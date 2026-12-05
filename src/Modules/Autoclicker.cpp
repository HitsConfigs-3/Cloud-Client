#include "Modules/Modules.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "Util/Random.h"
#include "JNI_Bridge.h"
#include <windows.h>
#include <string>

namespace Modules::Autoclicker {

static bool IsMinecraftFocused() {
  HWND fg = GetForegroundWindow();
  if (!fg) return false;
  char cls[256] = {}, title[256] = {};
  GetClassNameA(fg, cls, sizeof(cls));
  GetWindowTextA(fg, title, sizeof(title));
  std::string t = title;
  if (std::string(cls).find("LWJGL") != std::string::npos) return true;
  if (std::string(cls).find("GLFW") != std::string::npos) return true;
  if (t.find("Minecraft") != std::string::npos) return true;
  return false;
}

// Estados del clic humano
enum ClickState {
  STATE_IDLE,
  STATE_HELD,
  STATE_RELEASED
};

static ClickState s_clickState = STATE_IDLE;
static ULONGLONG s_stateTimer = 0;
static ULONGLONG s_pressStartTime = 0;

static void SendMouseDown() {
  INPUT in = {};
  in.type = INPUT_MOUSE;
  in.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
  // Firma + registro: sin la firma el WndProc tomaria este clic por FISICO y el
  // estado del usuario quedaria falseado (ver Util/MouseInput.h).
  in.mi.dwExtraInfo = MouseInput::Tag();
  SendInput(1, &in, sizeof(INPUT));
  MouseInput::NoteLeftClick();
  MouseInput::NoteInjectedLeftEvent(true);
}

static void SendMouseUp() {
  INPUT in = {};
  in.type = INPUT_MOUSE;
  in.mi.dwFlags = MOUSEEVENTF_LEFTUP;
  in.mi.dwExtraInfo = MouseInput::Tag();
  SendInput(1, &in, sizeof(INPUT));
  MouseInput::NoteInjectedLeftEvent(false);
}

void Update(const Settings& s) {
  if (!s.autoclickerEnabled) {
    if (s_clickState == STATE_HELD) {
      SendMouseUp();
      s_clickState = STATE_IDLE;
    }
    return;
  }

  // Comprobar que Minecraft sea la ventana activa y el menu no este abierto
  if (s.menuOpen) return;
  if (!IsMinecraftFocused()) return;

  // Comprobar si el usuario esta en un inventario o chat de Minecraft
  if (s.inventoryCheck && JNI::IsInGui()) {
    if (s_clickState == STATE_HELD) {
      SendMouseUp();
      s_clickState = STATE_IDLE;
    }
    return;
  }

  bool isLButtonDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
  ULONGLONG now = GetTickCount64();

  if (!isLButtonDown) {
    if (s_clickState == STATE_HELD) {
      SendMouseUp();
    }
    s_clickState = STATE_IDLE;
    s_stateTimer = 0;
    s_pressStartTime = 0;
    return;
  }

  if (s_pressStartTime == 0) {
    s_pressStartTime = now;
  }

  // Heuristica de Minado (Break Blocks):
  // Si el usuario mantiene pulsado mas de 350ms seguidos, deja de autoclickear
  // y mantiene el clic presionado para no interrumpir el progreso de picar bloques.
  if (s.breakBlocks && (now - s_pressStartTime > 380)) {
    if (s_clickState != STATE_HELD) {
      SendMouseDown();
      s_clickState = STATE_HELD;
    }
    return;
  }

  // Maquina de estados para humanizar el clic (Hold Time 40-75ms + Release Time)
  switch (s_clickState) {
  case STATE_IDLE: {
    // Iniciar clic
    SendMouseDown();
    s_clickState = STATE_HELD;

    // Duracion aleatoria de mantener el boton presionado (42ms a 75ms)
    float holdTime = Random::Float(42.0f, 75.0f);
    s_stateTimer = now + (ULONGLONG)holdTime;

    // Jitter aleatorio leve al hacer clic
    if (s.jitter > 0) {
      INPUT mv = {};
      mv.type = INPUT_MOUSE;
      mv.mi.dwFlags = MOUSEEVENTF_MOVE;
      mv.mi.dx = Random::Int(-s.jitter, s.jitter);
      mv.mi.dy = Random::Int(-s.jitter, s.jitter);
      SendInput(1, &mv, sizeof(INPUT));
    }
    break;
  }

  case STATE_HELD: {
    // Si ya expiro el tiempo de pulsacion, soltar boton
    if (now >= s_stateTimer) {
      SendMouseUp();
      s_clickState = STATE_RELEASED;

      // Calcular tiempo de espera hasta el proximo clic segun CPS
      float targetCps = Random::Float(s.minCps, s.maxCps);
      if (targetCps < 1.0f) targetCps = 1.0f;
      if (targetCps > 25.0f) targetCps = 25.0f;

      float totalCycle = 1000.0f / targetCps;
      float releaseDelay = totalCycle - 55.0f; // Tiempo restante
      if (releaseDelay < 15.0f) releaseDelay = 15.0f;

      // Variabilidad humana +/- 15%
      releaseDelay = Random::Humanized(releaseDelay, releaseDelay * 0.15f);
      s_stateTimer = now + (ULONGLONG)releaseDelay;
    }
    break;
  }

  case STATE_RELEASED: {
    // Si ya expiro el tiempo de descanso, pasar a IDLE para disparar el siguiente
    if (now >= s_stateTimer) {
      s_clickState = STATE_IDLE;
    }
    break;
  }
  }
}

} // namespace Modules::Autoclicker
