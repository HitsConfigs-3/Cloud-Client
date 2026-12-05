#include "Util/Music.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace Music {
namespace {

// ---------------------------------------------------------------------------
// Estado del motor
// ---------------------------------------------------------------------------
constexpr const wchar_t* kAlias = L"cloudmusic";

std::vector<Track> g_tracks;
int  g_index = -1;          // pista seleccionada (-1 = ninguna)
bool g_open = false;        // hay un archivo abierto en el motor MCI
bool g_playing = false;     // el sondeo confirma el modo del motor
bool g_paused = false;
long long g_posMs = 0;
long long g_lenMs = 0;
float g_volume = 0.80f;
bool g_shuffle = false;
int  g_repeat = 1;          // 0 = off, 1 = toda la lista, 2 = una pista

std::vector<LyricLine> g_lyrics;
std::string g_cover;

// Generador xorshift: aleatorio de la lista sin <random> en el render.
unsigned NextRandom() {
  static unsigned s_state = 0x9E3779B9u;
  s_state ^= s_state << 13;
  s_state ^= s_state >> 17;
  s_state ^= s_state << 5;
  return s_state;
}

// Declaraciones adelantadas (implementacion en las partes 2/3 del archivo).
void ParseLrcFile(const fs::path& path);
void ParseLrcText(const std::string& dataIn);
void LoadMetaForCurrent();

// ---------------------------------------------------------------------------
// Conversiones UTF-8 <-> UTF-16 (rutas de Windows desde std::string UTF-8)
// ---------------------------------------------------------------------------
std::wstring Widen(const std::string& s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w;
  if (n > 0) {
    w.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
  }
  n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0);
  if (n > 0) {
    w.resize((size_t)n);
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), w.data(), n);
  }
  return w;
}

// ---------------------------------------------------------------------------
// Rutas fs::path <-> UTF-8 SIN lanzar.
//
// std::filesystem convierte a narrow con la PAGINA DE CODIGOS ANSI y puede
// lanzar std::system_error con nombres que no existen en ella (❌, 🐎, CJK,
// emoji...). Eso mataba el JVM: el throw se compila DENTRO de nuestro DLL
// (MSVC implementa <filesystem> en cabeceras) y escapaba del hook de render.
// Estas dos funciones usan Win32 directamente: nunca lanzan, y ademas los
// nombres no ASCII funcionan de verdad (UTF-8 de ida y vuelta).
// ---------------------------------------------------------------------------
std::string PathToUtf8(const fs::path& p) {
  const std::wstring w = p.wstring();
  if (w.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0,
                                    nullptr, nullptr);
  std::string s;
  if (n > 0) {
    s.resize((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
  }
  return s;
}

fs::path PathFromUtf8(const std::string& s) {
  if (s.empty()) return fs::path();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w;
  if (n > 0) {
    w.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
  } else {
    n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n > 0) {
      w.resize((size_t)n);
      MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), w.data(), n);
    }
  }
  return fs::path(w);
}

// ---------------------------------------------------------------------------
// Puente MCI (winmm, ya enlazado): copias de trabajo, sin decodificar audio
// ---------------------------------------------------------------------------
void Mci(const std::wstring& cmd) {
  mciSendStringW(cmd.c_str(), nullptr, 0, nullptr);
}

long long MciNumber(const std::wstring& cmd) {
  wchar_t buf[64] = { 0 };
  if (mciSendStringW(cmd.c_str(), buf, 64, nullptr) != 0) return 0;
  return _wtoi64(buf);
}

std::wstring MciText(const std::wstring& cmd) {
  wchar_t buf[128] = { 0 };
  if (mciSendStringW(cmd.c_str(), buf, 128, nullptr) != 0) return std::wstring();
  return std::wstring(buf);
}

void ApplyVolume() {
  if (!g_open) return;
  int v = (int)(g_volume * 1000.0f + 0.5f);
  if (v < 0) v = 0;
  if (v > 1000) v = 1000;
  wchar_t cmd[128];
  swprintf_s(cmd, L"setaudio %s volume to %d", kAlias, v);
  Mci(cmd);
}

