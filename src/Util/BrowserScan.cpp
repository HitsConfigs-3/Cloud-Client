#include "Util/BrowserScan.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <utility>
#include <vector>

#include "Util/Json.h"

namespace fs = std::filesystem;

namespace BrowserScan {
namespace {

// Varints (LEB128 de LevelDB, hasta 64 bits).
bool Varint(const char* d, size_t len, size_t* at, unsigned long long* out) {
  unsigned long long v = 0;
  int shift = 0;
  size_t i = *at;
  while (i < len && shift <= 63) {
    const unsigned char b = (unsigned char)d[i++];
    v |= (unsigned long long)(b & 0x7F) << shift;
    if (!(b & 0x80)) {
      *at = i;
      *out = v;
      return true;
    }
    shift += 7;
  }
  return false;
}

unsigned long long Le64(const char* p) {
  unsigned long long v = 0;
  for (int i = 7; i >= 0; --i) v = (v << 8) | (unsigned char)p[i];
  return v;
}

std::string Lower(std::string s) {
  for (char& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

// --- Valor guardado: byte de tipo de Chromium + UTF-16LE (lo normal) o UTF-8
bool LooksUtf16(const char* d, size_t len) {
  if (len < 4) return false;
  size_t pairs = 0, nul = 0;
  for (size_t i = 1; i < len; i += 2) {
    ++pairs;
    if (d[i] == 0) ++nul;
  }
  return pairs >= 2 && nul * 2 >= pairs;
}

std::string DecodeStoredValue(const std::string& raw) {
  if (raw.empty()) return std::string();
  const char* d = raw.data();
  const size_t n = raw.size();
  size_t off = 0;
  if ((unsigned char)d[0] <= 1 && n > 3 && LooksUtf16(d + 1, n - 1)) off = 1;
  if (LooksUtf16(d + off, n - off)) return Utf16ToUtf8(d + off, n - off);
  return std::string(d + off, n - off);
}

// Un objeto que "parece" la cuenta de Discord: id de snowflake y usuario. Evita
// confundir con el `discord_id` de cualquier otra web.
bool LooksLikeDiscordUser(const std::string& json) {
  std::string id, user;
  if (!Json::StrAny(json, { "id", "discord_id", "discordId" }, &id)) return false;
  if (id.size() < 17 || id.size() > 20) return false;
  for (const char c : id)
    if (c < '0' || c > '9') return false;
  if (!Json::StrAny(json, { "username" }, &user) || user.empty()) return false;
  return true;
}

// Claves de Cloud Client dentro del almacen, mas las de la marca anterior
// (legacy). Las viejas se mantienen para poder leer sesiones ya guardadas en el
// navegador.
bool IsOurKey(const std::string& userKey) {
  static const char* kKeys[] = {
    "cloudclient_discord_user",
    "cloudclient_user",
    "cloudclient_auth",
    "cloudclient_discord_token",
    "pure_client_discord_user",
    "pure_client_user",
    "pure_client_auth",
    "pure_client_discord_token",
  };
  for (const char* k : kKeys)
    if (userKey.find(k) != std::string::npos) return true;
  return false;
}

// Mejor hallazgo del archivo, por numero de secuencia.
struct Hit {
  bool any = false;     // hay algo para nuestra clave
  bool live = false;    // y lo mas nuevo es un valor (no un borrado)
  unsigned long long seq = 0;
  std::string json;
};

void Consider(Hit* hit, const std::string& entryKey, const std::string& value) {
  // Clave interna = clave real + 8 bytes de (secuencia << 8 | tipo).
  if (entryKey.size() < 9) return;
  const std::string userKey = entryKey.substr(0, entryKey.size() - 8);
  const unsigned long long seqType = Le64(entryKey.data() + entryKey.size() - 8);
  const unsigned long long seq = seqType >> 8;
  const bool deleted = ((seqType & 0xFFull) == 0);   // kTypeDeletion

  const bool keyed = IsOurKey(userKey);
  std::string json;
  if (!deleted) {
    json = DecodeStoredValue(value);
    // Sin clave nuestra solo se acepta si el valor ES una cuenta de Discord.
    if (!keyed && !LooksLikeDiscordUser(json)) return;
  } else if (!keyed) {
    return;   // borrado de otro sitio: no nos interesa
  }
  if (hit->any && seq < hit->seq) return;                     // mas viejo
  if (hit->any && seq == hit->seq && hit->live && deleted) return;
  hit->any = true;
  hit->live = !deleted;
  hit->seq = seq;
  hit->json = deleted ? std::string() : json;
}

}  // namespace

namespace {

// Recorre un bloque de datos ya descomprimido. Las claves van comprimidas por
// prefijo (shared = bytes que repite de la anterior).
template <class F>
void WalkEntries(const std::string& blk, F&& visit) {
  const size_t n = blk.size();
  if (n < 5) return;
  const unsigned char* tail = (const unsigned char*)blk.data() + n - 4;
  const unsigned nrestart = (unsigned)tail[0] | ((unsigned)tail[1] << 8) |
                            ((unsigned)tail[2] << 16) | ((unsigned)tail[3] << 24);
  if (nrestart == 0 || (size_t)nrestart * 4 + 4 > n) return;
  const size_t end = n - 4 - (size_t)nrestart * 4;
  std::string prev;
  size_t at = 0;
  while (at < end) {
    unsigned long long shared = 0, unshared = 0, vlen = 0;
    if (!Varint(blk.data(), end, &at, &shared) || !Varint(blk.data(), end, &at, &unshared) ||
        !Varint(blk.data(), end, &at, &vlen))
      break;
    if (shared > prev.size() || at + unshared + vlen > n) break;
    std::string key = prev.substr(0, (size_t)shared);
    key.append(blk.data() + at, (size_t)unshared);
    at += (size_t)unshared;
    std::string value(blk.data() + at, (size_t)vlen);
    at += (size_t)vlen;
    prev = key;
    visit(key, value);
  }
}

// WAL de LevelDB: [crc32c(4)][len(2)][tipo(1)][payload]. Los registros partidos
// (FIRST..LAST) se reensamblan antes de leer clave y valor.
template <class F>
void WalkWal(const std::string& data, F&& visit) {
  const size_t n = data.size();
  size_t at = 0;
  std::string partial;
  while (at + 7 <= n) {
    const size_t recLen = (size_t)(unsigned char)data[at + 4] |
                          ((size_t)(unsigned char)data[at + 5] << 8);
    const unsigned type = (unsigned char)data[at + 6];
    at += 7;
    if (recLen == 0 && type == 0) continue;      // relleno preasignado
    if (type < 1 || type > 4) break;             // basura: se corta
    const size_t take = (std::min)(recLen, n - at);
    partial.append(data.data() + at, take);
    at += take;
    if (type == 1 || type == 4) {                // FULL o ultimo trozo
      const std::string& rec = partial;
      size_t p = 0;
      unsigned long long klen = 0, vlen = 0;
      if (Varint(rec.data(), rec.size(), &p, &klen) && p + klen + 8 <= rec.size()) {
        const std::string key(rec.data() + p, (size_t)klen);
        p += (size_t)klen + 8;                   // salta la secuencia interna
        if (Varint(rec.data(), rec.size(), &p, &vlen) && p + vlen <= rec.size())
          visit(key, std::string(rec.data() + p, (size_t)vlen));
      }
      partial.clear();
    }
  }
}

// Recorta el primer objeto JSON completo de `text` y comprueba que sea una
// cuenta. Vale para texto en bytes y para texto ya decodificado de UTF-16.
bool ObjectIn(const std::string& text, std::string* out) {
  const size_t start = text.find('{');
  if (start == std::string::npos) return false;
  std::string json;
  int depth = 0;
  bool inStr = false, esc = false;
  for (size_t i = start; i < text.size() && json.size() < 8192; ++i) {
    const char c = text[i];
    json.push_back(c);
    if (inStr) {
      if (esc) esc = false;
      else if (c == '\\') esc = true;
      else if (c == '"') inStr = false;
      continue;
    }
    if (c == '"') inStr = true;
    else if (c == '{') ++depth;
    else if (c == '}' && --depth == 0) break;
  }
  if (depth != 0) return false;
  std::string probe;
  if (!Json::StrAny(json, { "id", "discord_id", "username" }, &probe)) return false;
  if (out) *out = json;
  return true;
}

// Ultimo recurso: la clave aparece en crudo (formatos futuros, sqlite...).
bool RawScan(const char* data, size_t len, std::string* out) {
  const std::string key = SessionKey();
  if (!data || len <= key.size() + 8) return false;

  // 1) Clave en UTF-8/ASCII (Chromium la guarda asi): la ULTIMA aparicion.
  size_t best = std::string::npos;
  for (size_t i = 0; i + key.size() <= len; ++i) {
    if (data[i] != key[0]) continue;
    if (memcmp(data + i, key.data(), key.size()) == 0) best = i;
  }
  // 2) Clave en UTF-16LE (Firefox y volcados raros).
  std::string key16;
  key16.reserve(key.size() * 2);
  for (const char c : key) {
    key16.push_back(c);
    key16.push_back('\0');
  }
  for (size_t i = 0; i + key16.size() <= len; ++i) {
    if (memcmp(data + i, key16.data(), key16.size()) != 0) continue;
    const size_t tailLen = (std::min)((size_t)4096, len - i - key16.size());
    const std::string tail = Utf16ToUtf8(data + i + key16.size(), tailLen);
    std::string probe;
    if (Json::StrAny(tail, { "id", "discord_id", "username" }, &probe)) {
      if (out) *out = tail;
      return true;
    }
  }
  if (best == std::string::npos) return false;

  // Objeto JSON detras de la clave (cuenta llaves respetando cadenas).
  size_t at = best + key.size();
  const size_t searchEnd = (std::min)(len, at + 512);
  while (at < searchEnd && data[at] != '{') ++at;
  if (at >= searchEnd) return false;

  // En Chromium la CLAVE va en ASCII pero el VALOR en UTF-16LE: si el byte que
  // sigue al '{' es 0 hay que decodificar ANTES de contar llaves (si no, los
  // NUL intercalados rompen la lectura y el JSON sale vacio).
  if (at + 1 < len && data[at + 1] == 0) {
    const size_t tailLen = (std::min)((size_t)8192, len - at);
    return ObjectIn(Utf16ToUtf8(data + at, tailLen), out);
  }
  return ObjectIn(std::string(data + at, (std::min)((size_t)8192, len - at)), out);
}

}  // namespace

// ---------------------------------------------------------------------------
// Snappy
// ---------------------------------------------------------------------------
bool SnappyUncompress(const char* src, size_t len, std::string* out, size_t maxOut) {
  if (!src || len == 0) return false;
  size_t at = 0;
  unsigned long long ulen = 0;
  if (!Varint(src, len, &at, &ulen)) return false;
  if (ulen > maxOut) return false;
  std::string res;
  res.reserve((size_t)(std::min)(ulen, (unsigned long long)(1u << 16)));
  while (at < len && res.size() < ulen) {
    const unsigned char tag = (unsigned char)src[at++];
    const unsigned t = tag & 3;
    if (t == 0) {                                     // literal
      size_t ln = tag >> 2;
      if (ln >= 60) {
        const size_t extra = ln - 59;
        if (at + extra > len) return false;
        ln = 0;
        for (size_t i = 0; i < extra; ++i) ln |= (size_t)(unsigned char)src[at + i] << (8 * i);
        at += extra;
        ln += 1;
      } else {
        ln += 1;
      }
      if (at + ln > len) return false;
      res.append(src + at, ln);
      at += ln;
      continue;
    }
    size_t copy = 0;
    unsigned long long offset = 0;
    if (t == 1) {                                     // copia con offset de 1 byte
      copy = ((tag >> 2) & 7) + 4;
      if (at >= len) return false;
      offset = ((unsigned long long)(tag >> 5) << 8) | (unsigned char)src[at];
      at += 1;
    } else if (t == 2) {                              // offset de 2 bytes
      copy = (tag >> 2) + 1;
      if (at + 2 > len) return false;
      offset = (unsigned long long)(unsigned char)src[at] |
               ((unsigned long long)(unsigned char)src[at + 1] << 8);
      at += 2;
    } else {                                          // offset de 4 bytes
      copy = (tag >> 2) + 1;
      if (at + 4 > len) return false;
      for (int i = 3; i >= 0; --i) offset = (offset << 8) | (unsigned char)src[at + i];
      at += 4;
    }
    if (offset == 0 || offset > res.size()) return false;
    const size_t from = res.size() - (size_t)offset;
    if (res.size() + copy > maxOut) return false;
    for (size_t i = 0; i < copy; ++i) res.push_back(res[from + i]);   // copias solapadas
  }
  if (res.size() != ulen) return false;
  if (out) *out = std::move(res);
  return true;
}

bool DecodeTableBlock(const char* data, size_t len, size_t off, size_t size, std::string* out) {
  if (!data || size == 0 || off > len || off + size + 5 > len) return false;
  const unsigned type = (unsigned char)data[off + size];   // trailer: [tipo][crc32c]
  if (type == 0) {
    if (out) out->assign(data + off, size);
    return true;
  }
  if (type != 1) return false;
  return SnappyUncompress(data + off, size, out, kMaxBlock);
}

std::string Utf16ToUtf8(const char* data, size_t len) {
  std::string out;
  out.reserve(len);
  size_t i = 0;
  while (i + 1 < len) {
    const unsigned w = (unsigned char)data[i] | ((unsigned)(unsigned char)data[i + 1] << 8);
    i += 2;
    unsigned cp = w;
    if (w >= 0xD800 && w <= 0xDBFF) {                  // par subrogado
      if (i + 1 < len) {
        const unsigned lo = (unsigned char)data[i] | ((unsigned)(unsigned char)data[i + 1] << 8);
        if (lo >= 0xDC00 && lo <= 0xDFFF) {
          i += 2;
          cp = 0x10000u + ((w - 0xD800u) << 10) + (lo - 0xDC00u);
        } else {
          cp = '?';
        }
      } else {
        cp = '?';
      }
    } else if (w >= 0xDC00 && w <= 0xDFFF) {
      cp = '?';
    }
    if (cp < 0x80) {
      out.push_back((char)cp);
    } else if (cp < 0x800) {
      out.push_back((char)(0xC0 | (cp >> 6)));
      out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back((char)(0xE0 | (cp >> 12)));
      out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
      out.push_back((char)(0xF0 | (cp >> 18)));
      out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back((char)(0x80 | (cp & 0x3F)));
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// .ldb / .sst: tabla LevelDB
// ---------------------------------------------------------------------------
Store ReadTable(const char* data, size_t len, std::string* out) {
  if (!data || len < 48) return Store::Absent;
  static const unsigned char kMagic[8] = { 0x57, 0xfb, 0x80, 0x8b, 0x24, 0x75, 0x47, 0xdb };
  const char* footer = data + len - 48;
  if (memcmp(footer + 40, kMagic, 8) != 0) return Store::Absent;

  size_t at = 0;
  unsigned long long miOff = 0, miSize = 0, ixOff = 0, ixSize = 0;
  if (!Varint(footer, 48, &at, &miOff) || !Varint(footer, 48, &at, &miSize) ||
      !Varint(footer, 48, &at, &ixOff) || !Varint(footer, 48, &at, &ixSize))
    return Store::Absent;
  (void)miOff;
  (void)miSize;
  if (ixOff >= len || ixSize == 0 || ixOff + ixSize + 5 > len) return Store::Absent;

  std::string index;
  if (!DecodeTableBlock(data, len, (size_t)ixOff, (size_t)ixSize, &index)) return Store::Absent;

  Hit hit;
  WalkEntries(index, [&](const std::string&, const std::string& ival) {
    size_t p = 0;
    unsigned long long off = 0, size = 0;
    if (!Varint(ival.data(), ival.size(), &p, &off) || !Varint(ival.data(), ival.size(), &p, &size))
      return;
    if (off >= len || size == 0 || off + size + 5 > len) return;
    std::string blk;
    if (!DecodeTableBlock(data, len, (size_t)off, (size_t)size, &blk)) return;
    WalkEntries(blk, [&](const std::string& k, const std::string& v) { Consider(&hit, k, v); });
  });

  if (!hit.any) return Store::Absent;
  if (!hit.live) return Store::Deleted;
  if (out) *out = hit.json;
  return Store::Live;
}

// ---------------------------------------------------------------------------
// .log: WAL de LevelDB
// ---------------------------------------------------------------------------
Store ReadWal(const char* data, size_t len, std::string* out) {
  if (!data || len < 12) return Store::Absent;
  Hit hit;
  WalkWal(std::string(data, len), [&](const std::string& k, const std::string& v) {
    Consider(&hit, k, v);
  });
  if (!hit.any) return Store::Absent;
  if (!hit.live) return Store::Deleted;
  if (out) *out = hit.json;
  return Store::Live;
}

Store ReadUserJson(const char* data, size_t len, std::string* out) {
  Store r = ReadTable(data, len, out);
  if (r != Store::Absent) return r;
  r = ReadWal(data, len, out);
  if (r != Store::Absent) return r;
  std::string json;
  if (RawScan(data, len, &json)) {
    if (out) *out = json;
    return Store::Live;
  }
  return Store::Absent;
}

bool ExtractUserJson(const char* data, size_t len, std::string* out) {
  return ReadUserJson(data, len, out) == Store::Live;
}

namespace {

std::string ReadFileTail(const std::wstring& path, size_t maxBytes) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return std::string();
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0) {
    CloseHandle(h);
    return std::string();
  }
  unsigned long long start = 0;
  if (size.QuadPart > (long long)maxBytes) start = (unsigned long long)size.QuadPart - maxBytes;
  LARGE_INTEGER li{};
  li.QuadPart = (long long)start;
  SetFilePointerEx(h, li, nullptr, FILE_BEGIN);
  std::string out;
  out.resize((size_t)((unsigned long long)size.QuadPart - start));
  DWORD got = 0;
  if (!ReadFile(h, out.empty() ? nullptr : &out[0], (DWORD)out.size(), &got, nullptr)) {
    CloseHandle(h);
    return std::string();
  }
  out.resize(got);
  CloseHandle(h);
  return out;
}

// Perfiles con almacen local: Default y TODOS los "Profile N" (no solo 1..3).
void CollectProfiles(const fs::path& root, std::vector<fs::path>* out, size_t maxProfiles) {
  std::error_code ec;
  if (!fs::is_directory(root, ec)) return;
  auto hasStore = [](const fs::path& p) {
    std::error_code e2;
    return fs::is_directory(p / L"Local Storage" / L"leveldb", e2);
  };
  if (hasStore(root)) out->push_back(root);
  for (const auto& e : fs::directory_iterator(root, ec)) {
    if (ec || out->size() >= maxProfiles) break;
    std::error_code e3;
    if (!e.is_directory(e3)) continue;
    if (hasStore(e.path())) out->push_back(e.path());
  }
}

// Archivos del almacen, los MAS RECIENTES primero (ahi esta lo vivo).
void CollectStoreFiles(const fs::path& dir, std::vector<std::pair<long long, fs::path>>* out,
                       size_t maxFiles) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (ec || out->size() >= maxFiles) break;
    std::error_code e3;
    if (!e.is_regular_file(e3)) continue;
    const std::string ext = Lower(e.path().extension().string());
    if (ext != ".ldb" && ext != ".log" && ext != ".sst") continue;
    long long stamp = 0;
    const auto t = fs::last_write_time(e.path(), ec);
    if (!ec) stamp = (long long)t.time_since_epoch().count();
    out->push_back({ stamp, e.path() });
  }
  std::sort(out->begin(), out->end(),
            [](const std::pair<long long, fs::path>& a, const std::pair<long long, fs::path>& b) {
              return a.first > b.first;
            });
}

}  // namespace

bool FindInBrowsers(std::string* out, std::string* where, int budgetMs) {
  const DWORD start = GetTickCount();
  auto spent = [&]() { return (int)(GetTickCount() - start) > budgetMs; };

  auto env = [](const wchar_t* name) -> fs::path {
    wchar_t buf[MAX_PATH * 2] = L"";
    const DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 2);
    return (n && n < MAX_PATH * 2) ? fs::path(buf) : fs::path();
  };
  const fs::path local = env(L"LOCALAPPDATA");
  const fs::path roaming = env(L"APPDATA");

