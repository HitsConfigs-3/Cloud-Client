#pragma once
// ---------------------------------------------------------------------------
//  TEMA DEL CLIENTE para el inyector
// ---------------------------------------------------------------------------
// El inyector (CloudLoader.exe) se veia siempre con su color de marca, aunque el
// usuario tuviera el cliente en menta, rojo o cualquier otra paleta: los dos
// acabados vivian en mundos distintos.
//
// Este archivo lee el `cloudclient.cfg` que escribe el cliente (el MISMO que se
// carga al inyectar) y saca los colores reales del tema:
//   accentR/G/B                  acento del cliente (0..1)
//   navR/G/B, navFollowsAccent   color de ACCION (la barra del navbar)
//   themeGradient + themeGradB* + themeGradAngle   rampa de dos colores
//   uiRainbow                    acento arcoiris animado
//
// Sin ImGui ni D3D: solo Win32 + std, para poder compilarlo en una prueba
// aparte. Si el cfg no existe o no trae colores, el inyector se queda con su
// color de marca de siempre (ninguna regresion).
// ---------------------------------------------------------------------------
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace CloudTheme {

// CELESTE de marca de Cloud Client (#87dbfb, el ACENTO del cliente; el icono de
// marca va blanco): es el respaldo cuando no hay cfg o cuando el archivo no
// declara colores, asi que el inyector de una instalacion nueva sale ya con el
// color de la casa.
constexpr float kBrandAccent[3] = { 135.0f / 255.0f, 219.0f / 255.0f, 251.0f / 255.0f };

struct Theme {
  bool found = false;             // se leyo un cloudclient.cfg
  bool hasAccent = false;         // el archivo declaraba accentR/G/B
  bool hasNav = false;            // el archivo declaraba navR/G/B
  float accent[3] = { kBrandAccent[0], kBrandAccent[1], kBrandAccent[2] };
  float nav[3] = { kBrandAccent[0], kBrandAccent[1], kBrandAccent[2] };
  bool navFollowsAccent = false;  // la barra de accion usa el acento
  bool gradient = false;          // rampa de dos colores activa
  float gradB[3] = { 0.376f, 0.647f, 1.000f };
  float gradAngle = 90.0f;        // 0 izq->der · 90 arriba->abajo
  bool rainbow = false;           // acento arcoiris animado
  std::wstring path;              // cfg del que salio ("" si no se encontro)

  // Color de ACCION efectivo (la barra de accion del cliente).
  void Nav(float out[3]) const {
    if (navFollowsAccent) { out[0] = accent[0]; out[1] = accent[1]; out[2] = accent[2]; }
    else { out[0] = nav[0]; out[1] = nav[1]; out[2] = nav[2]; }
  }
  // Segundo color de la rampa (solo si el degradado esta activo).
  void GradB(float out[3]) const {
    out[0] = gradB[0]; out[1] = gradB[1]; out[2] = gradB[2];
  }
};

// ---------------------------------------------------------------------------
//  Utilidades de archivo (Win32, sin excepciones)
// ---------------------------------------------------------------------------
inline bool Exists(const std::wstring& p) {
  return !p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

inline bool IsDir(const std::wstring& p) {
  const DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

inline std::wstring Join(const std::wstring& a, const std::wstring& b) {
  if (a.empty()) return b;
  std::wstring out = a;
  if (out.back() != L'\\' && out.back() != L'/') out += L'\\';
  return out + b;
}

inline std::wstring Env(const wchar_t* name) {
  wchar_t buf[MAX_PATH * 2]{};
  const DWORD n = GetEnvironmentVariableW(name, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
  return (n > 0 && n < sizeof(buf) / sizeof(buf[0])) ? std::wstring(buf) : std::wstring();
}

// Fecha de ultima escritura (0 si no se puede leer): sirve para quedarse con el
// cfg MAS RECIENTE cuando hay varios (varios launchers, varias instancias).
inline unsigned long long WriteTime(const std::wstring& p) {
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return 0;
  ULARGE_INTEGER u;
  u.LowPart = fad.ftLastWriteTime.dwLowDateTime;
  u.HighPart = fad.ftLastWriteTime.dwHighDateTime;
  return u.QuadPart;
}

// ---------------------------------------------------------------------------
//  Parseo del cfg: solo las claves del tema (las demas se ignoran)
// ---------------------------------------------------------------------------
inline void Trim(std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  s = s.substr(a, b - a);
}

inline bool KeyIs(const std::string& k, const char* name) {
  return k.size() == strlen(name) && k.compare(name) == 0;
}

inline float Clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

// Lee un cfg del cliente. Devuelve true si se pudo abrir (aunque no traiga
// colores: eso lo dicen Theme::hasAccent / hasNav).
inline bool ReadConfig(const std::wstring& path, Theme& t) {
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return false;
  char line[512];
  while (fgets(line, sizeof(line), f)) {
    std::string s(line);
    Trim(s);
    if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;
    const size_t eq = s.find('=');
    if (eq == std::string::npos) continue;
    std::string k = s.substr(0, eq);
    std::string v = s.substr(eq + 1);
    Trim(k);
    Trim(v);
    if (k.empty() || v.empty()) continue;
    const float num = (float)atof(v.c_str());
    const bool on = (v == "1" || v == "true");
    if (KeyIs(k, "accentR")) { t.accent[0] = Clamp01(num); t.hasAccent = true; }
    else if (KeyIs(k, "accentG")) { t.accent[1] = Clamp01(num); t.hasAccent = true; }
    else if (KeyIs(k, "accentB")) { t.accent[2] = Clamp01(num); t.hasAccent = true; }
    else if (KeyIs(k, "navR")) { t.nav[0] = Clamp01(num); t.hasNav = true; }
    else if (KeyIs(k, "navG")) { t.nav[1] = Clamp01(num); t.hasNav = true; }
    else if (KeyIs(k, "navB")) { t.nav[2] = Clamp01(num); t.hasNav = true; }
    else if (KeyIs(k, "navFollowsAccent")) t.navFollowsAccent = on;
    else if (KeyIs(k, "themeGradient")) t.gradient = on;
    else if (KeyIs(k, "themeGradBr")) t.gradB[0] = Clamp01(num);
    else if (KeyIs(k, "themeGradBg")) t.gradB[1] = Clamp01(num);
    else if (KeyIs(k, "themeGradBb")) t.gradB[2] = Clamp01(num);
    else if (KeyIs(k, "themeGradAngle")) {
      t.gradAngle = num;
      while (t.gradAngle < 0.0f) t.gradAngle += 360.0f;
      while (t.gradAngle >= 360.0f) t.gradAngle -= 360.0f;
    } else if (KeyIs(k, "uiRainbow")) t.rainbow = on;
  }
  fclose(f);
  t.path = path;
  return true;
}
// ---------------------------------------------------------------------------
//  Busqueda del cfg del cliente
// ---------------------------------------------------------------------------
// Orden: ruta explicita (--cfg o CloudLoader.ini) · junto al inyector · directorio de
// trabajo · instalaciones conocidas de launcher · barrido acotado en %APPDATA%.
// El barrido se queda con el cloudclient.cfg MAS RECIENTE, que es el que el
// cliente esta usando de verdad.
inline void PushUnique(std::vector<std::wstring>& v, const std::wstring& p) {
  if (p.empty()) return;
  for (const std::wstring& e : v) if (_wcsicmp(e.c_str(), p.c_str()) == 0) return;
  v.push_back(p);
}

// Directorios que nunca contienen el cfg del juego y que si son enormes.
inline bool SkipDir(const std::wstring& name) {
  static const wchar_t* kSkip[] = {
    L"cache", L"logs", L"log", L"assets", L"libraries", L"versions", L"runtime",
    L"bin", L"obj", L"node_modules", L"Temp", L"tmp", L"CrashDumps", L"Packages",
    L"Microsoft", L"Windows", L"Google", L"Discord", L"Slack", L"Code", L"Code Cache",
    L"Programs", L"ScreenRecords", L"systemprofile", L"LocalLow", L"NuGet", L"pip"
  };
  for (const wchar_t* s : kSkip) if (_wcsicmp(name.c_str(), s) == 0) return true;
  return false;
}

// Candidatos directos (los que existen se prueban en orden).
inline std::vector<std::wstring> Candidates(const std::wstring& exeDir, const std::wstring& explicitPath) {
  std::vector<std::wstring> v;
  PushUnique(v, explicitPath);
  // Nombre nuevo primero; `hitsclient.cfg` y `pure_client.cfg` siguen leyendose
  // como respaldo de las marcas anteriores (instalaciones que aun no han
  // guardado con Cloud Client).
  static const wchar_t* kNames[] = { L"cloudclient.cfg", L"hitsclient.cfg", L"pure_client.cfg" };
  auto addIn = [&](const std::wstring& dir, const wchar_t* sub) {
    for (const wchar_t* n : kNames)
      PushUnique(v, sub ? Join(Join(dir, sub), n) : Join(dir, n));
  };
  addIn(exeDir, nullptr);
  wchar_t cwd[MAX_PATH]{};
  if (GetCurrentDirectoryW(MAX_PATH, cwd)) addIn(cwd, nullptr);
  // Instalaciones de launcher mas comunes: el cfg se escribe en la carpeta del
  // juego, que es el directorio de trabajo del proceso java.
  const std::wstring appdata = Env(L"APPDATA");
  const std::wstring user = Env(L"USERPROFILE");
  if (!appdata.empty()) {
    addIn(appdata, L".minecraft");
    addIn(appdata, L".dawn\\auto-sync\\groups\\default");
    addIn(appdata, L".dawn");
    addIn(appdata, L".tlauncher");
    addIn(appdata, L".feather");
  }
  if (!user.empty()) addIn(Join(user, L"AppData\\Roaming"), L".minecraft");
  return v;
}

// Barrido con tope de profundidad y de directorios visitados: en una maquina
// normal termina en milisegundos y nunca puede colgar el arranque.
inline std::wstring ScanNewest(const std::wstring& root, int maxDepth, int maxDirs) {
  std::wstring best;
  unsigned long long bestTime = 0;
  if (!IsDir(root)) return best;
  std::error_code ec;
  std::filesystem::recursive_directory_iterator it(
      root, std::filesystem::directory_options::skip_permission_denied, ec), end;
  int visited = 0;
  for (; it != end && visited < maxDirs; it.increment(ec)) {
    if (ec) { ec.clear(); continue; }
    const std::filesystem::path& p = it->path();
    if (it->is_directory(ec)) {
      const std::wstring nm = p.filename().wstring();
      // OJO: no se saltan las carpetas que empiezan por punto: en %APPDATA% las
      // del juego son justo esas (`.minecraft`, `.dawn`, `.lunarclient`).
      if (SkipDir(nm)) { it.disable_recursion_pending(); continue; }
      const std::wstring relp = p.wstring().substr(root.size());
      int depth = 0;
      for (wchar_t c : relp) if (c == L'\\' || c == L'/') ++depth;
      if (depth >= maxDepth) it.disable_recursion_pending();
      ++visited;
      continue;
    }
    const std::wstring fname = p.filename().wstring();
    if (_wcsicmp(fname.c_str(), L"cloudclient.cfg") != 0 &&
        _wcsicmp(fname.c_str(), L"hitsclient.cfg") != 0 &&
        _wcsicmp(fname.c_str(), L"pure_client.cfg") != 0) continue;
    const unsigned long long ts = WriteTime(p.wstring());
    if (ts >= bestTime) { bestTime = ts; best = p.wstring(); }
  }
  return best;
}

// Glob de un nivel: `<parent>\*\sub\cloudclient.cfg` (instancias de launcher).
inline std::wstring ScanOneLevel(const std::wstring& parent, const wchar_t* sub) {
  std::wstring best;
  unsigned long long bestTime = 0;
  if (!IsDir(parent)) return best;
  std::error_code ec;
  std::filesystem::directory_iterator it(
      parent, std::filesystem::directory_options::skip_permission_denied, ec), end;
  for (; it != end; it.increment(ec)) {
    if (ec) { ec.clear(); continue; }
    if (!it->is_directory(ec)) continue;
    const std::wstring dir = it->path().wstring();
    for (const wchar_t* name : { L"cloudclient.cfg", L"hitsclient.cfg", L"pure_client.cfg" }) {
      const std::wstring candidate = sub ? Join(Join(dir, sub), name) : Join(dir, name);
      if (!Exists(candidate)) continue;
      const unsigned long long ts = WriteTime(candidate);
      if (ts >= bestTime) { bestTime = ts; best = candidate; }
    }
  }
  return best;
}

// Carga el tema: primero los candidatos directos y, si no hay nada, el barrido
// de instancias conocidas y (como ultimo recurso) %APPDATA%.
inline Theme Load(const std::wstring& exeDir, const std::wstring& explicitPath, bool deepScan) {
  Theme t;
  for (const std::wstring& c : Candidates(exeDir, explicitPath)) {
    if (Exists(c) && ReadConfig(c, t)) { t.found = true; return t; }
  }
  if (!deepScan) return t;

  const std::wstring appdata = Env(L"APPDATA");
  const std::wstring user = Env(L"USERPROFILE");
  std::vector<std::wstring> globs;
  if (!appdata.empty()) {
    globs.push_back(ScanOneLevel(Join(appdata, L"PrismLauncher\\instances"), L"minecraft"));
    globs.push_back(ScanOneLevel(Join(appdata, L"ModrinthApp\\profiles"), nullptr));
    globs.push_back(ScanOneLevel(Join(appdata, L"com.modrinth.theseus\\profiles"), nullptr));
    globs.push_back(ScanOneLevel(Join(appdata, L".lunarclient\\profiles"), nullptr));
    globs.push_back(ScanOneLevel(Join(appdata, L"gdlauncher_next\\instances"), L"minecraft"));
  }
  if (!user.empty()) {
    globs.push_back(ScanOneLevel(Join(user, L"curseforge\\minecraft\\Instances"), nullptr));
    globs.push_back(ScanOneLevel(Join(user, L"AppData\\Roaming\\gdlauncher_next\\instances"), L"minecraft"));
  }
  std::wstring best;
  unsigned long long bestTime = 0;
  for (const std::wstring& g : globs) {
    if (g.empty()) continue;
    const unsigned long long ts = WriteTime(g);
    if (ts >= bestTime) { bestTime = ts; best = g; }
  }
  if (!best.empty() && ReadConfig(best, t)) { t.found = true; return t; }

  if (!appdata.empty()) {
    const std::wstring scan = ScanNewest(appdata, 5, 3000);
    if (!scan.empty() && ReadConfig(scan, t)) t.found = true;
  }
  return t;
}

}  // namespace CloudTheme