void CloseCurrent() {
  if (g_open) {
    wchar_t cmd[64];
    swprintf_s(cmd, L"close %s", kAlias);
    Mci(cmd);
  }
  g_open = false;
  g_playing = false;
  g_paused = false;
  g_posMs = 0;
  g_lenMs = 0;
}

std::wstring LowerExt(const std::string& path) {
  const size_t dot = path.find_last_of('.');
  std::string e = (dot == std::string::npos) ? std::string() : path.substr(dot + 1);
  std::wstring we = Widen(e);
  for (wchar_t& c : we) c = (wchar_t)towlower(c);
  return we;
}

bool OpenFile(const std::string& path) {
  CloseCurrent();
  const std::wstring wpath = Widen(path);
  const std::wstring hint = LowerExt(path);
  const wchar_t* type = nullptr;
  if (hint == L"wav") type = L"waveaudio";
  else if (hint == L"mp3" || hint == L"wma" || hint == L"m4a" || hint == L"aac" ||
           hint == L"mid" || hint == L"midi") type = L"mpegvideo";

  wchar_t cmd[1024];
  bool ok = false;
  if (type) {
    swprintf_s(cmd, L"open \"%s\" type %s alias %s", wpath.c_str(), type, kAlias);
    ok = (mciSendStringW(cmd, nullptr, 0, nullptr) == 0);
  }
  if (!ok) {
    swprintf_s(cmd, L"open \"%s\" alias %s", wpath.c_str(), kAlias);
    ok = (mciSendStringW(cmd, nullptr, 0, nullptr) == 0);
  }
  if (!ok) return false;

  g_open = true;
  wchar_t stat[64];
  swprintf_s(stat, L"status %s length", kAlias);
  g_lenMs = MciNumber(stat);
  ApplyVolume();
  return true;
}

void PlayFromZero() {
  if (!g_open) return;
  wchar_t cmd[64];
  swprintf_s(cmd, L"play %s from 0", kAlias);
  Mci(cmd);
  g_playing = true;
  g_paused = false;
  g_posMs = 0;
}

// Fin de pista: decide siguiente/repetir/parar segun los ajustes del motor.
void OnTrackEnded() {
  const int count = (int)g_tracks.size();
  if (count <= 0) {
    g_playing = false;
    return;
  }
  if (g_repeat == 2) {
    PlayFromZero();
    return;
  }
  int next = -1;
  if (g_shuffle && count > 1) {
    next = (int)(NextRandom() % (unsigned)count);
    if (next == g_index) next = (next + 1) % count;
  } else {
    next = g_index + 1;
    if (next >= count) next = (g_repeat == 1) ? 0 : -1;
  }
  if (next < 0) {
    g_playing = false;
    g_paused = false;
    return;
  }
  if (!PlayIndex(next)) {
    g_playing = false;
    g_paused = false;
  }
}

// ---------------------------------------------------------------------------
// Biblioteca: formatos de MCI, nombres "Artista - Titulo"
// ---------------------------------------------------------------------------
std::string Trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && isspace((unsigned char)s[a])) ++a;
  while (b > a && isspace((unsigned char)s[b - 1])) --b;
  return s.substr(a, b - a);
}

bool IsAudioFile(const fs::path& p) {
  std::string e = PathToUtf8(p.extension());
  for (char& c : e) c = (char)tolower((unsigned char)c);
  // Solo lo que MCI reproduce de forma fiable (sin decoders propios).
  static const char* kExts[] = { ".mp3", ".wav", ".wma", ".m4a", ".aac", ".mid", ".midi" };
  for (const char* x : kExts) if (e == x) return true;
  return false;
}

void FillNames(Track& t) {
  const fs::path p = PathFromUtf8(t.path);
  t.file = PathToUtf8(p.filename());
  const std::string stem = PathToUtf8(p.stem());
  const size_t dash = stem.find(" - ");
  if (dash != std::string::npos && dash > 0 && dash + 3 < stem.size()) {
    t.artist = Trim(stem.substr(0, dash));
    t.title = Trim(stem.substr(dash + 3));
  } else {
    t.artist.clear();
    t.title = stem;
  }
}

