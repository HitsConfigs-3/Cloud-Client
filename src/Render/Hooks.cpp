#include "Render/Hooks.h"
#include "Util/I18n.h"
#include "Render/Menu.h"
#include "Render/HUD.h"
#include "Media/Rewind.h"
#include "Render/DynamicIsland.h"
#include "Render/MusicPlayer.h"
#include "Modules/InspectItem.h"
#include "Modules/SlinkyVisual.h"
#include "Client.h"
#include "JNI_Bridge.h"
#include "Util/Stats.h"
#include "Util/Diag.h"
#include "Util/MouseInput.h"
#include "MinHook.h"

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl2.h"

#include <windows.h>
#include <gl/GL.h>

#include <string>
#include <string.h>
#include <math.h>
#include <vector>    // Chams: cache de skins de jugadores (id GL -> filtro)

#include "IconsFontAwesome6.h"

// Localiza un archivo junto a la DLL (el build copia ahi las fuentes).
static std::string DllSideFile(const char* name) {
  HMODULE hm = nullptr;
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         (LPCSTR)&DllSideFile, &hm) &&
      hm) {
    char dllPath[MAX_PATH] = {};
    if (GetModuleFileNameA(hm, dllPath, MAX_PATH)) {
      std::string dir = dllPath;
      const size_t p = dir.find_last_of("\\/");
      if (p != std::string::npos) {
        const std::string cand = dir.substr(0, p + 1) + name;
        const DWORD attr = GetFileAttributesA(cand.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return cand;
      }
    }
  }
  return {};
}

// Sin fa-solid-900.ttf, el navbar usa los iconos manuales de respaldo.
static std::string FaFontPath() {
  const std::string byDll = DllSideFile(FONT_ICON_FILE_NAME_FAS);
  if (!byDll.empty()) return byDll;
  static const char* kFallbacks[] = {
    ".\\fa-solid-900.ttf",
    ".\\assets\\fonts\\fa-solid-900.ttf",
  };
  for (const char* fb : kFallbacks) {
    const DWORD attr = GetFileAttributesA(fb);
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return fb;
  }
  return {};
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace Render {

// Chams (definido mas abajo): cierre de frame del pase GL (offset + skins).
namespace Chams { void FrameEnd(); }

using SwapBuffersFn = BOOL(WINAPI*)(HDC);
static SwapBuffersFn oSwapBuffers = nullptr;
static WNDPROC oWndProc = nullptr;
// Proc que tenia la ventana JUSTO ANTES del primer enganche (el de LWJGL). Es
// el unico al que se permite volver a reenganchar; el resto (overlays que
// subclasean despues) no se adopta nunca: cerraria un ciclo de subclases.
static WNDPROC s_origWndProcAtInstall = nullptr;
static HWND g_hwnd = nullptr;
static bool g_init = false;
static bool g_hooked = false;

HWND GameWindow() { return g_hwnd; }

bool IsGameForeground() {
  HWND fg = GetForegroundWindow();
  if (!fg) return false;
  // 1) La ventana que enganchamos (lo mas fiable: cualquier launcher, titulo o
  //    nombre de clase). Se acepta tambien su raiz por si el foco esta en un
  //    hijo (algunos overlays crean ventanas hijas).
  if (g_hwnd) {
    if (fg == g_hwnd || GetAncestor(fg, GA_ROOT) == GetAncestor(g_hwnd, GA_ROOT)) {
      return true;
    }
  }
  // 2) Respaldo clasico por clase/titulo (LWJGL, GLFW, "Minecraft"...).
  char cls[256] = {}, title[256] = {};
  GetClassNameA(fg, cls, sizeof(cls));
  GetWindowTextA(fg, title, sizeof(title));
  const std::string c = cls, t = title;
  if (c.find("LWJGL") != std::string::npos) return true;
  if (c.find("GLFW") != std::string::npos) return true;
  if (t.find("Minecraft") != std::string::npos) return true;
  // Lunar Client 1.8.9: misma ventana OpenGL/LWJGL2 pero con título propio.
  if (t.find("Lunar") != std::string::npos) return true;
  if (c.find("Lunar") != std::string::npos) return true;
  return false;
}

// ---------------------------------------------------------------------------
// GUARDA DE REENTRANCIA + SEH DEL WNDPROC (2026-09-23)
// ---------------------------------------------------------------------------
// SINTOMA: al abrir el ClickGUI y mover/plegar las listas, Minecraft se cerraba
// solo con "Unknown Crash" (Lunar) y SIN hs_err_pid (el JVM nunca llego a
// escribir el suyo). En %LOCALAPPDATA%\CrashDumps los minidumps de javaw.exe
// traian code=0xC000041D (STATUS_FATAL_USER_CALLBACK_EXCEPTION) y, en una de
// las corridas, code=0x80000001 con param[1] apuntando a la pagina de guarda de
// la pila: en los cuatro, rsp == base del stack (pila AGOTADA) y la pila
// alternaba CloudClient.dll (este WndProc) con owe-client-x64.dll (el overlay de
// Overwolf) y user32. Es decir: la ventana del juego tiene DOS subclases y la
// cadena se muerde la cola (nosotros -> oWndProc -> ... -> nosotros) mientras
// cada vuelta reejecuta TODO el cuerpo de abajo (feed de ImGui, JNI, Win32) ->
// recursion infinita -> stack overflow dentro de un callback -> el SO mata el
// proceso antes de que el JVM pueda capturar nada (de ahi que no haya hs_err).
//
// ARREGLO (dos capas, sin cambiar el comportamiento normal):
//   1) `s_wndDepth` corta el anidamiento: a partir de la 2ª vuelta NO se
//      reejecuta nada del menu (solo se reenvia el mensaje) — un mensaje
//      anidado legitimo (WM_KILLFOCUS/WM_CAPTURECHANGED que Win32 envia
//      sincronicamente mientras cambiamos el raton) sigue funcionando.
//   2) Tope duro `kWndDepthMax`: si la cadena de subclases se muerde la cola,
//      se responde con DefWindowProcA, que NO vuelve a entrar en el ciclo: la
//      recursion se deshace en vez de agotar la pila.
//   3) `__try/__except`: aunque algo reviente (una excepcion nativa escapando
//      del callback mata el proceso entero), aqui se contiene y el juego sigue.
// ---------------------------------------------------------------------------
static thread_local int s_wndDepth = 0;
static const int kWndDepthMax = 8;

// Ventana de gracia (ms) para la reconciliacion del boton "pegado": mientras el
// cliente haya inyectado un evento de LMB hace menos que esto, el sondeo de
// GetAsyncKeyState no puede distinguir el boton fisico del inyectado y NO se
// usa para borrar el estado fisico (ver el bloque en HookedSwapBuffers). 500 ms
// cubre de sobra el UP mas largo de un ciclo de autoclicker (1 CPS -> ~0.5 s)
// manteniendo la recuperacion del boton realmente perdido en medio segundo.
static constexpr unsigned kStuckInjectGraceMs = 500;

// El cuerpo NO puede vivir en la misma funcion que el __try: en cuanto tiene
// objetos con destructor (std::string, ImGui...) MSVC rechaza la funcion
// (C2712). noinline evita que el compilador lo incruste en el wrapper.
__declspec(noinline) static LRESULT WINAPI HookedWndProcBody(HWND h, UINT m, WPARAM w,
                                                             LPARAM l, bool nested);

// Filtro del __except: anota la excepcion nativa que se ha contenido (si la
// guarda esta salvando el juego, queda en %TEMP%\cloudclient_diag.log) y deja que el
// handler responda DefWindowProcA. Tiene que ser una funcion: en la expresion
// del filtro no puede haber objetos C++ con destructor.
static int WndFaultFilter(unsigned code) {
  Diag::MarkFault(code);
  return EXCEPTION_EXECUTE_HANDLER;
}

static LRESULT WINAPI HookedWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  // Cadena de subclases en bucle: romperla antes de volver a entrar.
  if (s_wndDepth >= kWndDepthMax) {
    Diag::MarkWnd(true, true);   // corte por el tope: queda anotado en el log
    return DefWindowProcA(h, m, w, l);
  }
  const bool nested = (s_wndDepth > 0);
  ++s_wndDepth;
  Diag::MarkWnd(nested, false);
  if (!nested) Diag::MarkMsg(m);  // mensajes REALES (no los del ciclo)
  LRESULT r = 0;   // POD: el __try necesita que la funcion no tenga unwinding
  __try {
    r = HookedWndProcBody(h, m, w, l, nested);
  } __except (WndFaultFilter(GetExceptionCode())) {
    // Nunca propagar la excepcion fuera del callback: el SO mata el proceso.
    r = DefWindowProcA(h, m, w, l);
  }
  --s_wndDepth;
  return r;
}

__declspec(noinline) static LRESULT WINAPI HookedWndProcBody(HWND h, UINT m, WPARAM w,
                                                             LPARAM l, bool nested) {
  const bool menuOpen = Client::Get().settings.menuOpen;
  const bool sheetOpen = Render::DynamicIsland::IsSheetOpen() || Render::MusicPlayer::IsSheetOpen();
  const bool uiActive = menuOpen || sheetOpen;

  // 0) Estado FISICO del raton: se alimenta ANTES que nada y con cada mensaje,
  //    para que los modulos puedan distinguir ("el usuario mantiene el boton")
  //    de ("el cliente acaba de inyectar un UP/DOWN"). Los eventos inyectados
  //    llevan la firma en dwExtraInfo (ver Util/MouseInput.h) y se ignoran.
  MouseInput::OnWindowMessage(m, GetMessageExtraInfo());

  // Vuelta ANIDADA (mensaje que Win32 envia sincronicamente desde dentro de
  // este mismo WndProc, o ciclo de subclases con el overlay de Overwolf): no se
  // reejecuta nada del menu — ni el feed de ImGui, ni los JNI, ni el toggle.
  // Solo se reenvia el mensaje a la cadena original. Ver el bloque de arriba.
  if (nested) return CallWindowProcA(oWndProc, h, m, w, l);

  // 0) Con el menu o la Sheet abiertos ImGui recibe SIEMPRE el mensaje en primer lugar:
  //    raton (posicion, clics, rueda) y teclado completo (keydown, keyup y
  //    char).
  if (uiActive) {
    // Evitar que LWJGL muestre su cursor (u oculte el nuestro) mientras el
    // menu/sheet esta activo: sin cursor de SO, ImGui dibuja el unico puntero.
    if (m == WM_SETCURSOR) {
      SetCursor(nullptr);
      return 1;
    }

    ImGui_ImplWin32_WndProcHandler(h, m, w, l);
    ImGuiIO& io = ImGui::GetIO();

    // Con un campo de texto activo (buscadores, nombres de config, texto custom...) el
    // teclado es SOLO de ImGui: ni el juego ni los atajos del cliente
    // (apertura del menu, ESC) pueden cortar la escritura.
    if (io.WantTextInput &&
        (m == WM_KEYDOWN || m == WM_SYSKEYDOWN || m == WM_KEYUP || m == WM_SYSKEYUP ||
         m == WM_CHAR || m == WM_DEADCHAR || m == WM_UNICHAR)) {
      return 1;
    }

    // Congelar la camara de raiz: LWJGL acumula los deltas del raton en su
    // propio WndProc (raw input WM_INPUT + seguimiento del cursor). Con el
    // menu/sheet abierto NO dejamos pasar NINGUN mensaje de raton a LWJGL/Minecraft;
    // ImGui ya recibio la posicion arriba. Junto con JNI::SetMouseFrozen(true)
    // (getDX/getDY devuelven 0) la camara no puede rotar por ningun camino.
    if (m == WM_INPUT || m == WM_MOUSEMOVE) {
      return 1;
    }
    // Bloquear clicks de raton para que el juego no golpee ni coloque bloques.
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP || m == WM_RBUTTONDOWN ||
        m == WM_RBUTTONUP || m == WM_MBUTTONDOWN || m == WM_MBUTTONUP ||
        m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) {
      return 1;
    }

    // Si la Sheet esta abierta (y el menu cerrado), ESC cierra la Sheet exclusivamente
    if (sheetOpen && !menuOpen) {
      if (m == WM_KEYDOWN && w == VK_ESCAPE) {
        if (Render::DynamicIsland::IsSheetOpen() || Render::MusicPlayer::IsSheetOpen()) Render::DynamicIsland::CloseSheet();
        if (Render::MusicPlayer::IsSheetOpen()) Render::MusicPlayer::CloseSheet();
        return 1;
      }
      // Bloquear teclas de juego para que el jugador no camine ni accione mientras la Sheet vive
      if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN || m == WM_CHAR) {
        return 1;
      }
    }

    // Con el menu ABIERTO el teclado es SOLO del menu: el jugador no puede
    // correr, moverse, saltar ni ejecutar NINGUNA accion del juego.
    if (menuOpen) {
      int mk = Client::Get().settings.menuKey;
      if (mk == 0) mk = VK_RSHIFT;
      const bool isMenuKey =
          w == VK_ESCAPE || w == (WPARAM)mk ||
          (mk == VK_RSHIFT && (w == VK_RSHIFT || w == VK_SHIFT)) ||
          ((mk == VK_SHIFT || mk == VK_LSHIFT) && (w == VK_SHIFT || w == VK_LSHIFT || w == VK_RSHIFT));
      if (!isMenuKey &&
          (m == WM_KEYDOWN || m == WM_SYSKEYDOWN ||
           m == WM_CHAR || m == WM_DEADCHAR || m == WM_UNICHAR)) {
        return 1;
      }
    }

    // Bloquear teclado al juego si ImGui esta capturando texto/inputs
    if (io.WantCaptureKeyboard && (m == WM_KEYDOWN || m == WM_KEYUP || m == WM_CHAR)) {
      return 1;
    }
  }

  // 1) Toggle del menu con RSHIFT (por defecto) o la tecla configurada.
  //     RSHIFT press -> abrir, RSHIFT press de nuevo -> cerrar.
  //     ImGui ya recibio el mensaje en el paso 0.
  if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
    bool isRepeat = (l & 0x40000000) != 0; // Prevenir auto-repeticion al mantener presionada

    if (!isRepeat) {
      if (w == VK_ESCAPE) {
        if (sheetOpen) {
          if (Render::DynamicIsland::IsSheetOpen() || Render::MusicPlayer::IsSheetOpen()) Render::DynamicIsland::CloseSheet();
          if (Render::MusicPlayer::IsSheetOpen()) Render::MusicPlayer::CloseSheet();
          return 1;
        }
        if (menuOpen) {
          if (!Render::HandleMenuEscape()) {
            Client::Get().SetMenuOpen(false);
          }
          return 1;
        }
      }

      int menuKey = Client::Get().settings.menuKey;
      if (menuKey == 0) menuKey = VK_RSHIFT;

      // No abrir/cerrar el menu mientras Minecraft tenga una pantalla propia
      // (chat al escribir, menu de pausa ESC, inventario, cofre, etc.).
      // IsInGui() lee currentScreen via GlobalRef: seguro desde este hilo.
      if (JNI::IsInGui()) {
        return CallWindowProcA(oWndProc, h, m, w, l);
      }

      bool isMenuToggle = false;

      // La tecla de apertura se elige en el submenu del teclado (RSHIFT o
      // INSERT, excluyentes): sin fallbacks cruzados entre ambas.
      if (menuKey == VK_RSHIFT) {
        // Windows reporta RSHIFT como VK_SHIFT (0x10) con scancode 0x36.
        // Aceptar tambien VK_RSHIFT directo por robustez.
        if (w == VK_RSHIFT) {
          isMenuToggle = true;
        } else if (w == VK_SHIFT) {
          UINT scanCode = (l >> 16) & 0xFF;
          if (scanCode == 0x36 ||
              (GetKeyState(VK_RSHIFT) & 0x8000) != 0 ||
              (GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0) {
            isMenuToggle = true;
          }
          // Si es LSHIFT (scancode 0x2A) NO togglear cuando el bind es RSHIFT.
        }
      } else if (menuKey == VK_SHIFT || menuKey == VK_LSHIFT) {
        if (w == VK_SHIFT || w == VK_LSHIFT || w == menuKey) isMenuToggle = true;
      } else {
        if (w == (WPARAM)menuKey) isMenuToggle = true;
      }

      if (isMenuToggle) {
        if (Client::Get().settings.menuOpenMode == 1) {
          // Modo mantener-3s: con el menu abierto, una pulsacion lo cierra;
          // con el menu cerrado la apertura la hace el temporizador de hold.
          if (Client::Get().settings.menuOpen) Client::Get().ToggleMenu();
        } else {
          Client::Get().ToggleMenu();
        }
        return 1; // Consumir el evento para que Minecraft no lo procese
      }

      // Inspect Item: atajo de teclado estilo CS:GO
      const auto& settings = Client::Get().settings;
      if (settings.inspectItemEnabled && !settings.menuOpen && !JNI::IsInGui() && !Client::Get().uiKeyCapture.load()) {
        const int ik = settings.inspectItemKey ? settings.inspectItemKey : 0x46; // default 'F'
        if ((int)w == ik) {
          InspectItem::Trigger();
        }
      }
    }
  }

  // 2) El feed de ImGui y el bloqueo del raton ya se hicieron en el paso 0
  //    (antes de este toggle), para que ImGui no pierda ningun evento.

  return CallWindowProcA(oWndProc, h, m, w, l);
}

