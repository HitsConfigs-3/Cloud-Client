#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <iostream>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Consola
// - La salida se hace SIEMPRE por std::cout en UTF-8. Mezclar std::cout y
//   std::wcout desordenaba las lineas (son dos buferes distintos) y un titulo
//   de ventana o una ruta con caracteres no ASCII dejaba std::wcout en failbit:
//   a partir de ahi no imprimia absolutamente nada mas.
// - Los codigos ANSI solo se emiten si la consola soporta VT (Windows 10+). En
//   una consola antigua se veian como basura ("[35m[1m") en pantalla.
// ---------------------------------------------------------------------------
static const char* C_RESET   = "";
static const char* C_BOLD    = "";
static const char* C_RED     = "";
static const char* C_GREEN   = "";
static const char* C_YELLOW  = "";
static const char* C_BLUE    = "";
static const char* C_MAGENTA = "";
static const char* C_CYAN    = "";
static const char* C_WHITE   = "";

static void SetupConsole() {
  // UTF-8 para que rutas y titulos de cualquier idioma salgan correctos.
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);

  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hOut == INVALID_HANDLE_VALUE || hOut == nullptr) return;

  DWORD mode = 0;
  if (!GetConsoleMode(hOut, &mode)) return;   // salida redirigida a archivo/pipe
  if (!SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return;

  C_RESET   = "\033[0m";
  C_BOLD    = "\033[1m";
  C_RED     = "\033[31m";
  C_GREEN   = "\033[32m";
  C_YELLOW  = "\033[33m";
  C_BLUE    = "\033[34m";
  C_MAGENTA = "\033[35m";
  C_CYAN    = "\033[36m";
  C_WHITE   = "\033[37m";
}

// std::wstring -> UTF-8 (necesario para imprimir por std::cout).
static std::string ToUtf8(const std::wstring& text) {
  if (text.empty()) return std::string();
  const int need = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(),
                                       nullptr, 0, nullptr, nullptr);
  if (need <= 0) return std::string();
  std::string out((size_t)need, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &out[0], need, nullptr, nullptr);
  return out;
}

// Texto legible de un error de Windows: antes solo se mostraba el numero.
static std::string ErrorText(DWORD code) {
  std::string text;
  if (code != 0) {
    LPWSTR buf = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                       FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                   (LPWSTR)&buf, 0, nullptr);
    if (n && buf) {
      std::wstring w(buf, n);
      while (!w.empty() && (w.back() == L'\r' || w.back() == L'\n' || w.back() == L' ' ||
                            w.back() == L'.'))
        w.pop_back();
      text = ToUtf8(w);
    }
    if (buf) LocalFree(buf);
  }
  if (text.empty()) text = "error desconocido";
  return text + " (codigo " + std::to_string(code) + ")";
}

static void FlushOut() { std::cout.flush(); }

// Lectura de linea tolerante a EOF: si stdin esta cerrado o redirigido no se
// queda bloqueado ni deja std::cin en estado de error.
static bool ReadLine(std::string& line) {
  line.clear();
  return std::getline(std::cin, line) ? true : false;
}

// Solo acepta numeros completos dentro de rango: std::stoi tomaba "2abc" como 2
// y una entrada invalida se convertia en una seleccion silenciosa.
static int ParseIndex(const std::string& line, int count) {
  size_t i = 0;
  while (i < line.size() && std::isspace((unsigned char)line[i])) i++;
  int value = 0;
  size_t digits = 0;
  while (i < line.size() && std::isdigit((unsigned char)line[i])) {
    value = value * 10 + (line[i] - '0');
    digits++;
    if (value > 1000000) return -1;
    i++;
  }
  while (i < line.size() && std::isspace((unsigned char)line[i])) i++;
  if (digits == 0 || i != line.size()) return -1;
  if (value < 1 || value > count) return -1;
  return value;
}

