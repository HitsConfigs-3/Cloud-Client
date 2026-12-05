// ===========================================================================
// Cloud Client - Launcher (v6.0) — el inyector es de UN SOLO USO
// ---------------------------------------------------------------------------
// Una sola pantalla: la SECUENCIA DE ARRANQUE. La nube de la
// marca (el MISMO icono que el watermark del cliente), placa
// sólida, barra de carga ENTREcortada que va de celeste a ámbar y a verde, y el
// paso real en curso:
//     Waiting Minecraft  ->  Downloading DLL  ->  Injecting Cloud Client
// En cuanto el modulo queda dentro, el inyector CIERRA EL PROCESO solo. Si no
// hay Minecraft se queda esperando (barrido cada 600 ms) y se cierra con ESC o
// con un clic.
//
// Render: ImGui + DirectX 11 (GPU + vsync). Mismo lenguaje de diseño que el
// cliente in-game: placas sólidas 8,8,8,214 + outline 58,60,66,210 + filo
// cenital, azul marino claro de marca (66,118,245), Changa One italic y mono.
//
// Fondo: pase de shader propio (port HLSL de "Clouds 2D" de HugoLnx,
// https://www.shadertoy.com/view/sttyW7 + https://github.com/HugoLnx/
// shaders-laboratory) teñido a azul marino -> negro, con velo para que el
// contenido se lea. Si el shader no compila, cae al degradado ImGui.
//
// Lógica de inyección intacta (detección, scoring, early-hook, CloudLoader.ini).
// Dependencias: Win32 + D3D11 + D3DCompiler + DWM + WinHTTP (d3dcompiler_47.dll
// ya la pide el backend DX11 de ImGui: compila sus shaders en runtime).
// ===========================================================================

#include <windows.h>
#include <winsock2.h>   // servidor de loopback: callback de Discord + puente web
#include <dwmapi.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "IconsFontAwesome6.h"
#include "theme_read.h"   // tema del cliente (cloudclient.cfg) para la paleta
#include "Render/CloudIcon.h"   // icono de la marca (nubes + dibujo con brillo)
#include "Util/Profile.h" // sesion de Discord compartida con el DLL (DPAPI)
#include "updater.h"      // actualizacion del payload (manifiesto + SHA-256 + swap)

#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <filesystem>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "winhttp.lib")       // payload del paso "Downloading DLL"
#pragma comment(lib, "ws2_32.lib")        // puente local del token de la web
#include <shellapi.h>                     // CommandLineToArgvW (--cfg)

// Tabla de recursos del cliente (fuentes + assets) generada por CMake.
struct EmbeddedAsset { int id; const wchar_t* rel; };
#include "client_assets.inc"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// ---------------------------------------------------------------------------
// Diagnostico de inyeccion: deja rastro en %TEMP%\cloudclient_loader.log.
// Sin esto, un "Cloud Client injected" que no aparece en el juego no dice NADA
// (ni a que proceso fue, ni con que ruta/titulo se eligio). Solo escribe texto.
// ---------------------------------------------------------------------------
static void DiagLog(const char* fmt, ...) {
  char tmp[MAX_PATH] = {};
  if (!GetTempPathA(MAX_PATH, tmp)) return;
  const std::string path = std::string(tmp) + "cloudclient_loader.log";
  HANDLE f = CreateFileA(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st{};
  GetLocalTime(&st);
  char head[64];
  const int hn = snprintf(head, sizeof(head), "[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
  char body[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);
  DWORD w = 0;
  WriteFile(f, head, (DWORD)hn, &w, nullptr);
  WriteFile(f, body, (DWORD)strlen(body), &w, nullptr);
  WriteFile(f, "\r\n", 2, &w, nullptr);
  CloseHandle(f);
}

// ---------------------------------------------------------------------------
// DLL EMBEBIDO (un solo archivo): CloudLoader.exe lleva CloudClient.dll como
// recurso RCDATA (lo enlaza CMake). Al arrancar se extrae a
// %LOCALAPPDATA%\CloudClient\CloudClient.dll y se inyecta desde ahi, de modo
// que el usuario nunca ve un DLL suelto junto al ejecutable.
// ---------------------------------------------------------------------------
#ifndef IDR_CLOUD_CLIENT_DLL
#define IDR_CLOUD_CLIENT_DLL 1000
#endif

static bool ExtractEmbeddedClient(std::wstring* outPath) {
  if (!outPath) return false;
  HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_CLOUD_CLIENT_DLL), RT_RCDATA);
  if (!res) return false;
  HGLOBAL glob = LoadResource(nullptr, res);
  if (!glob) return false;
  const void* data = LockResource(glob);
  const DWORD size = SizeofResource(nullptr, res);
  if (!data || size == 0) return false;

  wchar_t base[MAX_PATH * 2] = L"";
  if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH * 2)) return false;
  const std::wstring dir = std::wstring(base) + L"\\CloudClient";
  CreateDirectoryW(dir.c_str(), nullptr);
  const std::wstring path = dir + L"\\CloudClient.dll";

  // Si ya esta y coincide en tamano, se reutiliza (no se reescribe cada arranque).
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) &&
      fad.nFileSizeHigh == 0 && fad.nFileSizeLow == size) {
    *outPath = path;
    return true;
  }

  const std::wstring tmp = path + L".part";
  HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD wrote = 0;
  const bool ok = WriteFile(f, data, size, &wrote, nullptr) && wrote == size;
  CloseHandle(f);
  if (!ok) {
    DeleteFileW(tmp.c_str());
    return false;
  }
  if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    DeleteFileW(tmp.c_str());
    return false;
  }
  *outPath = path;
  return true;
}

// Extrae junto al DLL las fuentes y los assets que el cliente carga desde su
// propio directorio (DllSideFile en Hooks.cpp / HUD.cpp). Sin esto el cliente
// pierde Changa One (cabeceras) y Font Awesome (iconos) al ejecutarse desde
// %LOCALAPPDATA% en vez de junto a la carpeta del build.
static bool ExtractEmbeddedAssets(const std::wstring& baseDir) {
  namespace fs = std::filesystem;
  bool allOk = true;
  for (const EmbeddedAsset& a : kEmbeddedAssets) {
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(a.id), RT_RCDATA);
    if (!res) { allOk = false; continue; }
    HGLOBAL glob = LoadResource(nullptr, res);
    const void* data = glob ? LockResource(glob) : nullptr;
    const DWORD size = SizeofResource(nullptr, res);
    if (!data || size == 0) { allOk = false; continue; }

    const fs::path full = fs::path(baseDir) / fs::path(a.rel);
    std::error_code ec;
    fs::create_directories(full.parent_path(), ec);

    // Si ya esta con el mismo tamano, se reutiliza.
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(full.c_str(), GetFileExInfoStandard, &fad) &&
        fad.nFileSizeHigh == 0 && fad.nFileSizeLow == size) {
      continue;
    }

    const fs::path tmp = fs::path(full.wstring() + L".part");
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { allOk = false; continue; }
    DWORD wrote = 0;
    const bool ok = WriteFile(f, data, size, &wrote, nullptr) && wrote == size;
    CloseHandle(f);
    if (!ok) {
      DeleteFileW(tmp.c_str());
      allOk = false;
      continue;
    }
    if (!MoveFileExW(tmp.c_str(), full.c_str(), MOVEFILE_REPLACE_EXISTING)) {
      DeleteFileW(tmp.c_str());
      allOk = false;
    }
  }
  return allOk;
}

// ---------------------------------------------------------------------------
// Mensajes, DPI, archivos
// ---------------------------------------------------------------------------
#define WM_APP_JOB_DONE     (WM_APP + 1)
#define WM_APP_PAYLOAD_DONE (WM_APP + 2)   // fin del paso "Downloading DLL"

static float g_dpiScale = 1.0f;
static void RefreshDpi() {
  HDC dc = GetDC(nullptr);
  const int dpi = GetDeviceCaps(dc, LOGPIXELSY);
  ReleaseDC(nullptr, dc);
  g_dpiScale = (dpi > 0 ? dpi : 96) / 96.0f;
}
static float S(float px) { return px * g_dpiScale; }

// Radio de las esquinas de la ventana (px de diseño)
static constexpr float kWinRadius = 14.0f;

// Recorta la ventana en un rectangulo redondeado. En Win11 el DWM ya la redondea
// (con antialias) y esto no molesta; en el resto de Windows es lo unico que
// garantiza el redondeo. SetWindowRgn se queda con el HRGN: no hay que borrarlo.
static void ApplyWindowRound(HWND hwnd) {
  RECT rc{};
  if (!GetClientRect(hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return;
  const int dia = (int)(S(kWinRadius) * 2.0f + 0.5f);
  HRGN rgn = CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, dia, dia);
  if (rgn) SetWindowRgn(hwnd, rgn, TRUE);
}

static std::wstring ExeDir() {
  wchar_t self[MAX_PATH]{};
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::wstring dir(self);
  const size_t p = dir.find_last_of(L"\\/");
  if (p != std::wstring::npos) dir = dir.substr(0, p + 1);
  return dir;
}
static std::wstring FileNameOf(const std::wstring& path) {
  const size_t p = path.find_last_of(L"\\/");
  return (p == std::wstring::npos) ? path : path.substr(p + 1);
}
static bool FileExists(const std::wstring& path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
static std::wstring ToLower(std::wstring s) {
  for (auto& c : s) c = (wchar_t)towlower(c);
  return s;
}
static bool Contains(const std::wstring& hay, const wchar_t* needle) {
  return hay.find(needle) != std::wstring::npos;
}
static std::string ToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}
static std::wstring FmtW(const wchar_t* fmt, ...) {
  wchar_t buf[512];
  va_list args;
  va_start(args, fmt);
  _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, args);
  va_end(args);
  return buf;
}
// ---------------------------------------------------------------------------
// Detección y puntuación de Minecraft (intacto v3.5)
// ---------------------------------------------------------------------------
struct ProcessInfo {
  DWORD pid = 0;
  std::wstring name;
  std::wstring path;
  std::wstring title;
};

struct WindowSearch { DWORD pid; std::wstring title; };

static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
  WindowSearch* ws = (WindowSearch*)lParam;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == ws->pid && IsWindowVisible(hwnd)) {
    wchar_t title[512] = {};
    if (GetWindowTextW(hwnd, title, 512) > 0 && wcslen(title) > 0) {
      ws->title = title;
      return FALSE;
    }
  }
  return TRUE;
}

static std::wstring GetProcessWindowTitle(DWORD pid) {
  WindowSearch ws{ pid, L"" };
  EnumWindows(EnumWindowsProc, (LPARAM)&ws);
  return ws.title;
}

static std::wstring GetProcessPath(DWORD pid) {
  std::wstring path;
  HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (proc) {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD size = (DWORD)(sizeof(buf) / sizeof(wchar_t));
    if (QueryFullProcessImageNameW(proc, 0, buf, &size)) path = buf;
    CloseHandle(proc);
  }
  return path;
}

static std::vector<ProcessInfo> FindMinecraftProcesses() {
  std::vector<ProcessInfo> list;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return list;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  if (Process32FirstW(snap, &pe)) {
    do {
      if (_wcsicmp(pe.szExeFile, L"javaw.exe") == 0 ||
          _wcsicmp(pe.szExeFile, L"java.exe") == 0) {
        ProcessInfo pi{};
        pi.pid = pe.th32ProcessID;
        pi.name = pe.szExeFile;
        pi.path = GetProcessPath(pe.th32ProcessID);
        pi.title = GetProcessWindowTitle(pe.th32ProcessID);
        list.push_back(pi);
      }
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  return list;
}

static std::wstring ClientLabel(const ProcessInfo& p) {
  const std::wstring lp = ToLower(p.path);
  const std::wstring lt = ToLower(p.title);
  if (Contains(lp, L"lunar") || Contains(lt, L"lunar")) return L"Lunar Client";
  if (Contains(lp, L"badlion") || Contains(lt, L"badlion")) return L"Badlion Client";
  if (Contains(lp, L"feather") || Contains(lt, L"feather")) return L"Feather Client";
  if (Contains(lp, L"labymod") || Contains(lt, L"labymod")) return L"LabyMod";
  if (Contains(lp, L"curseforge") || Contains(lt, L"curseforge")) return L"CurseForge";
  if (Contains(lp, L"prism")) return L"Prism Launcher";
  if (Contains(lp, L"multimc")) return L"MultiMC";
  if (Contains(lp, L"modrinth")) return L"Modrinth App";
  if (Contains(lp, L"tlauncher") || Contains(lt, L"tlauncher")) return L"TLauncher";
  if (Contains(lp, L"forge")) return L"Forge";
  if (Contains(lp, L"fabric")) return L"Fabric";
  if (!p.title.empty()) return L"Minecraft";
  return L"Java Minecraft";
}

static int ScoreProcess(const ProcessInfo& p) {
  const std::wstring lowerPath = ToLower(p.path);
  const std::wstring lowerTitle = ToLower(p.title);
  if (Contains(lowerPath, L"redhat") || Contains(lowerPath, L"extensions") ||
      Contains(lowerPath, L".antigravity") || Contains(lowerPath, L".vscode") ||
      Contains(lowerPath, L"gradle")) {
    return -100;
  }
  int score = 0;
  if (_wcsicmp(p.name.c_str(), L"javaw.exe") == 0) score += 30;
  if (Contains(lowerPath, L"runtime") || Contains(lowerPath, L"jre-legacy") ||
      Contains(lowerPath, L".minecraft") || Contains(lowerPath, L"minecraft") ||
      Contains(lowerPath, L"lunar") || Contains(lowerPath, L"badlion") ||
      Contains(lowerPath, L"feather") || Contains(lowerPath, L"curseforge") ||
      Contains(lowerPath, L"prism")) {
    score += 80;
  }
  if (!p.title.empty()) {
    score += 40;
    if (Contains(lowerTitle, L"minecraft") || Contains(lowerTitle, L"lunar") ||
        Contains(lowerTitle, L"badlion") || Contains(lowerTitle, L"feather") ||
        Contains(lowerTitle, L"labymod")) {
      score += 100;
    }
  }
  return score;
}

static HMODULE FindRemoteModule(DWORD pid, const std::wstring& moduleName) {
  HMODULE hMod = nullptr;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
  if (snap == INVALID_HANDLE_VALUE) return nullptr;
  MODULEENTRY32W me{};
  me.dwSize = sizeof(me);
  if (Module32FirstW(snap, &me)) {
    do {
      if (_wcsicmp(me.szModule, moduleName.c_str()) == 0) { hMod = me.hModule; break; }
    } while (Module32NextW(snap, &me));
  }
  CloseHandle(snap);
  return hMod;
}
// ---------------------------------------------------------------------------
// Inyección / Expulsión (intacto v3.5)
// ---------------------------------------------------------------------------
struct JobResult {
  bool ok = false;
  bool eject = false;
  bool autoLaunch = false;
  DWORD code = 0;
  DWORD pid = 0;
};

static std::vector<DWORD> SuspendProcessThreads(DWORD pid) {
  std::vector<DWORD> frozen;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE) return frozen;
  THREADENTRY32 te{};
  te.dwSize = sizeof(te);
  if (Thread32First(snap, &te)) {
    do {
      if (te.th32OwnerProcessID != pid) continue;
      HANDLE th = OpenThread(THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
      if (!th) continue;
      if (SuspendThread(th) != (DWORD)-1) frozen.push_back(te.th32ThreadID);
      CloseHandle(th);
    } while (Thread32Next(snap, &te));
  }
  CloseHandle(snap);
  return frozen;
}

static void ResumeProcessThreads(const std::vector<DWORD>& frozen) {
  for (DWORD id : frozen) {
    HANDLE th = OpenThread(THREAD_SUSPEND_RESUME, FALSE, id);
    if (!th) continue;
    ResumeThread(th);
    CloseHandle(th);
  }
}

static JobResult InjectOnce(DWORD pid, const std::wstring& dllPath) {
  JobResult r{};
  r.pid = pid;
  HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                            PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                            FALSE, pid);
  if (!proc) proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
  if (!proc) { r.code = GetLastError(); return r; }

  const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
  LPVOID remoteMem = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!remoteMem) { r.code = GetLastError(); CloseHandle(proc); return r; }
  if (!WriteProcessMemory(proc, remoteMem, dllPath.c_str(), bytes, nullptr)) {
    r.code = GetLastError();
    VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
    CloseHandle(proc);
    return r;
  }
  HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
  auto loadW = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "LoadLibraryW");
  HANDLE th = CreateRemoteThread(proc, nullptr, 0, loadW, remoteMem, 0, nullptr);
  if (!th) {
    r.code = GetLastError();
    VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
    CloseHandle(proc);
    return r;
  }
  WaitForSingleObject(th, 8000);
  DWORD exitCode = 0;
  GetExitCodeThread(th, &exitCode);
  VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
  CloseHandle(th);
  CloseHandle(proc);
  r.code = exitCode;
  r.ok = (FindRemoteModule(pid, FileNameOf(dllPath)) != nullptr) || (exitCode != 0);
  DiagLog("InjectOnce pid=%lu exitCode=%lu moduleFound=%d ok=%d dll=%ls",
          (unsigned long)pid, (unsigned long)exitCode,
          FindRemoteModule(pid, FileNameOf(dllPath)) != nullptr ? 1 : 0, r.ok ? 1 : 0,
          dllPath.c_str());
  return r;
}