static BOOL WINAPI HookedSwapBuffers(HDC hdc); // fwd

// Rect del menu del frame anterior (lo publica Menu.cpp cada frame)
static ImVec2 s_menuPos(0, 0), s_menuSize(0, 0);
void SetMenuRect(const ImVec2& pos, const ImVec2& size) { s_menuPos = pos; s_menuSize = size; }
ImVec2 MenuRectPos() { return s_menuPos; }
ImVec2 MenuRectSize() { return s_menuSize; }

// Constantes ausentes en el gl.h 1.1 clasico de Windows
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_LINEAR_MIPMAP_LINEAR
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#endif
#ifndef GL_GENERATE_MIPMAP
#define GL_GENERATE_MIPMAP 0x8191
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_TEXTURE_LOD_BIAS
#define GL_TEXTURE_LOD_BIAS 0x8501
#endif
// Extensiones FBO (blur real por separabilidad). Se cargan en runtime.
#ifndef GL_FRAMEBUFFER_EXT
#define GL_FRAMEBUFFER_EXT 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0_EXT
#define GL_COLOR_ATTACHMENT0_EXT 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE_EXT
#define GL_FRAMEBUFFER_COMPLETE_EXT 0x8CD5
#endif
#ifndef GL_TEXTURE_ENV
#define GL_TEXTURE_ENV 0x2300
#endif
#ifndef GL_TEXTURE_ENV_MODE
#define GL_TEXTURE_ENV_MODE 0x2200
#endif
#ifndef GL_MODULATE
#define GL_MODULATE 0x2100
#endif
#ifndef GL_REPLACE
#define GL_REPLACE 0x1E01
#endif