// Pregunta S/N. Con stdin cerrado (scripts, tuberias) devuelve el valor por
// defecto en vez de quedarse esperando para siempre.
static bool AskYesNo(const std::string& question, bool defaultYes) {
  std::cout << C_YELLOW << question << C_RESET << C_WHITE
            << (defaultYes ? " [S/n]: " : " [s/N]: ") << C_RESET;
  FlushOut();

  std::string line;
  if (!ReadLine(line)) {
    std::cout << "\n";
    return defaultYes;
  }
  const size_t first = line.find_first_not_of(" \t");
  if (first == std::string::npos) return defaultYes;
  const char c = (char)std::tolower((unsigned char)line[first]);
  if (c == 's' || c == 'y') return true;
  if (c == 'n') return false;
  return defaultYes;
}

// ---------------------------------------------------------------------------
// Procesos de Minecraft
// ---------------------------------------------------------------------------
struct ProcessInfo {
  DWORD pid = 0;
  std::wstring name;
  std::wstring path;
  std::wstring windowTitle;
  bool isLunar = false;
};

struct WindowSearch {
  DWORD pid = 0;
  std::wstring title;
};

static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
  WindowSearch* ws = (WindowSearch*)lParam;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == ws->pid && IsWindowVisible(hwnd)) {
    wchar_t title[512] = {};
    if (GetWindowTextW(hwnd, title, 512) > 0) {
      ws->title = title;
      return FALSE;  // Ventana principal encontrada
    }
  }
  return TRUE;
}

static std::wstring GetProcessWindowTitle(DWORD pid) {
  WindowSearch ws;
  ws.pid = pid;
  EnumWindows(EnumWindowsProc, (LPARAM)&ws);
  return ws.title;
}

static std::wstring GetProcessPath(DWORD pid) {
  HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!proc) return std::wstring();
  wchar_t buf[MAX_PATH * 2] = {};
  DWORD size = (DWORD)(sizeof(buf) / sizeof(wchar_t));
  std::wstring path;
  if (QueryFullProcessImageNameW(proc, 0, buf, &size)) path = buf;
  CloseHandle(proc);
  return path;
}

static std::wstring ToLower(std::wstring s) {
  for (wchar_t& c : s) c = (wchar_t)towlower(c);
  return s;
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
        ProcessInfo pi;
        pi.pid = pe.th32ProcessID;
        pi.name = pe.szExeFile;
        pi.path = GetProcessPath(pe.th32ProcessID);
        pi.windowTitle = GetProcessWindowTitle(pe.th32ProcessID);
        // Marca Lunar: el juego de Lunar también es javaw.exe, pero vive
        // bajo .lunarclient o lleva "lunar" en ruta/título.
        const std::wstring lp = ToLower(pi.path), lt = ToLower(pi.windowTitle);
        pi.isLunar = lp.find(L"lunar") != std::wstring::npos ||
                     lt.find(L"lunar") != std::wstring::npos;
        list.push_back(pi);
      }
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  return list;
}

// Cuanto mas "parecido a Minecraft" es un proceso, mayor el puntaje. Los IDEs
// y daemons de Gradle (que tambien corren sobre java.exe) reciben puntaje
// negativo para que no se conviertan en la seleccion por defecto.
static int ScoreProcess(const ProcessInfo& p) {
  const std::wstring lowerName = ToLower(p.name);
  const std::wstring lowerPath = ToLower(p.path);
  const std::wstring lowerTitle = ToLower(p.windowTitle);

  if (lowerPath.find(L"redhat") != std::wstring::npos ||
      lowerPath.find(L"extensions") != std::wstring::npos ||
      lowerPath.find(L".antigravity") != std::wstring::npos ||
      lowerPath.find(L".vscode") != std::wstring::npos ||
      lowerPath.find(L"gradle") != std::wstring::npos) {
    return -100;
  }

  int score = 0;
  if (lowerName == L"javaw.exe") score += 30;

  if (lowerPath.find(L"runtime") != std::wstring::npos ||
      lowerPath.find(L"jre-legacy") != std::wstring::npos ||
      lowerPath.find(L".minecraft") != std::wstring::npos ||
      lowerPath.find(L"minecraft") != std::wstring::npos ||
      lowerPath.find(L"lunar") != std::wstring::npos ||
      lowerPath.find(L"badlion") != std::wstring::npos ||
      lowerPath.find(L"feather") != std::wstring::npos ||
      lowerPath.find(L"curseforge") != std::wstring::npos ||
      lowerPath.find(L"prism") != std::wstring::npos) {
    score += 80;
  }

  if (!p.windowTitle.empty()) {
    score += 40;
    if (lowerTitle.find(L"minecraft") != std::wstring::npos ||
        lowerTitle.find(L"lunar") != std::wstring::npos ||
        lowerTitle.find(L"badlion") != std::wstring::npos ||
        lowerTitle.find(L"feather") != std::wstring::npos ||
        lowerTitle.find(L"labymod") != std::wstring::npos) {
      score += 100;
    }
  }

  return score;
}