bool AddFileInternal(const std::string& path) {
  if (g_tracks.size() >= 1000) return false;
  for (const Track& t : g_tracks) {
    if (_stricmp(t.path.c_str(), path.c_str()) == 0) return false;
  }
  std::error_code ec;
  if (!fs::is_regular_file(PathFromUtf8(path), ec)) return false;
  Track t;
  t.path = path;
  FillNames(t);
  g_tracks.push_back(std::move(t));
  if (g_index < 0) g_index = 0;
  return true;
}

int AddFolderInternal(const std::string& dirRaw, bool recursive) {
  std::error_code ec;
  const fs::path dir = PathFromUtf8(dirRaw);
  if (!fs::is_directory(dir, ec)) return 0;
  int added = 0;
  if (recursive) {
    for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
      if (ec) break;
      std::error_code fe;
      if (!entry.is_regular_file(fe)) continue;
      if (!IsAudioFile(entry.path())) continue;
      if (AddFileInternal(PathToUtf8(entry.path()))) ++added;
    }
  } else {
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
      if (ec) break;
      std::error_code fe;
      if (!entry.is_regular_file(fe)) continue;
      if (!IsAudioFile(entry.path())) continue;
      if (AddFileInternal(PathToUtf8(entry.path()))) ++added;
    }
  }
  return added;
}

int ScanDefaultDirsImpl() {
  int added = 0;
  // Backstop: una excepcion (p.ej. de std::filesystem) NUNCA debe escapar al
  // hook de SwapBuffers: el JVM la trata como crash nativo (hs_err).
  try {
  HMODULE hm = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         (LPCWSTR)&AddFolderInternal, &hm) && hm) {
    wchar_t exe[MAX_PATH] = { 0 };
    if (GetModuleFileNameW(hm, exe, MAX_PATH) > 0) {
      fs::path base(exe);
      base.remove_filename();
      added += AddFolderInternal(PathToUtf8(base / L"music"), false);
    }
  }
  wchar_t up[MAX_PATH] = { 0 };
  if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH) > 0) {
    added += AddFolderInternal(PathToUtf8(fs::path(up) / L"Music"), false);
  }
  // Ordena por nombre de archivo SIN perder la pista seleccionada.
  std::string keep;
  if (g_index >= 0 && g_index < (int)g_tracks.size()) keep = g_tracks[(size_t)g_index].path;
  std::sort(g_tracks.begin(), g_tracks.end(), [](const Track& a, const Track& b) {
    return _stricmp(a.file.c_str(), b.file.c_str()) < 0;
  });
  if (!keep.empty()) {
    for (size_t i = 0; i < g_tracks.size(); ++i) {
      if (g_tracks[i].path == keep) {
        g_index = (int)i;
        break;
      }
    }
  }
  } catch (...) {
    // Sin biblioteca nueva antes que romper el frame.
  }
  return added;
}

// ---------------------------------------------------------------------------
// Metadatos de la pista actual: portada de la carpeta y letras .lrc
// ---------------------------------------------------------------------------
void LoadMetaForCurrent() {
  g_lyrics.clear();
  g_cover.clear();
  if (g_index < 0 || g_index >= (int)g_tracks.size()) return;
  // Backstop: nada de excepciones hacia el hook de render.
  try {
  const fs::path file = PathFromUtf8(g_tracks[(size_t)g_index].path);
  const fs::path dir = file.parent_path();
  const std::string stem = PathToUtf8(file.stem());
  std::error_code ec;

  static const char* kCoverNames[] = { "cover", "folder", "albumart", "album", "front" };
  static const char* kCoverExts[] = { ".jpg", ".jpeg", ".png", ".bmp", ".gif" };
  bool found = false;
  for (const char* name : kCoverNames) {
    for (const char* ext : kCoverExts) {
      const fs::path candidate = dir / (std::string(name) + ext);
      if (fs::exists(candidate, ec)) {
        g_cover = PathToUtf8(candidate);
        found = true;
        break;
      }
    }
    if (found) break;
  }
  if (!found) {
    for (const char* ext : kCoverExts) {
      const fs::path candidate = dir / PathFromUtf8(stem + ext);
      if (fs::exists(candidate, ec)) {
        g_cover = PathToUtf8(candidate);
        break;
      }
    }
  }

  fs::path lrc = dir / PathFromUtf8(stem + ".lrc");
  if (!fs::exists(lrc, ec)) lrc = dir / PathFromUtf8(stem + ".LRC");
  if (fs::exists(lrc, ec)) ParseLrcFile(lrc);
  } catch (...) {
    // Sin portada ni letras antes que romper el frame.
  }
}