// --- Blur real (FBO separable, fixed-function GL2) -------------------------
typedef void (APIENTRY *PFN_glGenFramebuffers)(GLsizei, GLuint*);
typedef void (APIENTRY *PFN_glBindFramebuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (APIENTRY *PFN_glCheckFramebufferStatus)(GLenum);
typedef void (APIENTRY *PFN_glDeleteFramebuffers)(GLsizei, const GLuint*);

static PFN_glGenFramebuffers p_GenFBO = nullptr;
static PFN_glBindFramebuffer p_BindFBO = nullptr;
static PFN_glFramebufferTexture2D p_FboTex = nullptr;
static PFN_glCheckFramebufferStatus p_CheckFBO = nullptr;
static PFN_glDeleteFramebuffers p_DelFBO = nullptr;
static bool s_fboTried = false;
static bool s_fboOk = false;

static void ResolveFboProcs() {
  if (s_fboTried) return;
  s_fboTried = true;
  p_GenFBO   = (PFN_glGenFramebuffers)wglGetProcAddress("glGenFramebuffersEXT");
  p_BindFBO  = (PFN_glBindFramebuffer)wglGetProcAddress("glBindFramebufferEXT");
  p_FboTex   = (PFN_glFramebufferTexture2D)wglGetProcAddress("glFramebufferTexture2DEXT");
  p_CheckFBO = (PFN_glCheckFramebufferStatus)wglGetProcAddress("glCheckFramebufferStatusEXT");
  p_DelFBO   = (PFN_glDeleteFramebuffers)wglGetProcAddress("glDeleteFramebuffersEXT");
  if (!p_GenFBO)   p_GenFBO   = (PFN_glGenFramebuffers)wglGetProcAddress("glGenFramebuffers");
  if (!p_BindFBO)  p_BindFBO  = (PFN_glBindFramebuffer)wglGetProcAddress("glBindFramebuffer");
  if (!p_FboTex)   p_FboTex   = (PFN_glFramebufferTexture2D)wglGetProcAddress("glFramebufferTexture2D");
  if (!p_CheckFBO) p_CheckFBO = (PFN_glCheckFramebufferStatus)wglGetProcAddress("glCheckFramebufferStatus");
  if (!p_DelFBO)   p_DelFBO   = (PFN_glDeleteFramebuffers)wglGetProcAddress("glDeleteFramebuffers");
  s_fboOk = (p_GenFBO != nullptr) && (p_BindFBO != nullptr) &&
            (p_FboTex != nullptr) && (p_CheckFBO != nullptr);
}

// Captura full-res + cadena de blur. El menu siempre muestrea s_blurOut cuando
// hay soporte FBO (desenfoque gaussiano real y suave), o s_bdTex si no lo hay.
static GLuint s_bdTex = 0;
static int s_bdW = 0, s_bdH = 0;
static ImVec2 s_bdPos(0, 0), s_bdSize(0, 0);

static GLuint s_fbo = 0;
static GLuint s_blurA = 0, s_blurB = 0;
static int s_blurW = 0, s_blurH = 0;
static GLuint s_blurOut = 0;
static int s_blurOutW = 0, s_blurOutH = 0;

void* BackdropTexId() {
  // El vidrio esmerilado es opcional (Ajustes > blur de fondo). Sin el, todas
  // las superficies del menu se dibujan oscuras y solidas: solo oscurecen.
  if (!Client::Get().settings.backgroundBlur) return nullptr;
  GLuint t = s_blurOut ? s_blurOut : s_bdTex;
  return t ? (void*)(intptr_t)t : nullptr;
}

// Grano real tileable (ImGui-Blur hash / OverShifted noise, sin shaders):
// textura 128px de luminancia aleatoria generada una vez, wrap Repeat.
static GLuint s_noiseTex = 0;

static void EnsureNoiseTex() {
  if (s_noiseTex) return;
  static constexpr int kN = 128;
  static unsigned char px[kN * kN * 4];
  // LCG determinista: mismo grano en todas las sesiones, sin <random>.
  unsigned int seed = 0x1F2E3D4Cu;
  for (int i = 0; i < kN * kN; i++) {
    seed = seed * 1664525u + 1013904223u;
    const unsigned char v = (unsigned char)((seed >> 16) & 0xFFu);
    px[i * 4 + 0] = v;
    px[i * 4 + 1] = v;
    px[i * 4 + 2] = v;
    px[i * 4 + 3] = 255;
  }
  glGenTextures(1, &s_noiseTex);
  glBindTexture(GL_TEXTURE_2D, s_noiseTex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kN, kN, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

void* NoiseTexId() {
  return s_noiseTex ? (void*)(intptr_t)s_noiseTex : nullptr;
}
ImVec2 BackdropPos() { return s_bdPos; }
ImVec2 BackdropSize() { return s_bdSize; }

static void EnsureBlurTargets(int w, int h) {
  if (s_blurA && s_blurB && s_blurW == w && s_blurH == h) return;
  if (s_blurA) glDeleteTextures(1, &s_blurA);
  if (s_blurB) glDeleteTextures(1, &s_blurB);
  s_blurA = s_blurB = 0;
  s_blurW = w;
  s_blurH = h;
  for (int i = 0; i < 2; i++) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    if (i == 0) s_blurA = t; else s_blurB = t;
  }
}

static void DrawUnitQuad(float uOff, float vOff) {
  glBegin(GL_QUADS);
  glTexCoord2f(0.0f + uOff, 0.0f + vOff); glVertex2f(-1.0f, -1.0f);
  glTexCoord2f(1.0f + uOff, 0.0f + vOff); glVertex2f( 1.0f, -1.0f);
  glTexCoord2f(1.0f + uOff, 1.0f + vOff); glVertex2f( 1.0f,  1.0f);
  glTexCoord2f(0.0f + uOff, 1.0f + vOff); glVertex2f(-1.0f,  1.0f);
  glEnd();
}

// Blur separable gaussiano (radio 6) acumulando taps con blending aditivo.
static void BlurPass(GLuint src, GLuint dst, int w, int h, bool horizontal, float texel) {
  static const float kW[13] = {
    0.0185f, 0.0342f, 0.0563f, 0.0831f, 0.1097f, 0.1296f, 0.1370f,
    0.1296f, 0.1097f, 0.0831f, 0.0563f, 0.0342f, 0.0185f
  };
  p_BindFBO(GL_FRAMEBUFFER_EXT, s_fbo);
  p_FboTex(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, dst, 0);
  glViewport(0, 0, w, h);
  glMatrixMode(GL_PROJECTION); glLoadIdentity();
  glMatrixMode(GL_MODELVIEW);  glLoadIdentity();
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glEnable(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, src);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE);
  for (int i = -6; i <= 6; i++) {
    float wgt = kW[i + 6];
    glColor4f(wgt, wgt, wgt, 1.0f);
    if (horizontal) DrawUnitQuad((float)i * texel, 0.0f);
    else            DrawUnitQuad(0.0f, (float)i * texel);
  }
  glDisable(GL_BLEND);
  glBindTexture(GL_TEXTURE_2D, 0);
}

static void CaptureBackdrop() {
  // Solo necesitamos la captura cuando el menu esta abierto (o en transicion).
  // Asi no pagamos el coste de glCopy cuando se juega normal.
  if (!Client::Get().settings.menuOpen) return;

  // El grano anti-banding se sigue necesitando (paneles oscuros solidos).
  EnsureNoiseTex();

  // Sin blur de fondo no se captura ni se desenfoca nada: el telon solo
  // oscurece y el juego se ve nitido por debajo.
  if (!Client::Get().settings.backgroundBlur) return;

  GLint vp[4] = {};
  glGetIntegerv(GL_VIEWPORT, vp);
  int fbW = vp[2], fbH = vp[3];
  if (fbW < 8 || fbH < 8) return;
  // Limite seguro para GPUs integradas (hasta 4K).
  if (fbW > 4096 || fbH > 4096) return;

  GLint prevTex = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);

  // Captura full-res. Min filter SIN mipmaps: la textura queda completa.
  if (!s_bdTex || s_bdW != fbW || s_bdH != fbH) {
    if (s_bdTex) glDeleteTextures(1, &s_bdTex);
    s_bdTex = 0;
    s_bdW = fbW;
    s_bdH = fbH;
    glGenTextures(1, &s_bdTex);
    glBindTexture(GL_TEXTURE_2D, s_bdTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, fbW, fbH, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
  } else {
    glBindTexture(GL_TEXTURE_2D, s_bdTex);
  }
  // Copia fullscreen: origen abajo-izquierda (0,0) del backbuffer.
  glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, fbW, fbH);

  // -----------------------------------------------------------------------
  // Blur real: downsample + gaussiano separable por FBO. Si la GPU no expone
  // FBO se cae al blur por mipmaps (menos fino pero igual de estable).
  // -----------------------------------------------------------------------
  ResolveFboProcs();
  bool blurred = false;
  if (s_fboOk) {
    if (!s_fbo) p_GenFBO(1, &s_fbo);

    // El slider de blur (0..32) controla el factor de reduccion: mas blur =>
    // mas pequenio el buffer de trabajo => desenfoque mas amplio y suave.
    float strength = Client::Get().settings.blurIntensity;
    if (strength < 0.0f) strength = 0.0f;
    if (strength > 32.0f) strength = 32.0f;
    int div = 3 + (int)(strength / 32.0f * 5.0f); // 3..8
    if (div < 2) div = 2;
    int w = fbW / div, h = fbH / div;
    if (w < 8) w = 8;
    if (h < 8) h = 8;
    EnsureBlurTargets(w, h);

    p_BindFBO(GL_FRAMEBUFFER_EXT, s_fbo);
    p_FboTex(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, s_blurA, 0);
    if (p_CheckFBO(GL_FRAMEBUFFER_EXT) == GL_FRAMEBUFFER_COMPLETE_EXT) {
      glMatrixMode(GL_PROJECTION); glPushMatrix();
      glMatrixMode(GL_MODELVIEW);  glPushMatrix();
      glViewport(0, 0, w, h);

      // 1) Downsample estilo Dual Kawase: 4 taps diagonales promediados
      // (±1.5px) en vez de 1 muestra. Suaviza bordes duros sin costo extra
      // de targets (mismo FBO, buffer reducido).
      glClearColor(0, 0, 0, 1);
      glClear(GL_COLOR_BUFFER_BIT);
      glMatrixMode(GL_PROJECTION); glLoadIdentity();
      glMatrixMode(GL_MODELVIEW);  glLoadIdentity();
      glDisable(GL_DEPTH_TEST);
      glDisable(GL_CULL_FACE);
      glEnable(GL_TEXTURE_2D);
      glBindTexture(GL_TEXTURE_2D, s_bdTex);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
      glEnable(GL_BLEND);
      glBlendFunc(GL_ONE, GL_ONE);
      {
        const float ox = 1.5f / (float)fbW, oy = 1.5f / (float)fbH;
        glColor4f(0.25f, 0.25f, 0.25f, 1.0f);
        DrawUnitQuad( ox,  oy);
        DrawUnitQuad(-ox,  oy);
        DrawUnitQuad( ox, -oy);
        DrawUnitQuad(-ox, -oy);
      }
      glDisable(GL_BLEND);
      glBindTexture(GL_TEXTURE_2D, 0);

      // 2) Gauss separable radio 6, iteraciones por slider (ImGui-Blur):
      // strength < 0.5 -> sin pasadas (downsample Kawase basta, skip total);
      // < 12 -> 1x H+V; >= 12 -> 2x H+V (radio efectivo ~12).
      // Todo en el buffer reducido (w,h pequenos).
      if (strength >= 0.5f) {
        BlurPass(s_blurA, s_blurB, w, h, true,  1.0f / (float)w);
        BlurPass(s_blurB, s_blurA, w, h, false, 1.0f / (float)h);
        if (strength >= 12.0f) {
          BlurPass(s_blurA, s_blurB, w, h, true,  1.0f / (float)w);
          BlurPass(s_blurB, s_blurA, w, h, false, 1.0f / (float)h);
        }
      }

      glMatrixMode(GL_PROJECTION); glPopMatrix();
      glMatrixMode(GL_MODELVIEW);  glPopMatrix();
      glViewport(0, 0, fbW, fbH);
      p_BindFBO(GL_FRAMEBUFFER_EXT, 0);

      s_blurOut = s_blurA;
      s_blurOutW = w;
      s_blurOutH = h;
      blurred = true;
    } else {
      p_BindFBO(GL_FRAMEBUFFER_EXT, 0);
    }
  }

  if (!blurred) {
    // Fallback: blur por mipmaps con sesgo de LOD proporcional al ajuste.
    glBindTexture(GL_TEXTURE_2D, s_bdTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 8);
    typedef void (APIENTRY * PFNGLGENERATEMIPMAPPROC)(unsigned int);
    static PFNGLGENERATEMIPMAPPROC pfnGen = nullptr;
    static bool tried = false;
    if (!tried) {
      tried = true;
      pfnGen = (PFNGLGENERATEMIPMAPPROC)wglGetProcAddress("glGenerateMipmap");
      if (!pfnGen) pfnGen = (PFNGLGENERATEMIPMAPPROC)wglGetProcAddress("glGenerateMipmapEXT");
    }
    if (pfnGen) pfnGen(0x0DE1 /* GL_TEXTURE_2D */);
    float lodBias = 2.0f + (Client::Get().settings.blurIntensity / 32.0f) * 5.0f; // 2..7
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, lodBias);
    s_blurOut = 0; // el menu muestrea la captura directa
    s_blurOutW = fbW;
    s_blurOutH = fbH;
  }

  glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
  s_bdPos = ImVec2(0.0f, 0.0f);
  s_bdSize = s_blurOut ? ImVec2((float)s_blurOutW, (float)s_blurOutH)
                       : ImVec2((float)fbW, (float)fbH);
}

