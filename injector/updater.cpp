#include "updater.h"

#include "Util/Http.h"
#include "Util/Json.h"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <mutex>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace Updater {
namespace {

// ---------------------------------------------------------------------------
// Limites y nombres
// ---------------------------------------------------------------------------
constexpr long long kMinPayload = 16 * 1024;         // un DLL real pesa MUCHO mas
constexpr long long kMaxPayload = 256 * 1024 * 1024;
constexpr DWORD kManifestTimeoutMs = 6000;
constexpr DWORD kDownloadTimeoutMs = 20000;
constexpr int kSwapRetries = 4;
// Cuanto se recuerda un build que no llego a inyectarse. Pasado ese plazo se
// vuelve a intentar (por si el fallo fue del entorno y no del build).
constexpr long long kBlockExpirySec = 7 * 24 * 60 * 60;

const wchar_t* kMutexName = L"Local\\CloudClientPayloadUpdate";
const wchar_t* kUserAgent = L"CloudLoader/6.0";

// ---------------------------------------------------------------------------
// Cadenas / rutas
// ---------------------------------------------------------------------------
std::wstring ToWide(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  if (n <= 0) return {};
  std::wstring out((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
  return out;
}

std::string ToUtf8(const std::wstring& s) {
  if (s.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return {};
  std::string out((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n, nullptr, nullptr);
  return out;
}

std::wstring FileNameOf(const std::wstring& path) {
  const size_t p = path.find_last_of(L"\\/");
  return (p == std::wstring::npos) ? path : path.substr(p + 1);
}

std::wstring ExeDir() {
  wchar_t self[MAX_PATH * 2]{};
  const DWORD n = GetModuleFileNameW(nullptr, self, (DWORD)(sizeof(self) / sizeof(self[0])));
  std::wstring dir(self, n);
  const size_t p = dir.find_last_of(L"\\/");
  if (p != std::wstring::npos) dir.resize(p + 1);
  return dir;
}

bool FileExists(const std::wstring& path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string ReadAll(const std::wstring& path) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return {};
  std::string out;
  char buf[4096];
  for (;;) {
    DWORD got = 0;
    if (!ReadFile(f, buf, sizeof(buf), &got, nullptr) || !got) break;
    out.append(buf, got);
    if (out.size() > 64u * 1024u) break;   // solo leemos marcadores pequenos
  }
  CloseHandle(f);
  return out;
}

bool WriteAll(const std::wstring& path, const std::string& data) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD wrote = 0;
  const bool ok = WriteFile(f, data.data(), (DWORD)data.size(), &wrote, nullptr) &&
                  wrote == data.size();
  CloseHandle(f);
  return ok;
}

// Carpetas de estado: %LOCALAPPDATA%\CloudClient, junto a la sesion DPAPI. Si
// no existe se cae a la carpeta del exe (nunca a un temporal volatil).
std::wstring StateDir() {
  wchar_t buf[MAX_PATH * 2]{};
  const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
  if (n > 0 && n < (DWORD)(sizeof(buf) / sizeof(buf[0]))) {
    std::wstring dir(buf);
    dir += L"\\CloudClient";
    CreateDirectoryW(dir.c_str(), nullptr);   // ya existe -> ERROR_ALREADY_EXISTS, se ignora
    dir += L"\\";
    return dir;
  }
  return ExeDir();
}

std::wstring SafeStem(const std::wstring& destPath) {
  std::wstring stem = FileNameOf(destPath);
  for (wchar_t& c : stem) {
    const bool safe = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                      (c >= L'0' && c <= L'9') || c == L'_' || c == L'-';
    if (!safe) c = L'_';
  }
  if (stem.empty()) stem = L"payload";
  return stem;
}

std::wstring StatePath(const std::wstring& destPath) {
  return StateDir() + SafeStem(destPath) + L".state";
}

std::wstring PendingPath(const std::wstring& destPath) {
  return StateDir() + SafeStem(destPath) + L".pending";
}

// ---------------------------------------------------------------------------
// SHA-256 (BCrypt, incremental: se hashea mientras se escribe)
// ---------------------------------------------------------------------------
class Sha256 {
 public:
  Sha256() {
    if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return;
    DWORD cbObj = 0, got = 0;
    if (BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, (PUCHAR)&cbObj, sizeof(cbObj), &got, 0) != 0)
      return;
    obj_.resize(cbObj);
    if (BCryptCreateHash(alg_, &hash_, obj_.empty() ? nullptr : obj_.data(), (ULONG)obj_.size(),
                         nullptr, 0, 0) != 0)
      return;
    valid_ = true;
  }

  ~Sha256() {
    if (hash_) BCryptDestroyHash(hash_);
    if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
  }

  Sha256(const Sha256&) = delete;
  Sha256& operator=(const Sha256&) = delete;

  bool Valid() const { return valid_; }

  bool Update(const void* data, DWORD len) {
    return valid_ && BCryptHashData(hash_, (PUCHAR)data, len, 0) == 0;
  }

  bool Final(std::string* hex) {
    if (!valid_) return false;
    unsigned char out[32];
    if (BCryptFinishHash(hash_, out, sizeof(out), 0) != 0) return false;
    valid_ = false;
    static const char* kHex = "0123456789abcdef";
    hex->clear();
    hex->reserve(64);
    for (unsigned char c : out) {
      hex->push_back(kHex[c >> 4]);
      hex->push_back(kHex[c & 0x0F]);
    }
    return true;
  }

 private:
  BCRYPT_ALG_HANDLE alg_ = nullptr;
  BCRYPT_HASH_HANDLE hash_ = nullptr;
  std::vector<unsigned char> obj_;
  bool valid_ = false;
};

std::string HexOf(const unsigned char* data, size_t n) {
  static const char* kHex = "0123456789abcdef";
  std::string out;
  out.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) {
    out.push_back(kHex[data[i] >> 4]);
    out.push_back(kHex[data[i] & 0x0F]);
  }
  return out;
}

bool IsSha256Hex(const std::string& s) {
  if (s.size() != 64) return false;
  for (unsigned char c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

std::string NormalizeHex(std::string s) {
  // Acepta "sha256:<hex>", "0x<hex>", mayusculas y separadores.
  const size_t colon = s.find(':');
  if (colon != std::string::npos && colon <= 8) s = s.substr(colon + 1);
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '-' || c == '"') continue;
    out.push_back((char)std::tolower(c));
  }
  if (out.rfind("0x", 0) == 0) out = out.substr(2);
  return out;
}

// ---------------------------------------------------------------------------
// URL: esquema permitido y resolucion de relativas
// ---------------------------------------------------------------------------
struct UrlParts {
  bool ok = false;
  bool https = false;
  std::wstring host;
  std::wstring path;
  INTERNET_PORT port = 0;
};

UrlParts SplitUrl(const std::wstring& url) {
  UrlParts p;
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256] = L"";
  wchar_t path[4096] = L"";
  uc.lpszHostName = host;
  uc.dwHostNameLength = 255;
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = 4095;
  if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return p;
  p.ok = true;
  p.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
  p.host = host;
  p.path = path;
  p.port = uc.nPort;
  return p;
}

bool IsLocalHost(const std::wstring& host) {
  return _wcsicmp(host.c_str(), L"localhost") == 0 || host == L"127.0.0.1" || host == L"::1";
}

// https siempre; http solo para desarrollo local. Devuelve las partes ya
// validadas para reutilizarlas.
bool UrlAllowed(const std::wstring& url, UrlParts* out) {
  const UrlParts p = SplitUrl(url);
  if (!p.ok) return false;
  if (!p.https && !IsLocalHost(p.host)) return false;
  if (out) *out = p;
  return true;
}

std::wstring ResolveUrl(const std::wstring& base, const std::string& ref8) {
  std::wstring ref = ToWide(ref8);
  if (ref.empty()) return {};
  if (ref.rfind(L"https://", 0) == 0 || ref.rfind(L"http://", 0) == 0) return ref;
  const UrlParts b = SplitUrl(base);
  if (!b.ok) return {};
  const std::wstring scheme = b.https ? L"https://" : L"http://";
  std::wstring origin = scheme + b.host;
  const INTERNET_PORT defaultPort = b.https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
  if (b.port && b.port != defaultPort) origin += L":" + std::to_wstring((unsigned)b.port);
  if (ref.rfind(L"//", 0) == 0) return scheme + ref.substr(2);
  if (ref[0] == L'/') return origin + ref;
  std::wstring dir = b.path;
  const size_t q = dir.find(L'?');
  if (q != std::wstring::npos) dir.resize(q);
  const size_t slash = dir.find_last_of(L'/');
  dir.resize(slash == std::wstring::npos ? 0 : slash + 1);
  if (dir.empty()) dir = L"/";
  return origin + dir + ref;
}

// ---------------------------------------------------------------------------
// Descarga en streaming + SHA-256 mientras escribe
// ---------------------------------------------------------------------------
bool HttpDownload(const std::wstring& url, const std::string& bearer, const std::wstring& dest,
                  long long expectedSize, std::string* outSha, long long* outBytes,
                  std::string* err) {
  *err = "descarga fallida";
  UrlParts parts;
  if (!UrlAllowed(url, &parts)) {
    *err = "URL de descarga insegura (se exige https)";
    return false;
  }

  HINTERNET ses = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) {
    *err = "WinHttpOpen fallo";
    return false;
  }
  WinHttpSetTimeouts(ses, 5000, 5000, (int)kDownloadTimeoutMs, (int)kDownloadTimeoutMs);