  struct Browser {
    fs::path root;
    const char* label;
  };
  std::vector<Browser> browsers;
  auto add = [&](const fs::path& base, const wchar_t* vendor, const char* label) {
    if (!base.empty()) browsers.push_back({ base / vendor / L"User Data", label });
  };
  add(local, L"Google\\Chrome", "Chrome");
  add(local, L"Google\\Chrome Beta", "Chrome Beta");
  add(local, L"Google\\Chrome SxS", "Chrome Canary");
  add(local, L"Microsoft\\Edge", "Edge");
  add(local, L"Microsoft\\Edge Beta", "Edge Beta");
  add(local, L"BraveSoftware\\Brave-Browser", "Brave");
  add(local, L"BraveSoftware\\Brave-Browser-Beta", "Brave Beta");
  add(local, L"Vivaldi", "Vivaldi");
  add(local, L"Chromium", "Chromium");
  add(local, L"Yandex\\YandexBrowser", "Yandex");
  if (!roaming.empty()) browsers.push_back({ roaming / L"Opera Software\\Opera Stable", "Opera" });
  if (!roaming.empty()) browsers.push_back({ roaming / L"Opera Software\\Opera GX Stable", "Opera GX" });

  bool sawDeletion = false;
  for (const Browser& b : browsers) {
    if (spent()) break;
    std::vector<fs::path> profiles;
    CollectProfiles(b.root, &profiles, 8);
    for (const fs::path& prof : profiles) {
      if (spent()) break;
      std::vector<std::pair<long long, fs::path>> files;
      CollectStoreFiles(prof / L"Local Storage" / L"leveldb", &files, 20);
      for (const auto& fp : files) {
        if (spent()) break;
        const std::string blob = ReadFileTail(fp.second.wstring(), 24u * 1024u * 1024u);
        if (blob.empty()) continue;
        std::string json;
        const Store r = (Lower(fp.second.extension().string()) == ".log")
                            ? ReadWal(blob.data(), blob.size(), &json)
                            : ReadTable(blob.data(), blob.size(), &json);
        if (r == Store::Live) {
          if (out) *out = json;
          if (where) *where = b.label;
          return true;
        }
        if (r == Store::Deleted) sawDeletion = true;
      }
    }
  }

// Firefox: sqlite por origen (el valor va en texto).
  if (!roaming.empty() && !spent()) {
    const fs::path ff = roaming / L"Mozilla\\Firefox\\Profiles";
    std::error_code ec;
    if (fs::is_directory(ff, ec)) {
      std::vector<std::pair<long long, fs::path>> files;
      for (const auto& p : fs::directory_iterator(ff, ec)) {
        if (ec) break;
        std::error_code e3;
        const fs::path dir = p.path() / L"storage" / L"default";
        if (!fs::is_directory(dir, e3)) continue;
        for (const auto& q : fs::directory_iterator(dir, e3)) {
          if (e3) break;
          const fs::path ls = q.path() / L"ls";
          if (!fs::is_directory(ls, e3)) continue;
          for (const auto& f : fs::directory_iterator(ls, e3)) {
            if (e3) break;
            std::error_code e4;
            if (!f.is_regular_file(e4)) continue;
            if (Lower(f.path().extension().string()) != ".sqlite") continue;
            files.push_back({ 0, f.path() });
          }
        }
      }
      for (const auto& fp : files) {
        if (spent()) break;
        const std::string blob = ReadFileTail(fp.second.wstring(), 16u * 1024u * 1024u);
        if (blob.empty()) continue;
        std::string json;
        if (RawScan(blob.data(), blob.size(), &json)) {
          if (out) *out = json;
          if (where) *where = "Firefox";
          return true;
        }
      }
    }
  }

  // Nada vivo: si lo mas nuevo fue un cierre de sesion, se dice ("deleted").
  if (sawDeletion && where) *where = "deleted";
  return false;
}

}  // namespace BrowserScan