// ===========================================================================
//  Captura de las matrices del MUNDO (GL) - 2026-09-29
// ===========================================================================
// La proyeccion propia del HUD/Chams reconstruia la camara a mano (posicion y
// yaw/pitch DEL TICK + FOV del slider). Eso NO es lo que el juego dibuja:
//   * el zoom de OptiFine/Lunar cambia el FOV de la proyeccion sin tocar
//     `fovSetting`  ->  el Chams se salia de los jugadores al hacer zoom;
//   * el bobbing de la vista, la sacudida de dano y la tercera persona viven en
//     la MODELVIEW, no en el yaw/pitch  ->  la silueta se despegaba al andar.
// Via exacta, sin replicar nada: en cada frame, el paso a 2D del HUD
// (`setupOverlayRendering`) llama a `GL11.glOrtho` — y en ese instante lo que
// todavia esta cargado en GL es la PROYECCION y la MODELVIEW del mundo. Se
// engancha el metodo nativo (`org.lwjgl.opengl.GL11.nglOrtho`, que LWJGL 2 y 3
// exportan con el mismo simbolo JNI) y ahi se leen las dos matrices con
// glGetFloatv. Las muestras que no son del mundo (la ortho de los efectos a
// pantalla completa, la del propio HUD, un pase de nubes...) se descartan con
// los validadores de abajo y, en ultima instancia, con la comprobacion contra la
// camara del frame que hace Visual::ReadCamera.
using NglOrthoFn = void (WINAPI*)(void*, void*, double, double, double, double, double, double, __int64);
using GetFloatvFn = void (APIENTRY*)(unsigned int, float*);
using GetCurrentContextFn = void* (WINAPI*)(void);

// psapi.h no entra con WIN32_LEAN_AND_MEAN: se usa la version de kernel32 (K32*)
// para no depender de psapi.dll.
extern "C" __declspec(dllimport) BOOL WINAPI K32EnumProcessModules(HANDLE, HMODULE*, DWORD, LPDWORD);

static NglOrthoFn s_oNglOrtho = nullptr;
static void* s_nglOrthoTarget = nullptr;
static GetFloatvFn s_glGetFloatv = nullptr;
static GetCurrentContextFn s_wglGetCurrentContext = nullptr;
static DWORD s_capNextTry = 0;
static bool s_capTried = false;
static bool s_capHooked = false;
static SRWLOCK s_capLock = SRWLOCK_INIT;
static float s_capProj[16] = { 0.0f };
static float s_capModel[16] = { 0.0f };
static unsigned long long s_capTick = 0;
static bool s_capValid = false;

// Proyeccion en PERSPECTIVA (como la construye gluPerspective): m[11] = -1,
// m[15] = 0, sin los terminos cruzados de las ortho y con 1/m[5] = tan(fovY/2)
// dentro de un rango creible. Deja fuera las ortho de los pases 2D.
static bool CapLooksLikePerspective(const float* p) {
  if (!(p[11] < 0.0f) || p[15] != 0.0f) return false;
  if (!(p[5] > 0.01f)) return false;
  if (fabsf(p[2]) > 1e-3f || fabsf(p[6]) > 1e-3f) return false;
  const float fov = 2.0f * atanf(1.0f / p[5]) * 57.29577951f;
  return fov > 5.0f && fov < 170.0f;
}

// Modelview de camara: [R | t] con R de rotacion (filas ortonormales) y la ultima
// fila de una matriz afin (0,0,0,1).
static bool CapLooksLikeCamera(const float* m) {
  if (fabsf(m[3]) > 1e-3f || fabsf(m[7]) > 1e-3f || fabsf(m[11]) > 1e-3f) return false;
  if (fabsf(m[15] - 1.0f) > 1e-3f) return false;
  for (int i = 0; i < 3; ++i) {
    const float len = m[i] * m[i] + m[4 + i] * m[4 + i] + m[8 + i] * m[8 + i];
    if (len < 0.97f || len > 1.03f) return false;
  }
  for (int i = 0; i < 3; ++i) {
    for (int j = i + 1; j < 3; ++j) {
      const float d = m[i] * m[j] + m[4 + i] * m[4 + j] + m[8 + i] * m[8 + j];
      if (d > 0.05f || d < -0.05f) return false;
    }
  }
  return true;
}

// Lee las DOS matrices reales del frame y guarda la muestra si es del mundo.
static void CapSample() {
  if (!s_glGetFloatv || !s_wglGetCurrentContext || !s_wglGetCurrentContext()) return;
  float p[16] = { 0.0f };
  s_glGetFloatv(0x0BA7 /* GL_PROJECTION_MATRIX */, p);
  if (!CapLooksLikePerspective(p)) return;
  float m[16] = { 0.0f };
  s_glGetFloatv(0x0BA6 /* GL_MODELVIEW_MATRIX */, m);
  if (!CapLooksLikeCamera(m)) return;
  AcquireSRWLockExclusive(&s_capLock);
  memcpy(s_capProj, p, sizeof(s_capProj));
  memcpy(s_capModel, m, sizeof(s_capModel));
  s_capTick = GetTickCount64();
  s_capValid = true;
  ReleaseSRWLockExclusive(&s_capLock);
}