  HINTERNET con = WinHttpConnect(ses, parts.host.c_str(), parts.port, 0);
  HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", parts.path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           parts.https ? WINHTTP_FLAG_SECURE : 0)
                      : nullptr;

  std::string why;
  bool ok = false;
  HANDLE file = INVALID_HANDLE_VALUE;

  if (!con) {
    why = "no se pudo conectar con el servidor del payload";
  } else if (!req) {
    why = "no se pudo abrir la peticion de descarga";
  } else {
    std::wstring headers = L"Accept: application/octet-stream\r\n";
    if (!bearer.empty()) headers += ToWide("Authorization: Bearer " + bearer) + L"\r\n";
    const BOOL sent = WinHttpSendRequest(
        req, headers.c_str(), (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(req, nullptr)) {
      why = "sin conexion con el servidor del payload";
    } else {
      DWORD status = 0, slen = sizeof(status);
      WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
      if (status != 200) {
        char b[96];
        snprintf(b, sizeof(b), "el servidor respondio HTTP %lu al descargar", (unsigned long)status);
        why = b;
      } else {
        file = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
          why = "no se puede escribir junto al inyector";
        } else {
          Sha256 sha;
          std::vector<char> buf(64u * 1024u);
          long long total = 0;
          bool ioOk = sha.Valid();
          while (ioOk) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) {
              why = "descarga interrumpida";
              ioOk = false;
              break;
            }
            if (avail == 0) break;
            const DWORD want = (DWORD)(std::min)((size_t)avail, buf.size());
            DWORD got = 0;
            if (!WinHttpReadData(req, buf.data(), want, &got) || !got) {
              why = "descarga interrumpida";
              ioOk = false;
              break;
            }
            total += got;
            if (total > kMaxPayload) {
              why = "el payload publicado es demasiado grande";
              ioOk = false;
              break;
            }
            DWORD wrote = 0;
            if (!WriteFile(file, buf.data(), got, &wrote, nullptr) || wrote != got) {
              why = "no se pudo escribir el payload descargado";
              ioOk = false;
              break;
            }
            if (!sha.Update(buf.data(), got)) {
              why = "no se pudo calcular la huella del payload";
              ioOk = false;
              break;
            }
          }
          FlushFileBuffers(file);
          CloseHandle(file);
          file = INVALID_HANDLE_VALUE;

          std::string digest;
          if (ioOk && !sha.Final(&digest)) {
            why = "no se pudo cerrar la huella del payload";
            ioOk = false;
          }
          if (ioOk && expectedSize > 0 && total != expectedSize) {
            why = "el tamano descargado no coincide con el publicado";
            ioOk = false;
          }
          if (ioOk && total < kMinPayload) {
            why = "el payload descargado es demasiado pequeno";
            ioOk = false;
          }
          if (ioOk) {
            *outSha = digest;
            *outBytes = total;
            ok = true;
          }
        }
      }
    }
  }

  if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
  if (req) WinHttpCloseHandle(req);
  if (con) WinHttpCloseHandle(con);
  WinHttpCloseHandle(ses);
  if (!ok) {
    DeleteFileW(dest.c_str());
    *err = why.empty() ? "descarga del payload fallida" : why;
  }
  return ok;
}