// [mm:ss] o [mm:ss.xx] (tambien mm:ss:xx). Solo digitos: los tags de metadatos
// ([ar:...], [ti:...]) no son tiempos y su linea se ignora entera.
bool ParseTimeTag(const std::string& tag, long long* outMs) {
  const char* p = tag.c_str();
  if (!isdigit((unsigned char)*p)) return false;
  const int mm = atoi(p);
  while (isdigit((unsigned char)*p)) ++p;
  if (*p != ':') return false;
  ++p;
  if (!isdigit((unsigned char)*p)) return false;
  const int ss = atoi(p);
  while (isdigit((unsigned char)*p)) ++p;
  int frac = 0;
  int fracDigits = 0;
  if (*p == '.' || *p == ':') {
    ++p;
    if (!isdigit((unsigned char)*p)) return false;
    frac = atoi(p);
    while (isdigit((unsigned char)*p)) { ++p; ++fracDigits; }
  }
  if (*p != '\0') return false;
  long long ms = (long long)mm * 60000 + (long long)ss * 1000;
  if (fracDigits == 1) ms += frac * 100;
  else if (fracDigits == 2) ms += frac * 10;
  else if (fracDigits >= 3) ms += frac;
  *outMs = ms;
  return true;
}

void ParseLrcText(const std::string& dataIn) {
  g_lyrics.clear();
  std::string data = dataIn;
  if (data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB &&
      (unsigned char)data[2] == 0xBF) {
    data.erase(0, 3);
  }
  // Offset global del LRC ([offset:+/-ms]): desplaza TODOS los tiempos. Muchos
  // archivos sincronizados lo traen para corregir el desfase del reproductor;
  // sin aplicarlo la letra va adelantada o atrasada respecto a la cancion.
  long long offsetMs = 0;
  size_t pos = 0;
  while (pos < data.size()) {
    size_t eol = data.find('\n', pos);
    if (eol == std::string::npos) eol = data.size();
    std::string line = data.substr(pos, eol - pos);
    pos = eol + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;

    size_t p = 0;
    std::vector<long long> times;
    bool meta = false;
    while (p < line.size() && line[p] == '[') {
      const size_t close = line.find(']', p);
      if (close == std::string::npos) break;
      const std::string tag = line.substr(p + 1, close - p - 1);
      long long ms = 0;
      if (tag.size() > 7 && _strnicmp(tag.c_str(), "offset:", 7) == 0) {
        offsetMs = atoll(tag.c_str() + 7);   // puede ser negativo
        meta = true;
        break;
      }
      if (ParseTimeTag(tag, &ms)) {
        times.push_back(ms);
      } else {
        meta = true;
        break;
      }
      p = close + 1;
    }
    if (meta || times.empty()) continue;
    std::string text = Trim(line.substr(p));
    // LRC enriquecido: algunos archivos/librerias meten timestamps POR PALABRA
    // (<mm:ss.xx>) dentro del texto. Se quitan para que la linea quede EXACTA
    // (solo la letra); solo se elimina el tramo si es un tiempo valido.
    {
      std::string clean;
      clean.reserve(text.size());
      for (size_t ci = 0; ci < text.size();) {
        if (text[ci] == '<') {
          const size_t gt = text.find('>', ci);
          if (gt != std::string::npos) {
            bool timeLike = gt > ci + 1;
            for (size_t cj = ci + 1; cj < gt && timeLike; ++cj) {
              const char ch = text[cj];
              if (!((ch >= '0' && ch <= '9') || ch == ':' || ch == '.')) timeLike = false;
            }
            if (timeLike) {
              ci = gt + 1;
              continue;
            }
          }
        }
        clean.push_back(text[ci++]);
      }
      text = Trim(clean);
    }
    for (long long ms : times) {
      long long at = ms + offsetMs;
      if (at < 0) at = 0;
      g_lyrics.push_back({ at, text });
    }
  }
  std::sort(g_lyrics.begin(), g_lyrics.end(),
            [](const LyricLine& a, const LyricLine& b) { return a.atMs < b.atMs; });
}