// Detour de `GL11.nglOrtho`: la muestra se toma ANTES de aplicar la ortho, que es
// cuando la proyeccion y la modelview del mundo siguen cargadas.
static void WINAPI HookedNglOrtho(void* env, void* cls, double l, double r, double b,
                                  double t, double zn, double zf, __int64 func) {
  CapSample();
  if (s_oNglOrtho) s_oNglOrtho(env, cls, l, r, b, t, zn, zf, func);
}

// Busca el modulo LWJGL cargado y engancha su nglOrtho. Se reintenta cada 2 s
// desde el swap (los nativos pueden cargarse DESPUES de la inyeccion): un fallo
// aqui solo deja la proyeccion en el camino de respaldo, nunca la rompe.
static void CapTryInstall() {
  if (s_capHooked) return;
  const DWORD now = GetTickCount();
  if (s_capTried && (DWORD)(now - s_capNextTry) < 2000u) return;
  s_capTried = true;
  s_capNextTry = now;
  HMODULE gl = GetModuleHandleA("opengl32.dll");
  if (!gl) gl = LoadLibraryA("opengl32.dll");
  if (gl) {
    if (!s_glGetFloatv) s_glGetFloatv = (GetFloatvFn)GetProcAddress(gl, "glGetFloatv");
    if (!s_wglGetCurrentContext) {
      s_wglGetCurrentContext = (GetCurrentContextFn)GetProcAddress(gl, "wglGetCurrentContext");
    }
  }
  if (!s_glGetFloatv || !s_wglGetCurrentContext) return;
  HMODULE mods[512];
  DWORD need = 0;
  if (!K32EnumProcessModules(GetCurrentProcess(), mods, (DWORD)sizeof(mods), &need)) return;
  DWORD n = need / (DWORD)sizeof(HMODULE);
  if (n > 512u) n = 512u;
  for (DWORD i = 0; i < n; ++i) {
    if (!mods[i] || mods[i] == gl) continue;
    void* fn = (void*)GetProcAddress(mods[i], "Java_org_lwjgl_opengl_GL11_nglOrtho");
    if (!fn) continue;
    if (MH_CreateHook(fn, (void*)HookedNglOrtho, (void**)&s_oNglOrtho) != MH_OK) continue;
    if (MH_EnableHook(fn) != MH_OK) {
      MH_RemoveHook(fn);
      s_oNglOrtho = nullptr;
      continue;
    }
    s_nglOrthoTarget = fn;
    s_capHooked = true;
    return;
  }
}

bool GetWorldMatrices(float proj[16], float model[16], unsigned long long& ageMs) {
  ageMs = 0;
  if (!proj || !model) return false;
  AcquireSRWLockShared(&s_capLock);
  const bool ok = s_capValid;
  if (ok) {
    memcpy(proj, s_capProj, sizeof(s_capProj));
    memcpy(model, s_capModel, sizeof(s_capModel));
    ageMs = GetTickCount64() - s_capTick;
  }
  ReleaseSRWLockShared(&s_capLock);
  return ok;
}