// Cabecera PE valida: MZ + PE\0\0 + AMD64 + IMAGE_FILE_DLL. Evita publicar un
// HTML de error o un ejecutable equivocado.
bool LooksLikePe64Dll(const std::wstring& path) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;

  bool ok = false;
  IMAGE_DOS_HEADER dos{};
  DWORD got = 0;
  if (ReadFile(f, &dos, sizeof(dos), &got, nullptr) && got == sizeof(dos) &&
      dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0 &&
      dos.e_lfanew < 4 * 1024 * 1024) {
    if (SetFilePointer(f, dos.e_lfanew, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER) {
      DWORD sig = 0;
      IMAGE_FILE_HEADER fh{};
      if (ReadFile(f, &sig, sizeof(sig), &got, nullptr) && got == sizeof(sig) &&
          sig == IMAGE_NT_SIGNATURE &&
          ReadFile(f, &fh, sizeof(fh), &got, nullptr) && got == sizeof(fh)) {
        ok = fh.Machine == IMAGE_FILE_MACHINE_AMD64 && (fh.Characteristics & IMAGE_FILE_DLL) != 0;
      }
    }
  }
  CloseHandle(f);
  return ok;
}

// Renombrado atomico con reintentos (antivirus y el propio juego pueden tener
// el archivo abierto un instante).
bool MoveWithRetry(const std::wstring& from, const std::wstring& to, bool replace) {
  for (int i = 0; i < kSwapRetries; ++i) {
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (MoveFileExW(from.c_str(), to.c_str(), flags)) return true;
    if (GetLastError() == ERROR_FILE_NOT_FOUND) return false;
    Sleep(200);
  }
  return false;
}