static JobResult InjectIntoPid(DWORD pid, const std::wstring& dllPath, bool earlyHook) {
  JobResult r{};
  r.pid = pid;
  const int attempts = earlyHook ? 14 : 1;
  for (int i = 0; i < attempts; ++i) {
    std::vector<DWORD> frozen;
    if (earlyHook) { frozen = SuspendProcessThreads(pid); Sleep(40); }
    r = InjectOnce(pid, dllPath);
    if (earlyHook) ResumeProcessThreads(frozen);
    if (r.ok) break;
    if (i + 1 < attempts) Sleep(earlyHook ? 110 : 250);
  }
  return r;
}


// ---------------------------------------------------------------------------
// Opciones persistentes (CloudLoader.ini; el Pure.ini historico se sigue leyendo)
// ---------------------------------------------------------------------------
// Endpoint por defecto del manifiesto de actualizacion. Vacio en el .ini
// desactiva la comprobacion (y entonces solo cuenta `dllUrl`, el modo clasico).
// La web es la que publica este JSON: ver docs/updater.md.
static const wchar_t* kDefaultManifestUrl =
    L"https://hitsconfigs.thfndrdt.workers.dev/api/client/manifest";

struct Options {
  bool betaChannel = false;
  bool earlyHook = false;
  bool zeroTrace = false;
  // [launcher] autoUpdate = 0 desactiva la comprobacion del manifiesto. Con 1
  // (por defecto) el loader compara el SHA-256 del DLL local con el publicado y
  // lo sustituye si cambio, sin que el usuario vuelva a descargar nada.
  bool autoUpdate = true;
  // [launcher] manifestUrl = JSON con el build publicado (vacio = desactivado).
  std::wstring manifestUrl = kDefaultManifestUrl;
  // [launcher] dllUrl = URL del payload. Reserva historica: solo se usa si el
  // manifiesto no da un payload (por ejemplo, en una instalacion sin autoUpdate).
  std::wstring dllUrl;
  // Ruta del cloudclient.cfg que VISTE el inyector (se recuerda tras encontrarlo;
  // se puede forzar con `CloudLoader.exe --cfg "C:\...\cloudclient.cfg"`).
  std::wstring configPath;
};
static Options g_opt;

// Archivo de opciones de la casa. Si junto al exe solo queda el `Pure.ini`
// historico se sigue usando ESE (y se reescribe ahi): una instalacion anterior
// conserva su `dllUrl`/`configPath` y el rebrand no rompe el arranque.
static std::wstring IniPath() {
  const std::wstring dir = ExeDir();
  const std::wstring fresh = dir + L"CloudLoader.ini";
  if (FileExists(fresh)) return fresh;
  const std::wstring legacy = dir + L"Pure.ini";
  if (FileExists(legacy)) return legacy;
  return fresh;
}

static void LoadOptions() {
  const std::wstring ini = IniPath();
  if (!FileExists(ini)) return;
  g_opt.betaChannel = GetPrivateProfileIntW(L"launcher", L"betaChannel", 0, ini.c_str()) != 0;
  g_opt.earlyHook   = GetPrivateProfileIntW(L"launcher", L"earlyHook", 0, ini.c_str()) != 0;
  g_opt.zeroTrace   = GetPrivateProfileIntW(L"launcher", L"zeroTrace", 0, ini.c_str()) != 0;
  g_opt.autoUpdate  = GetPrivateProfileIntW(L"launcher", L"autoUpdate", 1, ini.c_str()) != 0;
  wchar_t man[1024] = L"";
  GetPrivateProfileStringW(L"launcher", L"manifestUrl", kDefaultManifestUrl, man, 1024, ini.c_str());
  g_opt.manifestUrl = man;
  wchar_t url[1024] = L"";
  GetPrivateProfileStringW(L"launcher", L"dllUrl", L"", url, 1024, ini.c_str());
  g_opt.dllUrl = url;
  wchar_t cfg[1024] = L"";
  GetPrivateProfileStringW(L"launcher", L"configPath", L"", cfg, 1024, ini.c_str());
  g_opt.configPath = cfg;
}

static void SaveOptions() {
  const std::wstring ini = IniPath();
  WritePrivateProfileStringW(L"launcher", L"betaChannel", g_opt.betaChannel ? L"1" : L"0", ini.c_str());
  WritePrivateProfileStringW(L"launcher", L"earlyHook", g_opt.earlyHook ? L"1" : L"0", ini.c_str());
  WritePrivateProfileStringW(L"launcher", L"zeroTrace", g_opt.zeroTrace ? L"1" : L"0", ini.c_str());
  WritePrivateProfileStringW(L"launcher", L"autoUpdate", g_opt.autoUpdate ? L"1" : L"0", ini.c_str());
  WritePrivateProfileStringW(L"launcher", L"manifestUrl", g_opt.manifestUrl.c_str(), ini.c_str());
  WritePrivateProfileStringW(L"launcher", L"dllUrl", g_opt.dllUrl.c_str(), ini.c_str());
  WritePrivateProfileStringW(L"launcher", L"configPath", g_opt.configPath.c_str(), ini.c_str());
}

static void CleanTraces() {
  const std::wstring ini = IniPath();
  if (FileExists(ini)) DeleteFileW(ini.c_str());
}

// ---------------------------------------------------------------------------
// Estado global
// ---------------------------------------------------------------------------
static HWND g_hwnd = nullptr;
static std::wstring g_statusMsg = L"Open Minecraft before continuing.";
static std::string g_statusMsgUtf8;
static std::vector<ProcessInfo> g_procs;
static int g_sel = -1;
static std::wstring g_dllPath;
static bool g_busy = false;

static void RefreshStatusTexts() {
  auto u8 = [](const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
  };
  g_statusMsgUtf8 = u8(g_statusMsg);
}

static std::vector<std::pair<DWORD, bool>> g_injCache;
static bool CachedInjected(DWORD pid);
static void RefreshInjectionCache();

static std::wstring PayloadPath() {
  if (g_opt.betaChannel) {
    const std::wstring beta = ExeDir() + L"CloudClient_beta.dll";
    // Con autoUpdate el canal beta SIEMPRE usa su propio archivo: el manifiesto
    // del canal lo crea y lo mantiene. Sin autoUpdate se conserva el
    // comportamiento clasico (solo si el archivo ya existe), igual que antes.
    if (FileExists(beta) || g_opt.autoUpdate) return beta;
  }
  return g_dllPath;
}
static std::wstring PayloadName() { return FileNameOf(PayloadPath()); }

static bool CachedInjectedImpl(DWORD pid) {
  for (const auto& pr : g_injCache) if (pr.first == pid) return pr.second;
  const bool inj = FindRemoteModule(pid, PayloadName()) != nullptr;
  g_injCache.push_back({ pid, inj });
  return inj;
}
static bool CachedInjected(DWORD pid) { return CachedInjectedImpl(pid); }
static void RefreshInjectionCache() {
  g_injCache.clear();
  for (const ProcessInfo& p : g_procs)
    g_injCache.push_back({ p.pid, FindRemoteModule(p.pid, PayloadName()) != nullptr });
}

// Estado textual que la secuencia de arranque usa como detalle real del
// objetivo fijado ("Open Minecraft...", "Missing CloudClient.dll...", etc.).
static void ApplyPayloadStateFor(int idx) {
  const std::wstring payload = PayloadPath();
  if (idx < 0 || idx >= (int)g_procs.size()) {
    g_statusMsg = L"Open Minecraft before continuing.";
  } else if (!FileExists(payload)) {
    g_statusMsg = L"Missing " + FileNameOf(payload) + L" next to the injector.";
  } else if (FindRemoteModule(g_procs[idx].pid, PayloadName())) {
    g_statusMsg = ClientLabel(g_procs[idx]) +
                  L" is running Cloud Client. Press RSHIFT in game for the menu.";
  } else {
    g_statusMsg = ClientLabel(g_procs[idx]) + L" is ready for Cloud Client.";
  }
  RefreshStatusTexts();
}
// Cronometro real del trabajo en curso (independiente del reloj de ImGui: el
// job puede terminar ANTES del siguiente frame y ahora mismo se mediria mal).
static ULONGLONG g_jobStartTick = 0;


// ---------------------------------------------------------------------------
// Rescaneo de contactos: deja g_procs ordenado por score y fija el mejor
// candidato en g_sel (la secuencia de arranque barre con esto cada 600 ms).
// ---------------------------------------------------------------------------
void Rescan() {
  if (g_busy) return;
  g_procs = FindMinecraftProcesses();
  std::sort(g_procs.begin(), g_procs.end(),
            [](const ProcessInfo& a, const ProcessInfo& b) {
              return ScoreProcess(a) > ScoreProcess(b);
            });
  const DWORD prevPid = (g_sel >= 0 && g_sel < (int)g_procs.size()) ? g_procs[g_sel].pid : 0;
  g_sel = -1;
  if (!g_procs.empty()) {
    for (int i = 0; i < (int)g_procs.size(); i++) {
      if (g_procs[i].pid == prevPid) { g_sel = i; break; }
    }
    if (g_sel == -1) g_sel = 0;
  }
  RefreshInjectionCache();
  ApplyPayloadStateFor(g_sel);
  DiagLog("Rescan: %d proceso(s) java; best=%d", (int)g_procs.size(), g_sel);
  for (int i = 0; i < (int)g_procs.size() && i < 8; ++i) {
    DiagLog("  [%d] pid=%lu score=%d title='%ls' path='%ls'", i,
            (unsigned long)g_procs[i].pid, ScoreProcess(g_procs[i]),
            g_procs[i].title.c_str(), g_procs[i].path.c_str());
  }
}

struct Job {
  HWND hwnd = nullptr;
  DWORD pid = 0;
  std::wstring dllPath;
  bool earlyHook = false;
};

static DWORD WINAPI JobThread(LPVOID lp) {
  Job* job = (Job*)lp;
  JobResult* r = new JobResult();
  *r = InjectIntoPid(job->pid, job->dllPath, job->earlyHook);
  PostMessageW(job->hwnd, WM_APP_JOB_DONE, 0, (LPARAM)r);
  delete job;
  return 0;
}

// ---------------------------------------------------------------------------
// Entrega: la orden la da SIEMPRE la secuencia de arranque (ya con el PID del
// contacto que ha encontrado). El job corre en su hilo y avisa por
// WM_APP_JOB_DONE; aqui solo se deja el estado textual al dia.
// ---------------------------------------------------------------------------
static void StartJob(DWORD pid) {
  if (g_busy || !pid) return;
  const std::wstring payload = PayloadPath();
  if (!FileExists(payload)) {
    g_statusMsg = L"Missing " + FileNameOf(payload) + L" next to the injector.";
    RefreshStatusTexts();
    return;
  }
  Job* job = new Job();
  job->hwnd = g_hwnd;
  job->pid = pid;
  job->dllPath = payload;
  job->earlyHook = g_opt.earlyHook;
  g_busy = true;
  g_jobStartTick = GetTickCount64();
  g_statusMsg = job->earlyHook
      ? L"Early hook: freezing the JVM and loading Cloud Client before the menu…"
      : L"Injecting Cloud Client…";
  RefreshStatusTexts();
  HANDLE th = CreateThread(nullptr, 0, JobThread, job, 0, nullptr);
  if (th) CloseHandle(th);
}
// ---- Servidor de LOOPBACK: puente de entrega del token de la web -----------
// CloudLoader.exe escucha SOLO en 127.0.0.1 y sirve dos rutas:
//
//   GET /token      -> guarda el LAUNCHER TOKEN que entrega el sitio (verifica
//                      el nonce `state`). El sitio redirige aqui tras comprobar
//                      la sesion de Discord (gremio + rol).
//   GET /           -> estado del puente, en texto.
//
// El puerto es FIJO (Profile::kBridgePort) para poder abrir una regla de
// firewall una sola vez. La web lo recibe como `port=` en /launcher.
static std::atomic<bool> g_bridgeStop{false};
static std::atomic<bool> g_bridgeUp{false};
static std::atomic<bool> g_bridgeStarted{false};
static std::mutex g_bridgeMtx;
static std::string g_bridgeToken;
static std::string g_bridgeState;                   // nonce que enviamos
static std::string g_bridgeError;                   // error= de la web

// Valor de un parametro de la query, desescapando %XX y '+'.
static std::string QueryValue(const char* req, const char* name) {
  const std::string key = std::string(name) + "=";
  const char* p = strstr(req, key.c_str());
  if (!p) return std::string();
  p += key.size();
  std::string val;
  while (*p && *p != ' ' && *p != '&' && *p != '\r' && *p != '\n') {
    if (*p == '%' && p[1] && p[2]) {
      const auto hexv = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return 0;
      };
      val.push_back((char)((hexv(p[1]) << 4) | hexv(p[2])));
      p += 3;
      continue;
    }
    val.push_back(*p == '+' ? ' ' : *p);
    ++p;
  }
  return val;
}

static void SendHttp(SOCKET c, int code, const char* status, const std::string& body) {
  char hdr[512];
  snprintf(hdr, sizeof(hdr),
           "HTTP/1.1 %d %s\r\nContent-Type: text/html; charset=utf-8\r\n"
           "Access-Control-Allow-Origin: *\r\nCache-Control: no-store\r\n"
           "Content-Length: %d\r\nConnection: close\r\n\r\n",
           code, status, (int)body.size());
  send(c, hdr, (int)strlen(hdr), 0);
  if (!body.empty()) send(c, body.data(), (int)body.size(), 0);
}