static BOOL WINAPI HookedSwapBuffers(HDC hdc) {
  // Diagnostico: cada llamada aqui es una presentacion (Util/Diag.h). Si
  // `swap` sube al doble que `ui`, el juego presenta dos veces por frame.
  Diag::MarkSwap();
  // Matrices del mundo: reintenta el enganche de LWJGL si aun no estaba cargado
  // cuando se instalo el hook (ver el bloque de captura de arriba).
  CapTryInstall();
  InspectItem::TryInstallHook();
  HWND curHwnd = WindowFromDC(hdc);
  if (!curHwnd) return oSwapBuffers(hdc);

  // Capturar el frame del juego para el blur del menu (antes de dibujar UI).
  if (!g_init) {
    g_hwnd = curHwnd;
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;

    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_NavHighlight] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_NavWindowingHighlight] = ImVec4(0, 0, 0, 0);

    // Fuentes de la UI estilo Cursed Injection (Space Grotesk / Inter / JetBrains Mono)
    {
      ImFontConfig cfg;
      cfg.PixelSnapH = true;
      cfg.OversampleH = 2;
      cfg.OversampleV = 1;
      // Rango de glifos: Latin-1 completo + los signos tipograficos que usa la
      // interfaz. El rango por defecto de ImGui (0x20-0xFF) NO incluye el guion
      // largo ni el corto, asi que cualquier texto con ellos (una tecla sin
      // asignar, el indicador de paginas, la barra de novedades) se dibujaba
      // con un hueco vacio en medio de la frase.
      static const ImWchar kGlyphRanges[] = {
        0x0020, 0x00FF, // ASCII + Latin-1 (acentos, middot)
        0x2013, 0x2014, // guion corto / largo
        0x2018, 0x201D, // comillas curvas
        0x2022, 0x2022, // vineta
        0x2026, 0x2026, // elipsis
        0x2039, 0x203A, // comillas angulares
        0,
      };
      cfg.GlyphRanges = kGlyphRanges;

      // 1. Fuente por defecto (cuerpo general - Segoe UI 14px)
      ImFont* body = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 14.0f, &cfg);
      if (!body) body = io.Fonts->AddFontDefault();
      Render::SetBodyFont(body);

      // 2. Fuente negrita para titulos de modulos y tabs (Segoe UI Bold 14px)
      ImFont* bold = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 14.0f, &cfg);
      if (!bold) bold = body;
      Render::SetBoldFont(bold);

      // 3. Fuente pequena para descripciones, tags y subtitulos (Segoe UI 11px)
      ImFont* small = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 11.0f, &cfg);
      if (!small) small = body;
      Render::SetSmallFont(small);

      // 4. Titular display grande (Segoe UI Bold 16px)
      ImFont* title = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 16.0f, &cfg);
      if (!title) title = bold;
      Render::SetTitleFont(title);

      // 5. Logo de marca (Segoe UI Bold 18px)
      ImFont* logo = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 18.0f, &cfg);
      if (!logo) logo = title;
      Render::SetLogoFont(logo);

      // 6. Cursiva
      ImFont* italic = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuii.ttf", 11.0f, &cfg);
      if (!italic) italic = small;
      Render::SetItalicFont(italic);

      // 6b. Titular de cabeceras de lista ("Changa One" italic 26px, la
      // fuente exacta de la referencia; fallback a Segoe Bold Italic/Bold)
      ImFont* head = nullptr;
      {
        const std::string chPath = DllSideFile("ChangaOne-Italic.ttf");
        if (!chPath.empty()) head = io.Fonts->AddFontFromFileTTF(chPath.c_str(), 26.0f, &cfg);
      }
      if (!head) head = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuiz.ttf", 26.0f, &cfg);
      if (!head) head = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 26.0f, &cfg);
      if (!head) head = title;
      Render::SetHeadFont(head);

      // 7. Fuente limpia para subconfigs y letras pequenas (Segoe UI 11px)
      ImFont* mono = small ? small : body;
      Render::SetMonoFont(mono);

      // 8. Fuente limpia negrita (Segoe UI Bold 14px)
      ImFont* monoBold = bold ? bold : body;
      Render::SetMonoBoldFont(monoBold);

      // 9. Iconos Font Awesome Solid para el navbar (IconFontCppHeaders):
      // fuente real horneada a 30px (se dibuja a 25px: downscale nitido),
      // solo los 8 glifos del dock para no inflar el atlas.
      ImFont* iconFont = nullptr;
      {
        ImFontConfig iconCfg;
        iconCfg.PixelSnapH = true;
        iconCfg.OversampleH = 2;
        iconCfg.OversampleV = 1;
        static const ImWchar kFaRanges[] = {
          0xf5fd, 0xf5fd, // LAYER_GROUP (ClickGUI)
          0xf002, 0xf002, // MAGNIFYING_GLASS (Buscar)
          0xf084, 0xf084, // KEY (Keybinds)
          0xf0c2, 0xf0c2, // CLOUD (Configs)
          0xf53f, 0xf53f, // PALETTE (Theme)
          0xf013, 0xf013, // GEAR (Ajustes)
          0xf06e, 0xf06e, // EYE (HUD)
          0xf011, 0xf011, // POWER_OFF (Salir)
          0xf11c, 0xf11c, // KEYBOARD (boton teclado esquina)
          0xf30c, 0xf30c, // UP_LONG (abrir con RSHIFT)
          0xf120, 0xf120, // TERMINAL (abrir con INSERT)
          0xf25a, 0xf25a, // HAND_POINTER (modo una pulsacion)
          0xf252, 0xf252, // HOURGLASS_HALF (modo mantener 3s)
          0xf54c, 0xf54c, // SKULL (Combat)
          0xf424, 0xf424, // UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER (mostrar todas las listas)
          0xf422, 0xf422, // DOWN_LEFT_AND_UP_RIGHT_TO_CENTER (ocultar todas)
          0xf0b2, 0xf0b2, // ARROWS_UP_DOWN_LEFT_RIGHT (MOVER HUD del navbar)
          0xf70c, 0xf70c, // PERSON_RUNNING (Movement)
          0xf007, 0xf007, // USER (Player)
          0xf0ac, 0xf0ac, // GLOBE (World)
          0xf466, 0xf466, // BOX (Misc)
          0xf0c9, 0xf0c9, // BARS (Presets del modal Keybinds)
          0xf0e2, 0xf0e2, // ARROW_ROTATE_LEFT (Restore defaults)
          0xf0b0, 0xf0b0, // FILTER (filtros del buscador)
          0xf00c, 0xf00c, // CHECK (casillas de los filtros)
          0xf625, 0xf625, // GAUGE_HIGH (FPS de la barra superior)
          0xf005, 0xf005, // STAR (estrella del watermark del HUD)
          0xf1eb, 0xf1eb, // WIFI (Ping de la barra superior)
          0xf1b2, 0xf1b2, // CUBE (version del cliente en la barra superior)
          0xf07b, 0xf07b, // FOLDER (filas de archivos del Config Manager)
          0xf019, 0xf019, // DOWNLOAD (Cargar/Recargar de las filas)
          0xf0c7, 0xf0c7, // FLOPPY_DISK (guardar)
          0xf028, 0xf028, // VOLUME_HIGH (seccion Audio de Ajustes)
          0xf2d2, 0xf2d2, // WINDOW_RESTORE (pagina Ventana del Theme Studio)
          0xf72b, 0xf72b, // WAND_SPARKLES (pagina Efectos del Theme Studio)
          0xf021, 0xf021, // ARROWS_ROTATE (pagina Movimiento del Theme Studio)
          0xf29a, 0xf29a, // UNIVERSAL_ACCESS (pagina Accesibilidad del Theme Studio)
          0xf071, 0xf071, // TRIANGLE_EXCLAMATION (notificacion de aviso)
          0xf057, 0xf057, // CIRCLE_XMARK (notificacion de error)
          0xf05e, 0xf05e, // BAN (notificacion desactivado)
          0xf05a, 0xf05a, // CIRCLE_INFO (notificacion informativa)
          0xf060, 0xf060, // ARROW_LEFT (paginacion de las listas: pagina anterior)
          0xf061, 0xf061, // ARROW_RIGHT (paginacion de las listas: pagina siguiente)
          0xf043, 0xf043, // DROPLET (pagina Degradado del Theme Studio)
          0xf185, 0xf185, // SUN (Button Group de apariencia: modo claro)
          0xf186, 0xf186, // MOON (Button Group de apariencia: modo oscuro)
          0xf042, 0xf042, // CIRCLE_HALF_STROKE (Button Group de apariencia: modo negro)
          0xf0f3, 0xf0f3, // BELL (Notificaciones)
          0xf017, 0xf017, // CLOCK (Dynamic Island time)
          0xf054, 0xf054, // CHEVRON_RIGHT (flecha de configuracion)
          0xf1de, 0xf1de, // SLIDERS (ajustes de la isla)
          0xf46b, 0xf46b, // CAPSULES (isla dinamica)
          0xf03d, 0xf03d, // VIDEO (Cloud Rewind)
          0xf04b, 0xf04b, // PLAY (reproductor de Cloud Rewind)
          0xf04d, 0xf04d, // STOP (parar grabacion)
          0xf030, 0xf030, // CAMERA (screenshots)
          0xf111, 0xf111, // CIRCLE (punto REC)
          0xf1da, 0xf1da, // CLOCK_ROTATE_LEFT (historial de clips)
          0xf0dc, 0xf0dc, // SORT (orden de la lista)
          0xf07c, 0xf07c, // FOLDER_OPEN (reveal en carpeta)
          0xf0c5, 0xf0c5, // COPY (copiar ruta)
          0xf08e, 0xf08e, // ARROW_UP_RIGHT_FROM_SQUARE (abrir externo)
          0xf1f8, 0xf1f8, // TRASH_CAN (borrar clip)
          0,
        };
        const std::string faPath = FaFontPath();
        if (!faPath.empty()) {
          iconFont = io.Fonts->AddFontFromFileTTF(faPath.c_str(), 30.0f, &iconCfg, kFaRanges);
        }
        Render::SetIconFont(iconFont);
      }
    }
    ImGui_ImplWin32_InitForOpenGL(g_hwnd);
    ImGui_ImplOpenGL2_Init();
    oWndProc = (WNDPROC)SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)HookedWndProc);
    s_origWndProcAtInstall = oWndProc;   // el unico proc al que se puede volver
    g_init = true;
  } else if (curHwnd != g_hwnd) {
    // El HWND cambio (por ejemplo al alternar a pantalla completa F11 o recreacion de ventana LWJGL)
    if (g_hwnd && oWndProc) {
      SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
    }
    g_hwnd = curHwnd;
    oWndProc = (WNDPROC)SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)HookedWndProc);
    s_origWndProcAtInstall = oWndProc;   // ventana nueva, original nuevo
    ImGui_ImplWin32_Shutdown();
    ImGui_ImplWin32_InitForOpenGL(g_hwnd);
  } else {
    // REENGANCHE SIN CICLOS (2026-09-23)
    // Antes: si el proc actual no era el nuestro, se ADOPTABA como "original"
    // y se reinstalaba el nuestro. Con un overlay que subclasea la misma
    // ventana (Overwolf: owe-client-x64.dll) eso cierra un ciclo perfecto —
    // nosotros -> overlay -> (su "original" ya era nosotros) -> nosotros...
    // — y cada vuelta reejecuta el WndProc completo hasta agotar la pila
    // (minidumps: 0xC000041D / 0x80000001, rsp == base del stack).
    // Ahora solo se reengancha si la ventana volvio al proc que tenia ANTES
    // del primer enganche (LWJGL restableciendolo al cambiar resolucion o modo
    // de video). Si el proc es de otro (un overlay que subclaseo DESPUES de
    // nosotros) NO se toca: nuestro hook sigue dentro de la cadena y los
    // mensajes nos llegan igual, sin adoptar nada.
    WNDPROC curProc = (WNDPROC)GetWindowLongPtrA(g_hwnd, GWLP_WNDPROC);
    if (curProc == s_origWndProcAtInstall && curProc != (WNDPROC)HookedWndProc) {
      SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)HookedWndProc);
    }
  }

  if (g_init) {
    // Sincronizar tamano de pantalla exacto en tiempo real (esencial para pantalla completa F11)
    RECT clientRect = { 0, 0, 0, 0 };
    GetClientRect(g_hwnd, &clientRect);
    int clientW = clientRect.right - clientRect.left;
    int clientH = clientRect.bottom - clientRect.top;
    if (clientW > 0 && clientH > 0) {
      ImGui::GetIO().DisplaySize = ImVec2((float)clientW, (float)clientH);
    }

    // Modo T("mantener 3s"): el WndProc solo ve el keydown inicial, asi que el
    // temporizador se sondea por frame con la tecla fisicamente abajo.
    {
      Settings& st = Client::Get().settings;
      if (st.menuOpenMode == 1 && !st.menuOpen) {
        const int mk = st.menuKey ? st.menuKey : VK_RSHIFT;
        const bool down = (GetAsyncKeyState(mk) & 0x8000) != 0;
        static ULONGLONG s_holdStart = 0;
        const ULONGLONG now = GetTickCount64();
        if (down) {
          if (s_holdStart == 0) {
            s_holdStart = now;
          } else if (now - s_holdStart >= 3000ULL) {
            // Igual que el toggle: nada si Minecraft tiene GUI propia.
            if (!JNI::IsInGui()) Client::Get().SetMenuOpen(true);
            s_holdStart = 0;
          }
        } else {
          s_holdStart = 0;
        }
      }
    }

    // Preservar estado completo de OpenGL de Minecraft/OptiFine
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glPushMatrix();

    // Capturar el frame del juego para el blur del menu dentro del bloque OpenGL limpio
    CaptureBackdrop();

    // Desvincular shaders GLSL y VBOs de Minecraft para que ImGui dibuje correctamente en pantalla completa
    typedef void (APIENTRY *PFNGLUSEPROGRAMPROC)(GLuint);
    static PFNGLUSEPROGRAMPROC pfnGlUseProgram = (PFNGLUSEPROGRAMPROC)wglGetProcAddress("glUseProgram");
    GLint lastProgram = 0;
    if (pfnGlUseProgram) {
      glGetIntegerv(0x8B8D /* GL_CURRENT_PROGRAM */, &lastProgram);
      if (lastProgram != 0) {
        pfnGlUseProgram(0);
      }
    }

    typedef void (APIENTRY *PFNGLBINDBUFFERPROC)(GLenum, GLuint);
    static PFNGLBINDBUFFERPROC pfnGlBindBuffer = (PFNGLBINDBUFFERPROC)wglGetProcAddress("glBindBuffer");
    GLint lastArrayBuffer = 0, lastElementBuffer = 0;
    if (pfnGlBindBuffer) {
      glGetIntegerv(0x8894 /* GL_ARRAY_BUFFER_BINDING */, &lastArrayBuffer);
      glGetIntegerv(0x8895 /* GL_ELEMENT_ARRAY_BUFFER_BINDING */, &lastElementBuffer);
      if (lastArrayBuffer != 0) pfnGlBindBuffer(0x8894, 0);
      if (lastElementBuffer != 0) pfnGlBindBuffer(0x8895, 0);
    }

    auto& settings = Client::Get().settings;

    // Al ABRIR el menu: soltar todas las teclas que el juego tenia presionadas
    // (WM_KEYUP sinteticos para cada VK activo). Sin esto, si el jugador iba
    // caminando con W y abre el menu, LWJGL sigue creyendo que W esta abajo
    // (el keydown ya llego antes del bloqueo) y el personaje T("anda solo").
    // Combinado con el keyup REAL que ahora si pasa en HookedWndProc, el
    // movimiento se corta al instante y al soltar la tecla fisica.
    {
      static bool s_wasOpen = false;
      if (settings.menuOpen && !s_wasOpen && g_hwnd) {
        for (UINT vk = 0x04; vk < 0xFF; ++vk) {
          if ((GetAsyncKeyState((int)vk) & 0x8000) != 0) {
            const UINT scan = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
            PostMessageA(g_hwnd, WM_KEYUP, (WPARAM)vk,
                         (LPARAM)((1u << 30) | (1u << 31) | (scan << 16) | 1u));
          }
        }
      }
      s_wasOpen = settings.menuOpen;
    }

    // Congelacion de camara POR FRAME: Minecraft re-captura el raton al inicio
    // de cada frame (runTick) y aplica los deltas en updateCameraAndRender.
    // Liberar + drenar aqui (hilo de render) reduce la ventana de fuga a menos
    // de un frame, y el cero de los acumuladores dx/dy de LWJGL la elimina.
    if (settings.menuOpen) {
      ClipCursor(nullptr);
      JNI::SetMouseGrabbed(false);
      JNI::DrainMouseDeltas();
      // El cursor del SO fuera de la ecuacion: LWJGL lo re-muestra cada vez que
      // alterna grab/ungrab. Re-ocultarlo por frame es barato e idempotente;
      // ImGui dibuja el unico puntero visible (el estilizado).
      while (ShowCursor(FALSE) >= 0) {}
    }

    // Coste de NUESTRO frame (de NewFrame a RenderDrawData): si la UI se come
    // decenas de ms, el bajon de FPS del menu queda medido, no supuesto.
    const ULONGLONG ui0 = GetTickCount64();
    ImGui_ImplOpenGL2_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // Boton del raton "pegado": los WM_LBUTTONUP / WM_RBUTTONUP se pueden perder
    // (un overlay que subclasea la ventana y no devuelve el mensaje, soltar el
    // boton fuera de ella, Alt+Tab en pleno clic). Cuando eso pasa, el estado
    // fisico de Util/MouseInput y el de ImGui se quedan PULSADOS para siempre:
    // ImGui sigue arrastrando la lista indefinidamente y la lista que quede
    // debajo no vuelve a desplegar sus modulos.
    //
    // CAUSA REAL del "no clickea al mantener" (2026-09-23): GetAsyncKeyState NO
    // distingue el clic fisico del inyectado (SendInput mueve el mismo estado,
    // como documenta Util/MouseInput.h). El autoclicker inyecta su LEFTUP en
    // cada ciclo, asi que el sondeo decia "suelto" -durante 20..60 ms por clic-
    // mientras el usuario seguia manteniendo el boton: esta reconciliacion
    // borraba el estado FISICO y LeftClicker/AutoClickerV2 se apagaban solos
    // (Hold to Click) hasta volver a pulsar. El parpadeo dependia del azar entre
    // el UP inyectado y el frame, de ahi el "a veces si, a veces no".
    // Arreglo: reconciliar SOLO cuando no hay inyeccion reciente; ahi el sondeo
    // del SO vuelve a ser una prueba valida de boton perdido.
    {
      const bool liveLeft = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
      const bool liveRight = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
      const bool leftPollTrustworthy = !MouseInput::InjectedLeftRecently(kStuckInjectGraceMs);
      if (leftPollTrustworthy && MouseInput::PhysicalLeftDown() && !liveLeft) {
        MouseInput::ClearPhysical();   // el estado del proyecto tambien resincroniza
        Diag::MarkStuck();
      }
      if (leftPollTrustworthy && ImGui::IsMouseDown(ImGuiMouseButton_Left) && !liveLeft) {
        ImGui::GetIO().MouseDown[ImGuiMouseButton_Left] = false;
        ImGui::GetIO().MouseDownDuration[ImGuiMouseButton_Left] = -1.0f;
        Diag::MarkStuck();
      }
      if (ImGui::IsMouseDown(ImGuiMouseButton_Right) && !liveRight) {
        ImGui::GetIO().MouseDown[ImGuiMouseButton_Right] = false;
        ImGui::GetIO().MouseDownDuration[ImGuiMouseButton_Right] = -1.0f;
        Diag::MarkStuck();
      }
    }

    // Estadisticas vivas (FPS, bloques/s, ping y nombre) que alimentan la barra
    // superior del menu. Se leen una vez por frame: FPS del propio bucle de
    // render, BPS del delta de posicion y ping/nombre por JNI (best-effort).
    Stats::Update(settings);

    // Control del cursor: solo el puntero dibujado por ImGui (el del SO queda
    // oculto por SetMenuOpen + WM_SETCURSOR). Nunca dos cursores a la vez.
    const bool sheetOpen = Render::DynamicIsland::IsSheetOpen() || Render::MusicPlayer::IsSheetOpen();
    ImGui::GetIO().MouseDrawCursor = settings.menuOpen || sheetOpen;

    static bool s_lastSheetOpen = false;
    if (sheetOpen != s_lastSheetOpen) {
      s_lastSheetOpen = sheetOpen;
      if (sheetOpen) {
        if (!settings.menuOpen) {
          ClipCursor(nullptr);
          ReleaseCapture();
          JNI::SetMouseFrozen(true);
          while (ShowCursor(FALSE) >= 0);
          JNI::SetMouseGrabbed(false);
        }
      } else {
        if (!settings.menuOpen) {
          ReleaseCapture();
          ClipCursor(nullptr);
          JNI::SetMouseFrozen(false);
          while (ShowCursor(TRUE) < 0);
          JNI::DrainMouseDeltas();
          if (!JNI::IsInGui()) {
            JNI::SetMouseGrabbed(true);
          }
        }
      }
    }
    if (sheetOpen && !settings.menuOpen) {
      JNI::DrainMouseDeltas();
    }

    const float dtHook = (float)(ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f);
    InspectItem::Update(settings, dtHook);

    // 1) Si el menú está abierto, dibujar primero el telón de fondo (scrim + haze + blur)
    //    para que el HUD se dibuje por encima del scrim y quede nítido y brillante como en preview.html.
    if (settings.menuOpen) {
      DrawMenuBackdrop(settings);
    }

    // 2) Dibujar siempre el HUD (Watermark, ArrayList, InfoHUD, Keystrokes, Reticle, Toasts)
    HUD::Draw(settings);
    // Modulos VISUAL con HUD propio (CoordsHUD, Watermark): mismo draw list,
    // justo despues del HUD del cliente.
    HUD::DrawVisualModules(settings);

    // CLOUD MUSIC: sondeo del motor (fin de pista) + tarjeta flotante del
    // reproductor. Va con el HUD: sobre el telon y bajo las ventanas del menu.
    Render::MusicPlayer::DrawWidget(settings,
        (float)(ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f),
        ImGui::GetIO().DisplaySize);

    // =======================================================================
    //  (2026-09-23) El pase 3D con el renderer del JUEGO se RETIRA
    // =======================================================================
    // Intento anterior: re-invocar `RenderManager.renderEntityStatic` desde este
    // hook para dibujar el modelo real del jugador con GL_POLYGON_OFFSET_FILL.
    // CRASHEABA Minecraft, y por diseno, no por un detalle:
    //  1) `RenderManager.renderEntity` envuelve `doRender` en un try/catch que
    //     re-lanza la excepcion como REPORTED EXCEPTION ("Rendering entity in
    //     world"): cualquier fallo minimo del renderer (estado GL, textura,
    //     modelo) no se ignora, se convierte en crash report.
    //  2) El renderer vanilla usa `GlStateManager`, que CACHEA el estado GL
    //     (matrixMode, blend, lighting, texture, color). Al tocar GL a mano
    //     (glMatrixMode/glPushMatrix/glPolygonOffset...) el cache queda
    //     desincronizado: el juego cree que el estado es uno y el driver tiene
    //     otro, asi que un `glLoadIdentity` posterior acaba en la matriz
    //     equivocada (matrices basura -> crash/artefactos).
    //  3) Ademas `setupCameraTransform` (privado) asume que hay mundo + jugador:
    //     en el menu o durante la carga lanza NPE.
    // No se re-invoca el renderer del juego desde este hook (ver nota anterior).

    // 3) Dibujar ventanas, announce bar y taskbar del menu si esta activo
    if (settings.menuOpen) {
      Diag::MarkDraw();
      DrawMenu(settings);
    }

    // 3b) Sheet lateral izquierda de Dynamic Island
    {
      const float dtFrame = (float)(ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f);
      Render::DynamicIsland::DrawSheet(settings, dtFrame, ImGui::GetIO().DisplaySize);
    }

    // 3c) CLOUD MUSIC: modal de reproduccion y sheet de ajustes visuales.
    {
      const float dtFrame = (float)(ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f);
      Render::MusicPlayer::DrawModal(settings, dtFrame, ImGui::GetIO().DisplaySize);
      Render::MusicPlayer::DrawSheet(settings, dtFrame, ImGui::GetIO().DisplaySize);
    }

    // Quien tiene el teclado ahora mismo, para el bucle de modulos (otro hilo):
    //  - uiTextInput : un campo de texto del menu tiene el foco.
    //  - uiKeyCapture: el modal de Keybinds espera una tecla ("Press key...").
    // Con cualquiera activo, pulsar una tecla NO activa ni desactiva modulos:
    // la tecla pertenece a lo que el usuario esta escribiendo o asignando.
    {
      auto& client = Client::Get();
      client.uiTextInput = (settings.menuOpen || Render::DynamicIsland::IsSheetOpen() || Render::MusicPlayer::IsSheetOpen()) && ImGui::GetIO().WantTextInput;
      client.uiKeyCapture = settings.menuOpen && IsCapturingKeybind();
    }

    ImGui::Render();
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
    // Cloud Rewind: captura del frame presentado (hilo de render, GL vivo).
    // En mantenimiento NO se captura nada (la funcion esta deshabilitada).
    if (!Rewind::IsInMaintenance()) {
      Rewind::OnFrame(settings,
          (float)(ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f));
    }
    Diag::MarkSwapCost((float)(GetTickCount64() - ui0));

    // Segundo drenado del frame, justo antes de presentar: los deltas que
    // Minecraft lea al comienzo del siguiente frame seran ~0.
    if (settings.menuOpen || Render::DynamicIsland::IsSheetOpen() || Render::MusicPlayer::IsSheetOpen()) {
      JNI::DrainMouseDeltas();
    }

    // Restaurar buffers y shaders de Minecraft
    if (pfnGlBindBuffer) {
      if (lastArrayBuffer != 0) pfnGlBindBuffer(0x8894, lastArrayBuffer);
      if (lastElementBuffer != 0) pfnGlBindBuffer(0x8895, lastElementBuffer);
    }
    if (pfnGlUseProgram && lastProgram != 0) {
      pfnGlUseProgram(lastProgram);
    }

    // Restaurar matrices y estados de OpenGL
    glPopMatrix();
    glPopAttrib();

    // Chams: soltar el offset del pase y refrescar la cache de skins de
    // jugadores (una sola lectura JNI por frame, fuera del hook de GL).
    Chams::FrameEnd();
  }

  return oSwapBuffers(hdc);
}