// ---------------------------------------------------------------------------
// Manifiesto
// ---------------------------------------------------------------------------
struct Manifest {
  bool ok = false;
  std::string version;
  std::string url;
  std::string sha256;
  long long size = 0;
  std::string notes;
  bool mandatory = false;
};

Manifest ParseManifest(const std::string& doc, const std::string& channel) {
  Manifest m;
  std::string_view obj(doc);
  const std::string_view channels = Json::Object(doc, "channels");
  if (!channels.empty()) {
    // Nada de caer a "stable" si se pidio "beta": cada canal publica su build y
    // mezclarlos instalaria el DLL equivocado.
    const std::string_view sub = Json::Object(channels, channel.c_str());
    if (sub.empty()) return m;   // m.ok sigue false
    obj = sub;
  }

  Json::StrAny(obj, {"version", "build", "buildId", "build_id"}, &m.version);
  Json::StrAny(obj, {"url", "dll", "download_url", "downloadUrl", "download"}, &m.url);
  Json::StrAny(obj, {"sha256", "hash", "checksum"}, &m.sha256);
  Json::StrAny(obj, {"notes", "changelog", "description"}, &m.notes);
  double size = 0;
  if (Json::Num(obj, "size", &size) || Json::Num(obj, "bytes", &size))
    m.size = (long long)size;
  if (!Json::Bool(obj, "mandatory", &m.mandatory)) Json::Bool(obj, "required", &m.mandatory);
  m.sha256 = NormalizeHex(m.sha256);
  m.ok = !m.url.empty();
  return m;
}

// ---------------------------------------------------------------------------
// Estado en disco
// ---------------------------------------------------------------------------
struct State {
  std::string version;         // version del build que hay en `dest`
  std::string sha;             // sha del build que hay en `dest`
  std::string blocked;         // sha de un build que no llego a inyectarse
  std::string blockedVersion;
  long long blockedAt = 0;     // epoch (seg)
};

long long NowSec() { return (long long)time(nullptr); }

State ReadState(const std::wstring& destPath) {
  State st;
  const std::string data = ReadAll(StatePath(destPath));
  size_t at = 0;
  while (at < data.size()) {
    size_t end = data.find('\n', at);
    if (end == std::string::npos) end = data.size();
    const std::string line = data.substr(at, end - at);
    const size_t eq = line.find('=');
    if (eq != std::string::npos) {
      const std::string k = line.substr(0, eq);
      const std::string v = line.substr(eq + 1);
      if (k == "version") st.version = v;
      else if (k == "sha256") st.sha = v;
      else if (k == "blocked") st.blocked = v;
      else if (k == "blockedVersion") st.blockedVersion = v;
      else if (k == "blockedAt") st.blockedAt = strtoll(v.c_str(), nullptr, 10);
    }
    at = end + 1;
  }
  return st;
}