// Busca si una DLL ya esta cargada en el proceso remoto y devuelve su HMODULE.
static HMODULE FindRemoteModule(DWORD pid, const std::wstring& moduleName) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
  if (snap == INVALID_HANDLE_VALUE) return nullptr;

  HMODULE hMod = nullptr;
  MODULEENTRY32W me{};
  me.dwSize = sizeof(me);
  if (Module32FirstW(snap, &me)) {
    do {
      if (_wcsicmp(me.szModule, moduleName.c_str()) == 0) {
        hMod = me.hModule;
        break;
      }
    } while (Module32NextW(snap, &me));
  }
  CloseHandle(snap);
  return hMod;
}

// Expulsa la DLL del proceso: LocalFree del HMODULE remoto via FreeLibrary.
static bool EjectDll(DWORD pid, const std::wstring& dllName) {
  std::cout << C_YELLOW << "[*] Buscando modulo '" << ToUtf8(dllName)
            << "' en el PID " << pid << "..." << C_RESET << "\n";

  HMODULE remoteMod = FindRemoteModule(pid, dllName);
  if (!remoteMod) {
    std::cout << C_RED << "[-] No se encontro el modulo en el proceso objetivo." << C_RESET << "\n";
    return false;
  }
  std::cout << C_CYAN << "[*] Modulo encontrado en direccion remota: 0x" << std::hex
            << (uintptr_t)remoteMod << std::dec << C_RESET << "\n";

  // Derechos minimos para crear un hilo remoto; PROCESS_ALL_ACCESS pide mas de
  // lo necesario y falla en escenarios con privilegios distintos.
  HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                PROCESS_VM_OPERATION,
                            FALSE, pid);
  if (!proc) {
    std::cout << C_RED << "[-] No se pudo abrir el proceso: "
              << ErrorText(GetLastError()) << C_RESET << "\n";
    return false;
  }

  HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
  auto freeLib = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "FreeLibrary");
  if (!freeLib) {
    std::cout << C_RED << "[-] No se encontro FreeLibrary en kernel32.dll." << C_RESET << "\n";
    CloseHandle(proc);
    return false;
  }

  HANDLE th = CreateRemoteThread(proc, nullptr, 0, freeLib, (LPVOID)remoteMod, 0, nullptr);
  if (!th) {
    std::cout << C_RED << "[-] Fallo al crear hilo remoto para FreeLibrary: "
              << ErrorText(GetLastError()) << C_RESET << "\n";
    CloseHandle(proc);
    return false;
  }

  const DWORD wait = WaitForSingleObject(th, 10000);
  DWORD exitCode = 0;
  const bool gotCode = GetExitCodeThread(th, &exitCode) != 0;
  CloseHandle(th);
  CloseHandle(proc);

  if (wait == WAIT_TIMEOUT) {
    std::cout << C_YELLOW << "[!] FreeLibrary no regreso tras 10 s. El hilo remoto sigue\n"
              << "    en ejecucion; verifica de nuevo en unos segundos." << C_RESET << "\n";
    return false;
  }
  if (!gotCode) {
    std::cout << C_RED << "[-] No se pudo leer el resultado del hilo remoto: "
              << ErrorText(GetLastError()) << C_RESET << "\n";
    return false;
  }
  if (exitCode != 0) {
    std::cout << C_GREEN << C_BOLD << "[+] DLL expulsada (eject) con exito!" << C_RESET << "\n";
    return true;
  }
  std::cout << C_RED << "[-] FreeLibrary devolvio 0 (fallo al descargar el modulo)." << C_RESET << "\n";
  return false;
}