// ===========================================================================
//  Chams (port 1:1 de SlinkyFX `chams`)
// ===========================================================================
// Slinky engancha el render de la entidad viva: si el modulo esta activo y la
// entidad pasa el filtro, activa GL_POLYGON_OFFSET_FILL + glPolygonOffset(
// 1, -3000000) mientras el juego dibuja el modelo, de modo que el CUERPO real
// se ve a traves de los bloques. El filtro usa la MISMA mascara que su
// Player ESP (skip = hide_friendlies*5 + 2: 2 = bot SIEMPRE, 1|4 = amigo con
// hide_friendlies).
//
// Cloud Client no puede re-invocar el renderer de Java (ver la nota del pase 3D
// retirado mas arriba), asi que reproduce el MISMO efecto enganchando
// glBindTexture: al bindear la skin de un jugador por la ruta de render se
// arma el offset hasta el siguiente bind ajeno o el fin de frame. La cache de
// skins se refresca en FrameEnd (1 vez cada 250 ms): NUNCA se llama a JNI
// dentro del hook de GL.
namespace Chams {
using BindTextureFn = void(APIENTRY*)(GLenum, GLuint);
static BindTextureFn oBindTexture = nullptr;

struct SkinEntry { GLuint tex; bool friendly; bool bot; };
static std::vector<SkinEntry> s_skins;
static ULONGLONG s_stamp = 0;
static bool s_armed = false;
static ULONGLONG s_since = 0;
static DWORD s_renderThread = 0;
static bool s_inGui = false;

static void Release() {
  if (!s_armed) return;
  s_armed = false;
  glPolygonOffset(1.0f, 0.0f);
  glDisable(GL_POLYGON_OFFSET_FILL);
}

static void Arm() {
  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(1.0f, -3000000.0f);
  s_armed = true;
  s_since = GetTickCount64();
}

// Cache de skins cada 250 ms (las skins no cambian por frame). Slinky actua por
// evento de render, sin rango: 256 cubre la lista de jugadores cargada.
static void RefreshSkins() {
  const Settings& s = Client::Get().settings;
  if (!s.chamsEnabled) { s_skins.clear(); return; }
  const ULONGLONG now = GetTickCount64();
  if (now - s_stamp < 250) return;
  s_stamp = now;
  JNI::EspPlayerInfo players[100];
  for (int i = 0; i < 100; ++i) players[i].dist = -1.0;
  JNI::GetEspPlayers(players, 100, 256.0f, true, false);
  s_skins.clear();
  for (int i = 0; i < 100 && players[i].dist >= 0.0; ++i) {
    if (players[i].skinTex <= 0) continue;
    SkinEntry e;
    e.tex = (GLuint)players[i].skinTex;
    e.friendly = players[i].friendly;
    e.bot = players[i].bot;
    s_skins.push_back(e);
  }
}

static void APIENTRY HookedBindTexture(GLenum target, GLuint texture) {
  const Settings& s = Client::Get().settings;
  const bool onRenderThread = (s_renderThread == 0 || s_renderThread == GetCurrentThreadId());
  if (s.chamsEnabled && onRenderThread && target == GL_TEXTURE_2D) {
    // Red de seguridad: el offset nunca queda colgado mas de un frame.
    if (s_armed && GetTickCount64() - s_since > 250) Release();
    const SkinEntry* hit = nullptr;
    if (texture != 0 && !s_skins.empty()) {
      for (std::size_t k = 0; k < s_skins.size(); ++k) {
        if (s_skins[k].tex == texture) { hit = &s_skins[k]; break; }
      }
    }
    if (hit) {
      // Misma mascara que Slinky: bot siempre; amigo solo con hide_friendlies.
      const bool hide = SlinkyVisual::GetBool("chams", "hide_friendlies");
      const bool skip = hit->bot || (hide && hit->friendly);
      if (!skip && !s_inGui && !s.menuOpen) Arm();
      else if (s_armed) Release();
    } else if (s_armed) {
      Release();   // fin del modelo del jugador (etiqueta, armadura, mundo...)
    }
  } else if (s_armed) {
    Release();
  }
  if (oBindTexture) oBindTexture(target, texture);
}

void FrameEnd() {
  s_renderThread = GetCurrentThreadId();
  Release();
  s_inGui = JNI::IsInGui();
  RefreshSkins();
}
}  // namespace Chams