void WriteState(const std::wstring& destPath, const State& st) {
  std::string body = "dest=" + ToUtf8(FileNameOf(destPath)) + "\n";
  body += "version=" + st.version + "\n";
  body += "sha256=" + st.sha + "\n";
  body += "blocked=" + st.blocked + "\n";
  body += "blockedVersion=" + st.blockedVersion + "\n";
  body += "blockedAt=" + std::to_string(st.blockedAt) + "\n";
  WriteAll(StatePath(destPath), body);
}

// Un build queda bloqueado si no llego a inyectarse y aun no ha caducado.
bool IsBlocked(const State& st, const std::string& sha) {
  if (!IsSha256Hex(st.blocked) || st.blocked != sha) return false;
  if (st.blockedAt == 0) return false;
  return NowSec() - st.blockedAt < kBlockExpirySec;
}

// ---------------------------------------------------------------------------
// Rollback de una actualizacion que no llego a inyectarse
// ---------------------------------------------------------------------------
struct Pending {
  std::string prev;         // sha del .bak
  std::string prevVersion;  // version del .bak
  std::string inst;         // sha instalado
  std::string instVersion;  // version instalada
};

Pending ReadPending(const std::wstring& destPath) {
  Pending p;
  const std::string data = ReadAll(PendingPath(destPath));
  size_t at = 0;
  while (at < data.size()) {
    size_t end = data.find('\n', at);
    if (end == std::string::npos) end = data.size();
    const std::string line = data.substr(at, end - at);
    const size_t eq = line.find('=');
    if (eq != std::string::npos) {
      const std::string k = line.substr(0, eq);
      const std::string v = line.substr(eq + 1);
      if (k == "prev") p.prev = v;
      else if (k == "prevVersion") p.prevVersion = v;
      else if (k == "inst") p.inst = v;
      else if (k == "version") p.instVersion = v;
    }
    at = end + 1;
  }
  return p;
}

// Actualizacion hecha por ESTE proceso (para no revertir un `.bak` viejo).
// El hilo del payload escribe; la interfaz lee al llegar WM_APP_PAYLOAD_DONE,
// asi que se protege con un mutex (no se asume el orden de memoria del mensaje).
std::mutex g_swapMtx;
std::wstring g_updatedDest;
std::string g_updatedPrevSha;
std::string g_updatedPrevVersion;
std::string g_updatedNewSha;
std::wstring g_pendingPath;

void ClearGlobals() {
  std::lock_guard<std::mutex> lock(g_swapMtx);
  g_updatedDest.clear();
  g_updatedPrevSha.clear();
  g_updatedPrevVersion.clear();
  g_updatedNewSha.clear();
  g_pendingPath.clear();
}

// Exclusividad entre dos loaders abiertos a la vez.
struct UpdateLock {
  HANDLE h = nullptr;
  bool owned = false;

  UpdateLock() {
    h = CreateMutexW(nullptr, FALSE, kMutexName);
    if (!h) return;
    const DWORD w = WaitForSingleObject(h, 20000);
    owned = (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED);
  }
  ~UpdateLock() {
    if (h) {
      if (owned) ReleaseMutex(h);
      CloseHandle(h);
    }
  }
};

// ---------------------------------------------------------------------------
// Comparacion: el SHA del DLL local manda. Sin SHA se usa la version guardada.
// ---------------------------------------------------------------------------
bool NeedUpdate(bool haveLocal, const std::string& localSha, const Manifest& m,
                const std::string& stateVersion) {
  if (IsSha256Hex(m.sha256)) return !haveLocal || localSha != m.sha256;
  if (!m.version.empty()) return !haveLocal || stateVersion != m.version;
  return !haveLocal;
}

std::string VersionNote(const Manifest& m, const std::string& fallback) {
  if (!m.version.empty()) return m.version;
  return fallback;
}

}  // namespace

// ---------------------------------------------------------------------------
// API publica
// ---------------------------------------------------------------------------
std::string FileSha256(const std::wstring& path) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return {};
  Sha256 sha;
  if (!sha.Valid()) {
    CloseHandle(f);
    return {};
  }
  std::vector<unsigned char> buf(64u * 1024u);
  bool ok = true;
  for (;;) {
    DWORD got = 0;
    if (!ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr)) {
      ok = false;
      break;
    }
    if (!got) break;
    if (!sha.Update(buf.data(), got)) {
      ok = false;
      break;
    }
  }
  CloseHandle(f);
  if (!ok) return {};
  std::string hex;
  if (!sha.Final(&hex)) return {};
  return hex;
}