static void BridgeThread() {
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return;
  SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (srv == INVALID_SOCKET) {
    WSACleanup();
    return;
  }
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons((u_short)Profile::kBridgePort());
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const bool ok = (bind(srv, (sockaddr*)&a, sizeof(a)) == 0) && (listen(srv, 8) == 0);
  g_bridgeUp.store(ok);
  if (!ok) {
    closesocket(srv);
    WSACleanup();
    return;
  }
  while (!g_bridgeStop.load()) {
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(srv, &rd);
    timeval tv{};
    tv.tv_usec = 200000;   // 200 ms: se comprueba la salida con frecuencia
    if (select(0, &rd, nullptr, nullptr, &tv) <= 0) continue;
    SOCKET c = accept(srv, nullptr, nullptr);
    if (c == INVALID_SOCKET) continue;

    std::string req;
    char buf[2048];
    for (;;) {                                  // hasta el fin de cabeceras
      const int n = recv(c, buf, sizeof(buf) - 1, 0);
      if (n <= 0) break;
      req.append(buf, (size_t)n);
      if (req.find("\r\n\r\n") != std::string::npos || req.size() > 8192) break;
    }

    if (req.find("GET /token") == 0) {
      const std::string tok = QueryValue(req.c_str(), "value");
      const std::string qtok = tok.empty() ? QueryValue(req.c_str(), "token") : tok;
      const std::string state = QueryValue(req.c_str(), "state");
      const std::string err = QueryValue(req.c_str(), "error");
      if (!qtok.empty()) {
        std::lock_guard<std::mutex> lock(g_bridgeMtx);
        // El nonce tiene que ser el nuestro y no estar vacio: la web lo recibe
        // en /launcher y lo devuelve tal cual al redirigir aqui.
        if (!g_bridgeState.empty() && state == g_bridgeState) {
          g_bridgeToken = qtok;
          g_bridgeError.clear();
        } else {
          g_bridgeError = "state no coincide";
        }
      } else if (!err.empty()) {
        std::lock_guard<std::mutex> lock(g_bridgeMtx);
        g_bridgeError = err;
      }
      SendHttp(c, 200, "OK",
               "<meta charset='utf-8'><body style='background:#0c0d0f;color:#f1f4f5;"
               "font-family:Segoe UI,sans-serif;display:grid;place-items:center;height:100vh'>"
               "<div style='text-align:center'><h2>Cloud Client</h2>"
               "<p>Cuenta verificada. Ya puedes cerrar esta pestana.</p></div>");
      closesocket(c);
      continue;
    }
    if (req.find("GET / ") == 0 || req.find("GET /?") == 0) {
      char body[320];
      snprintf(body, sizeof(body),
               "<meta charset='utf-8'><body style='background:#0c0d0f;color:#f1f4f5;"
               "font-family:Segoe UI,sans-serif;padding:24px'><h3>Cloud Client</h3>"
               "<p>%s</p><p style='color:#b2b8c0'>puente: 127.0.0.1:%d</p>",
               g_bridgeUp.load() ? "esperando la autorización de Cloud Client"
                                 : "puente no disponible",
               Profile::kBridgePort());
      SendHttp(c, 200, "OK", body);
      closesocket(c);
      continue;
    }
    SendHttp(c, 404, "Not Found",
             "<meta charset='utf-8'><body style='background:#0c0d0f;color:#f1f4f5'>404</body>");
    closesocket(c);
  }
  closesocket(srv);
  WSACleanup();
}

static void BridgeStart() {
  if (g_bridgeStarted.exchange(true)) return;
  std::thread(BridgeThread).detach();
}

// Abre la web de Cloud Client para autorizar la cuenta (nonce nuevo en cada
// intento). La web comprueba el rol y entrega el token al puente /token.
static void SiteOpenLogin() {
  std::string state;
  {
    std::lock_guard<std::mutex> lock(g_bridgeMtx);
    g_bridgeState = Profile::RandomHex(16);
    g_bridgeError.clear();
    state = g_bridgeState;
  }
  const std::string url = Profile::LauncherUrl(state, Profile::kBridgePort());
  DiagLog("site-login: open %s", url.c_str());
  ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Recoge lo que haya llegado por el puente: devuelve el token la primera vez y
// lo limpia (una sola entrega).
static std::string BridgeTakeToken() {
  std::lock_guard<std::mutex> lock(g_bridgeMtx);
  const std::string tok = g_bridgeToken;
  g_bridgeToken.clear();
  return tok;
}

// ---------------------------------------------------------------------------
// Lenguaje de diseño del cliente (tokens + recursos)
// ---------------------------------------------------------------------------
namespace D {
  constexpr ImU32 Bg       = IM_COL32(12, 13, 15, 255);    // fondo de la ventana
  constexpr ImU32 Plate    = IM_COL32(8, 8, 8, 214);       // placa sólida (modales)
  constexpr ImU32 PlateIn  = IM_COL32(26, 28, 34, 255);    // tarjeta insetada (filas)
  constexpr ImU32 Outline  = IM_COL32(58, 60, 66, 210);    // outline 1.5px
  constexpr ImU32 Filo     = IM_COL32(255, 255, 255, 22);  // filo cenital
  constexpr ImU32 Navy     = IM_COL32(66, 118, 245, 255);  // azul marino claro (marca)
  constexpr ImU32 NavyHi   = IM_COL32(96, 150, 255, 255);  // hover azul luminoso
  constexpr ImU32 White    = IM_COL32(241, 244, 245, 255); // primario
  constexpr ImU32 Sub      = IM_COL32(178, 184, 192, 255); // secundario
  constexpr ImU32 Muted    = IM_COL32(122, 128, 136, 255); // atenuado
  constexpr ImU32 Green    = IM_COL32(52, 211, 153, 255);
  constexpr ImU32 Amber    = IM_COL32(251, 191, 36, 255);
  constexpr ImU32 ErrorC   = IM_COL32(248, 113, 113, 255);
}

// ---------------------------------------------------------------------------
//  PALETA DEL INYECTOR = EL TEMA DEL CLIENTE
// ---------------------------------------------------------------------------
// El inyector lee el `cloudclient.cfg` del cliente (Util/Config + Config.h del
// DLL) y se pinta con SUS colores:
//   · color de ACCION del tema  -> barra de accion del encabezado (y su rampa si
//     el degradado esta activo) y tintes del fondo del shader;
//   · acento del tema           -> estrella, LEDs, borde de la ventana, filo
//     superior, pista de cierre y halos.
// Si no hay cfg (o no trae colores) se queda el azul de marca historico, byte a
// byte igual que antes: la lectura del tema nunca puede empeorar el arranque.
// Elige la ruta con `CloudLoader.exe --cfg "C:\...\cloudclient.cfg"` o con
// `[launcher] configPath=` en CloudLoader.ini; si no, se busca sola (junto al exe, en
// la carpeta del juego de los launchers habituales y, en ultimo lugar, un
// barrido acotado de %APPDATA%) y se recuerda donde estaba.
// ---------------------------------------------------------------------------
static CloudTheme::Theme g_theme;
static std::string g_themeLog = "tema: sin leer";

static ImVec4 V4(const float c[3]) { return ImVec4(c[0], c[1], c[2], 1.0f); }

static float Now();   // reloj (definido mas abajo); RainbowIf gira el arcoiris con el
static void BackdropLog(const char* txt);   // log del fondo (%TEMP%\cloudclient_backdrop.log)

// Rotacion de matiz del acento arcoiris, a la MISMA velocidad que el cliente
// (VisualSystem::RainbowShift usa 0.055), para que los dos giren juntos.
static ImVec4 RainbowIf(const ImVec4& c) {
  if (!g_theme.rainbow) return c;
  float h, s, v;
  ImGui::ColorConvertRGBtoHSV(c.x, c.y, c.z, h, s, v);
  h = fmodf(h + (float)Now() * 0.055f, 1.0f);
  ImVec4 out = c;
  ImGui::ColorConvertHSVtoRGB(h, s, v, out.x, out.y, out.z);
  return out;
}

// Correcciones de legibilidad del cliente (FromSettings): un color de accion
// casi negro dejaria el titulo blanco del encabezado ilegible; uno grisaceo
// desaparece sobre la placa. Se ajusta el VALOR sin tocar el matiz elegido.
static ImVec4 Readable(const ImVec4& in) {
  float h, s, v;
  ImGui::ColorConvertRGBtoHSV(in.x, in.y, in.z, h, s, v);
  if (v < 0.30f) v = 0.30f + v * 0.35f;
  if (s < 0.22f) { s = (std::max)(s, 0.10f); v = (std::min)(v, 0.72f); }
  ImVec4 out = in;
  ImGui::ColorConvertHSVtoRGB(h, s, v, out.x, out.y, out.z);
  return out;
}

static ImU32 Col(const ImVec4& c, float a) {
  const float k = c.w * a;
  return IM_COL32((int)(c.x * 255.0f + 0.5f), (int)(c.y * 255.0f + 0.5f),
                  (int)(c.z * 255.0f + 0.5f), (int)(k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k) * 255.0f + 0.5f));
}

// Acento vivo (con arcoiris si toca) y color de accion vivo del tema.
static ImVec4 AccentNow() { return RainbowIf(Readable(V4(g_theme.accent))); }
static ImVec4 NavNow() {
  float n[3];
  g_theme.Nav(n);
  ImVec4 v4(n[0], n[1], n[2], 1.0f);
  return g_theme.rainbow ? RainbowIf(v4) : Readable(v4);
}

// Tinte del fondo: se apaga hasta que el canal mas alto baja de `cap` para que
// el texto y la placa sigan mandando (el fondo del cliente es oscuro; si el
// acento es un menta claro, sin esto el velo no bastaria).
static ImVec4 BackdropTint(const ImVec4& c, float cap) {
  const float m = (std::max)(c.x, (std::max)(c.y, c.z));
  if (m <= 0.001f) return ImVec4(0, 0, 0, 1);
  const float k = (m > cap) ? (cap / m) : 1.0f;
  return ImVec4(c.x * k, c.y * k, c.z * k, 1.0f);
}
// Segunda parada: la rampa del tema si el degradado esta activo; si no, el
// mismo color un poco mas oscuro (como hacia el navyDeep original).
static ImVec4 BackdropTintB(const ImVec4& base) {
  if (g_theme.gradient) {
    float b[3];
    g_theme.GradB(b);
    return BackdropTint(RainbowIf(ImVec4(b[0], b[1], b[2], 1.0f)), 0.30f);
  }
  return ImVec4(base.x * 0.55f, base.y * 0.55f, base.z * 0.55f, 1.0f);
}

// ---------------------------------------------------------------------------
//  Paleta derivada del tema: los fijos del inyector que antes eran azules
//  de marca (velo del fondo, banda de trabajo, cantos, pista de la barra y
//  hint) salen del acento real del cliente. Se refresca en cada carga.
// ---------------------------------------------------------------------------
struct Palette {
  ImU32 veilTop, veilBot, band;        // velo y banda de trabajo del fondo
  ImU32 windowBorder, edgeTop;         // canto de la ventana y filo cenital
  ImU32 barTrack, hint;                // pista de los LEDs y hint de cierre
  float tintLite[3], tintDeep[3];      // cielo del shader (claro y oscuro)
};
static Palette g_pal;

static ImU32 TintCol(const ImVec4& c, int a) {
  return IM_COL32((int)(c.x * 255.0f + 0.5f), (int)(c.y * 255.0f + 0.5f),
                  (int)(c.z * 255.0f + 0.5f), a < 0 ? 0 : (a > 255 ? 255 : a));
}
static ImVec4 Mixv(const ImVec4& a, const ImVec4& b, float k) {
  return ImVec4(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k, 1.0f);
}
// Escala un color para que su canal mas alto valga `peak` (mantiene el matiz).
static ImVec4 PeakScale(const ImVec4& c, float peak) {
  const float m = (std::max)(c.x, (std::max)(c.y, c.z));
  if (m <= 0.001f) return ImVec4(0, 0, 0, 1);
  return ImVec4(c.x * peak / m, c.y * peak / m, c.z * peak / m, 1.0f);
}
static void RefreshPalette() {
  const ImVec4 acc  = AccentNow();   // acento vivo (arcoiris si toca; marca si no hay cfg)
  const ImVec4 white(1.0f, 1.0f, 1.0f, 1.0f);
  // Velo del fondo: el original era un navy casi negro (4,9,22): pico 0.086.
  const ImVec4 dark = PeakScale(acc, 0.086f);
  g_pal.veilTop      = TintCol(dark, 92);
  g_pal.veilBot      = TintCol(Mixv(dark, ImVec4(0, 0, 0, 1), 0.25f), 176);
  g_pal.band         = TintCol(PeakScale(acc, 0.102f), 118);   // banda: 5,10,26 original
  // Cantos: mezclas con blanco (el original 160,200,255 / 124,168,240 son azules
  // palidos de marca; con otro tema salen palidos del tono del tema).
  g_pal.edgeTop      = TintCol(Mixv(acc, white, 0.65f), 58);
  g_pal.windowBorder = Col(Mixv(acc, white, 0.45f), 0.25f);
  // La pista de la barra de carga es NEUTRA (blanco alfa 20), como el original.
  g_pal.barTrack     = IM_COL32(255, 255, 255, 20);
  g_pal.hint         = Col(Mixv(acc, white, 0.55f), 0.67f);
  // Cielo del shader. SIN cfg del cliente: los bytes de marca EXACTOS de siempre
  // (regresion cero). CON cfg: el tono del tema con el MISMO pico que el
  // navyLite original (0.585) para conservar las bandas de luminancia medidas
  // (31.7 · 21.7 · ...); el oscuro es la sombra del navyDeep (~x0.26).
  if (!g_theme.found) {
    g_pal.tintLite[0] = 0.105f; g_pal.tintLite[1] = 0.245f; g_pal.tintLite[2] = 0.585f;
    g_pal.tintDeep[0] = 0.024f; g_pal.tintDeep[1] = 0.066f; g_pal.tintDeep[2] = 0.168f;
  } else {
    const ImVec4 lite = PeakScale(acc, 0.585f);
    g_pal.tintLite[0] = lite.x; g_pal.tintLite[1] = lite.y; g_pal.tintLite[2] = lite.z;
    g_pal.tintDeep[0] = lite.x * 0.26f; g_pal.tintDeep[1] = lite.y * 0.26f; g_pal.tintDeep[2] = lite.z * 0.26f;
  }
}

// ---------------------------------------------------------------------------
//  Carga del tema (una vez, al arrancar la ventana)
// ---------------------------------------------------------------------------
static void LoadClientTheme() {
  const std::wstring explicitPath = g_opt.configPath;
  g_theme = CloudTheme::Load(ExeDir(), explicitPath, /*deepScan=*/true);
  RefreshPalette();   // la paleta vive con el tema (o con la marca si no hay cfg)
  if (!g_theme.found) {
    g_themeLog = "tema: no se encontro cloudclient.cfg (paleta de marca)";
    BackdropLog(g_themeLog.c_str());
    return;
  }
  char buf[512];
  snprintf(buf, sizeof(buf),
           "tema: %s  accent=%.3f,%.3f,%.3f  nav=%.3f,%.3f,%.3f  navFollows=%d grad=%d rainbow=%d",
           ToUtf8(g_theme.path).c_str(),
           (double)g_theme.accent[0], (double)g_theme.accent[1], (double)g_theme.accent[2],
           (double)g_theme.nav[0], (double)g_theme.nav[1], (double)g_theme.nav[2],
           g_theme.navFollowsAccent ? 1 : 0, g_theme.gradient ? 1 : 0, g_theme.rainbow ? 1 : 0);
  g_themeLog = buf;
  BackdropLog(buf);
  // Recordar la ruta para el proximo arranque (no volver a buscar).
  if (!g_theme.path.empty()) {
    g_opt.configPath = g_theme.path;
    SaveOptions();
  }
}

static ImFont* g_fReg = nullptr;     // Segoe UI 15
static ImFont* g_fBold = nullptr;    // Segoe UI Bold 15
static ImFont* g_fHead = nullptr;    // Changa One Italic 30 (fallback Segoe UI Black)
static ImFont* g_fMono = nullptr;    // Consolas Bold 13
static ImFont* g_fIcon = nullptr;    // fa-solid-900 16

static std::string FirstExistingFile(std::initializer_list<std::wstring> cands) {
  for (const std::wstring& c : cands)
    if (FileExists(c)) return ToUtf8(c);
  return {};
}

static void BuildFonts() {
  ImGuiIO& io = ImGui::GetIO();
  io.Fonts->Clear();
  ImFontConfig cfg;
  cfg.OversampleH = 2;
  cfg.OversampleV = 2;

  const std::string reg = FirstExistingFile({ L"C:\\Windows\\Fonts\\segoeui.ttf" });
  const std::string bold = FirstExistingFile({ L"C:\\Windows\\Fonts\\segoeuib.ttf" });
  const std::string head = FirstExistingFile({
      ExeDir() + L"ChangaOne-Italic.ttf",
      ExeDir() + L"assets\\fonts\\ChangaOne-Italic.ttf",
      L"C:\\Windows\\Fonts\\segoeuiz.ttf",
      L"C:\\Windows\\Fonts\\segoeuib.ttf" });
  const std::string monoB = FirstExistingFile({ L"C:\\Windows\\Fonts\\consolab.ttf" });
  const std::string mono = FirstExistingFile({ L"C:\\Windows\\Fonts\\consola.ttf" });
  const std::string fa = FirstExistingFile({
      ExeDir() + L"assets\\fonts\\fa-solid-900.ttf",
      ExeDir() + L"fa-solid-900.ttf" });

  g_fReg = reg.empty() ? io.Fonts->AddFontDefault(&cfg)
                       : io.Fonts->AddFontFromFileTTF(reg.c_str(), S(15.0f), &cfg);
  g_fBold = bold.empty() ? g_fReg : io.Fonts->AddFontFromFileTTF(bold.c_str(), S(15.0f), &cfg);
  g_fHead = head.empty() ? g_fBold : io.Fonts->AddFontFromFileTTF(head.c_str(), S(30.0f), &cfg);
  g_fMono = monoB.empty()
      ? (mono.empty() ? g_fReg : io.Fonts->AddFontFromFileTTF(mono.c_str(), S(13.0f), &cfg))
      : io.Fonts->AddFontFromFileTTF(monoB.c_str(), S(13.0f), &cfg);
  if (!fa.empty()) {
    static const ImWchar iconRange[] = { 0xe005, 0xf8ff, 0 };
    ImFontConfig ic;
    g_fIcon = io.Fonts->AddFontFromFileTTF(fa.c_str(), S(16.0f), &ic, iconRange);
  } else {
    g_fIcon = nullptr;
  }
  io.FontDefault = g_fReg;
}