// Inyecta dllPath en el proceso pid via LoadLibraryW remoto.
static bool InjectDll(DWORD pid, const std::wstring& dllPath) {
  // Derechos minimos necesarios. Se intenta PROCESS_ALL_ACCESS como respaldo
  // por si alguna configuracion del sistema rechaza la mascara reducida.
  const DWORD rights = PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                       PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ;
  HANDLE proc = OpenProcess(rights, FALSE, pid);
  if (!proc) proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
  if (!proc) {
    std::cout << C_RED << "[-] Error al abrir el proceso: " << ErrorText(GetLastError())
              << C_RESET << "\n    (Prueba a ejecutar el inyector como administrador.)\n";
    return false;
  }

  const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
  LPVOID remoteMem = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!remoteMem) {
    std::cout << C_RED << "[-] Error en VirtualAllocEx: " << ErrorText(GetLastError())
              << C_RESET << "\n";
    CloseHandle(proc);
    return false;
  }

  if (!WriteProcessMemory(proc, remoteMem, dllPath.c_str(), bytes, nullptr)) {
    std::cout << C_RED << "[-] Error en WriteProcessMemory: " << ErrorText(GetLastError())
              << C_RESET << "\n";
    VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
    CloseHandle(proc);
    return false;
  }

  HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
  auto loadW = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "LoadLibraryW");
  if (!loadW) {
    std::cout << C_RED << "[-] No se encontro LoadLibraryW en kernel32.dll." << C_RESET << "\n";
    VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
    CloseHandle(proc);
    return false;
  }

  HANDLE th = CreateRemoteThread(proc, nullptr, 0, loadW, remoteMem, 0, nullptr);
  if (!th) {
    std::cout << C_RED << "[-] Error al crear el hilo con CreateRemoteThread: "
              << ErrorText(GetLastError()) << C_RESET << "\n";
    VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
    CloseHandle(proc);
    return false;
  }

  std::cout << C_YELLOW << "[*] Esperando inicializacion del cliente..." << C_RESET << "\n";
  const DWORD wait = WaitForSingleObject(th, 15000);
  DWORD exitCode = 0;
  const bool gotCode = GetExitCodeThread(th, &exitCode) != 0;
  CloseHandle(th);

  if (wait == WAIT_TIMEOUT) {
    // Si LoadLibraryW sigue en ejecucion NO se libera la memoria remota: puede
    // estar leyendo la ruta y liberarla corromperia el proceso objetivo.
    std::cout << C_YELLOW
              << "[!] LoadLibraryW no regreso tras 15 s. La DLL esta tardando mas de\n"
              << "    lo normal (antivirus, dependencias) o se quedo bloqueada. La\n"
              << "    memoria remota no se libera para no romper el proceso.\n"
              << C_RESET;
    CloseHandle(proc);
    return false;
  }

  VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
  CloseHandle(proc);

  if (!gotCode) {
    std::cout << C_RED << "[-] No se pudo leer el resultado del hilo remoto: "
              << ErrorText(GetLastError()) << C_RESET << "\n";
    return false;
  }
  // El codigo de salida del hilo solo trae 32 bits del HMODULE; basta para
  // saber si hubo exito (no cero) pero la direccion completa se verifica
  // buscando el modulo con el snapshot de la toolhelp.
  if (exitCode == 0) {
    std::cout << C_RED << C_BOLD
              << "\n[-] Error: LoadLibraryW retorno 0 (fallo al cargar la DLL en el proceso)."
              << C_RESET << "\n"
              << "    Verifica que la DLL sea x64 y que cuente con las dependencias\n"
              << "    necesarias de Visual C++.\n";
    return false;
  }
  return true;
}

static void PrintBanner() {
  std::cout << C_MAGENTA << C_BOLD
            << "  _____       _                             _          \n"
            << " | ____|_ __ | |_ ___ _ __ _ __  _ __ _   _| | ___ ___ \n"
            << " |  _| | '_ \\| __/ _ \\ '__| '_ \\| '__| | | | |/ _ \\ __|\n"
            << " | |___| | | | ||  __/ |  | |_) | |  | |_| | |  __/ __|\n"
            << " |_____|_| |_|\\__\\___|_|  | .__/|_|   \\__, |_|\\___|___|\n"
            << "                          |_|         |___/            \n"
            << C_CYAN << "  Cloud Client  |  CloudLoader  |  v1.0 (x64)\n"
            << C_RESET << "--------------------------------------------------------\n\n";
}

