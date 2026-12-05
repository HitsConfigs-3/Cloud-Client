#include "Client.h"
#include "Util/I18n.h"
#include "JNI_Bridge.h"
#include "Modules/Modules.h"
#include "Modules/Registry.h"
#include "Modules/SlinkyPlayer.h"
#include "Modules/SlinkyVisual.h"
#include "Modules/SlinkyWorld.h"
#include "Render/Hooks.h"
#include "Media/Rewind.h"
#include "Render/HUD.h"
#include "Util/ProfileStore.h"
#include "Util/Spotify.h"
#include <windows.h>
#include <string>
#include <cstdio>

Client& Client::Get() {
  static Client c;
  return c;
}

// ---------------------------------------------------------------------------
// Diagnostico de arranque del DLL (%TEMP%\cloudclient_load.log).
// Una inyeccion que "queda mapeada pero no hace nada" no dice DONDE se cuelga:
// estas lineas por etapa lo dejan claro (config, hooks, bucle). Coste: unas
// pocas decenas de bytes por inyeccion; se trunca al empezar cada arranque.
// ---------------------------------------------------------------------------
static void StartupLog(const char* stage, bool truncate = false) {
  char tmp[MAX_PATH] = {};
  if (!GetTempPathA(MAX_PATH, tmp)) return;
  const std::string path = std::string(tmp) + "cloudclient_load.log";
  HANDLE hf = CreateFileA(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                          truncate ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return;
  char exe[MAX_PATH] = {};
  GetModuleFileNameA(nullptr, exe, MAX_PATH);
  char buf[600];
  const int n = snprintf(buf, sizeof(buf), "pid=%lu %-16s exe=%s tick=%llu\r\n",
                         (unsigned long)GetCurrentProcessId(), stage, exe,
                         (unsigned long long)GetTickCount64());
  DWORD w = 0;
  WriteFile(hf, buf, (DWORD)n, &w, nullptr);
  CloseHandle(hf);
}

// ---------------------------------------------------------------------------
// Puerta de enganche JNI: espera a que exista la ventana del juego.
// ---------------------------------------------------------------------------
// Loaders como Essential relanzan el juego DENTRO del mismo proceso invocando
// Launch.main otra vez. Si el cliente resuelve clases de Minecraft por JNI antes
// de ese relanzamiento, quedan marcadas como cargadas y los mixins fallan
// ("target net.minecraft.server.MinecraftServer was loaded too early"), matando
// el arranque. La ventana del juego solo existe DESPUES del relanzamiento, asi
// que se usa como señal: la inyeccion temprana (el launcher, antes de la ventana)
// queda segura y la inyeccion clasica (juego ya abierto) engancha al instante.
static BOOL CALLBACK HasOwnVisibleWindow(HWND hwnd, LPARAM lp) {
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != GetCurrentProcessId()) return TRUE;
  if (!IsWindowVisible(hwnd)) return TRUE;
  *reinterpret_cast<bool*>(lp) = true;
  return FALSE;  // ya hay una: no seguir enumerando
}

static bool GameWindowReady() {
  bool found = false;
  EnumWindows(HasOwnVisibleWindow, reinterpret_cast<LPARAM>(&found));
  return found;
}

