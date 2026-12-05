#include "Modules/Modules.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "Util/Random.h"
#include "JNI_Bridge.h"
#include <windows.h>

namespace Modules {

namespace FastPlace {
void Update(const Settings& s) {
  if (!s.fastPlaceEnabled) return;
  if (s.menuOpen || JNI::IsInGui()) return;

  // Modifica el delay interno de Minecraft para colocacion rapida
  JNI::SetRightClickDelay(s.fastPlaceDelay);
}
} // namespace FastPlace

namespace RightClicker {
void Update(const Settings& s) {
  if (!s.rightClickerEnabled) return;
  if (s.menuOpen || JNI::IsInGui()) return;

  bool rDown = MouseInput::RightDown();
  if (!rDown) return;

  static ULONGLONG nextClick = 0;
  ULONGLONG now = GetTickCount64();
  if (now < nextClick) return;

  // Enviar clic derecho (marcado: es input nuestro, no del usuario).
  INPUT in[2] = {};
  in[0].type = INPUT_MOUSE;
  in[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
  in[0].mi.dwExtraInfo = MouseInput::Tag();
  in[1].type = INPUT_MOUSE;
  in[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
  in[1].mi.dwExtraInfo = MouseInput::Tag();
  SendInput(2, in, sizeof(INPUT));

  float cps = s.rightCps;
  if (cps < 1.0f) cps = 1.0f;
  float interval = 1000.0f / cps;
  interval = Random::Humanized(interval, interval * 0.10f);
  nextClick = now + (ULONGLONG)interval;
}
} // namespace RightClicker

} // namespace Modules