static std::wstring ResolveDefaultDllPath() {
  wchar_t self[MAX_PATH]{};
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::wstring dir(self);
  const size_t lastSlash = dir.find_last_of(L"\\/");
  if (lastSlash != std::wstring::npos) dir.resize(lastSlash + 1);
  return dir + L"CloudClient.dll";
}

int wmain(int argc, wchar_t** argv) {
  SetupConsole();
  PrintBanner();

  bool doEject = false;
  std::wstring customDll;

  for (int i = 1; i < argc; i++) {
    const std::wstring arg = argv[i];
    if (arg == L"--help" || arg == L"-h" || arg == L"/?") {
      std::cout << "Uso: CloudInjector.exe [opciones] [ruta_a_CloudClient.dll]\n\n"
                << "Opciones:\n"
                << "  --help, -h          Muestra este mensaje de ayuda y sintaxis\n"
                << "  --eject, -e         Expulsa / descarga la DLL inyectada de Minecraft\n"
                << "  [ruta_dll]          Ruta a una DLL personalizada (opcional)\n\n"
                << "Si no se pasa ninguna opcion, inyectara automaticamente CloudClient.dll.\n\n";
      return 0;
    } else if (arg == L"--eject" || arg == L"-e" || arg == L"/e") {
      doEject = true;
    } else if (customDll.empty()) {
      customDll = arg;
    }
  }

  // Resolver ruta de la DLL objetivo.
  std::wstring dllPath = customDll.empty() ? ResolveDefaultDllPath() : customDll;
  std::wstring dllName = L"CloudClient.dll";
  {
    const size_t pSlash = dllPath.find_last_of(L"\\/");
    if (pSlash != std::wstring::npos) dllName = dllPath.substr(pSlash + 1);
  }

  std::cout << C_WHITE << "[*] DLL objetivo : " << C_CYAN << ToUtf8(dllPath) << C_RESET << "\n\n";

  // Buscar procesos de Minecraft.
  auto procs = FindMinecraftProcesses();
  if (procs.empty()) {
    std::cout << C_RED << C_BOLD
              << "\n[!] No se encontro ninguna instancia de Minecraft (javaw.exe/java.exe)."
              << C_RESET << "\n"
              << C_YELLOW
              << "    Asegurate de que Minecraft este abierto y vuelve a ejecutar este inyector.\n"
              << C_RESET;
    return 1;
  }

  // Priorizar el proceso que mas se parezca a Minecraft.
  std::stable_sort(procs.begin(), procs.end(),
                   [](const ProcessInfo& a, const ProcessInfo& b) {
                     return ScoreProcess(a) > ScoreProcess(b);
                   });

  // Si hay un Lunar a la vista, avisarlo una sola vez: Lunar vigila la
  // inyección de DLLs (anticheat). Inyectar puede marcar/banear la cuenta;
  // úsalo bajo tu responsabilidad y mejor en cuentas alternas.
  bool anyLunar = false;
  for (const auto& p : procs) {
    if (p.isLunar) {
      anyLunar = true;
      break;
    }
  }
  if (anyLunar) {
    std::cout << C_YELLOW
              << "[!] Detectado Lunar Client. Lunar tiene anticheat y puede detectar\n"
              << "    DLLs inyectadas: existe riesgo de expulsion o baneo. Si continuas,\n"
              << "    los modulos sin mapping se desactivaran solos (revisa cloudclient_mappings.log)."
              << C_RESET << "\n";
  }

  // Seleccion del proceso objetivo.
  DWORD targetPid = procs[0].pid;
  if (procs.size() > 1) {
    std::cout << C_YELLOW
              << "[!] Se detectaron multiples procesos de Java. Selecciona el de tu juego:\n"
              << C_RESET;
    for (size_t i = 0; i < procs.size(); i++) {
      std::cout << "  " << C_CYAN << "[" << (i + 1) << "]" << C_RESET << " PID "
                << procs[i].pid << " - " << ToUtf8(procs[i].name);
      if (procs[i].isLunar) std::cout << C_MAGENTA << " [Lunar]" << C_RESET;
      if (!procs[i].windowTitle.empty()) {
        std::cout << " -> \"" << ToUtf8(procs[i].windowTitle) << "\"";
      }
      std::cout << "\n";
      if (!procs[i].path.empty()) {
        std::string path = ToUtf8(procs[i].path);
        if (path.size() > 78) path = "..." + path.substr(path.size() - 75);
        std::cout << "      " << C_WHITE << path << C_RESET << "\n";
      }
    }

    std::cout << C_YELLOW << C_BOLD << "  [1]"
              << C_RESET << C_WHITE << " es el recomendado. " << C_RESET;

    // Reintenta ante entradas invalidas; con stdin cerrado usa el recomendado.
    for (;;) {
      std::cout << C_WHITE << "Seleccion (1-" << procs.size()
                << ", ENTER = recomendado): " << C_RESET;
      FlushOut();

      std::string line;
      const bool haveLine = ReadLine(line);
      if (!haveLine) {
        std::cout << "\n";
        break;  // EOF: usar recomendado
      }
      if (line.find_first_not_of(" \t\r") == std::string::npos) break;  // ENTER: recomendado

      const int sel = ParseIndex(line, (int)procs.size());
      if (sel > 0) {
        targetPid = procs[sel - 1].pid;
        break;
      }
      std::cout << C_RED << "  [!] Opcion invalida. Introduce un numero entre 1 y "
                << procs.size() << "." << C_RESET << "\n";
    }
  } else {
    std::cout << C_GREEN << "[+] Instancia de Minecraft encontrada: " << ToUtf8(procs[0].name)
              << " (PID: " << procs[0].pid << ")";
    if (procs[0].isLunar) std::cout << " [Lunar 1.8.9]";
    if (!procs[0].windowTitle.empty()) {
      std::cout << " -> \"" << ToUtf8(procs[0].windowTitle) << "\"";
    }
    std::cout << C_RESET << "\n";
  }

  std::cout << C_GREEN << "[+] Proceso objetivo seleccionado: PID " << targetPid
            << C_RESET << "\n";

  // Modo Eject: no requiere que el archivo DLL exista en disco.
  if (doEject) {
    return EjectDll(targetPid, dllName) ? 0 : 2;
  }

  // Verificar que la DLL exista en disco antes de tocar el proceso.
  if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    std::cout << C_RED << "\n[!] Error: No se encuentra el archivo DLL en el disco."
              << C_RESET << "\n"
              << "    Ruta buscada: " << ToUtf8(dllPath) << "\n";
    return 4;
  }

  // Verificar si la DLL ya esta inyectada.
  if (FindRemoteModule(targetPid, dllName)) {
    std::cout << C_YELLOW << "\n[!] Advertencia: " << ToUtf8(dllName)
              << " ya se encuentra inyectada en este proceso." << C_RESET << "\n";
    if (AskYesNo("Deseas expulsarla / descargarla (eject)?", false)) {
      return EjectDll(targetPid, dllName) ? 0 : 3;
    }
    return 0;
  }

  // Inyectar.
  if (!InjectDll(targetPid, dllPath)) return 5;

  // Confirmar que el modulo quedo realmente cargado.
  HMODULE remote = FindRemoteModule(targetPid, dllName);
  if (remote) {
    std::cout << C_GREEN << C_BOLD << "\n[+] Cloud Client inyectado correctamente!"
              << C_RESET << "\n"
              << C_CYAN << "    Modulo cargado en: 0x" << std::hex << (uintptr_t)remote
              << std::dec << C_RESET << "\n";
  } else {
    std::cout << C_YELLOW << "\n[+] LoadLibraryW tuvo exito, pero el modulo no aparece\n"
              << "    aun en la lista de modulos (puede seguir inicializandose)."
              << C_RESET << "\n";
  }
  std::cout << C_WHITE << "    Presiona " << C_YELLOW << C_BOLD << "RSHIFT"
            << C_WHITE << " en Minecraft para abrir el menu de opciones.\n\n"
            << C_RESET;
  return 0;
}