void ParseLrcFile(const fs::path& path) {
  // ifstream con ruta WIDE (extension de MSVC): los nombres no ASCII abren.
  std::ifstream in(path.wstring().c_str(), std::ios::binary);
  if (!in) return;
  std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  ParseLrcText(data);
}

// ---------------------------------------------------------------------------
// Sondeo del motor (modo + posicion + fin de pista)
// ---------------------------------------------------------------------------
void UpdateImpl() {
  static ULONGLONG s_lastPoll = 0;
  const ULONGLONG now = GetTickCount64();
  if (now - s_lastPoll < 150) return;
  s_lastPoll = now;
  if (!g_open) return;

  const std::wstring mode = MciText(std::wstring(L"status ") + kAlias + L" mode");
  wchar_t cmd[64];
  swprintf_s(cmd, L"status %s position", kAlias);
  const long long pos = MciNumber(cmd);
  if (pos >= 0) g_posMs = pos;
  if (g_lenMs <= 0) {
    swprintf_s(cmd, L"status %s length", kAlias);
    const long long len = MciNumber(cmd);
    if (len > 0) g_lenMs = len;
  }

  if (mode == L"playing") {
    g_playing = true;
    g_paused = false;
  } else if (mode == L"paused") {
    g_paused = true;
    g_playing = false;
  } else {
    // "stopped": si veniamos reproduciendo, el motor llego al final.
    if (g_playing) {
      const bool atEnd = (g_lenMs > 0 && g_posMs >= g_lenMs - 750) || g_posMs > 250;
      g_playing = false;
      if (atEnd) {
        OnTrackEnded();
      } else {
        g_paused = false;
      }
    }
  }
}

} // namespace

// ---------------------------------------------------------------------------
// API publica
// ---------------------------------------------------------------------------
int TrackCount() { return (int)g_tracks.size(); }

const Track* TrackAt(int index) {
  if (index < 0 || index >= (int)g_tracks.size()) return nullptr;
  return &g_tracks[(size_t)index];
}

int CurrentIndex() {
  return (g_index >= 0 && g_index < (int)g_tracks.size()) ? g_index : -1;
}

const Track* Current() { return TrackAt(g_index); }

bool HasCurrent() { return Current() != nullptr; }

int ScanDefaultDirs() { return ScanDefaultDirsImpl(); }

int AddPaths(const std::vector<std::string>& paths) {
  int added = 0;
  try {
    for (const std::string& p : paths) {
      std::error_code ec;
      const fs::path path = PathFromUtf8(p);
      if (fs::is_directory(path, ec)) {
        added += AddFolderInternal(p, false);
      } else if (fs::is_regular_file(path, ec)) {
        if (IsAudioFile(path) && AddFileInternal(p)) ++added;
      }
    }
  } catch (...) {
    // Sin pistas nuevas antes que romper el frame.
  }
  return added;
}

void ClearPlaylist() {
  CloseCurrent();
  g_tracks.clear();
  g_index = -1;
  g_lyrics.clear();
  g_cover.clear();
}

bool PlayIndex(int index) {
  if (index < 0 || index >= (int)g_tracks.size()) return false;
  g_index = index;
  LoadMetaForCurrent();
  if (!OpenFile(g_tracks[(size_t)index].path)) {
    g_playing = false;
    g_paused = false;
    return false;
  }
  PlayFromZero();
  return true;
}

void Toggle() {
  if (!g_open) {
    if (TrackCount() > 0) PlayIndex(g_index >= 0 ? g_index : 0);
    return;
  }
  wchar_t cmd[64];
  if (g_playing) {
    swprintf_s(cmd, L"pause %s", kAlias);
    Mci(cmd);
    g_playing = false;
    g_paused = true;
  } else {
    if (g_lenMs > 0 && g_posMs >= g_lenMs - 400) {
      PlayFromZero();
    } else {
      swprintf_s(cmd, L"resume %s", kAlias);
      Mci(cmd);
      g_playing = true;
      g_paused = false;
    }
  }
}

void Next() {
  const int count = TrackCount();
  if (count <= 0) return;
  int next = g_index + 1;
  if (g_shuffle && count > 1) {
    next = (int)(NextRandom() % (unsigned)count);
    if (next == g_index) next = (next + 1) % count;
  } else if (next >= count) {
    next = 0;
  }
  PlayIndex(next);
}