// Glifo FA girado 10° a la derecha (ICON_ROT_MARK del cliente): mismo
// tratamiento que los watermarks — quad de 4 esquinas rotado sobre las UVs
// del glifo horneado, sin cizallado. Usa la API de fuentes baked de ImGui.
static void DrawFaIcon(ImDrawList* d, ImWchar cp, const ImVec2& center, float px, ImU32 col) {
  if (!g_fIcon) return;
  ImFontBaked* baked = g_fIcon->GetFontBaked(px);
  if (!baked || baked->Size <= 0.0f) return;
  ImFontGlyph* g = baked->FindGlyphNoFallback(cp);
  if (!g || !g->Visible) return;
  const float scale = px / baked->Size;
  const float w = (g->X1 - g->X0) * scale;
  const float h = (g->Y1 - g->Y0) * scale;
  if (w <= 0.0f || h <= 0.0f) return;
  const float x0 = center.x - w * 0.5f, x1 = center.x + w * 0.5f;
  const float y0 = center.y - h * 0.5f, y1 = center.y + h * 0.5f;
  const float rad = 10.0f * 3.14159265f / 180.0f;
  const float cs = cosf(rad), sn = sinf(rad);
  auto rot = [&](float x, float y) {
    const float dx = x - center.x, dy = y - center.y;
    return ImVec2(center.x + dx * cs - dy * sn, center.y + dx * sn + dy * cs);
  };
  const ImU32 c = g->Colored ? (col | ~IM_COL32_A_MASK) : col;
  d->PushTextureID(g_fIcon->OwnerAtlas->TexRef.GetTexID());
  d->PrimReserve(6, 4);
  d->PrimQuadUV(rot(x0, y0), rot(x1, y0), rot(x1, y1), rot(x0, y1),
                ImVec2(g->U0, g->V0), ImVec2(g->U1, g->V0),
                ImVec2(g->U1, g->V1), ImVec2(g->U0, g->V1), c);
  d->PopTextureID();
}

// Placa sólida del lenguaje nuevo: sombra proyectada + fill 8,8,8 + filo
// cenital + outline 58,60,66 (1.5px). El único dueño del look.
static void DrawPlate(ImDrawList* d, const ImVec2& p0, const ImVec2& p1, float r, ImU32 fill) {
  d->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 3.0f), ImVec2(p1.x + 2.0f, p1.y + 4.0f),
                   IM_COL32(0, 0, 0, 120), r);
  d->AddRectFilled(p0, p1, fill, r);
  d->AddLine(ImVec2(p0.x + r * 0.55f, p0.y + 0.5f), ImVec2(p1.x - r * 0.55f, p0.y + 0.5f),
             D::Filo, 1.0f);
  d->AddRect(p0, p1, D::Outline, r, 0, 1.5f);
}
static float Dt() { return ImGui::GetIO().DeltaTime; }
static float Smooth01(float t) { t = t < 0 ? 0 : (t > 1 ? 1 : t); return 1 - (1 - t) * (1 - t) * (1 - t); }


static bool  g_resOk = true;
static int   g_resMs = 0;

static float Now() { return (float)ImGui::GetTime(); }
// Elipsis por el centro: conserva el nombre del archivo, que es lo importante.
static std::string ElideMid(const std::string& s, size_t maxChars) {
  if (s.size() <= maxChars || maxChars < 8) return s;
  const size_t keep = (maxChars - 3) / 2;
  return s.substr(0, keep) + "..." + s.substr(s.size() - (maxChars - 3 - keep));
}

// ===========================================================================
// SECUENCIA DE ARRANQUE  (lo primero que ve el usuario al abrir CloudLoader.exe)
// ===========================================================================
// Antes la ventana entraba directa a la cabina con un velo de 1.15 s. Ahora
// corre una secuencia REAL de arranque con el mismo lenguaje del cliente
// in-game:
//   1) El icono de la marca (la misma nube que el watermark del HUD,
//      vectorial): entra SUBIENDO un poco, con fundido.
//   2) Placa solida + barra de carga ENTREcortada: los mismos 13 LEDs de
//      6.5 px del aviso in-game, que va de AZUL MARINO a AMBAR y a VERDE.
//   3) El texto del paso en curso: "Waiting Minecraft" -> "Downloading DLL"
//      -> "Injecting Cloud Client".
// Si no hay Minecraft la secuencia se queda en "Waiting Minecraft" (barrido
// cada 600 ms) y se puede omitir con ESC o un clic. Si aparece una instancia,
// prepara el payload y la inyecta sola, cerrando la barra en verde.
enum class BootStep { Logo = 0, Login, Waiting, Payload, Injecting, Success, Failed, Hidden };

// Tramos de la barra (monotonos): espera 0.34 · payload 0.72 · entrega 0.94 ·
// exito 1.00. La barra PERSIGUE su objetivo con easing, nunca salta de golpe.
constexpr float kBootWaitTop = 0.34f;
constexpr float kBootPayTop  = 0.72f;
constexpr float kBootBusyTop = 0.94f;

static BootStep g_bootStep = BootStep::Logo;
static float g_bootOpenAt = -1.0f;     // apertura de la ventana (cuelga todo el motion)
static float g_bootStepAt = 0.0f;      // instante en que empezo el paso actual
static float g_bootVis = 1.0f;         // 1 visible · 0 fuera (fundido de salida)
static float g_bootProg = 0.0f;        // recorrido REAL de la barra (0..1)
static float g_bootProgTo = 0.0f;      // objetivo actual de la barra
static float g_bootScanAt = 0.0f;      // proximo barrido de contactos
static int   g_bootSweeps = 0;         // barridos hechos por la secuencia
static DWORD g_bootPid = 0;            // contacto elegido
static bool  g_bootPreloaded = false;  // el contacto ya traia el cliente cargado
static bool  g_bootInjAsked = false;   // la orden de entrega ya se lanzo
static bool  g_bootPayAsked = false;   // el payload ya se pidio
static bool  g_bootHandedOff = false;  // el telon se ha apagado del todo
static std::string g_bootTitle = "Waiting Minecraft";
static std::string g_bootDetail;
static constexpr float kBootHoldLogo = 2.2f; // seg. con el icono SOLO en el centro
static float g_bootLoginAt = 0.0f;     // proxima revalidacion de la sesion (paso Login)
static bool  g_bootGateForced = false; // identidad + acceso ya forzados en este paso
static float g_bootLoginOkAt = 0.0f;   // cuando se dio por valida (se ensena 1,3 s)
static float g_bootSiteAt = 0.0f;      // cuando toca (re)abrir la web de Cloud Client
static int   g_bootSiteTries = 0;      // aperturas automaticas hechas (max 2)
static float g_bootHintAt = 0.0f;      // aviso de "login sin completar" (0 = sin aviso)
static bool  g_bootClicked = false;    // clic izquierdo visto por Win32 (cierre)
static bool  g_bootEsc = false;        // ESC visto por Win32 (cierre)
static bool  g_backdropOk = false;     // el pase de shader del fondo esta vivo

// Resultado del paso "Downloading DLL" (lo deja el hilo del payload).
static bool g_payDone = false;
static bool g_payOk = false;
static std::string g_payErr;
static std::string g_payNote;   // "actualizado a vX" / "al dia" para el detalle

static bool BootOverlay() { return g_bootStep != BootStep::Hidden || g_bootVis > 0.004f; }
// Reloj de la secuencia: 0 hasta que BuildFrame fija g_bootOpenAt en el primer
// frame (con el centinela -1 no se depende de que ImGui::GetTime() no sea 0).
static float BootOpen() { return g_bootOpenAt >= 0.0f ? Now() - g_bootOpenAt : 0.0f; }

// Atenua un color ya empaquetado (fundidos sin recomponer el color).
static ImU32 AScale(ImU32 c, float k) {
  int a = (int)(((c >> IM_COL32_A_SHIFT) & 0xFF) * k);
  if (a < 0) a = 0;
  if (a > 255) a = 255;
  return (c & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
}

// ---- Encabezado tipo LISTA DESPLEGABLE del ClickGUI ------------------------
// Réplica local (el inyector no enlaza VisualSystem/Settings) de las primitivas
// exactas del cliente: OuterGlow de 3 pasadas, BevelCut, DrawActionBar con la
// familia del AZUL MARINO de la secuencia (NavPaletteOf: hover S*0.94 V*1.12,
// deep V*0.86, edge S*0.62 V*1.30) y el título Changa One italic con tracking.
static ImU32 BootTone(const ImVec4& base, float sMul, float vMul) {
  float h, s, v;
  ImGui::ColorConvertRGBtoHSV(base.x, base.y, base.z, h, s, v);
  s = (std::max)(0.0f, (std::min)(1.0f, s * sMul));
  v = (std::max)(0.0f, (std::min)(1.0f, v * vMul));
  ImVec4 out;
  ImGui::ColorConvertHSVtoRGB(h, s, v, out.x, out.y, out.z);
  return IM_COL32((int)(out.x * 255.0f + 0.5f), (int)(out.y * 255.0f + 0.5f),
                  (int)(out.z * 255.0f + 0.5f), 255);
}
static void BootOuterGlow(ImDrawList* d, const ImVec2& mn, const ImVec2& mx, float r, ImU32 col, float expand) {
  struct L { float k; float a; };
  const L ls[3] = { { 1.00f, 0.16f }, { 0.60f, 0.30f }, { 0.28f, 0.55f } };
  for (const L& ly : ls) {
    const float e = expand * ly.k;
    d->AddRectFilled(ImVec2(mn.x - e, mn.y - e), ImVec2(mx.x + e, mx.y + e), AScale(col, ly.a), r + e);
  }
}
static float BootCornerArcInset(float r, float dy) {
  if (r <= 0.0f) return 0.0f;
  if (dy <= 0.0f) return r;
  if (dy >= r) return 0.0f;
  const float d = r - dy;
  return r - sqrtf((std::max)(0.0f, r * r - d * d));
}
static float BootBevelCut(float r) { return (std::max)(2.0f, BootCornerArcInset(r, 0.5f) + 0.5f); }
// Barra de ACCION del encabezado: transcribe Visual::DrawActionBar. En la
// secuencia no hay hover, así que solo intervienen sombra, base, degradado
// inferior, contorno y filo cenital — igual que el encabezado en reposo.
static void BootActionBar(ImDrawList* d, const ImVec2& b0, const ImVec2& b1, float rounding, float alpha) {
  if (!d || b1.x <= b0.x || b1.y <= b0.y) return;
  const ImVec4 base = NavNow();   // barra de ACCION del tema (marca si no hay cfg)
  const ImU32 colBase = BootTone(base, 1.00f, 1.00f);
  BootOuterGlow(d, b0, b1, rounding, AScale(IM_COL32(0, 0, 0, 122), alpha), S(4.0f));
  d->AddRectFilled(b0, b1, AScale(colBase, alpha), rounding);
  d->AddRectFilledMultiColor(b0, b1,
                             AScale(IM_COL32(0, 0, 0, 0), alpha), AScale(IM_COL32(0, 0, 0, 0), alpha),
                             AScale(IM_COL32(0, 0, 0, 17), alpha), AScale(IM_COL32(0, 0, 0, 17), alpha));
  d->AddRect(b0, b1, AScale(IM_COL32(0, 0, 0, 140), alpha), rounding, 1.0f, 0);
  const float bc = BootBevelCut(rounding);
  if (b1.x - b0.x > bc * 2.0f)
    d->AddLine(ImVec2(b0.x + bc, b0.y + 0.5f), ImVec2(b1.x - bc, b0.y + 0.5f),
               AScale(IM_COL32(255, 255, 255, 15), alpha), 1.0f);
}

// ---------------------------------------------------------------------------
// Boton de la secuencia de arranque: ELIMINADO el 2026-09-21.
// El paso LOGIN ya no tiene controles (el dialogo de Discord se abre solo), asi
// que este helper quedo sin uso y se retiro: menos codigo y, sobre todo, ningun
// control que impida cerrar el inyector con ESC o con el clic.
// ---------------------------------------------------------------------------
// Misma piel que el encabezado del ClickGUI (base = color de ACCION del tema,
// filo cenital, contorno negro y sombra exterior) para que los botones del paso
// "Verifying your account" lean como parte de la interfaz y no como un añadido:
//   · primario  -> barra de accion del tema;
//   · secundario-> placa 8,8,8 con contorno.
// En hover: halo del ACENTO, subida de 1 px, base un 18% mas viva y un brillo
// que barre el boton (la misma clase de vida que el resto del cliente).
// Título sticker con letter-spacing (DrawTrackedOutlinedText del Menu), pero
// con fuente y tamaño explícitos para poder encogerlo si el título es largo.
static float BootTrackedW(ImFont* f, float px, const char* text, float tracking) {
  if (!f || !text) return 0.0f;
  float w = 0.0f;
  int n = 0;
  for (const char* p = text; *p; p++, n++) {
    char b[2] = { *p, 0 };
    w += f->CalcTextSizeA(px, FLT_MAX, 0.0f, b).x;
  }
  if (n > 1) w += tracking * (float)(n - 1);
  return w;
}
static void BootTrackedText(ImDrawList* d, ImFont* f, float px, ImVec2 pos, const char* text,
                            ImU32 fill, ImU32 outline, int r, float tracking) {
  if (!d || !f || !text) return;
  if (r < 1) r = 1;
  if (r > 2) r = 2;
  float x = pos.x;
  for (const char* p = text; *p; p++) {
    char b[2] = { *p, 0 };
    const float cw = f->CalcTextSizeA(px, FLT_MAX, 0.0f, b).x;
    for (int oy = -r; oy <= r; oy++) {
      for (int ox = -r; ox <= r; ox++) {
        if (!ox && !oy) continue;
        d->AddText(f, px, ImVec2(x + (float)ox, pos.y + (float)oy), outline, b);
      }
    }
    d->AddText(f, px, ImVec2(x, pos.y), fill, b);
    d->AddText(f, px, ImVec2(x + 1.0f, pos.y), fill, b);
    x += cw + tracking;
  }
}

// ---- Iconos del arranque --------------------------------------------------
// ICON_FA_* viaja como bytes UTF-8 ("\xef\x80\x85"): se decodifica al
// codepoint, igual que el watermark del HUD in-game.
static ImWchar BootCp(const char* ic) {
  const unsigned char* s = (const unsigned char*)ic;
  return (ImWchar)(((s[0] & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu));
}

// ---- Icono de la marca (nubes) -------------------------------------------
// Se dibuja como TEXTURA desde la mascara de Render/CloudIcon.h: el icono se
// rasteriza UNA vez y se pinta con el tinte que pida cada pantalla. El cliente
// lo sube con OpenGL y el loader/inyector con D3D11 (Texture() mas abajo).

// Glifo del encabezado segun el paso (los encabezados del ClickGUI llevan su
// icono: watermark recortado por la barra, girado 10°, blanco alfa bajo). Los
// pasos Logo y Login no tienen codepoint: devuelven 0 y quien pinta dibuja la
// mascara de nubes de la marca.
static ImWchar BootStepIcon() {
  switch (g_bootStep) {
  case BootStep::Login:    return 0;
  case BootStep::Waiting:  return BootCp(ICON_FA_MAGNIFYING_GLASS);
  case BootStep::Payload:  return BootCp(ICON_FA_DOWNLOAD);
  case BootStep::Injecting: return BootCp(ICON_FA_SYRINGE);
  case BootStep::Success:  return BootCp(ICON_FA_CIRCLE_CHECK);
  case BootStep::Failed:   return BootCp(ICON_FA_TRIANGLE_EXCLAMATION);
  default:                 return 0;
  }
}
// El icono entra con fundido y se QUEDA en el centro; una vez arriba FLOTA
// (seno suave) y BRILLA: aureola del color del tema (dos pasadas grandes y muy
// transparentes) por debajo del icono, que va en blanco casi opaco.
static void DrawBootCloud(ImDrawList* d, const ImVec2& c, float px, float rise, float alpha) {
  if (alpha <= 0.01f) return;
  const ImVec2 p(c.x, c.y + rise);
  const ImVec4 acc = AccentNow();   // halo del tema (marca si no hay cfg)
  const ImU32 glow = TintCol(acc, (int)(150.0f * alpha));
  Render::CloudIcon::Draw(d, p, px * 1.02f, IM_COL32(255, 255, 255, (int)(252.0f * alpha)),
                          0.0f, glow);
}
// ---- Color de la barra: rampa del tema (azul marino claro al empezar ·
// ambar a mitad · verde al completar), encadenada con smoothstep.
static ImU32 BootLedColor(float p, float alpha) {
  const ImVec4 green(0.361f, 0.886f, 0.612f, 1.0f);
  const ImVec4 amber(1.000f, 0.757f, 0.369f, 1.0f);
  const ImVec4 blue (0.259f, 0.463f, 0.961f, 1.0f);   // azul marino claro (inicio)
  p = p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
  ImVec4 a = blue, b = amber;
  float k = p / 0.5f;
  if (p >= 0.5f) { a = amber; b = green; k = (p - 0.5f) / 0.5f; }
  k = Smooth01(k);
  return IM_COL32((int)((a.x + (b.x - a.x) * k) * 255.0f + 0.5f),
                  (int)((a.y + (b.y - a.y) * k) * 255.0f + 0.5f),
                  (int)((a.z + (b.z - a.z) * k) * 255.0f + 0.5f), (int)(255.0f * alpha));
}
// Barra ENTREcortada: el MISMO recurso del aviso in-game (13 LEDs de 6.5 px
// con 3 px de aire, pista 255,255,255,20 siempre visible, brillo cenital por
// LED, el ultimo encendiendose por sub-pixel y halo del tramo lleno).
static void DrawBootBar(ImDrawList* d, const ImVec2& p0, float w, float h, float frac, float ease, ImU32 track) {
  if (ease <= 0.01f) return;
  const int segs = 13;
  const float gap = S(3.0f);
  const float segW = (w - gap * (float)(segs - 1)) / (float)segs;
  const float filled = frac * (float)segs;
  const ImU32 col = BootLedColor(frac, ease);
  if (filled > 0.15f) {   // halo del tramo lleno (barato: placa redondeada al 22%)
    const float litW = segW * filled + gap * (filled - 1.0f);
    d->AddRectFilled(ImVec2(p0.x - S(2.0f), p0.y - S(3.0f)),
                     ImVec2(p0.x + litW + S(2.0f), p0.y + h + S(3.0f)), AScale(col, 0.22f), S(3.0f));
  }
  for (int i = 0; i < segs; ++i) {
    const float x0 = p0.x + (float)i * (segW + gap);
    const ImVec2 s0(x0, p0.y), s1(x0 + segW, p0.y + h);
    d->AddRectFilled(s0, s1, AScale(track, ease), S(2.5f));
    float f = filled - (float)i;
    if (f <= 0.02f) continue;
    if (f > 1.0f) f = 1.0f;
    const float xf = x0 + segW * f;
    d->AddRectFilled(s0, ImVec2(xf, s1.y), col, S(2.5f));
    if (xf - S(1.5f) > x0 + S(1.0f)) {   // brillo cenital del LED
      d->AddLine(ImVec2(x0 + S(1.0f), p0.y + S(1.0f)), ImVec2(xf - S(1.5f), p0.y + S(1.0f)),
                 IM_COL32(255, 255, 255, (int)(70.0f * ease)), 1.0f);
    }
  }
}

// ---- Paso "Downloading DLL" ----------------------------------------------
// El payload es el DLL que se inyecta. Con autoUpdate, primero se COMPRUEBA el
// manifiesto publicado y se sustituye el DLL local si cambio (ver updater.h);
// si eso no da un payload, cae al modo clasico: el archivo junto al inyector o,
// si falta, la descarga de [launcher] dllUrl con WinHTTP. Nunca bloquea el
// frame: va en su hilo y avisa por WM_APP_PAYLOAD_DONE.
struct PayloadJob {
  HWND hwnd = nullptr;
  std::wstring path;
  std::wstring url;          // reserva historica (dllUrl)
  std::wstring manifestUrl;  // manifiesto de actualizacion ("" = desactivado)
  std::string bearer;        // launcher token de Profile ("" = publico)
  std::string channel;       // "stable" | "beta"
  bool autoUpdate = true;
};
struct PayloadResult {
  bool ok = false;
  bool downloaded = false;
  bool updated = false;
  std::string err;
  std::string note;   // "actualizado a vX", "al dia", "copia local"...
};

static bool DownloadUrlToFile(const std::wstring& url, const std::wstring& dest, std::string* err) {
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256] = L"";
  wchar_t urlPath[2048] = L"";
  uc.lpszHostName = host;      uc.dwHostNameLength = 255;
  uc.lpszUrlPath = urlPath;    uc.dwUrlPathLength = 2047;
  if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) { *err = "URL invalida"; return false; }
  const bool secure = (uc.nScheme == INTERNET_SCHEME_HTTPS);

  HINTERNET ses = WinHttpOpen(L"CloudLoader/5.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) { *err = "WinHttpOpen fallo"; return false; }
  bool ok = false;
  HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
  HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", urlPath, nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           secure ? WINHTTP_FLAG_SECURE : 0)
                      : nullptr;
  if (req) {
    if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
      DWORD status = 0, slen = sizeof(status);
      WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
      if (status == 200) {
        const std::wstring tmp = dest + L".part";   // descarga a .part y luego sustituye
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
          *err = "no se puede escribir junto al inyector";
        } else {
          std::vector<char> buf(64u * 1024u);
          bool writeOk = true;
          for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) { writeOk = false; break; }
            if (avail == 0) break;
            DWORD got = 0;
            const DWORD want = (DWORD)(std::min)((size_t)avail, buf.size());
            if (!WinHttpReadData(req, buf.data(), want, &got)) { writeOk = false; break; }
            if (!got) break;
            DWORD wrote = 0;
            if (!WriteFile(f, buf.data(), got, &wrote, nullptr) || wrote != got) { writeOk = false; break; }
          }
          CloseHandle(f);
          if (writeOk && MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            ok = true;
          } else {
            DeleteFileW(tmp.c_str());
            *err = writeOk ? "no se pudo colocar el payload en su sitio" : "descarga interrumpida";
          }
        }
      } else if (status) {
        char b[80];
        snprintf(b, sizeof(b), "el servidor respondio HTTP %lu", (unsigned long)status);
        *err = b;
      } else {
        *err = "respuesta sin codigo de estado";
      }
    } else {
      *err = "sin conexion con el servidor del payload";
    }
  } else {
    *err = "no se pudo abrir la peticion del payload";
  }
  if (req) WinHttpCloseHandle(req);
  if (con) WinHttpCloseHandle(con);
  WinHttpCloseHandle(ses);
  if (!ok && err->empty()) *err = "descarga del payload fallida";
  return ok;
}