// ===========================================================================
bool IsMenuWanted() { return Client::Get().settings.menuOpen; }

bool InstallHooks() {
  if (g_hooked) return true;
  if (MH_Initialize() != MH_OK) return false;

  HMODULE gl = GetModuleHandleA("opengl32.dll");
  if (!gl) gl = LoadLibraryA("opengl32.dll");
  void* target = (void*)GetProcAddress(gl, "wglSwapBuffers");
  if (!target) return false;

  if (MH_CreateHook(target, (void*)HookedSwapBuffers, (void**)&oSwapBuffers) != MH_OK)
    return false;
  if (MH_EnableHook(target) != MH_OK) return false;

  // Chams (SlinkyFX): glBindTexture de opengl32 (funcion GL 1.1: LWJGL la
  // resuelve por export del modulo, no por wglGetProcAddress). Segun el driver,
  // wglGetProcAddress puede devolver una direccion propia del ICD: se enganchan
  // las DOS rutas si son distintas. Si alguna falla, el modulo queda inerte.
  {
    HMODULE glMod = GetModuleHandleA("opengl32.dll");
    if (!glMod) glMod = LoadLibraryA("opengl32.dll");
    typedef void* (WINAPI* GetProcAddrWGLFn)(LPCSTR);
    GetProcAddrWGLFn wglGPA = nullptr;
    if (glMod) wglGPA = (GetProcAddrWGLFn)GetProcAddress(glMod, "wglGetProcAddress");
    void* exportAddr = glMod ? (void*)GetProcAddress(glMod, "glBindTexture") : nullptr;
    if (exportAddr && MH_CreateHook(exportAddr, (void*)Chams::HookedBindTexture,
                                    (void**)&Chams::oBindTexture) == MH_OK) {
      MH_EnableHook(exportAddr);
    }
    if (wglGPA) {
      void* icdAddr = wglGPA("glBindTexture");
      if (icdAddr && icdAddr != exportAddr) {
        void* orig2 = nullptr;
        if (MH_CreateHook(icdAddr, (void*)Chams::HookedBindTexture, &orig2) == MH_OK) {
          MH_EnableHook(icdAddr);
          // El hook del ICD manda (es el que usa el juego): su original
          // sustituye al de opengl32 si este no se instalo.
          if (orig2 && !Chams::oBindTexture) Chams::oBindTexture = (Chams::BindTextureFn)orig2;
        }
      }
    }
  }

  // Matrices reales del mundo (best-effort: si los nativos de LWJGL todavia no
  // estan cargados, el propio swap reintenta cada 2 s).
  CapTryInstall();

  g_hooked = true;
  return true;
}

void RemoveHooks() {
  if (!g_hooked) return;

  // Restaurar WndProc de la ventana original antes de destruir MinHook
  if (g_hwnd && oWndProc) {
    SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
    oWndProc = nullptr;
  }

  MH_DisableHook(MH_ALL_HOOKS);
  MH_Uninitialize();

  // El trampolin de la captura deja de ser valido al desinicializar MinHook: el
  // gancho ya esta desactivado, asi que nadie mas entra por ahi.
  s_oNglOrtho = nullptr;
  s_nglOrthoTarget = nullptr;
  s_capHooked = false;
  s_capValid = false;

  // Liberar texturas del blur (captura + cadena FBO + grano)
  if (s_bdTex) { glDeleteTextures(1, &s_bdTex); s_bdTex = 0; }
  if (s_blurA) { glDeleteTextures(1, &s_blurA); s_blurA = 0; }
  if (s_blurB) { glDeleteTextures(1, &s_blurB); s_blurB = 0; }
  if (s_noiseTex) { glDeleteTextures(1, &s_noiseTex); s_noiseTex = 0; }
  if (s_fbo && p_DelFBO) { p_DelFBO(1, &s_fbo); s_fbo = 0; }
  s_blurOut = 0;
  s_bdW = s_bdH = 0;
  s_blurW = s_blurH = 0;

  // Limpieza completa de ImGui
  if (g_init) {
    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    g_init = false;
  }

  g_hooked = false;
}

} // namespace Render