static bool IsKeyActive(int vk) {
  if (vk == 0) return false;
  if (vk == VK_RSHIFT) {
    return (GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0 ||
           ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 && (GetKeyState(VK_RSHIFT) & 0x8000) != 0);
  }
  if (vk == VK_LSHIFT) {
    return (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0 ||
           ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 && (GetKeyState(VK_LSHIFT) & 0x8000) != 0);
  }
  return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

static void CheckKeyToggle(int key, bool& targetState, bool& lastState, const char* modName,
                           bool suppress) {
  if (key == 0) return;
  bool isDown = IsKeyActive(key);
  // `suppress` = el usuario esta ESCRIBIENDO (chat de Minecraft abierto o un
  // buscador del menu con el teclado). La tecla pertenece al texto: se sigue
  // actualizando el estado para no disparar un toggle al salir del campo, pero
  // el modulo no se alterna.
  if (!suppress && isDown && !lastState) {
    targetState = !targetState;
    Render::HUD::Notify(modName, targetState ? "Habilitado" : "Deshabilitado", 2.0f,
                       targetState ? Render::HUD::ToastKind::Enabled : Render::HUD::ToastKind::Disabled);
  }
  lastState = isDown;
}

DWORD WINAPI Client::UnloadRoutine(LPVOID p) {
  Client* self = (Client*)p;
  HMODULE mod = self->module;
  self->Stop();
  Sleep(150);
  FreeLibraryAndExitThread(mod, 0);
  return 0;
}

void Client::SelfDestruct() {
  if (!running) return;
  CreateThread(nullptr, 0, UnloadRoutine, this, 0, nullptr);
}

// ---------------------------------------------------------------------------
// Hilo de inicializacion: TODO el trabajo pesado vive AQUI, nunca en DllMain.
// ---------------------------------------------------------------------------
// Por que: DllMain corre con el LOADER LOCK tomado. `Render::InstallHooks()`
// acaba en MinHook (MH_EnableHook -> Freeze -> CreateToolhelp32Snapshot), y las
// APIs Toolhelp esperan un lock de proceso que ya tenemos -> DEADLOCK: el hilo
// remoto de `LoadLibraryW` no vuelve nunca (exitCode 259 = STILL_ACTIVE) y el
// juego se queda congelado con el modulo mapeado. Igual con `Config::Load`
// (I/O) y `CreateThread` dentro de DllMain. Sacandolo a este hilo, DllMain
// retorna al instante y el loader lock se libera antes de instalar los hooks.
DWORD WINAPI Client::InitThread(LPVOID p) {
  Client* self = (Client*)p;
  StartupLog("init-thread", /*truncate=*/true);

  Config::Load(self->settings);
  // Forzar estado inicial: menu cerrado, sin autodestruccion.
  self->settings.menuOpen = false;
  self->settings.selfDestruct = false;
  // La tecla de apertura (menuKey: RSHIFT o INSERT) se RESPETA tal como quedó
  // guardada: Config::Load ya la trae del archivo y la sanea a RSHIFT solo si
  // es inválida. Forzarla aquí borraba la elección del usuario en cada
  // inyección.
  StartupLog("config-loaded");

  Render::InstallHooks();
  StartupLog("hooks-installed");

  return TickLoop(p);
}

DWORD WINAPI Client::TickLoop(LPVOID p) {
  Client* self = (Client*)p;

  // Unica notificacion permitida al inyectar: avisa que el cliente esta listo.
  // No notificar nada de JNI para no spamear al usuario.
  Render::HUD::Notify("Cloud Client", T("Cliente inyectado correctamente. Pulsa RSHIFT para abrir el menu."), 5.0f, Render::HUD::ToastKind::Success);

  // Prueba de que el DLL CORRIO y en QUE proceso. El loader puede decir
  // "Cloud Client injected" sin ser el juego; este log lo confirma o lo desmiente
  // (y el de JNI, %TEMP%\cloudclient_attach.log, dice si engancho el JVM).
  StartupLog("tick-begin");

  // No resolver mapeos JNI hasta que el juego tenga ventana: evita cargar clases
  // de Minecraft antes del relanzamiento en proceso de Essential (ver
  // GameWindowReady). Tope de 2 min por si la pista nunca aparece: se intenta
  // igual y el reintento periodico de mas abajo se encarga del resto.
  const ULONGLONG windowWaitStart = GetTickCount64();
  while (self->running && !GameWindowReady() &&
         GetTickCount64() - windowWaitStart < 120000) {
    Sleep(100);
  }

  // Intento inicial silencioso de enganche JNI (sin toast)
  JNI::Attach();

  // Estados previos de teclas para evitar toggles continuos
  bool keyStates[128] = {};
  ULONGLONG lastJniAttempt = GetTickCount64();
  ULONGLONG lastUngrab = 0, lastDrain = 0;

  // --- Autoguardado --------------------------------------------------------
  // Antes la configuracion SOLO se escribia al pulsar T("Guardar ahora") o al
  // expulsar la DLL: cerrar Minecraft (o un crash) se llevaba por delante los
  // keybinds, los modulos y las subconfiguraciones cambiadas. Ahora se compara
  // la huella del estado y, 900 ms despues del ULTIMO cambio real, se escribe
  // sola (tambien en el perfil activo, si hay uno). El coste es un archivo de
  // ~12 KB y solo cuando algo cambio de verdad.
  const ULONGLONG kAutoSaveDelayMs = 900;
  size_t lastFingerprint = 0;
  ULONGLONG lastChangeTick = 0;

  // Bucle principal de modulos a ~500Hz
  while (self->running) {
    auto& s = self->settings;
    ULONGLONG now = GetTickCount64();

    // Reintentar enganchar JNI asincronamente cada 2 segundos sin congelar el cliente (silencioso, sin toast)
    if (!JNI::IsMinecraftFound() && (now - lastJniAttempt > 2000)) {
      lastJniAttempt = now;
      JNI::Attach();
    }

    // Motor de paquetes: instalar/reinstalar el handler Netty del pipeline
    // (una vez por segundo basta; al cambiar de canal se reengancha solo).
    static ULONGLONG lastPktEnsure = 0;
    if (JNI::IsMinecraftFound() && now - lastPktEnsure > 1000) {
      lastPktEnsure = now;
      JNI::EnsurePacketHandler();
    }

    // Verificar si se solicito autodestruccion desde la GUI
    if (s.selfDestruct) {
      self->SelfDestruct();
      break;
    }

    // Con el menu abierto Minecraft re-captura el mouse solo (clics, foco...).
    // Re-liberarlo periodicamente + drenar deltas acumulados congela la camara.
    if (s.menuOpen) {
      if (now - lastUngrab > 120) {
        lastUngrab = now;
        JNI::SetMouseGrabbed(false);
      }
      // Drenado agresivo: el congelado principal vive en HookedSwapBuffers
      // (por frame); esto es solo una red de seguridad del hilo de modulos.
      if (now - lastDrain > 15) {
        lastDrain = now;
        JNI::DrainMouseDeltas();
      }
    }

    // Actualizacion de modulos de Combate y Player (18 + 18)
    Modules::Combat::Update(s);
    SlinkyPlayer::Update(s);
    // Modulos de MOVEMENT (spec JAR module.movement): lote 1.
    Modules::Movement::Update(s);
    // Modulos de RENDER/VISUAL (spec JAR module.visual): lote 1.
    SlinkyVisual::Update(s);
    SlinkyWorld::Update(s);

    // NOTA: El atajo para abrir/cerrar el menu se procesa en HookedWndProc
    // para evitar race conditions y desincronizacion entre hilos.

    // El registro es la única fuente de verdad de keybinds: cualquier módulo
    // mostrado y reasignado desde ClickGUI se activa aquí de verdad.
    const Modules::Definition* definitions = Modules::All();
    // Teclas mientras el usuario escribe: con el chat de Minecraft abierto o
    // un buscador del menu con el teclado, las teclas pertenecen al texto. Con
    // el menu abierto y SIN campo de texto activo los keybinds siguen
    // funcionando como siempre.
    const bool typing = JNI::IsInGui() || self->uiTextInput.load() || self->uiKeyCapture.load();

    // Cloud Rewind: flancos de atajos (F6/F7/F8). Sin GL aqui: solo banderas.
    // En mantenimiento no se atienden atajos ni auto-clip.
    if (!Rewind::IsInMaintenance()) {
      Rewind::PollKeys(s, typing);
      // Auto-clip por evento (muerte local / kill cercano) y tope de disco.
      Rewind::UpdateAuto(s);
    }

    const size_t definitionCount = Modules::Count();
    for (size_t i = 0; i < definitionCount && i < _countof(keyStates); ++i) {
      const auto& definition = definitions[i];
      CheckKeyToggle(s.*(definition.key), s.*(definition.enabled), keyStates[i], definition.name,
                     typing);
    }

    // --- Autoguardado (ver comentario de arriba) ---
    {
      const size_t fp = Config::Fingerprint(s);
      if (fp != lastFingerprint) {
        lastFingerprint = fp;
        lastChangeTick = now;
      } else if (lastChangeTick != 0 && now - lastChangeTick >= kAutoSaveDelayMs) {
        lastChangeTick = 0;
        Config::Save(s);
        if (!s.activeProfile.empty()) Profiles::Save(s.activeProfile, s);
      }
    }

    Sleep(2);
  }
  return 0;
}

void Client::SetMenuOpen(bool open) {
  if (settings.menuOpen == open) return;
  settings.menuOpen = open;
  if (settings.menuOpen) {
    ClipCursor(nullptr);
    ReleaseCapture();
    // Congelar la camara en el ORIGEN: mientras el menu vive, Mouse.getDX/
    // getDY devuelven 0 (override nativo via RegisterNatives). Es la unica
    // tecnica 100% independiente del orden interno LWJGL/Minecraft.
    JNI::SetMouseFrozen(true);
    // Ocultar el cursor del SISTEMA: ImGui dibuja el suyo (estilizado y con
    // glow). Dejar ambos visibles producía el efecto de "cursor doble". El
    // render hook lo re-oculta cada frame por si LWJGL lo re-muestra.
    while (ShowCursor(FALSE) >= 0);
    JNI::SetMouseGrabbed(false);
  } else {
    ReleaseCapture();
    ClipCursor(nullptr);
    // Devolver getDX/getDY a su implementacion original ANTES de re-capturar.
    JNI::SetMouseFrozen(false);
    // Restaurar el cursor del SO por si Minecraft no re-captura (p.ej. en un GUI)
    while (ShowCursor(TRUE) < 0);
    // Drenar deltas antes de re-capturar para que la camara no salte al cerrar
    JNI::DrainMouseDeltas();
    if (!JNI::IsInGui()) {
      JNI::SetMouseGrabbed(true);
    }
  }
}

void Client::ToggleMenu() {
  SetMenuOpen(!settings.menuOpen);
}

void Client::Start(HMODULE hMod) {
  if (running) return;
  module = hMod;
  running = true;
  // SOLO se lanza el hilo y se retorna: DllMain vuelve inmediatamente y libera
  // el loader lock. Todo el init (config, hooks) lo hace InitThread (ver arriba).
  tickThread = CreateThread(nullptr, 0, InitThread, this, 0, nullptr);
}

void Client::Stop() {
  if (!running) return;
  running = false;
  if (settings.menuOpen) {
    settings.menuOpen = false;
    ReleaseCapture();
    ClipCursor(nullptr);
    if (!JNI::IsInGui()) {
      JNI::SetMouseGrabbed(true);
    }
  }
  Config::Save(settings);
  // Cierra el worker de Spotify y su servidor local antes de descargar el DLL
  // (los hilos deben morir ANTES de liberar las paginas del modulo).
  Spotify::Shutdown();
  // No dejar la tecla sneak pisada al expulsar (como el onDisable del JAR):
  // si se eyecta puenteando, el juego seguiría agachado hasta tocar shift.
  JNI::SetSneakKey(false);
  JNI::SetSneaking(false);
  JNI::RemovePacketHandler(); // retirar el tap Netty antes de desconectar JNI
  JNI::ResetIncomingHold(); // nunca dejar la red congelada al expulsar
  Render::RemoveHooks();
  JNI::Detach();
  if (tickThread) {
    WaitForSingleObject(tickThread, 2000);
    CloseHandle(tickThread);
    tickThread = nullptr;
  }
}