static DWORD WINAPI PayloadThread(LPVOID lp) {
  PayloadJob* job = (PayloadJob*)lp;
  PayloadResult* r = new PayloadResult();

  // 1) Actualizacion: el loader instalado se queda quieto y solo cambia el DLL.
  if (job->autoUpdate && !job->manifestUrl.empty()) {
    Updater::Result u =
        Updater::CheckAndApply(job->path, job->manifestUrl, job->bearer, job->channel);
    r->ok = u.havePayload;
    r->updated = u.updated;
    r->note = u.note;
    r->err = u.error;
    DiagLog("updater: have=%d updated=%d ver='%s' note='%s' err='%s'", u.havePayload ? 1 : 0,
            u.updated ? 1 : 0, u.version.c_str(), u.note.c_str(), u.error.c_str());
  }

  // 2) Modo clasico / reserva: el archivo local o la descarga de dllUrl. Solo
  //    entra si la actualizacion no dejo un payload inyectable.
  if (!r->ok) {
    if (FileExists(job->path)) {
      r->ok = true;
      if (r->note.empty()) r->note = "copia local";
      r->err.clear();
    } else if (!job->url.empty()) {
      std::string err;
      const bool dl = DownloadUrlToFile(job->url, job->path, &err);
      if (dl) {
        r->downloaded = true;
        r->ok = true;
        r->err.clear();
        r->note = "descargado";
      } else if (r->err.empty()) {
        r->err = err;
      }
    } else if (r->err.empty()) {
      r->err = "no se encontro " + ToUtf8(FileNameOf(job->path)) + " junto al inyector";
    }
  }

  PostMessageW(job->hwnd, WM_APP_PAYLOAD_DONE, 0, (LPARAM)r);
  delete job;
  return 0;
}

// ---- Maquina de estados de la secuencia ----------------------------------
static void BootStepEnter(BootStep s, const char* title, const std::string& detail) {
  g_bootStep = s;
  g_bootStepAt = Now();
  if (title) g_bootTitle = title;
  g_bootDetail = detail;
}
// Cierra la secuencia: funde el telon y, en cuanto se apaga, mata el proceso —
// el inyector es de un solo uso (exito, fallo o cancelacion del usuario).
static void BootHide() {
  if (g_bootStep != BootStep::Hidden) {
    g_bootStep = BootStep::Hidden;
    g_bootStepAt = Now();
  }
}
// Contacto valido: el mejor candidato del barrido que sea de verdad Minecraft
// (score >= 100: ruta de launcher/instancia o titulo con "minecraft").
static int BootContactIndex() {
  for (int i = 0; i < (int)g_procs.size(); ++i)
    if (ScoreProcess(g_procs[i]) >= 100) return i;
  return -1;
}
static std::string BootTargetLabel(DWORD pid) {
  for (const ProcessInfo& p : g_procs)
    if (p.pid == pid) return ToUtf8(ClientLabel(p));
  return "Minecraft";
}