Result CheckAndApply(const std::wstring& destPath, const std::wstring& manifestUrl,
                     const std::string& bearer, const std::string& channel) {
  Result r;
  ClearGlobals();

  // Exclusividad: dos loaders abiertos a la vez no deben pisarse el payload.
  UpdateLock lock;
  const bool locked = lock.owned;

  // 1) Si la sesion anterior intento inyectar un build que fallo, se vuelve al
  //    anterior UNA vez (y se avisa en la pantalla).
  if (ReconcilePending(destPath)) {
    r.changed = true;
    r.note = "rollback · version anterior restaurada";
  }

  bool haveLocal = FileExists(destPath);
  std::string localSha = haveLocal ? FileSha256(destPath) : std::string();
  State st = ReadState(destPath);
  const std::string stateVersion = st.version;
  const std::wstring partPath = destPath + L".part";
  const std::wstring bakPath = destPath + L".bak";

  if (manifestUrl.empty()) {
    r.havePayload = haveLocal;
    r.version = stateVersion;
    if (!haveLocal) r.error = "no se encontro " + ToUtf8(FileNameOf(destPath));
    return r;
  }

  // 2) Manifiesto. Cualquier fallo de red con un DLL local valido es fail-open:
  //    se juega con lo que ya habia (el motivo queda en `error` para el log).
  Http::Headers headers;
  headers.push_back("Accept: application/json");
  headers.push_back("X-CloudClient-Channel: " + (channel.empty() ? std::string("stable") : channel));
  headers.push_back("X-CloudClient-Loader: 6.0");
  if (!bearer.empty()) headers.push_back("Authorization: Bearer " + bearer);

  const Http::Response resp =
      Http::Request("GET", ToUtf8(manifestUrl), headers, "", (int)kManifestTimeoutMs, 256u * 1024u);

  auto failOpen = [&](const std::string& why) {
    r.havePayload = haveLocal;
    r.version = stateVersion;
    r.error = why;   // se conserva para el log; el arranque solo mira havePayload
    if (haveLocal) r.note = "sin comprobar actualizaciones · copia local";
    return r;
  };

  if (!resp.Ok()) {
    if (resp.status)
      return failOpen("el manifiesto respondio HTTP " + std::to_string(resp.status));
    return failOpen(resp.error.empty() ? "sin conexion con el servidor de actualizaciones"
                                      : resp.error);
  }

  Manifest m = ParseManifest(resp.body, channel);
  if (!m.ok) return failOpen("manifiesto de actualizacion invalido");
  r.version = VersionNote(m, stateVersion);

  // Un build que ya fallo al inyectarse no se vuelve a instalar hasta que
  // caduque el bloqueo o se publique otro. Sin esto, el rollback y la
  // actualizacion se pelearian en cada arranque.
  if (haveLocal && IsBlocked(st, m.sha256)) {
    r.havePayload = true;
    r.note = "el build publicado no arranco · se usa la copia anterior";
    return r;
  }

  // 3) ¿Hace falta bajar algo?
  if (!NeedUpdate(haveLocal, localSha, m, stateVersion)) {
    r.havePayload = haveLocal;
    r.note = m.version.empty() ? "al dia" : ("al dia · v" + m.version);
    if (haveLocal) {
      State out = st;
      out.version = m.version.empty() ? st.version : m.version;
      out.sha = localSha;
      if (out.blocked != m.sha256) {   // el build bloqueado ya no es el publicado
        out.blocked.clear();
        out.blockedVersion.clear();
        out.blockedAt = 0;
      }
      WriteState(destPath, out);
    }
    return r;
  }

  if (!locked) {
    r.havePayload = haveLocal;
    if (!haveLocal) r.error = "otro loader esta actualizando el cliente";
    else r.note = "actualizacion en curso en otro loader · copia local";
    return r;
  }

  const std::wstring dlUrl = ResolveUrl(manifestUrl, m.url);
  if (dlUrl.empty()) return failOpen("URL de descarga invalida en el manifiesto");
  if (!UrlAllowed(dlUrl, nullptr)) return failOpen("URL de descarga insegura (se exige https)");

  DeleteFileW(partPath.c_str());
  std::string newSha;
  long long bytes = 0;
  std::string dlErr;
  if (!HttpDownload(dlUrl, bearer, partPath, m.size, &newSha, &bytes, &dlErr)) {
    return failOpen(dlErr);
  }

  // 4) Verificacion ANTES de tocar el archivo bueno.
  if (IsSha256Hex(m.sha256) && newSha != m.sha256) {
    DeleteFileW(partPath.c_str());
    return failOpen("la huella del build publicado no coincide");
  }
  if (!LooksLikePe64Dll(partPath)) {
    DeleteFileW(partPath.c_str());
    return failOpen("el build publicado no es un DLL x64 valido");
  }

  // 5) Sustitucion atomica: local -> .bak, .part -> local. Si el segundo paso
  //    falla, se restaura el anterior en el acto.
  const bool hadLocal = FileExists(destPath);
  if (hadLocal && !MoveWithRetry(destPath, bakPath, true)) {
    DeleteFileW(partPath.c_str());
    return failOpen("el DLL esta en uso; cierra Minecraft y vuelve a abrir el loader");
  }
  if (!MoveWithRetry(partPath, destPath, true)) {
    if (hadLocal) MoveWithRetry(bakPath, destPath, true);
    DeleteFileW(partPath.c_str());
    return failOpen("no se pudo colocar el payload actualizado en su sitio");
  }

  State out;
  out.version = m.version;
  out.sha = newSha;
  WriteState(destPath, out);

  {
    std::lock_guard<std::mutex> lock(g_swapMtx);
    g_updatedDest = destPath;
    g_updatedPrevSha = hadLocal ? localSha : std::string();
    g_updatedPrevVersion = stateVersion;
    g_updatedNewSha = newSha;
  }

  r.havePayload = true;
  r.updated = true;
  r.changed = true;
  r.version = m.version;
  r.note = m.version.empty() ? "payload actualizado" : ("actualizado a v" + m.version);
  return r;
}