void Prev() {
  const int count = TrackCount();
  if (count <= 0) return;
  if (g_posMs > 4000) {  // gesto clasico: primero rebobina
    SeekTo(0);
    return;
  }
  int prev = g_index - 1;
  if (prev < 0) prev = count - 1;
  PlayIndex(prev);
}

bool SeekTo(long long ms) {
  if (!g_open) return false;
  if (ms < 0) ms = 0;
  if (g_lenMs > 0 && ms > g_lenMs - 250) ms = (std::max)(0LL, g_lenMs - 250);
  wchar_t cmd[96];
  if (g_playing) {
    swprintf_s(cmd, L"play %s from %lld", kAlias, ms);
    Mci(cmd);
  } else {
    swprintf_s(cmd, L"seek %s to %lld", kAlias, ms);
    Mci(cmd);
    g_paused = true;
  }
  g_posMs = ms;
  return true;
}

bool IsPlaying() { return g_playing; }
bool IsPaused() { return g_paused; }
bool IsLoaded() { return g_open; }

long long PositionMs() { return g_posMs; }
long long LengthMs() { return g_lenMs; }

float Progress01() {
  if (g_lenMs <= 0) return 0.0f;
  const float p = (float)g_posMs / (float)g_lenMs;
  return (std::max)(0.0f, (std::min)(1.0f, p));
}

void SetVolume(float v) {
  const float nv = (std::max)(0.0f, (std::min)(1.0f, v));
  if (nv > g_volume - 0.001f && nv < g_volume + 0.001f) return;
  g_volume = nv;
  ApplyVolume();
}

float Volume() { return g_volume; }

void SetShuffle(bool on) { g_shuffle = on; }
bool Shuffle() { return g_shuffle; }

void SetRepeat(int mode) { g_repeat = (mode < 0) ? 0 : (mode > 2 ? 2 : mode); }
int Repeat() { return g_repeat; }

bool HasLyrics() { return !g_lyrics.empty(); }
const std::vector<LyricLine>& Lyrics() { return g_lyrics; }

int LyricIndexAt(long long posMs) {
  if (g_lyrics.empty()) return -1;
  // Busqueda binaria: primera linea con atMs > posMs; la activa es la anterior.
  // (Antes era un barrido lineal: con letras largas y por frame costaba mas.)
  size_t lo = 0, hi = g_lyrics.size();
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (g_lyrics[mid].atMs <= posMs) lo = mid + 1;
    else hi = mid;
  }
  return (int)lo - 1;
}

int CurrentLyricIndex() { return LyricIndexAt(g_posMs); }

bool LoadLyricsFor(const std::string& artist, const std::string& title) {
  g_lyrics.clear();
  if (title.empty()) return false;
  try {
  std::string base = artist.empty() ? title : (artist + " - " + title);
  for (char& c : base) {   // sanea los caracteres prohibidos de Windows
    if (strchr("\\/:*?\"<>|", c)) c = '_';
  }
  std::vector<fs::path> dirs;
  HMODULE hm = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         (LPCWSTR)&LyricIndexAt, &hm) && hm) {
    wchar_t exe[MAX_PATH] = { 0 };
    if (GetModuleFileNameW(hm, exe, MAX_PATH) > 0) {
      fs::path b(exe);
      b.remove_filename();
      dirs.push_back(b / L"music");
    }
  }
  wchar_t up[MAX_PATH] = { 0 };
  if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH) > 0) {
    dirs.push_back(fs::path(up) / L"Music");
  }
  std::error_code ec;
  for (const fs::path& dir : dirs) {
    fs::path lrc = dir / PathFromUtf8(base + ".lrc");
    if (!fs::exists(lrc, ec)) lrc = dir / PathFromUtf8(base + ".LRC");
    if (fs::exists(lrc, ec)) {
      ParseLrcFile(lrc);
      return !g_lyrics.empty();
    }
  }
  } catch (...) {
    // Sin letras antes que romper el frame.
  }
  return false;
}

void SetLyricsFromText(const std::string& lrcText) { ParseLrcText(lrcText); }

std::string CoverPath() { return g_cover; }

void Update() { UpdateImpl(); }

} // namespace Music