static void BootUpdate(float dt) {
  const float el = Now() - g_bootStepAt;

  // Secuencia terminada: se funde el telon y, al apagarse del todo, el inyector
  // CIERRA EL PROCESO solo (PostQuitMessage). Sin Minecraft esperando arriba, el
  // inyector solo se apaga cuando el usuario lo cierra con ESC o un clic.
  if (g_bootStep == BootStep::Hidden) {
    g_bootVis += (0.0f - g_bootVis) * (std::min)(1.0f, dt * 7.0f);
    if (g_bootVis <= 0.006f) {
      g_bootVis = 0.0f;
      if (!g_bootHandedOff) {
        g_bootHandedOff = true;
        PostQuitMessage(0);
      }
    }
    return;
  }

  switch (g_bootStep) {
  case BootStep::Logo:
    if (el >= 0.95f) BootStepEnter(BootStep::Login, "Verifying your account",
                                   "opening Cloud Client…");
    break;

  case BootStep::Login: {
    // AQUI se decide si hay acceso: el launcher abre la web de Cloud Client, la
    // web comprueba la sesion de Discord (gremio + rol) y entrega un launcher
    // token al puente. No hay botones ni datos de la cuenta: solo el estado, y
    // en cuanto la web confirma el acceso la secuencia sigue sola e inyecta.
    Profile::Init();
    Profile::Tick();
    BridgeStart();
    {
      const std::string tok = BridgeTakeToken();
      if (!tok.empty()) {
        Profile::SetToken(tok, "site");
        g_bootGateForced = false;   // token nuevo: hay que comprobar el acceso otra vez
      }
    }
    // PUERTA REAL: al entrar a este paso se FUERZA la comprobacion contra la web
    // (identidad + acceso en la misma llamada), aunque hubiera una sesion cacheada.
    if (!g_bootGateForced) {
      g_bootGateForced = true;
      Profile::Refresh(true);
      g_bootLoginAt = Now() + 3.0f;
      g_bootSiteAt = Now() + 1.6f;   // margen: si el token guardado vale, no se abre nada
      g_bootSiteTries = 0;
    }
    // La barra no finge progreso: avanza solo un tramo corto mientras espera.
    g_bootProgTo = kBootWaitTop * 0.22f * (1.0f - expf(-el / 2.0f));

    const bool identOk = (Profile::Get() == Profile::State::Valid);
    // Acceso: Allowed = pasa. Unknown (sin token, o la web sin contestar) NO
    // bloquea la espera: solo Denied (veredicto real) corta.
    const bool accessOk = (Profile::GetGate() == Profile::Gate::Allowed);
    // Se abre la web cuando no hay token, cuando el token ya no vale
    // (caducado/desconocido) o cuando la web dice que no hay acceso (sin gremio
    // o sin rol, para que vea la invitacion) y hay que volver a autorizar.
    const bool needSite = (!Profile::HasToken() ||
                           Profile::Get() == Profile::State::Unauthorized ||
                           Profile::GetGate() == Profile::Gate::Denied);

    if (identOk && accessOk) {
      // Todo verificado: un instante de cortesia y a inyectar.
      if (g_bootLoginOkAt <= 0.0f) g_bootLoginOkAt = Now();
      g_bootDetail = "account verified  ·  starting";
      if (Now() - g_bootLoginOkAt >= 0.90f) {
        g_bootLoginOkAt = 0.0f;
        BootStepEnter(BootStep::Waiting, "Waiting Minecraft", "scanning java processes");
      }
      break;
    }

    // Apertura AUTOMATICA: si el acceso no esta listo, se abre la web sin que el
    // usuario pulse nada. Dos intentos como maximo, 15 s aparte, para no ser
    // pesado si cierra la pestaña a proposito. Solo si el puente escucha: si el
    // puerto esta ocupado, la web no podria entregar el token.
    if (g_bootSiteTries < 2 && Now() >= g_bootSiteAt && needSite && g_bridgeUp.load()) {
      SiteOpenLogin();
      g_bootSiteTries++;
      g_bootSiteAt = Now() + 15.0f;
      g_bootLoginAt = Now() + 2.0f;
      // Ultimo intento hecho: si en 25 s sigue sin haber sesion, se avisa de que
      // hay que cerrar y reintentar (nada se queda mudo ni bloqueado).
      if (g_bootSiteTries >= 2) g_bootHintAt = Now() + 25.0f;
    }

    if (!identOk && Now() >= g_bootLoginAt) {
      g_bootLoginAt = Now() + 3.0f;
      Profile::Refresh(true);            // revalida el token contra la web
    }

    if (identOk && Profile::GetGate() == Profile::Gate::Denied) {
      g_bootDetail = std::string("no access  ·  ") + Profile::GateWhy();
    } else if (identOk) {
      g_bootDetail = "checking your access…";
    } else {
      std::string err;
      {
        std::lock_guard<std::mutex> lock(g_bridgeMtx);
        err = g_bridgeError;
      }
      if (!err.empty()) {
        g_bootDetail = "sign-in was not authorized  ·  " + err;
      } else if (!g_bridgeUp.load()) {
        g_bootDetail = "port " + std::to_string(Profile::kBridgePort()) +
                       " busy  ·  close the app using it and retry";
      } else {
        switch (Profile::Get()) {
          case Profile::State::Checking:
            g_bootDetail = "verifying with Cloud Client…";
            break;
          case Profile::State::Unauthorized:
            g_bootDetail = "session expired  ·  sign in again";
            break;
          case Profile::State::Error:
            g_bootDetail = "no answer from Cloud Client  ·  retrying";
            break;
          default:
            g_bootDetail = g_bootSiteTries > 0
                               ? "waiting for the browser…"
                               : "preparing the sign-in…";
            break;
        }
      }
    }
    // Ya se abrio el dialogo un par de veces y no volvio nada: se dice que hacer
    // (y ESC o el clic cierran, porque aqui no hay ningun control que lo impida).
    if (g_bootHintAt > 0.0f && Now() >= g_bootHintAt && needSite && !identOk) {
      g_bootDetail = "sign-in not completed  ·  ESC to close and retry";
    }
    break;
  }

  case BootStep::Waiting: {
    // La barra avanza sola (tope 0.34: en este paso no hay entrega) mientras se
    // barre cada 600 ms. Sin Minecraft la secuencia se queda AQUI esperando.
    g_bootProgTo = kBootWaitTop * (1.0f - expf(-el / 2.4f));
    if (Now() >= g_bootScanAt) {
      g_bootScanAt = Now() + 0.6f;
      ++g_bootSweeps;
      Rescan();
      const int best = BootContactIndex();
      if (best >= 0) {
        const ProcessInfo& p = g_procs[best];
        g_bootPid = p.pid;
        g_bootPreloaded = CachedInjected(g_bootPid);
        char buf[240];
        snprintf(buf, sizeof(buf), "%s  ·  PID %lu  ·  %s", ToUtf8(ClientLabel(p)).c_str(),
                 (unsigned long)p.pid,
                 g_bootPreloaded ? "el cliente ya esta cargado" : "objetivo confirmado");
        BootStepEnter(BootStep::Payload, "Downloading DLL", buf);
        DiagLog("target: pid=%lu label='%ls' preloaded=%d", (unsigned long)p.pid,
                ClientLabel(p).c_str(), g_bootPreloaded ? 1 : 0);
      } else {
        char buf[240];
        snprintf(buf, sizeof(buf),
                 "barrido %d  ·  %d proceso(s) java  ·  ninguno responde como minecraft",
                 g_bootSweeps, (int)g_procs.size());
        g_bootDetail = buf;
      }
    }
    break;
  }

  case BootStep::Payload: {
    g_bootProgTo = kBootWaitTop + (kBootPayTop - kBootWaitTop) * (std::min)(1.0f, el / 0.55f);
    if (!g_bootPayAsked) {
      g_bootPayAsked = true;
      g_payDone = false;
      g_payOk = false;
      g_payNote.clear();
      PayloadJob* job = new PayloadJob();
      job->hwnd = g_hwnd;
      job->path = PayloadPath();
      job->url = g_opt.dllUrl;
      job->manifestUrl = g_opt.manifestUrl;
      job->autoUpdate = g_opt.autoUpdate;
      job->channel = g_opt.betaChannel ? "beta" : "stable";
      if (Profile::HasToken()) job->bearer = Profile::GetData().launcherToken;
      if (g_opt.autoUpdate && !job->manifestUrl.empty())
        g_bootDetail = "comprobando el build publicado  ·  sin descargar el loader de nuevo";
      HANDLE th = CreateThread(nullptr, 0, PayloadThread, job, 0, nullptr);
      if (th) {
        CloseHandle(th);
      } else {
        delete job;
        g_payDone = true;
        g_payErr = "no se pudo lanzar el hilo del payload";
      }
    }
    if (g_payDone && el >= 0.5f) {   // cortesia de 0.5 s: el paso se lee, no parpadea
      if (!g_payOk) {
        BootStepEnter(BootStep::Failed, "Payload not available", g_payErr);
      } else if (g_bootPreloaded) {
        std::string detail = "el objetivo ya tenia el cliente cargado  ·  RSHIFT en el juego";
        if (g_payNote.size()) detail = g_payNote + "  ·  " + detail;
        BootStepEnter(BootStep::Success, "Cloud Client already active", detail);
      } else if (!FileExists(PayloadPath())) {
        BootStepEnter(BootStep::Failed, "Payload not available",
                      "el DLL desaparecio durante el paso");
      } else {
        std::string detail = BootTargetLabel(g_bootPid) + "  ·  PID " +
                             std::to_string((unsigned long)g_bootPid);
        if (g_payNote.size()) detail = g_payNote + "  ·  " + detail;
        BootStepEnter(BootStep::Injecting, "Injecting Cloud Client", detail);
      }
    }
    break;
  }

  case BootStep::Injecting: {
    if (!g_bootInjAsked) {
      g_bootInjAsked = true;
      // Justo antes de inyectar: si el build nuevo no llega a cargar, la proxima
      // apertura restaura el anterior (rollback de una sola vez).
      Updater::MarkInjectionPending(PayloadPath());
      if (g_opt.earlyHook) g_bootDetail = "early hook  ·  freeze del JVM antes del menu";
      StartJob(g_bootPid);
      if (!g_busy)
        BootStepEnter(BootStep::Failed, "Injection failed", "la orden no llego a lanzarse");
    }
    g_bootProgTo = kBootPayTop + (kBootBusyTop - kBootPayTop) * (std::min)(1.0f, el / 1.2f);
    // Minimo 0.45 s: aunque la entrega sea instantanea, el paso "Injecting Cloud
    // Client" tiene que LEERSE antes de cerrar la barra.
    if (el >= 0.45f && !g_busy) {   // el hilo del job ya respondio
      if (g_resOk) {
        Updater::CommitInjection();   // el build nuevo cargado: se descarta la marca
        char buf[240];
        snprintf(buf, sizeof(buf), "%s  ·  PID %lu  ·  %d ms  ·  RSHIFT abre el menu",
                 BootTargetLabel(g_bootPid).c_str(), (unsigned long)g_bootPid, g_resMs);
        BootStepEnter(BootStep::Success, "Cloud Client injected", buf);
      } else {
        BootStepEnter(BootStep::Failed, "Injection failed", g_statusMsgUtf8);
      }
    }
    break;
  }

  case BootStep::Success:
    // Barra en VERDE al 100 %, un respiro para leerlo y el inyector SE CIERRA
    // SOLO (BootHide -> fundido -> PostQuitMessage).
    g_bootProgTo = 1.0f;
    if (el >= 1.10f) BootHide();
    break;

  case BootStep::Failed:
    // Se queda donde fallo (la barra se congela) con el motivo real en pantalla: el usuario
    // lo cierra con ESC o un clic (nunca se cierra solo y en silencio).
    break;

  default:
    break;
  }

  // La barra PERSIGUE su objetivo: recorrido continuo, sin saltos.
  g_bootProg += (g_bootProgTo - g_bootProg) * (std::min)(1.0f, dt * 6.0f);
}

// ---------------------------------------------------------------------------
// Pantalla de la secuencia: el icono GRANDE (la nube) que se queda solo
// y centrado en la ventana compacta; despues SUBE un poco y aparece el TITULO
// del paso como un
// ENCABEZADO DE LISTA DESPLEGABLE del ClickGUI (barra de accion AZUL de marca +
// Changa One italic con tracking y outline), con la barra ENTREcortada y el
// detalle en mono debajo. Sin placas ni ventanas inventadas.
static void DrawBootScreen(const ImVec2& disp) {
  const float vis = Smooth01(g_bootVis);                  // 1 visible · 0 fuera
  if (vis <= 0.01f) {
    // Overlay oculto: se limpian las banderas crudas de cierre para que un clic
    // suelto (o un ESC) no quede guardado y cierre el proximo aviso.
    g_bootEsc = false;
    g_bootClicked = false;
    return;
  }
  const float open = BootOpen();                          // reloj de la secuencia
  const float tLogo = Smooth01(open / 0.9f);              // entrada del icono
  // Pasado el tiempo del icono solo, SUBE y el encabezado entra con ella.
  const float tRise = Smooth01((open - kBootHoldLogo) / 0.4f);
  ImDrawList* d = ImGui::GetForegroundDrawList();

  // ---- FONDO ----
  // Con el shader vivo (port de "Clouds 2D" tintado a azul marino -> negro) el
  // fondo ya lo pinta el pase DX11: aqui va solo el VELO que garantiza lectura
  // (oscurece la banda de trabajo, calma las esquinas) + el filo de marca.
  if (g_backdropOk) {
    // Velo y banda de trabajo del TEMA (derivados del acento; ver RefreshPalette).
    d->AddRectFilledMultiColor(ImVec2(0, 0), disp,
                               g_pal.veilTop, g_pal.veilTop, g_pal.veilBot, g_pal.veilBot);
    const float band = disp.y * 0.40f;
    const ImU32 bandA = g_pal.band & ~IM_COL32_A_MASK;   // mismo RGB, alpha 0
    d->AddRectFilledMultiColor(ImVec2(0, band - S(104.0f)), ImVec2(disp.x, band + S(152.0f)),
                               bandA, bandA, g_pal.band, g_pal.band);
    d->AddRectFilled(ImVec2(0, 0), ImVec2(disp.x, S(1.0f)), AScale(g_pal.edgeTop, vis));
    d->AddRect(ImVec2(0.5f, 0.5f), ImVec2(disp.x - 0.5f, disp.y - 0.5f),
               AScale(g_pal.windowBorder, vis), kWinRadius, 0, S(1.0f));
  } else {
    // Respaldo (si el shader no compila): degradado vivo del TEMA -> negro con
    // esquinas respirando en desfase + dos resplandores que derivan despacio.
    const float br1 = 0.5f + 0.5f * sinf(open * 0.40f);
    const float br2 = 0.5f + 0.5f * sinf(open * 0.27f + 2.0f);
    const float br3 = 0.5f + 0.5f * cosf(open * 0.19f + 4.0f);
    const ImVec4 accB = BackdropTint(AccentNow(), 0.30f);   // azul de marca si no hay cfg
    auto navy = [&](float k, int a) {
      return IM_COL32((int)(accB.x * 255.0f * k + 0.5f), (int)(accB.y * 255.0f * k + 0.5f),
                      (int)(accB.z * 255.0f * k + 0.5f), a);
    };
    d->AddRectFilledMultiColor(ImVec2(0, 0), disp,
                               navy(0.62f + 0.38f * br1, (int)(255.0f * vis)),
                               navy(0.30f + 0.30f * br2, (int)(255.0f * vis)),
                               navy(0.05f + 0.05f * br3, (int)(255.0f * vis)),
                               navy(0.20f + 0.20f * br2, (int)(255.0f * vis)));
    d->AddCircleFilled(ImVec2(disp.x * (0.5f + 0.30f * sinf(open * 0.13f)),
                              disp.y * (0.35f + 0.22f * cosf(open * 0.17f))),
                       disp.x * 0.42f, navy(1.6f, (int)(18.0f * vis)));
    d->AddCircleFilled(ImVec2(disp.x * (0.5f + 0.32f * cosf(open * 0.11f + 3.0f)),
                              disp.y * (0.70f + 0.18f * sinf(open * 0.15f + 1.0f))),
                       disp.x * 0.36f, TintCol(AccentNow(), (int)(13.0f * vis)));
    d->AddRect(ImVec2(0.5f, 0.5f), ImVec2(disp.x - 0.5f, disp.y - 0.5f),
               AScale(g_pal.windowBorder, vis), kWinRadius, 0, S(1.0f));
  }

  const float cx = disp.x * 0.5f;
  const float cy = disp.y * 0.40f;

  // ---- 1) NUBE (el icono de la marca): grande, CENTRADA, sin prisa ----
  // Mientras esta SOLA vive en el centro exacto de la ventana (0.5 de alto: antes
  // arrancaba en 0.40 y parecia volar por encima del hueco). Cuando entra el
  // encabezado SUBE a su sitio definitivo, arriba, y la composicion completa
  // (icono + encabezado + placa + detalle) queda centrada. Una vez arriba FLOTA
  // con un seno suave: no se queda estatica.
  const float cySolo = disp.y * 0.5f;                     // icono solo: al centro
  const float cyUp = cy - S(26.0f);                       // icono arriba: con encabezado
  float logoFloat = 0.0f;
  if (tRise >= 0.999f) {
    const float ft = open - (kBootHoldLogo + 0.4f);
    if (ft > 0.0f) logoFloat = sinf(ft * 2.2f) * S(6.0f);
  }
  DrawBootCloud(d, ImVec2(cx, cySolo + logoFloat), S(86.0f),
                (cyUp - cySolo) * tRise, tLogo * vis);

  // ---- 2) ENCABEZADO del paso: una barra de accion AZUL EXACTA a la de los
  // encabezados de listas desplegables del ClickGUI (BootActionBar) con el
  // titulo en Changa One italic, tracking y outline blanco (BootTrackedText).
  const float ea = tRise * vis;
  if (ea > 0.01f) {
    const float headW = S(324.0f), headH = S(38.0f), placaH = S(30.0f);
    const float drop = (1.0f - tRise) * S(14.0f);         // baja entrando con la estrella
    const float hx0 = cx - headW * 0.5f;
    // El encabezado va SIEMPRE a la misma altura: el offset antiguo del paso
    // LOGIN (-38 px para unos botones que ya no existen) lo subia hasta tapar
    // un poco la estrella. Sin controles, todos los pasos comparten hueco.
    const float hy0 = cy + S(52.0f) + drop;
    const ImVec2 head0(hx0, hy0), head1(hx0 + headW, hy0 + headH);
    const ImVec2 pl0(hx0, head1.y), pl1(hx0 + headW, head1.y + placaH);

    // ---- PLACA de la barra de carga: el shell del NAVBAR del ClickGUI, PEGADA
    // al encabezado (0 px de aire: las dos piezas leen como un instrumento).
    // Placa 8,8,8 + borde blanco 18 + BootOuterGlow, con las esquinas de abajo
    // redondeadas. Se pinta ANTES que la barra azul para que el encabezado
    // (opaco) tape la costura del canto de arriba.
    const float pr = S(11.0f);
    BootOuterGlow(d, pl0, pl1, pr, AScale(IM_COL32(0, 0, 0, 158), ea), S(10.0f));
    d->AddRectFilled(pl0, pl1, AScale(IM_COL32(8, 8, 8, 215), ea), pr,
                     ImDrawFlags_RoundCornersBottom);
    d->AddRect(pl0, pl1, AScale(IM_COL32(255, 255, 255, 18), ea), pr,
               ImDrawFlags_RoundCornersBottom, 1.0f);
    // La barra ENTREcortada va DENTRO de la placa.
    DrawBootBar(d, ImVec2(pl0.x + S(18.0f), pl0.y + (placaH - S(11.0f)) * 0.5f),
                headW - S(36.0f), S(11.0f), g_bootProg, ea, g_pal.barTrack);

    // ---- ENCABEZADO del paso: la barra de accion AZUL del ClickGUI.
    BootActionBar(d, head0, head1, S(9.0f), ea);

    // Icono del paso como en los encabezados del ClickGUI: 52 px recortados por
    // la barra y desbordando arriba/abajo. El paso LOGO NO tiene codepoint: lo
    // pinta la NUBE vectorial girada 10° (el mismo watermark del cliente); los
    // demas pasos llevan su glifo FA (DrawFaIcon ya gira).
    const ImWchar stepCp = BootStepIcon();
    d->PushClipRect(head0, head1, true);
    if (stepCp) {
      if (g_fIcon)
        DrawFaIcon(d, stepCp, ImVec2(head1.x - S(34.0f), head0.y + headH * 0.5f),
                   S(52.0f), IM_COL32(255, 255, 255, (int)(95.0f * ea)));
    } else {
      Render::CloudIcon::Draw(d, ImVec2(head1.x - S(34.0f), head0.y + headH * 0.5f),
                              S(38.0f), IM_COL32(255, 255, 255, (int)(95.0f * ea)), 10.0f);
    }
    d->PopClipRect();

    if (g_fHead) {
      // Titulo con puntos vivos mientras espera (Login y Waiting comparten la
      // MISMA animacion: 0..3 puntos a 2.2 Hz sobre el reloj de la secuencia).
      std::string title = g_bootTitle;
      if (g_bootStep == BootStep::Waiting || g_bootStep == BootStep::Login) {
        const int dots = (int)(open * 2.2f) % 4;
        if (dots > 0) title += std::string((size_t)dots, '.');
      }
      // La Changa entra al ancho del encabezado: se encoge si el titulo es largo.
      const float track = S(2.0f);
      float tpx = S(21.0f);
      const float maxTw = headW - S(48.0f);
      float tw = BootTrackedW(g_fHead, tpx, title.c_str(), track);
      if (tw > maxTw) tpx = (std::max)(S(13.0f), maxTw * tpx / tw);
      const ImVec2 ts = g_fHead->CalcTextSizeA(tpx, FLT_MAX, 0.0f, "Ag");
      BootTrackedText(d, g_fHead, tpx,
                      ImVec2(cx - tw * 0.5f, hy0 + (headH - ts.y) * 0.5f - S(2.0f)),
                      title.c_str(), IM_COL32(255, 255, 255, (int)(255 * ea)),
                      IM_COL32(4, 10, 28, (int)(200 * ea)), 2, track);
    }

    // ---- 3) Detalle del paso en mono, justo debajo de la placa ----
    // Se RECORTA al ancho de la placa: un mensaje largo (un motivo de acceso, un
    // error de red) no puede montarse encima de la pista de cierre.
    if (g_fMono) {
      const float maxW = headW - S(12.0f);
      std::string line = g_bootDetail;
      float tw = g_fMono->CalcTextSizeA(S(11.0f), FLT_MAX, 0.0f, line.c_str()).x;
      while (tw > maxW && line.size() > 4) {
        line.pop_back();
        tw = g_fMono->CalcTextSizeA(S(11.0f), FLT_MAX, 0.0f, (line + "…").c_str()).x;
      }
      if (line != g_bootDetail) line += "…";
      const ImVec2 ss = g_fMono->CalcTextSizeA(S(11.0f), FLT_MAX, 0.0f, line.c_str());
      d->AddText(g_fMono, S(11.0f), ImVec2(cx - ss.x * 0.5f, pl1.y + S(9.0f)),
                 IM_COL32(178, 184, 192, (int)(235.0f * ea)), line.c_str());
    }
  }

  // ---- 3) Pista de cierre abajo del todo ----
  if (g_fMono && ea > 0.01f) {
    const char* hint = (g_bootStep == BootStep::Success)
                           ? "cliente inyectado  ·  cerrando el inyector…"
                           : "ESC o clic para cerrar el inyector";
    const ImVec2 hs = g_fMono->CalcTextSizeA(S(10.0f), FLT_MAX, 0.0f, hint);
    d->AddText(g_fMono, S(10.0f), ImVec2(cx - hs.x * 0.5f, disp.y - S(30.0f)),
               AScale(g_pal.hint, ea), hint);
  }

  // ---- 3b) Paso LOGIN: SIN controles ---------------------------------------
  // El usuario pidio una secuencia limpia: aqui NO se enseña su cuenta de
  // Discord ni hay botones. El launcher abre el dialogo de Discord solo, espera
  // y, cuando la cuenta esta verificada (identidad + acceso), inyecta. Al no
  // haber controles, ESC y el clic cierran SIEMPRE.

  // ---- 4) Cerrar: ESC o clic, SIEMPRE. No cancela nada lanzado (la entrega
  // termina en su hilo y el resultado ya se ve en la propia secuencia).
  // Se mira la entrada cruda de Windows (g_bootEsc/g_bootClicked, anotada en el
  // WndProc) ADEMAS de la de ImGui: asi el cierre no puede perderse por un frame
  // con el boton pulsado y soltado en el mismo tick.
  const bool esc = g_bootEsc || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  const bool clic = g_bootClicked || ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  g_bootEsc = false;
  g_bootClicked = false;
  if (g_bootStep != BootStep::Hidden && (esc || clic)) {
    BootHide();
  }
}