void MarkInjectionPending(const std::wstring& destPath) {
  std::wstring expectedDest;
  std::string prev;
  std::string prevVersion;
  std::string inst;
  {
    std::lock_guard<std::mutex> lock(g_swapMtx);
    expectedDest = g_updatedDest;
    prev = g_updatedPrevSha;
    prevVersion = g_updatedPrevVersion;
    inst = g_updatedNewSha;
  }
  if (expectedDest.empty() || _wcsicmp(expectedDest.c_str(), destPath.c_str()) != 0) return;
  const std::string current = FileSha256(destPath);
  if (current.empty() || current != inst) return;   // alguien lo cambio por su cuenta

  const State st = ReadState(destPath);
  std::string body = "prev=" + prev + "\n";
  body += "prevVersion=" + prevVersion + "\n";
  body += "inst=" + inst + "\n";
  body += "version=" + st.version + "\n";
  const std::wstring path = PendingPath(destPath);
  if (WriteAll(path, body)) {
    std::lock_guard<std::mutex> lock(g_swapMtx);
    g_pendingPath = path;
  }
}

void CommitInjection() {
  std::wstring path;
  {
    std::lock_guard<std::mutex> lock(g_swapMtx);
    path = g_pendingPath;
    g_pendingPath.clear();
  }
  if (!path.empty()) DeleteFileW(path.c_str());
}

bool ReconcilePending(const std::wstring& destPath) {
  const std::wstring path = PendingPath(destPath);
  if (!FileExists(path)) return false;

  const Pending p = ReadPending(destPath);
  bool restored = false;
  const std::wstring bak = destPath + L".bak";
  if (!p.prev.empty() && !p.inst.empty() && FileExists(destPath) && FileExists(bak)) {
    const std::string cur = FileSha256(destPath);
    const std::string old = FileSha256(bak);
    // Solo se revierte si el archivo sigue siendo EXACTAMENTE el build que no
    // llego a inyectarse y el `.bak` es exactamente el anterior.
    if (cur == p.inst && old == p.prev) restored = MoveWithRetry(bak, destPath, true);
  }
  if (restored) {
    // Se recuerda el build que fallo para no reinstalarlo en bucle y se
    // reescribe el estado del build que vuelve a estar en su sitio.
    State st;
    st.version = p.prevVersion;
    st.sha = p.prev;
    st.blocked = p.inst;
    st.blockedVersion = p.instVersion;
    st.blockedAt = NowSec();
    WriteState(destPath, st);
  }
  DeleteFileW(path.c_str());
  return restored;
}

}  // namespace Updater