// ---------------------------------------------------------------------------
// Frame: la UNICA pantalla del inyector es la secuencia de arranque. Al fundirse
// el telon (exito o cierre del usuario) BootUpdate publica WM_QUIT y el proceso
// termina; no hay ninguna otra interfaz que atender.
// ---------------------------------------------------------------------------
static void BuildFrame() {
  ImGui_ImplDX11_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();

  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  const float dt = Dt();
  if (g_bootOpenAt < 0.0f) {   // primer frame: arranca el reloj de la secuencia
    g_bootOpenAt = Now();
    g_bootStepAt = Now();
    g_bootScanAt = Now() + 0.25f;
  }
  BootUpdate(dt);

  // Fondo: si el shader vive, el fondo lo pinta el pase DX11 (no se puede tapar
  // con el color solido de la ventana); si no, el telon de siempre.
  if (!g_backdropOk)
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), disp, D::Bg);
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(disp);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::Begin("##root", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
  DrawBootScreen(disp);
  ImGui::End();
  ImGui::PopStyleVar(3);
}






















// ---------------------------------------------------------------------------
// Dispositivo DirectX 11 (boilerplate estándar del backend de ImGui)
// ---------------------------------------------------------------------------
static ID3D11Device* g_pd3dDevice = nullptr;
static ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;


// La mascara del icono de la marca se sube a D3D11 una sola vez (Texture(),
// al final de este archivo) y se pinta con el tinte de cada pantalla.

static IDXGISwapChain* g_pSwapChain = nullptr;
static UINT g_ResizeWidth = 0, g_ResizeHeight = 0;
static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

static void CreateRenderTarget() {
  ID3D11Texture2D* pBackBuffer = nullptr;
  g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
  if (pBackBuffer) {
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();
  }
}

static void CleanupRenderTarget() {
  if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

static HRESULT CreateDeviceD3D(HWND hWnd) {
  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 2;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferDesc.RefreshRate.Numerator = 60;
  sd.BufferDesc.RefreshRate.Denominator = 1;
  sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hWnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

  D3D_FEATURE_LEVEL featureLevel;
  const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
  HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                              0, featureLevelArray, 2,
                                              D3D11_SDK_VERSION, &sd, &g_pSwapChain,
                                              &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
  if (res == DXGI_ERROR_UNSUPPORTED) {
    res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                        0, featureLevelArray, 2,
                                        D3D11_SDK_VERSION, &sd, &g_pSwapChain,
                                        &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
  }
  if (res != S_OK) return res;
  CreateRenderTarget();
  return S_OK;
}

static void CleanupDeviceD3D() {
  CleanupRenderTarget();
  if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
  if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
  if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}
// ---------------------------------------------------------------------------
// FONDO ANIMADO: port a HLSL de "Clouds 2D" de HugoLnx (shaders-laboratory)
//   shader original: https://www.shadertoy.com/view/sttyW7
//   repo:            https://github.com/HugoLnx/shaders-laboratory
// Se conserva la matematica del autor (simplex 3D de stegu/webgl-noise,
// nturb2Simplex, drawDrySky/blurredSky) y solo se cambia la PINTURA final: el
// cielo se convierte en azul marino claro -> negro por altura + viñeta, que es
// lo que pide el lenguaje del cliente. El contenido va encima con velo, asi que
// el fondo nunca compite con el texto.
// ---------------------------------------------------------------------------
static const char* kBackdropHlsl = R"HLSL(
cbuffer BackdropCB : register(b0) {
  float2 gRes;    // resolucion del cliente en px fisicos
  float  gTime;   // segundos desde el arranque del inyector
  float  gFade;   // 1 = fondo visible | 0 = fundido a negro (cierre)
  float4 gTintLite;  // xyz = color CLARO del cielo (tema del cliente o marca)
  float4 gTintDeep;  // xyz = color OSCURO del cielo (la sombra del tema)
};

struct VSOut { float4 pos : SV_POSITION; };

// Triangulo a pantalla completa sin vertex buffer (3 vertices, sobra 1 pixel)
VSOut VSMain(uint id : SV_VertexID) {
  VSOut o;
  float2 p = float2((float)((id << 1) & 2), (float)(id & 2));
  o.pos = float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
  return o;
}

#define TWO_PI 6.283185
#define PI 3.14159
#define SKY_COLOR1 float3(0.0, 0.65, 1.0)
#define SKY_COLOR2 float3(0.0, 0.25, 0.85)
#define WHITE      float3(1.0, 1.0, 1.0)
#define CROWDED_LEVEL 0.5
#define OCTAVES 6
#define SIMPLEX_VARS_SCALE 1.0

float  norm(float x) { return x * 0.5 + 0.5; }
float  satf(float t) { return saturate(t); }
float  xstep(float b, float e, float v) { return step(b, v) - step(e, v); }

// --- stegu/webgl-noise (mod289/permute/taylorInvSqrt) ---
float3 mod289(float3 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
float4 mod289(float4 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
float3 permute(float3 x) { return mod289((34.0 * x + 10.0) * x); }
float4 permute(float4 x) { return mod289(((x * 34.0) + 10.0) * x); }
float4 taylorInvSqrt(float4 r) { return 1.79284291400159 - 0.85373472095314 * r; }

// --- Simplex 3D (Ashima, tal cual el original) ---
float simplex(float3 v) {
  const float2 C = float2(1.0 / 6.0, 1.0 / 3.0);
  const float4 D = float4(0.0, 0.5, 1.0, 2.0);

  float3 i  = floor(v + dot(v, C.yyy));
  float3 x0 = v - i + dot(i, C.xxx);

  float3 g = step(x0.yzx, x0.xyz);
  float3 l = 1.0 - g;
  float3 i1 = min(g.xyz, l.zxy);
  float3 i2 = max(g.xyz, l.zxy);

  float3 x1 = x0 - i1 + C.xxx;
  float3 x2 = x0 - i2 + C.yyy;
  float3 x3 = x0 - D.yyy;

  i = mod289(i);
  float4 p = permute(permute(permute(
             i.z + float4(0.0, i1.z, i2.z, 1.0))
           + i.y + float4(0.0, i1.y, i2.y, 1.0))
           + i.x + float4(0.0, i1.x, i2.x, 1.0));

  float n_ = 0.142857142857;   // 1/7
  float3 ns = n_ * D.wyz - D.xzx;

  float4 j = p - 49.0 * floor(p * ns.z * ns.z);
  float4 x_ = floor(j * ns.z);
  float4 y_ = floor(j - 7.0 * x_);
  float4 x = x_ * ns.x + ns.yyyy;
  float4 y = y_ * ns.x + ns.yyyy;
  float4 h = 1.0 - abs(x) - abs(y);

  float4 b0 = float4(x.xy, y.xy);
  float4 b1 = float4(x.zw, y.zw);

  float4 s0 = floor(b0) * 2.0 + 1.0;
  float4 s1 = floor(b1) * 2.0 + 1.0;
  float4 sh = -step(h, float4(0.0, 0.0, 0.0, 0.0));

  float4 a0 = b0.xzyw + s0.xzyw * sh.xxyy;
  float4 a1 = b1.xzyw + s1.xzyw * sh.zzww;

  float3 p0 = float3(a0.xy, h.x);
  float3 p1 = float3(a0.zw, h.y);
  float3 p2 = float3(a1.xy, h.z);
  float3 p3 = float3(a1.zw, h.w);

  float4 nrm = taylorInvSqrt(float4(dot(p0, p0), dot(p1, p1), dot(p2, p2), dot(p3, p3)));
  p0 *= nrm.x; p1 *= nrm.y; p2 *= nrm.z; p3 *= nrm.w;

  float4 m = max(0.6 - float4(dot(x0, x0), dot(x1, x1), dot(x2, x2), dot(x3, x3)), 0.0);
  m = m * m;
  return 42.0 * dot(m * m, float4(dot(p0, x0), dot(p1, x1), dot(p2, x2), dot(p3, x3)));
}
)HLSL";

static const char* kBackdropHlslTail = R"HLSL(
// --- nturb2Simplex: la variacion de ruido que usa el shader original ---
float nturb2Simplex(float2 st2, float seed) {
  seed *= 0.04;
  float3 st = float3(st2, seed);
  st *= SIMPLEX_VARS_SCALE * 3.0;
  float value = 0.0;
  float amplitude = 0.9;
  float3 shift = float3(200.0, 200.0, 200.0);
  for (int i = 0; i < OCTAVES; i++) {
    value += amplitude * abs(simplex(st));
    st = st * 2.0 + shift;
    amplitude *= 0.5;
  }
  return clamp(value, -1.0, 1.0);
}

// --- Un cuadro de "cielo seco" del original (nubes FBM sobre degradado) ---
float3 drawDrySky(float2 uv, float t) {
  float3 c = lerp(SKY_COLOR2, SKY_COLOR1, length(uv - float2(0.0, 1.0)) / 1.414);
  float tt = t / 60.0 * 3.0;
  float v = nturb2Simplex(float2(uv.x - tt, uv.y - tt / 4.0), tt);
  float cutMin = 1.0 - CROWDED_LEVEL;
  float cutMax = 1.001;
  v = v * xstep(cutMin, cutMax, v);
  c = lerp(c, WHITE, v);
  return c;
}

// El original promedia 4 muestras vecinas (nubes suaves): se conserva.
float3 blurredSky(float2 uv, float dist, float t) {
  float3 c1 = drawDrySky(uv + float2(0.0, 1.0) * dist, t);
  float3 c2 = drawDrySky(uv + float2(1.0, 0.0) * dist, t);
  float3 c3 = drawDrySky(uv + float2(0.0, -1.0) * dist, t);
  float3 c4 = drawDrySky(uv + float2(-1.0, 0.0) * dist, t);
  return (c1 + c2 + c3 + c4) / 4.0;
}

// --- Pintura de marca: el cielo se vuelve azul marino claro -> negro ---
float3 brandPaint(float3 sky, float2 q) {
  float lum = dot(sky, float3(0.299, 0.587, 0.114));
  // El cielo del original tiene luminancia ~0.42: el corte se pone por encima
  // para que 1 = nube y 0 = cielo (sin que el cielo se cuente como nube).
  float cloud = satf((lum - 0.50) / 0.30);
  // OJO con el eje: fragCoord viene en Y hacia ARRIBA (shadertoy), asi que q.y es
  // 0 en el borde INFERIOR. Antes estaba invertido (1 - q.y) y eso dejaba la zona
  // mas clara pegada al canto de abajo (una banda clara en el borde).
  float v = satf(q.y);                              // 0 = abajo · 1 = arriba
  float grad = pow(satf(v * 1.06), 1.35);           // azul arriba -> negro abajo
  grad = lerp(0.16, grad, satf(v * 7.0));           // suelo: el canto inferior no es negro puro
  float3 navyDeep = gTintDeep.xyz;  // oscuro del tema (marca si no hay cfg)
  float3 navyLite = gTintLite.xyz;  // claro del tema (mismo pico que el navy original)
  float3 col = lerp(navyDeep, navyLite, grad);
  // Las nubes son la parte VIVA: se suman para que el movimiento se vea de un
  // vistazo incluso en una ventana pequeña, pero sin quemarse (ver techo abajo).
  col += cloud * lerp(navyDeep, navyLite, 0.92) * grad * 0.90;
  float d = length(q - 0.5) * 1.45;
  col *= satf(1.0 - 0.30 * d * d);                  // viñeta (calma las esquinas)
  // Techo suave: ni las nubes ni el azul llegan a blanco. El contenido (estrella,
  // encabezado, placa y textos) tiene que mandar sobre el fondo.
  float peak = max(col.r, max(col.g, col.b));
  col /= (1.0 + 0.65 * peak);
  return col * 0.92;
}

float4 PSMain(float4 pos : SV_POSITION) : SV_Target {
  float2 fragCoord = float2(pos.x, gRes.y - pos.y);  // shadertoy: Y hacia arriba
  float mx = max(gRes.x, gRes.y);
  float2 ct = gRes / mx / 2.0;
  float2 uv = fragCoord / mx - ct;
  uv *= 1.9;                                         // ventana pequeña: mas nubes
  float2 q = fragCoord / gRes;                       // 0..1 (0,0) arriba-izquierda
  float3 col = blurredSky(uv, 0.0015, gTime);
  col = brandPaint(col, q);
  col *= satf(gFade);
  return float4(col, 1.0);
}
)HLSL";

// ---- Estado del pase de fondo (se crea una vez, tras el device D3D11) ------
// El bloque va a un constant buffer: D3D11 exige tamaño multiplo de 16 bytes.
// Dos float4 de tinte (xyz + pad) para que el packing de HLSL no mueva nada:
// res+time+fade (16) · lite (16..32) · deep (32..48).
struct BackdropCBData { float res[2]; float time; float fade; float lite[4]; float deep[4]; };

static ID3D11VertexShader*    g_bdVS = nullptr;
static ID3D11PixelShader*     g_bdPS = nullptr;
static ID3D11Buffer*          g_bdCB = nullptr;
static ID3D11RasterizerState* g_bdRS = nullptr;
static float                  g_bdTime = 0.0f;

static void BackdropRelease() {
  if (g_bdRS) { g_bdRS->Release(); g_bdRS = nullptr; }
  if (g_bdCB) { g_bdCB->Release(); g_bdCB = nullptr; }
  if (g_bdPS) { g_bdPS->Release(); g_bdPS = nullptr; }
  if (g_bdVS) { g_bdVS->Release(); g_bdVS = nullptr; }
  g_backdropOk = false;
}

// Diagnostico del fondo: deja una linea en %TEMP%\cloudclient_backdrop.log (nunca toca
// la carpeta del juego). Sirve para saber si el pase de shader esta vivo.
static void BackdropLog(const char* txt) {
  wchar_t tmp[MAX_PATH]{};
  if (!GetTempPathW(MAX_PATH, tmp)) return;
  const std::wstring log = std::wstring(tmp) + L"cloudclient_backdrop.log";
  HANDLE hf = CreateFileW(log.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return;
  DWORD wr = 0;
  WriteFile(hf, txt, (DWORD)strlen(txt), &wr, nullptr);
  CloseHandle(hf);
}

// Compila el shader en runtime. d3dcompiler_47.dll ya es dependencia del backend
// DX11 de ImGui (compila sus shaders con D3DCompile), asi que aqui se usa igual.
// Si algo falla se devuelve false y el inyector se queda con el degradado de
// ImGui: el fondo nunca puede romper el inyector.
static bool BackdropInit() {
  if (g_backdropOk) return true;
  const std::string src = std::string(kBackdropHlsl) + kBackdropHlslTail;
  ID3DBlob* vsb = nullptr;
  ID3DBlob* psb = nullptr;
  ID3DBlob* err = nullptr;
  const UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
  HRESULT hr = D3DCompile(src.c_str(), src.size(), "cloudclient_backdrop", nullptr, nullptr,
                          "VSMain", "vs_4_0", flags, 0, &vsb, &err);
  if (SUCCEEDED(hr))
    hr = D3DCompile(src.c_str(), src.size(), "cloudclient_backdrop", nullptr, nullptr,
                    "PSMain", "ps_4_0", flags, 0, &psb, &err);
  if (err && FAILED(hr)) {
    BackdropLog(static_cast<const char*>(err->GetBufferPointer()));   // error real
  }
  if (err) { err->Release(); err = nullptr; }
  if (FAILED(hr) || !vsb || !psb) {
    if (vsb) vsb->Release();
    if (psb) psb->Release();
    return false;
  }

  bool ok = SUCCEEDED(g_pd3dDevice->CreateVertexShader(vsb->GetBufferPointer(),
                                                       vsb->GetBufferSize(), nullptr, &g_bdVS)) &&
            SUCCEEDED(g_pd3dDevice->CreatePixelShader(psb->GetBufferPointer(),
                                                      psb->GetBufferSize(), nullptr, &g_bdPS));
  vsb->Release();
  psb->Release();

  D3D11_BUFFER_DESC bd{};
  bd.ByteWidth = sizeof(BackdropCBData);   // 32: multiplo de 16 (lo exige D3D11)
  bd.Usage = D3D11_USAGE_DYNAMIC;
  bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  if (ok) ok = SUCCEEDED(g_pd3dDevice->CreateBuffer(&bd, nullptr, &g_bdCB));

  D3D11_RASTERIZER_DESC rd{};
  rd.FillMode = D3D11_FILL_SOLID;
  rd.CullMode = D3D11_CULL_NONE;      // triangulo a pantalla completa
  rd.DepthClipEnable = TRUE;
  if (ok) ok = SUCCEEDED(g_pd3dDevice->CreateRasterizerState(&rd, &g_bdRS));

  if (!ok) {
    char msg[192];
    snprintf(msg, sizeof(msg),
             "recursos D3D del fondo: fallo VS=%s PS=%s CB=%s RS=%s",
             g_bdVS ? "ok" : "no", g_bdPS ? "ok" : "no",
             g_bdCB ? "ok" : "no", g_bdRS ? "ok" : "no");
    BackdropRelease();
    BackdropLog(msg);
    return false;
  }
  g_bdTime = 0.0f;
  g_backdropOk = true;
  BackdropLog("ok: fondo = Clouds 2D (sttyW7) tintado navy->negro");
  return true;
}

// Pinta el fondo animado ANTES de que ImGui dibuje su capa (el backend de ImGui
// guarda y restaura el estado del pipeline, asi que no hay conflicto).
static void BackdropDraw(float fade) {
  if (!g_backdropOk) return;
  // Reloj propio: el shader no depende del frame de ImGui y, si el hilo se
  // quedo parado (freeze del JVM durante el early hook), no da saltos.
  static ULONGLONG lastTick = 0;
  const ULONGLONG nowTick = GetTickCount64();
  float dt = (lastTick == 0) ? 0.0f : (float)((double)(nowTick - lastTick) / 1000.0);
  lastTick = nowTick;
  if (dt > 0.1f) dt = 0.1f;
  g_bdTime += dt;

  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  if (disp.x < 1.0f || disp.y < 1.0f) return;

  BackdropCBData cb{};
  cb.res[0] = disp.x;
  cb.res[1] = disp.y;
  cb.time = g_bdTime;
  cb.fade = (fade < 0.0f) ? 0.0f : (fade > 1.0f ? 1.0f : fade);
  cb.lite[0] = g_pal.tintLite[0]; cb.lite[1] = g_pal.tintLite[1];
  cb.lite[2] = g_pal.tintLite[2]; cb.lite[3] = 0.0f;
  cb.deep[0] = g_pal.tintDeep[0]; cb.deep[1] = g_pal.tintDeep[1];
  cb.deep[2] = g_pal.tintDeep[2]; cb.deep[3] = 0.0f;

  D3D11_MAPPED_SUBRESOURCE ms{};
  if (FAILED(g_pd3dDeviceContext->Map(g_bdCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
  memcpy(ms.pData, &cb, sizeof(cb));
  g_pd3dDeviceContext->Unmap(g_bdCB, 0);

  D3D11_VIEWPORT vp{};
  vp.Width = disp.x;
  vp.Height = disp.y;
  vp.MaxDepth = 1.0f;
  g_pd3dDeviceContext->RSSetViewports(1, &vp);
  g_pd3dDeviceContext->RSSetState(g_bdRS);
  g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xffffffff);
  g_pd3dDeviceContext->IASetInputLayout(nullptr);
  g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  g_pd3dDeviceContext->VSSetShader(g_bdVS, nullptr, 0);
  g_pd3dDeviceContext->VSSetConstantBuffers(0, 1, &g_bdCB);
  g_pd3dDeviceContext->PSSetShader(g_bdPS, nullptr, 0);
  g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_bdCB);
  g_pd3dDeviceContext->Draw(3, 0);
}

// ---------------------------------------------------------------------------
// WndProc
// ---------------------------------------------------------------------------
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  // CIERRE A NIVEL DE WINDOWS: ESC y el clic se anotan aqui, con el mensaje
  // crudo, para que el cierre NO dependa del muestreo de entrada de ImGui (que
  // puede perderse si el boton sube dentro del mismo frame). El usuario cerro
  // este requisito a la primera: "ESC o clic cierran SIEMPRE".
  if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_NCLBUTTONDOWN) {
    g_bootClicked = true;
  } else if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
    g_bootEsc = true;
  }
  if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
  switch (msg) {
  case WM_CREATE:
    g_hwnd = hwnd;
    // El DLL viaja DENTRO del exe: se extrae a %LOCALAPPDATA%\CloudClient.
    // Si el recurso no existe (build de desarrollo sin embeber), se conserva el
    // comportamiento clasico: buscarlo junto al ejecutable.
    if (!ExtractEmbeddedClient(&g_dllPath)) {
      g_dllPath = ExeDir() + L"CloudClient.dll";
      DiagLog("embedded: recurso ausente; fallback '%ls'", g_dllPath.c_str());
    } else {
      DiagLog("embedded: extraido a '%ls'", g_dllPath.c_str());
    }
    // Fuentes + assets junto al DLL (el cliente los busca en su directorio).
    {
      const std::wstring base =
          std::filesystem::path(g_dllPath).parent_path().wstring();
      const bool assetsOk = ExtractEmbeddedAssets(base);
      DiagLog("embedded: assets en '%ls' (%s)", base.c_str(), assetsOk ? "ok" : "parcial");
    }
    LoadOptions();
    Rescan();
    return 0;

  case WM_APP_JOB_DONE: {
    // Resultado de la entrega: la secuencia de arranque lee g_resOk / g_resMs y
    // decide el texto (y si cierra el inyector en verde).
    JobResult* r = (JobResult*)lp;
    g_busy = false;
    g_resOk = r->ok;
    g_resMs = (int)(GetTickCount64() - g_jobStartTick);
    if (g_resMs < 1) g_resMs = 1;
    g_statusMsg = r->ok
        ? L"Cloud Client injected. Press RSHIFT in game for the menu."
        : FmtW(L"Injection failed (code %lu). Try again or run as admin.", r->code);
    delete r;
    RefreshStatusTexts();
    Rescan();
    return 0;
  }
  case WM_APP_PAYLOAD_DONE: {
    // Fin del paso "Downloading DLL" de la secuencia de arranque: comprueba el
    // manifiesto publicado, sustituye el DLL si cambio o, en su defecto, usa la
    // copia local / la descarga clasica de [launcher] dllUrl.
    PayloadResult* r = (PayloadResult*)lp;
    g_payDone = true;
    g_payOk = r->ok;
    g_payErr = r->err;
    g_payNote = r->note;
    delete r;
    Rescan();
    return 0;
  }

  // La ventana no se arrastra ni se redimensiona: la secuencia ocupa todo.
  case WM_NCHITTEST:
    return HTCLIENT;

  case WM_SIZE:
    if (wp != SIZE_MINIMIZED) {
      g_ResizeWidth = (UINT)LOWORD(lp);
      g_ResizeHeight = (UINT)HIWORD(lp);
      ApplyWindowRound(hwnd);   // la ventana redimensionada conserva las esquinas
    }
    return 0;

  case WM_DPICHANGED:
    RefreshDpi();
    BuildFonts();
    ApplyWindowRound(hwnd);     // el radio se escala con el DPI
    ImGui_ImplDX11_InvalidateDeviceObjects();
    return 0;

  case WM_SYSCOMMAND:
    if ((wp & 0xfff0) == SC_KEYMENU) return 0;
    break;

  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}
// ---------------------------------------------------------------------------
// wWinMain
// ---------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
  SetProcessDPIAware();
  RefreshDpi();

  g_dllPath = ExeDir() + L"CloudClient.dll";
  LoadOptions();
  DiagLog("---- arranque ---- dll=%ls exists=%d earlyHook=%d", g_dllPath.c_str(),
          FileExists(g_dllPath) ? 1 : 0, g_opt.earlyHook ? 1 : 0);
  { // `CloudLoader.exe --cfg "C:\...\cloudclient.cfg"`: fuerza el cfg del que sale el
    // tema del inyector (tiene prioridad sobre el CloudLoader.ini).
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
      for (int i = 1; i < argc; ++i)
        if ((wcscmp(argv[i], L"--cfg") == 0 || wcscmp(argv[i], L"/cfg") == 0) && i + 1 < argc)
          g_opt.configPath = argv[++i];
      LocalFree(argv);
    }
  }
  RefreshStatusTexts();

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = CreateSolidBrush(RGB(12, 13, 15));
  wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));     // icono del exe (cloudloader.ico)
  wc.hIconSm = wc.hIcon;                               // (barra de tareas / alt-tab)
  wc.lpszClassName = L"CloudLoaderClass";
  RegisterClassExW(&wc);

  const int W = (int)S(480.0f), H = (int)S(300.0f);
  RECT wa{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  const int x = wa.left + ((wa.right - wa.left) - W) / 2;
  const int y = wa.top + ((wa.bottom - wa.top) - H) / 2;

  g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"CloudLoaderClass", L"Cloud Client • Injector",
                           WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU, x, y, W, H,
                           nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return 1;

  // Esquinas redondeadas de la ventana (Win11) + sin sombra dura del sistema
  DWM_BLURBEHIND bb{};
  bb.dwFlags = DWM_BB_ENABLE;
  bb.fEnable = FALSE;
  DwmEnableBlurBehindWindow(g_hwnd, &bb);
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
  UINT cornerPref = DWMWCP_ROUND;
  DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPref, sizeof(cornerPref));
  ApplyWindowRound(g_hwnd);   // redondeo garantizado (Win10 incluido)

  if (CreateDeviceD3D(g_hwnd) != S_OK) {
    CleanupDeviceD3D();
    return 1;
  }
  BackdropInit();             // fondo animado (si falla, queda el degradado ImGui)
  ShowWindow(g_hwnd, SW_SHOW);
  UpdateWindow(g_hwnd);
  // Re-aplicar con la ventana ya visible: algunas builds del DWM solo lo aceptan
  // despues del primer show, y el HRGN necesita el tamaño real del cliente.
  DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPref, sizeof(cornerPref));
  ApplyWindowRound(g_hwnd);

  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  ImGui::StyleColorsDark();
  BuildFonts();
  ImGui_ImplWin32_Init(g_hwnd);
  ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

  // Estilo base ImGui (los controles propios pintan a mano; esto es respaldo)
  ImGui::StyleColorsDark();

  // Tema del cliente (cloudclient.cfg) que viste toda la secuencia de arranque:
  // va DESPUES de crear el contexto porque la paleta vive con ImGui (arcoiris).
  LoadClientTheme();

  ULONGLONG lastRescan = GetTickCount64();
  bool done = false;
  while (!done) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
      if (msg.message == WM_QUIT) done = true;
    }
    if (done) break;

    // Rescaneo cada 2 s (dentro del loop, sin timer de Win32)
    if (GetTickCount64() - lastRescan >= 2000) {
      lastRescan = GetTickCount64();
      Rescan();
    }

    if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
      CleanupRenderTarget();
      g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
      g_ResizeWidth = g_ResizeHeight = 0;
      CreateRenderTarget();
    }

    BuildFrame();
    ImGui::Render();
    const float clear[4] = { 12.0f / 255.0f, 13.0f / 255.0f, 15.0f / 255.0f, 1.0f };
    g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
    g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear);
    BackdropDraw(Smooth01(g_bootVis));   // fondo animado (shader) debajo de la UI
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_pSwapChain->Present(1, 0); // vsync: fluido y barato en CPU/GPU
  }

  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  BackdropRelease();
  CleanupDeviceD3D();
  DestroyWindow(g_hwnd);
  if (g_opt.zeroTrace) CleanTraces();
  return 0;
}
















// ---------------------------------------------------------------------------
//  Subida a GPU de la mascara del icono, version D3D11 (launcher/inyector)
// ---------------------------------------------------------------------------
// El loader corre sobre el backend DX11 de ImGui, asi que aqui se crea la
// textura con D3D11. El cliente (OpenGL) define la suya en VisualSystem.cpp:
// cada binario sube la MISMA mascara por el camino de su backend.
namespace Render {
namespace CloudIcon {

ImTextureID Texture() {
  static ImTextureID s_tex = 0;
  if (s_tex != 0 || !g_pd3dDevice) return s_tex;
  const int side = kSide;
  const int n = side * side;
  unsigned char* alpha = new unsigned char[(size_t)n];
  DecodeAlpha(alpha, n);
  unsigned char* rgba = new unsigned char[(size_t)n * 4];
  for (int i = 0; i < n; i++) {
    rgba[i * 4 + 0] = 255;   // blanca: el color lo pone el tinte
    rgba[i * 4 + 1] = 255;
    rgba[i * 4 + 2] = 255;
    rgba[i * 4 + 3] = alpha[i];
  }
  D3D11_TEXTURE2D_DESC td{};
  td.Width = (UINT)side;
  td.Height = (UINT)side;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_IMMUTABLE;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA sd{};
  sd.pSysMem = rgba;
  sd.SysMemPitch = (UINT)side * 4;
  ID3D11Texture2D* tex = nullptr;
  if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&td, &sd, &tex)) && tex) {
    ID3D11ShaderResourceView* srv = nullptr;
    if (SUCCEEDED(g_pd3dDevice->CreateShaderResourceView(tex, nullptr, &srv))) {
      s_tex = (ImTextureID)(intptr_t)srv;
    }
    tex->Release();
  }
  delete[] rgba;
  delete[] alpha;
  return s_tex;
}

}  // namespace CloudIcon
}  // namespace Render
