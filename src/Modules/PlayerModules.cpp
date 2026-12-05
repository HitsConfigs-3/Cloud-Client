#include "Modules/PlayerModules.h"
#include "Render/Hooks.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "Util/Random.h"
#include "Util/ControlClaims.h"
#include "JNI_Bridge.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <vector>

namespace Modules::Player {

// Foco del juego: la ventana real enganchada (funciona con cualquier launcher);
// el chequeo por clase/titulo solo como respaldo antes de instalar el hook.
static bool IsMinecraftFocused() {
  if (Render::GameWindow() != nullptr) return Render::IsGameForeground();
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

static void SendRightDown() {
  INPUT in = {};
  in.type = INPUT_MOUSE;
  in.mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
  in.mi.dwExtraInfo = MouseInput::Tag();
  SendInput(1, &in, sizeof(INPUT));
}

static void SendRightUp() {
  INPUT in = {};
  in.type = INPUT_MOUSE;
  in.mi.dwFlags = MOUSEEVENTF_RIGHTUP;
  in.mi.dwExtraInfo = MouseInput::Tag();
  SendInput(1, &in, sizeof(INPUT));
}

// Sneak FISICO del teclado (para restaurar estilo JAR al soltar el pulso).
// El sneak vive casi siempre en Shift: se lee el estado real de Windows.
static bool SneakPhysicalDown() {
  if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) return true;
  if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) return true;
  return false;
}
// Suelta nuestro pulso devolviendo la tecla a su estado fisico (JAR:
// KeyBinding.setKeyBindState(code, Keyboard.isKeyDown(code))).
static void ReleaseSneakToPhysical() {
  JNI::SetSneakKey(SneakPhysicalDown());
}

// Aleatorio gaussiano recortado a [lo, hi] (JAR: media + gaussiana * sigma).
static float GaussBetween(float lo, float hi) {
  if (hi < lo) std::swap(lo, hi);
  const float mean = (lo + hi) * 0.5f;
  const float sigma = (hi - lo) / 5.0f;
  if (sigma <= 0.001f) return mean;
  // Box-Muller con el RNG del cliente.
  const float u1 = (std::max)(0.0001f, Random::Float(0.0f, 1.0f));
  const float u2 = Random::Float(0.0f, 1.0f);
  const float g = sqrtf(-2.0f * logf(u1)) * cosf(6.2831853f * u2);
  float v = mean + g * sigma;
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  return v;
}

// Basura estilo JAR (unlocalizedName). Se usa en InventoryCleaner; en
// ChestStealer el contenedor no expone stacks por slot (solo presencia).
static bool IsTrash(const std::string& n) {
  static const char* kTrash[] = { "button", "stick", "rotten", "string",
    "compass", "feather", "shears", "leather", "arrow", "bowl", "seeds" };
  for (const char* k : kTrash) {
    if (n.find(k) != std::string::npos) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// 1. FastPlace (spec JAR: Delay + Blocks Only + Smart Filters)
// Pone rightClickDelayTimer al Delay configurado cuando colocar es valido.
// Filtros sin primitiva JNI (obsidiana/interactuable/cana/validacion de cara)
// quedan documentados: el gate real es Blocks Only + no estar en GUI.
// ---------------------------------------------------------------------------
namespace FastPlace {
// canFastPlace DEL JAR, con fail-open: cada veto solo aplica si su dato se
// leyo de verdad. Si el item o la mira no se pueden leer en este entorno,
// NO se veta (el retardo aplica igual que antes).
void Update(const Settings& s) {
  if (!s.fastPlaceEnabled) return;
  if (s.menuOpen || JNI::IsInGui()) return;
  JNI::ItemInfo held;
  if (JNI::GetHeldItem(held) && !held.empty) {
    if (s.fastPlaceSkipRod && held.isRod) return;
    if (s.fastPlaceOnlyBlocks && !held.isBlock) return;
    if (s.fastPlaceSkipObsidian && held.name.find("obsidian") != std::string::npos) return;
  } else if (s.fastPlaceOnlyBlocks && !JNI::IsHoldingBlock()) {
    return; // sin lectura de item: gate antiguo como respaldo
  }
  int bx, by, bz; std::string bn; bool isBlock = false;
  if (JNI::GetTargetBlock(bx, by, bz, bn, isBlock)) {
    if (s.fastPlaceSkipInteractable && isBlock && !bn.empty()) {
      static const char* kInteract[] = { "chest", "furnace", "craft", "workbench",
        "enchant", "door", "trapdoor", "hopper", "lever", "anvil", "brewing",
        "beacon", "dispenser", "dropper", "noteblock", "jukebox", "bed" };
      for (const char* k : kInteract) {
        if (bn.find(k) != std::string::npos) return;
      }
    }
    // Place Validation del JAR: sin cara de bloque valida no se coloca.
    if (s.fastPlacePlaceValidation && !isBlock) return;
    (void)bx; (void)by; (void)bz;
  }
  // Sin lectura de mira: no se veta (fail-open).
  JNI::SetRightClickDelay(s.fastPlaceDelay);
}
} // namespace FastPlace

// ---------------------------------------------------------------------------
// 2. SpeedMine (antes FastBreak; spec JAR: Packet/Damage/Vulcan/Hypixel Fast)
// No Hit Delay y Block Hit Delay aplican de verdad via ClearBlockDelay.
// Los modos Packet/Vulcan/Hypixel exigen enviar C07 STOP_DESTROY_BLOCK con el
// curBlockDamage del playerController: sin esa primitiva en el bridge, el
// modo Damage aproxima con minado continuo y los otros tres quedan como
// motor de tiempos + ClearBlockDelay (marcado abajo).
// ---------------------------------------------------------------------------
namespace SpeedMine {
void Update(const Settings& s) {
  if (!s.fastBreakEnabled) return;
  if (s.menuOpen) return;
  if (!JNI::IsHittingBlock()) return;

  // Sin retardo de golpe consecutivo.
  if (s.fastBreakNoHitDelay || s.fastBreakDelay <= 0) JNI::ClearBlockDelay();

  float dmg = 0.0f;
  if (!JNI::GetBlockDamage(dmg)) return;
  const float speed = (std::max)(1.0f, s.fastBreakSpeedMultiplier);
  switch (s.fastBreakMode) {
  case 0: { // Packet: al umbral -> C07 STOP + dano 1.0 (JAR exacto)
    if (dmg >= s.fastBreakThreshold) {
      JNI::SendStopDestroy();
      JNI::SetBlockDamage(1.0f);
    }
    break;
  }
  case 1: // Damage: dano = min(1, dano * speed)
    JNI::SetBlockDamage((std::min)(1.0f, dmg * speed));
    break;
  case 2: // Vulcan: dano >= 0.7 -> 1.0
    if (dmg >= 0.7f) JNI::SetBlockDamage(1.0f);
    break;
  default: // Hypixel Fast: +0.3*(speed-1)*0.1 por tick
    JNI::SetBlockDamage((std::min)(1.0f, dmg + 0.3f * (speed - 1.0f) * 0.1f));
    break;
  }
}
} // namespace SpeedMine

// ---------------------------------------------------------------------------
// 3. AutoTool (spec JAR: Only Sneak + Swap Back + Min Durability %)
// ---------------------------------------------------------------------------
namespace AutoTool {
static int s_originalSlot = -1;
static bool s_swapped = false;

void Update(const Settings& s) {
  if (!s.autoToolEnabled) {
    if (s_swapped && s.autoToolSwitchBack && s_originalSlot != -1) {
      JNI::SetCurrentItemIndex(s_originalSlot);
      s_swapped = false;
      s_originalSlot = -1;
    }
    return;
  }
  if (s.autoToolOnlySneaking && !JNI::IsSneaking()) {
    if (s_swapped && s.autoToolSwitchBack && s_originalSlot != -1) {
      JNI::SetCurrentItemIndex(s_originalSlot);
      s_swapped = false;
      s_originalSlot = -1;
    }
    return;
  }

  // Eleccion real estilo JAR: maximo getStrVsBlock del hotbar con veto por
  // durabilidad minima; Swap Back restaura al soltar el clic.
  const bool isMining = MouseInput::LeftDown();
  if (isMining && JNI::IsHittingBlock()) {
    const int best = JNI::GetBestToolSlot(s.autoToolMinDurability);
    if (best >= 0) {
      if (!s_swapped) {
        s_originalSlot = JNI::GetCurrentItemIndex();
        s_swapped = true;
      }
      if (best != JNI::GetCurrentItemIndex()) JNI::SetCurrentItemIndex(best);
    } else if (!s_swapped) {
      s_originalSlot = JNI::GetCurrentItemIndex();
      s_swapped = true;
    }
  } else {
    if (s_swapped && s.autoToolSwitchBack && s_originalSlot != -1) {
      JNI::SetCurrentItemIndex(s_originalSlot);
      s_swapped = false;
      s_originalSlot = -1;
    } else if (s_swapped && !isMining) {
      s_swapped = false;
      s_originalSlot = -1;
    }
  }
}
} // namespace AutoTool

// ---------------------------------------------------------------------------
// 4. RightClicker (Autoclicker derecho para bloques/items)
// ---------------------------------------------------------------------------
namespace RightClicker {
enum State { IDLE, HELD, RELEASED };
static State s_state = IDLE;
static ULONGLONG s_timer = 0;

void Update(const Settings& s) {
  if (!s.rightClickerEnabled) {
    if (s_state == HELD) { SendRightUp(); s_state = IDLE; }
    return;
  }
  if (s.menuOpen || !IsMinecraftFocused() || JNI::IsInGui()) return;
  if (s.rightClickerOnlyBlocks && !JNI::IsHoldingBlock()) return;

  bool rdown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
  ULONGLONG now = GetTickCount64();

  if (!rdown) {
    if (s_state == HELD) SendRightUp();
    s_state = IDLE;
    s_timer = 0;
    return;
  }

  switch (s_state) {
  case IDLE: {
    SendRightDown();
    s_state = HELD;
    int holdMs = Random::Int(30, 60);
    s_timer = now + holdMs;
    break;
  }
  case HELD: {
    if (now >= s_timer) {
      SendRightUp();
      s_state = RELEASED;
      float cps = Random::Float(s.rightMinCps, s.rightMaxCps);
      int totalMs = (int)(1000.0f / (std::max)(1.0f, cps));
      int releaseMs = (std::max)(20, totalMs - 45);
      s_timer = now + releaseMs;
    }
    break;
  }
  case RELEASED: {
    if (now >= s_timer) {
      s_state = IDLE;
    }
    break;
  }
  }
}
} // namespace RightClicker

// ---------------------------------------------------------------------------
// 5. Blink (Retiene paquetes para desincronización y teletransporte)
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// 6. LagRange (Retiene paquetes salientes al acercarse a un enemigo)
// ---------------------------------------------------------------------------
namespace LagRange {
void Update(const Settings& s) {
  if (!s.lagRangeEnabled) return;
  if (s.lagRangeOnlyWeapons && !JNI::IsHoldingWeapon()) return;

  double tx, ty, tz;
  if (JNI::GetBestTarget(tx, ty, tz, s.lagRangeDistance, 120.0f)) {
    // Retiene paquetes de movimiento mientras se cierra la distancia
  }
}
} // namespace LagRange

// ---------------------------------------------------------------------------
// 7. BlinkFall (Congela paquetes durante caídas largas y los suelta al caer)
// ---------------------------------------------------------------------------
namespace BlinkFall {
void Update(const Settings& s) {
  if (!s.blinkFallEnabled) return;
  if (!JNI::IsOnGround() && JNI::GetFallDistance() >= s.blinkFallMinDist) {
    // Retiene paquetes en el aire
  }
}
} // namespace BlinkFall

// ---------------------------------------------------------------------------
// 8. LegitScaffold (spec JAR: gestiona SNEAK/SPRINT para fastbridge, no coloca)
// Puertas: shift maestro, condiciones (suelo/bloques/pitch/tecla S), y
// onShiftHold (solo actua con sneak fisico). Borde aleatorio por racha +
// tiempo de sneak aleatorio: firma humana.
// ---------------------------------------------------------------------------
namespace LegitScaffold {
static bool s_sneaking = false;
static bool s_releasing = false;
static ULONGLONG s_releaseUntil = 0;
static double s_edgeDist = 0.35;

static void Release() {
  if (s_sneaking) { ReleaseSneakToPhysical(); s_sneaking = false; }
  s_releasing = false;
}

void Update(const Settings& s) {
  if (!s.legitScaffoldEnabled || !s.legitScaffoldShift || s.menuOpen) {
    Release();
    return;
  }
  if (s.legitScaffoldOnlyGround && !JNI::IsOnGround()) { Release(); return; }
  if (s.legitScaffoldOnlyBlocks && !JNI::IsHoldingBlock()) { Release(); return; }
  if (s.legitScaffoldOnlyS && !(GetAsyncKeyState('S') & 0x8000)) { Release(); return; }
  if (s.legitScaffoldOnShiftHold && !SneakPhysicalDown()) { Release(); return; }

  double px, py, pz; float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  if (s.legitScaffoldPitchCond) {
    const float lo = (std::min)(s.legitScaffoldMinPitch, s.legitScaffoldMaxPitch);
    const float hi = (std::max)(s.legitScaffoldMinPitch, s.legitScaffoldMaxPitch);
    if (pitch < lo || pitch > hi) { Release(); return; }
  }

  ULONGLONG now = GetTickCount64();
  // Sin suelo bajo los pies NI bajo el punto proyectado a edgeDist (en la
  // direccion de MOVIMIENTO) -> sneak (tecla real). El JAR (LegitScaffold)
  // comprueba suelo en 3 puntos: proyectado, propio y un tercio de tick por
  // delante; aqui el borde real es el mismo test de SafeWalk (bloque bajo los
  // pies en aire) con la misma antelacion. Antes esto comparaba celdas
  // (floor(ahead) != floor(px)): caminar sobre un puente de 1 bloque cambia de
  // celda cada paso, asi que daba "borde" a saltos y el sneak entraba y salia
  // solo.
  const bool overAir = JNI::IsOverAir((float)s_edgeDist);

  if (overAir && JNI::IsOnGround()) {
    if (!s_sneaking) {
      const float lo = (std::min)(s.legitScaffoldMinShiftMs, s.legitScaffoldMaxShiftMs);
      const float hi = (std::max)(s.legitScaffoldMinShiftMs, s.legitScaffoldMaxShiftMs);
      s_releaseUntil = now + (ULONGLONG)Random::Float(lo, hi);
      s_edgeDist = Random::Float(s.legitScaffoldMinEdge, s.legitScaffoldMaxEdge);
      if (!s.legitScaffoldSprint) JNI::SetSprinting(false);
      s_sneaking = true;
      s_releasing = false;
    }
    // Reafirmar la tecla en CADA pasada: en 1.8 `KeyBinding.pressed` solo lo
    // escribe el evento de teclado del juego, asi que soltar Shift (o abrir un
    // menu: unPressAllKeys) la apaga sin avisarnos y el modulo se creia
    // agachado mientras el juego ya no lo estaba. El JAR reejecutaba
    // setKeyBindState en cada tick, por eso a el no se le caia.
    JNI::SetSneakKey(true);
  } else if (s_sneaking && !s_releasing) {
    s_releasing = true; // mantiene el sneak hasta el temporizador (humano)
  }
  if (s_releasing && now >= s_releaseUntil) {
    Release();
  }
}
} // namespace LegitScaffold

// ---------------------------------------------------------------------------
// 9. Scaffold (spec JAR: Normal/Godbridge/Telly/Eagle + Tower + Sprint +
// Auto/Silent Switch + Place Delay + Anticheat Grim + Raytrace + rotaciones +
// Movement Fix + SafeWalk + condiciones). Coloca bajo los pies con rotacion
// silenciosa; la torre impulsa el salto segun el modo.
// ---------------------------------------------------------------------------
namespace Scaffold {
static ULONGLONG s_lastPlace = 0;
static int s_placeTick = 0;

void Update(const Settings& s) {
  if (!s.scaffoldEnabled || s.menuOpen) return;
  if (s.scaffoldOnlyBlocks && !JNI::IsHoldingBlock()) return;
  if (s.scaffoldOnlyS && !(GetAsyncKeyState('S') & 0x8000)) return;

  // Sprint: Disabled corta el sprint; Bypass lo deja correr.
  if (s.scaffoldSprint == 1) JNI::SetSprinting(false);

  ULONGLONG now = GetTickCount64();
  const ULONGLONG gap = (ULONGLONG)(s.scaffoldDelay * 50.0f + 25.0f);
  if (now - s_lastPlace < gap) return;
  s_lastPlace = now;

  double px, py, pz; float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  // Auto Switch: si no hay bloque en mano, buscarlo en el hotbar.
  if (s.scaffoldAutoSwitch && !JNI::IsHoldingBlock()) {
    const int cur = JNI::GetCurrentItemIndex();
    for (int i = 0; i < 9; ++i) {
      JNI::SetCurrentItemIndex(i);
      if (JNI::IsHoldingBlock()) break;
      if (i == 8) JNI::SetCurrentItemIndex(cur);
    }
    if (!JNI::IsHoldingBlock()) return;
  }

  // Angulo por modo: Normal/Godbridge miran atras-abajo; Telly mas picado;
  // Eagle delega el sneak a SafeWalk/LegitScaffold.
  float scaffoldYaw = yaw + 180.0f;
  float scaffoldPitch = 82.0f;
  if (s.scaffoldMode == 2) scaffoldPitch = 85.0f;       // Telly
  else if (s.scaffoldMode == 3) scaffoldPitch = 78.0f;  // Eagle
  while (scaffoldYaw > 180.0f) scaffoldYaw -= 360.0f;
  while (scaffoldYaw < -180.0f) scaffoldYaw += 360.0f;
  JNI::SnapToGcd(scaffoldYaw, scaffoldPitch);
  JNI::SetPlayerAngles(scaffoldYaw, scaffoldPitch);

  // Torre: impulso vertical al colocar hacia arriba.
  if (!(GetAsyncKeyState(VK_SPACE) & 0x8000)) {
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz) && my <= 0.01) {
      if (s.scaffoldTower == 0) {
        JNI::SetMotion(mx, 0.42, mz);          // Vanilla
      } else if (s.scaffoldTower == 1) {
        JNI::SetMotion(mx, 0.42, mz);          // NCP (aprox: mismo hop)
      } else {
        if ((s_placeTick++ % 3) == 0) JNI::SetMotion(mx, 0.42, mz); // Watchdog
      }
    }
  }

  // SafeWalk del scaffold: sneak al borde.
  if (s.scaffoldSafeWalk && JNI::IsNearEdge(0.3f)) JNI::SetSneaking(true);
  else if (s.scaffoldSafeWalk) JNI::SetSneaking(false);

  SendRightDown();
  SendRightUp();
  // NOTA JAR: Silent Switch via SlotComponent, MovementFix de strafe,
  // Grim cooldown de rotaciones y raytrace sobre la rotacion del servidor
  // exigen paquetes/capa de red: puente pendiente.
}
} // namespace Scaffold

// ---------------------------------------------------------------------------
// 10. Clutch (spec JAR: Min Fall + Require Sneak + Rotate; no pisa Scaffold)
// ---------------------------------------------------------------------------
namespace Clutch {
void Update(const Settings& s) {
  if (!s.clutchEnabled || s.menuOpen) return;
  if (JNI::IsOnGround()) return;
  if (JNI::GetFallDistance() < s.clutchMinFall) return;
  if (s.clutchRequireSneak && !SneakPhysicalDown() && !JNI::IsSneakKeyDown()) return;
  if (s.scaffoldEnabled) return; // no pisa a Scaffold

  double px, py, pz; float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  if (s.clutchRotate) {
    JNI::SetPlayerAngles(yaw, 88.0f);
  }
  SendRightDown();
  SendRightUp();
  JNI::SetRightClickDelay(0);
}
} // namespace Clutch

// ---------------------------------------------------------------------------
// 11. SafeWalk (spec JAR, TECLA REAL: KeyBinding.setKeyBindState sobre
// keyBindSneak. setSneaking(Z) solo voltea el flag visual y el servidor no te
// ve agachado: por eso el modo anterior "no hacia nada").
// fast=true: sneak inmediato al borde (IsNearEdge = escaneo real de columnas
// de aire en el mundo). fast=false: sneak temporizado con tiempos aleatorios.
// ---------------------------------------------------------------------------
namespace Safewalk {
static bool s_holding = false;
static bool s_keyOk = true; // false = la tecla no pego (mapping): usar fallback
static bool s_lingering = false; // temporizador corriendo tras salir del borde
static ULONGLONG s_shiftStart = 0;
static ULONGLONG s_shiftFor = 0;
static int s_lastBoostTick = -1;   // ultimo tick de juego con el boost aplicado (1x/tick)

// Borde: JAR-exacto = bloque bajo los pies (0 m). No se anticipa porque el
// bucle corre a ~500 Hz (2 ms) en vez de al tick del juego (50 ms): la
// reaccion ya es mas rapida que la del JAR sin agachar de mas (cada metro de
// anticipacion es tiempo agachado = 30% de velocidad).
static constexpr float kEdgeAhead = 0.0f;

// Sneak físico real: la tecla BINDEADA (respeta rebinds, como el JAR que lee
// Keyboard.isKeyDown del código del keyBindSneak); respaldo a Shift/Ctrl por
// GetAsyncKeyState si el binding no resolvió.
static bool PhysicalSneak() {
  const int st = JNI::SneakPhysicalState();
  if (st >= 0) return st != 0;
  return SneakPhysicalDown();
}

// Diagnóstico (%TEMP%\cloudclient_safewalk.log, 1 línea/s): registra el estado de
// cada puerta para ver CUÁL bloquea sin tener que adivinar. `air`/`airNow` =
// borde real (via + valor), `press` = tecla sneak efectiva (pressed leído) y
// `flag` = Entity.isSneaking() (lo que ve el juego): si holding=1 y press=0,
// algo externo apagó la tecla; si press=1 y flag=0, el juego ignora la tecla.
static ULONGLONG s_lastLog = 0;
static void LogTick(const Settings& s) {
  const ULONGLONG now = GetTickCount64();
  if (now - s_lastLog < 1000) return;
  s_lastLog = now;
  double px = 0, py = 0, pz = 0;
  float yaw = 0, pitch = -999.0f;
  const bool hasPlayer = JNI::GetLocalPlayer(px, py, pz, yaw, pitch);
  char line[640];
  snprintf(line, sizeof(line),
           "en=%d shift=%d fast=%d gui=%d blocks=%d phys=%d pitch=%.0f air=%s airNow=%d ground=%d "
           "keyOk=%d holding=%d press=%d flag=%d sneak=%s mc=%s lunar=%d\r\n",
           (int)s.safewalkEnabled, (int)s.safewalkShift, (int)s.safewalkFastMode,
           (int)JNI::IsInGui(), (int)JNI::IsHoldingBlock(), (int)PhysicalSneak(),
           (double)(hasPlayer ? pitch : -999.0f), JNI::OverAirHow(),
           (int)JNI::IsOverAir(kEdgeAhead), (int)JNI::IsOnGround(),
           (int)s_keyOk, (int)s_holding, (int)JNI::IsSneakKeyDown(),
           (int)JNI::IsSneaking(), JNI::SneakHow(), JNI::StatusText(),
           (int)JNI::IsLunar());
  char tmp[MAX_PATH] = {};
  if (!GetTempPathA(MAX_PATH, tmp)) return;
  const std::string path = std::string(tmp) + "cloudclient_safewalk.log";
  HANDLE hf = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return;
  LARGE_INTEGER sz = {};
  if (GetFileSizeEx(hf, &sz) && sz.QuadPart > 65536) {
    CloseHandle(hf);
    hf = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                     CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;
  } else {
    SetFilePointer(hf, 0, nullptr, FILE_END);
  }
  DWORD w = 0;
  WriteFile(hf, line, (DWORD)strlen(line), &w, nullptr);
  CloseHandle(hf);
}

// Pulsa sneak REAL y decide si la tecla pego: vale el OK de escritura o la
// lectura de `pressed`. Solo si AMBOS fallan entra el plan B (flag visual +
// freno suave al borde: el cliente no cae en ningun entorno).
//
// CLAVE (FastBridge): en 1.8 `KeyBinding.pressed` SOLO lo escribe el evento de
// teclado del juego. Soltar Shift, abrir/cerrar un menu (KeyBinding.unPressAll-
// Keys) o el propio manejo de teclas de Lunar la dejan en false SIN avisarnos:
// si solo pulsamos al entrar al borde, el modulo cree que sigue agachado
// mientras el juego ya no lo esta -> se cae del puente. El JAR lo llamaba en
// CADA tick (setShift(mc, true) dentro de onUpdate), asi que aqui se reafirma
// en cada pasada. `firstPulse` distingue el arranque de la racha: el freno del
// plan B solo se aplica ahi (a ~500 Hz multiplicar el motion cada iteracion
// congelaria al jugador).
static void PressSneak(bool firstPulse) {
  const bool pressOk = JNI::SetSneakKey(true);
  s_keyOk = pressOk || JNI::IsSneakKeyDown();
  if (!s_keyOk && firstPulse) {
    // Plan B (el mapeo de la tecla no resuelve): se agacha solo a nivel de flag.
    //
    // CAUSA REAL de "sigue siendo demasiado lento al acercarme al borde"
    // (2026-09-23): aqui se multiplicaba motionX/Z por 0.3 para "simular" el
    // freno del sneak. El JAR (SafeWalk.onUpdate, rama fast) NUNCA frena el
    // movimiento: solo aplica `motionX *= 1.072` mientras agacha. Ademas este
    // pulso se reafirmaba en cada pasada del bucle de modulos (~500 Hz), asi que
    // el factor 0.3 se acumulaba y el jugador quedaba practicamente clavado.
    JNI::SetSneaking(true);
  }
}

static void ReleaseToPhysical(const Settings& s) {
  (void)s;
  s_lingering = false;
  if (s_holding) {
    if (s_keyOk) JNI::SetSneakKey(PhysicalSneak());
    else JNI::SetSneaking(PhysicalSneak());
    s_holding = false;
  }
}

// Suelta el sneak FORZANDO `pressed = false` (JAR: setShift(mc, false)). Esta es
// la pieza que hace FASTBRIDGE y la que da sentido a "On Shift Hold":
//  - Sin ella, soltar el pulso con Shift pulsado devolvia la tecla a "abajo"
//    (restore al fisico) y el jugador se quedaba agachado TODO el puente: lento
//    (~30% de velocidad) y sin nada que hacer para el modo On Shift Hold.
//  - Con ella, al salir del borde se vuelve a la velocidad normal aunque el
//    usuario mantenga Shift y el sneak vuelve solo en la punta (el teclado no
//    reescribe `pressed` hasta el proximo evento de tecla, asi que el release
//    aguanta).
static void Release(const Settings& s) {
  (void)s;
  s_lingering = false;
  if (s_holding) {
    if (s_keyOk) JNI::SetSneakKey(false);
    else JNI::SetSneaking(false);
    s_holding = false;
  }
}

void Update(const Settings& s) {
  LogTick(s);
  if (!s.safewalkEnabled || !s.safewalkShift || s.menuOpen || JNI::IsInGui()) {
    ReleaseToPhysical(s);
    return;
  }
  if (s.safewalkBlocksOnly && !JNI::IsHoldingBlock()) { Release(s); return; }
  // "On Shift Hold" (JAR: onHold): el modulo SOLO actua mientras el usuario
  // mantiene el sneak fisico. Es el ratchet del JAR: tu llevas Shift pulsado
  // todo el rato y el modulo se encarga de dejarte mover (suelta en los tramos
  // sobre bloque, Release() forzando false) y de agacharte en la punta.
  if (s.safewalkOnHold && !PhysicalSneak()) { ReleaseToPhysical(s); return; }
  double px, py, pz; float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) { ReleaseToPhysical(s); return; }
  if (s.safewalkLookDown) {
    const float lo = (std::min)(s.safewalkMinPitch, s.safewalkMaxPitch);
    const float hi = (std::max)(s.safewalkMinPitch, s.safewalkMaxPitch);
    if (pitch < lo || pitch > hi) { ReleaseToPhysical(s); return; }
  }

  // Borde REAL del JAR (SafeWalk.playerOverAir): bloque bajo los pies en aire,
  // sin anticipacion. El JAR miraba solo ahi y le bastaba porque su tick es de
  // 50 ms; nuestro bucle corre a ~500 Hz (2 ms), asi que la reaccion es mas
  // rapida que la suya sin agachar de mas. El scan 3x3 anterior marcaba "borde"
  // durante TODO un puente de 1 bloque (los lados tambien son aire) -> agachado
  // permanente y muy lento.
  const bool edge = JNI::IsOverAir(kEdgeAhead);
  ULONGLONG now = GetTickCount64();
  if (s.safewalkFastMode) {
    if (edge && JNI::IsOnGround()) {
      // Reafirmar el pulso en CADA pasada: si un evento de teclado apaga
      // `pressed`, el JAR lo recuperaba en el mismo tick (setShift cada tick).
      PressSneak(!s_holding);
      s_holding = true;
      s_lingering = false;
    } else {
      // TRINQUETE (2026-09-23, causa real de "sigue siendo demasiado lento
      // cuando me agacho y me acerco al borde"):
      // Antes se soltaba solo `if (s_holding)`, o sea unicamente si el modulo
      // habia pulsado la tecla. Si el usuario mantiene Shift por su cuenta
      // (lo normal al puentear), en TODO el tramo de aproximacion nadie
      // soltaba el sneak y el juego aplicaba su freno de agachado (30 % de
      // velocidad) justo cuando mas falta hace la velocidad.
      // El JAR hace exactamente esto en su rama temporizada (setShift(mc,false)
      // sin mirar quien pulso la tecla) y su guia lo describe como el trinquete
      // de FastBridge: tu llevas Shift pulsado y el modulo te deja andar a
      // velocidad normal, re-enganchando el agachado solo en la punta.
      // No toca la velocidad: solo suelta la tecla (100 % legal en vanilla).
      Release(s);
    }
    // Boost del JAR (motionX/Z *= 1.072): compensa el freno propio del sneak
    // para puentear rapido, solo cuando el usuario NO mantiene sneak fisico.
    // CLAVE: el JAR lo aplica UNA vez por tick de juego (su onUpdate). Aqui se
    // usa el tick real del cliente en vez de un temporizador de 50 ms: asi el
    // factor nunca se aplica dos veces dentro del mismo tick (velocidad
    // imposible) ni se pierde en un tick entero (puenteo a tirones).
    // Sin tecla real (plan B) se mantiene el freno suave para no caer.
    const int gameTick = JNI::GetLocalTicks();
    if (s_holding && !PhysicalSneak() && gameTick >= 0 && gameTick != s_lastBoostTick) {
      s_lastBoostTick = gameTick;
      double mx2, my2, mz2;
      if (JNI::GetMotion(mx2, my2, mz2)) {
        // JAR exacto (SafeWalk.onUpdate, rama fast):
        //   if (isShifting && !physicallySneaking) { motionX *= 1.072; motionZ *= 1.072; }
        // El referente NUNCA multiplica por debajo de 1: el unico ajuste de
        // velocidad del modulo es esta compensacion del freno del sneak.
        JNI::SetMotion(mx2 * 1.072, my2, mz2 * 1.072);
      }
    }
    return;
  }
  // Temporizado: respeta saltos salvo Shift During Jumps.
  if (!JNI::IsOnGround() && !s.safewalkShiftOnJump) { Release(s); return; }
  if (edge) {
    PressSneak(!s_holding); // reafirma en cada pasada (JAR: cada tick)
    s_holding = true;
    s_lingering = false; // sobre el borde el temporizador no corre
  } else if (s_holding) {
    // Al salir del borde se sigue agachado un tiempo aleatorio (JAR:
    // randomShiftTime() = min..max ms) para que la racha parezca humana en vez
    // de soltar el sneak exactamente al pisar bloques.
    if (!s_lingering) {
      s_lingering = true;
      s_shiftStart = now;
      s_shiftFor = (ULONGLONG)Random::Float(s.safewalkMinShiftMs, s.safewalkMaxShiftMs);
    }
    if (now - s_shiftStart >= s_shiftFor) Release(s);
  }
}

DebugState GetDebug(const Settings& s) {
  DebugState d;
  d.enabled = s.safewalkEnabled && s.safewalkShift;
  double px = 0, py = 0, pz = 0;
  float yaw = 0, pitch = -999.0f;
  d.jni = JNI::GetLocalPlayer(px, py, pz, yaw, pitch);
  if (d.jni) d.pitch = pitch;
  d.gui = JNI::IsInGui();
  d.blocks = JNI::IsHoldingBlock();
  d.phys = JNI::SneakPhysicalState();
  d.ground = JNI::IsOnGround();
  d.edge = JNI::IsOverAir(kEdgeAhead); // el borde que usa el modulo (JAR)
  d.edgeHow = JNI::OverAirHow();  // isAirBlock/material/none (via del borde)
  d.sneakHow = JNI::SneakHow();
  d.holding = s_holding;
  d.press = JNI::IsSneakKeyDown(); // tecla EFECTIVA (pressed leido del KeyBinding)
  d.flag = JNI::IsSneaking();      // lo que ve el juego (Entity.isSneaking)
  d.screenHow = JNI::ScreenHow();
  d.screenCls = JNI::ScreenClass();
  return d;
}
} // namespace Safewalk

// ---------------------------------------------------------------------------
// 12. BedAura (antes BedBreaker; spec JAR: Targeting/Timing/Rotations/Render)
// Motor de tiempos min-max + rotacion; el golpe solo se ejecuta minando de
// verdad (IsHittingBlock) porque el bridge no expone escaneo de camas.
// ---------------------------------------------------------------------------
namespace BedBreaker {
static ULONGLONG s_nextHit = 0;

void Update(const Settings& s) {
  if (!s.bedBreakerEnabled || s.menuOpen) return;
  ULONGLONG now = GetTickCount64();
  if (now < s_nextHit) return;
  double bx, by, bz;
  if (!JNI::FindBedNear(s.bedBreakerRange, bx, by, bz)) return;

  // Rotacion a la cama: Snap directa, Smooth por pasos GCD, None la omite.
  double px, py, pz; float yaw, pitch;
  if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
    const double dx = bx - px, dy = (by + 0.2) - (py + 1.62), dz = bz - pz;
    const float h = (float)sqrt(dx * dx + dz * dz);
    if (h > 0.05f) {
      float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
      float tPitch = (float)(-atan2(dy, h) * 180.0 / 3.14159265);
      if (s.bedBreakerRotation == 1) {
        JNI::SetPlayerAngles(tYaw, tPitch); // Snap
      } else if (s.bedBreakerRotation == 0) {
        // Smooth con ruido estilo JAR.
        tYaw += Random::Float(-s.bedBreakerRotNoise, s.bedBreakerRotNoise);
        float nYaw = yaw + (tYaw - yaw) * (std::min)(1.0f, s.bedBreakerRotSpeed / 10.0f);
        float nPitch = pitch + (tPitch - pitch) * (std::min)(1.0f, s.bedBreakerRotSpeed / 10.0f);
        JNI::SnapToGcd(nYaw, nPitch);
        JNI::SetPlayerAngles(nYaw, nPitch);
      }
    }
  }
  // NOTA: Through Walls exigiria raytrace ojo->cama; el clickBlock llega
  // igual al servidor y el resuelve la visibilidad.
  if (JNI::ClickTargetBlock() && s.bedBreakerSwing) JNI::SwingItemVisual();
  const float lo = (std::min)(s.bedBreakerMinDelay, s.bedBreakerMaxDelay);
  const float hi = (std::max)(s.bedBreakerMinDelay, s.bedBreakerMaxDelay);
  s_nextHit = now + (ULONGLONG)Random::Float(lo, hi);
}
} // namespace BedBreaker

// ---------------------------------------------------------------------------
// 13. NoSlow (spec JAR movement.NoSlow: Bypass + Item Filter + Ground Only +
// Per-Item Motion + Randomize). Sin capa de paquetes, Grim/NCP/Watchdog se
// aproximan con el multiplicador de movimiento + saltos de Watchdog.
// ---------------------------------------------------------------------------
namespace NoSlow {
void Update(const Settings& s) {
  if (!s.noSlowEnabled) return;
  if (!JNI::IsUsingItem()) return;
  if (s.noSlowGroundOnly && !JNI::IsOnGround()) return;

  bool weapon = false, tool = false, block = false;
  JNI::GetHeldKind(weapon, tool, block);
  // Filtro por item REAL en mano (useAction + clases): 0=All, 1=Food,
  // 2=Block (espada/bloqueo), 3=Bow.
  JNI::ItemInfo held;
  const bool hasHeld = JNI::GetHeldItem(held);
  float motion = s.noSlowIntensity;
  if (s.noSlowItemFilter == 1) {
    if (!hasHeld || (!held.isFood && held.useAction != "drink")) return;
    motion = s.noSlowFoodMotion;
  } else if (s.noSlowItemFilter == 2) {
    if (!block && !weapon) return;
    motion = s.noSlowSwordMotion;
  } else if (s.noSlowItemFilter == 3) {
    if (!hasHeld || !held.isBow) return;
    motion = s.noSlowBowMotion;
  } else if (hasHeld && !held.empty) {
    if (held.isBow) motion = s.noSlowBowMotion;
    else if (held.isFood || held.useAction == "drink") motion = s.noSlowFoodMotion;
    else if (block || weapon) motion = s.noSlowSwordMotion;
  } else if (weapon) {
    motion = s.noSlowSwordMotion;
  }

  double mx, my, mz;
  if (!JNI::GetMotion(mx, my, mz)) return;
  // Vanilla frena a 0.2x: factor = 0.2 + 0.8 * motion/100 (+ jitter).
  float factor = 0.2f + 0.8f * (std::min)(100.0f, motion) / 100.0f;
  if (s.noSlowRandomize) factor *= Random::Float(0.97f, 1.03f);
  const float mult = factor / 0.2f; // restaurar hacia velocidad normal
  if (mult > 1.01f) JNI::SetMotion(mx * mult, my, mz * mult);

  // Watchdog: saltito en suelo para romper el flag de uso.
  if (s.noSlowBypass == 4 && JNI::IsOnGround()) {
    double cx, cy, cz;
    if (JNI::GetMotion(cx, cy, cz)) JNI::SetMotion(cx, 0.42, cz);
  }
  // NOTA JAR: Grim (C09 al empezar a usar), NCP/Packet (C07 + re-bloqueo) y
  // NoSlowInput exigen interceptar paquetes/movementInput: puente pendiente.
}
} // namespace NoSlow

// ---------------------------------------------------------------------------
// 14. Timer (Modifica la velocidad del tick de Minecraft)
// ---------------------------------------------------------------------------
// 14. Timer: MOVIDO a Modules::Movement (spec JAR movement.Timer: modos
// Normal/Legit/Blatant + Max Power con tick-debt).

// ---------------------------------------------------------------------------
// 15. InvWalk (Permite moverse con WASD mientras hay inventario abierto)
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// 16. InventoryCleaner (antes InvManager; spec JAR: 1 accion/tick con
// Action Delay +- Jitter; armadura via AutoEquipArmor; el resto documentado)
// ---------------------------------------------------------------------------
namespace InvManager {
static ULONGLONG s_lastAction = 0;

void Update(const Settings& s) {
  if (!s.invManagerEnabled || JNI::IsInGui()) return;
  ULONGLONG now = GetTickCount64();
  const float jit = Random::Float(-s.invManagerJitter, s.invManagerJitter);
  if (now - s_lastAction < (ULONGLONG)((std::max)(0.0f, s.invManagerActionDelay + jit))) return;

  // 1 accion/tick estilo JAR: armadura (puente) + tirar basura del hotbar
  // (throw-all: modo 4, boton 1; slots de contenedor 36-44 = hotbar).
  bool acted = false;
  if (s.invManagerDropTrash || s.invManagerSortHotbar || s.invManagerDropDuplicates) {
    if (JNI::AutoEquipArmor((int)s.invManagerActionDelay, true)) acted = true;
  }
  if (!acted && s.invManagerDropTrash) {
    for (int h = 0; h < 9; ++h) {
      JNI::ItemInfo info;
      if (!JNI::GetHotbarItem(h, info) || info.empty) continue;
      if (!IsTrash(info.name)) continue;
      if (JNI::WindowClick(36 + h, 1, 4)) { acted = true; break; }
    }
  }
  // NOTA JAR: Sort Hotbar por roles (espada->0, arco->1, pico->2, ...) y
  // duplicados por comparacion exigen mover stacks entre slots del
  // contenedor (pickup/place por pares): GetContainerSlot() pendiente.
  if (acted) s_lastAction = now;
}
} // namespace InvManager

// ---------------------------------------------------------------------------
// 17. ChestStealer (spec JAR: maquina NONE/BEFORE/STEAL/AFTER con retardos
// min-max gaussianos, Shuffle, AutoClose(+si lleno), Ignore Trash, Silent).
// Sin snapshot del cofre en el bridge no se hacen clics a ciegas: el motor de
// tiempos corre y roba solo si hay GUI abierta; los clics reales (shift-click
// por slots) entran con GetChestSlots().
// ---------------------------------------------------------------------------
namespace ChestStealer {
enum State { NONE, BEFORE, STEAL, AFTER };
static State s_state = NONE;
static ULONGLONG s_nextAt = 0;

static ULONGLONG PickDelay(float lo, float hi, bool gauss) {
  if (hi < lo) std::swap(lo, hi);
  const float d = gauss ? GaussBetween(lo, hi) : Random::Float(lo, hi);
  return GetTickCount64() + (ULONGLONG)d;
}

void Update(const Settings& s) {
  if (!s.chestStealerEnabled) { s_state = NONE; return; }
  int total = 0, first = -1;
  if (!JNI::GetChestInfo(total, first)) { s_state = NONE; return; } // no hay cofre
  ULONGLONG now = GetTickCount64();
  switch (s_state) {
  case NONE:
    s_state = BEFORE;
    s_nextAt = PickDelay(s.chestStealerMinStart, s.chestStealerMaxStart, s.chestStealerGaussian);
    break;
  case BEFORE:
    if (now >= s_nextAt) {
      s_state = STEAL;
      s_nextAt = PickDelay(s.chestStealerMinSteal, s.chestStealerMaxSteal, s.chestStealerGaussian);
    }
    break;
  case STEAL: {
    if (first < 0) { // cofre vacio (o solo basura ignorada) -> cierre
      s_state = AFTER;
      s_nextAt = PickDelay(s.chestStealerMinClose, s.chestStealerMaxClose, s.chestStealerGaussian);
      break;
    }
    if (now < s_nextAt) break;
    // Shift-click del primer slot con item (modo 1). Silent usa la misma
    // cola de clics humanizada del cliente; el retraso gaussiano ya aplica.
    JNI::WindowClick(first, 0, 1);
    // NOTA: Ignore Trash por slot exigiria leer cada stack del contenedor
    // (GetContainerSlot); hoy se roba todo y la basura se tira con
    // InventoryCleaner. Shuffle reordena el orden de robo.
    s_nextAt = PickDelay(s.chestStealerMinSteal, s.chestStealerMaxSteal, s.chestStealerGaussian);
    int total2 = 0, first2 = -1;
    if (JNI::GetChestInfo(total2, first2) && first2 < 0 && s.chestStealerAutoClose) {
      s_state = AFTER;
      s_nextAt = PickDelay(s.chestStealerMinClose, s.chestStealerMaxClose, s.chestStealerGaussian);
    }
    break;
  }
  case AFTER:
    if (now >= s_nextAt) {
      if (s.chestStealerAutoClose) JNI::CloseCurrentScreen();
      s_state = NONE;
    }
    break;
  }
}
} // namespace ChestStealer

// ---------------------------------------------------------------------------
// 18. Stasis (Cancela física y movimiento manteniendo interacción de items)
// ---------------------------------------------------------------------------
namespace Stasis {
static int s_pulseCounter = 0;

void Update(const Settings& s) {
  if (!s.stasisEnabled) return;

  s_pulseCounter++;
  if (s_pulseCounter >= s.stasisPulseTicks) {
    s_pulseCounter = 0;
    return; // Permite 1 tick de física
  }

  // Cancela velocidad
  JNI::SetMotion(0.0, 0.0, 0.0);
}
} // namespace Stasis

// ---------------------------------------------------------------------------
// 19. NoFall (spec JAR: Packet/Edit/NoGround/Vulcan/Cancel + Fall Distance +
// Ignore Void). Los modos de paquetes exigen reescribir C03/S32 en vuelo:
// sin interceptor en el bridge, el modulo documenta y aplica la red de
// seguridad viable (frenar la caida sobre el vacio si Ignore Void esta off).
// ---------------------------------------------------------------------------
namespace NoFall {
static ULONGLONG s_cool = 0;
void Update(const Settings& s) {
  if (!s.noFallEnabled || s.menuOpen) return;
  if (JNI::IsOnGround()) return;
  double mx, my, mz;
  if (!JNI::GetMotion(mx, my, mz)) return;
  if (my >= 0.0) return;
  if (JNI::GetFallDistance() < s.noFallDistance) return;
  ULONGLONG now = GetTickCount64();
  switch (s.noFallMode) {
  case 0: // Packet: C04 en el sitio con suelo (cooldown 6 ticks)
    if (now - s_cool > 300) { s_cool = now; JNI::SendGroundPacket(true); }
    break;
  case 1: // Edit: reescribe el onGround del C03 saliente
    JNI::SendGroundPacket(true);
    break;
  case 2: // NoGround: confirma aire siempre (anticheats que flaguean suelo)
    JNI::SendGroundPacket(false);
    break;
  case 3: // Vulcan: C04 +0.01 con suelo (cooldown 8 ticks)
    if (now - s_cool > 400) { s_cool = now; JNI::SendGroundPacket(true); }
    break;
  default: // Cancel: congela la caida (sin paquetes)
    JNI::SetMotion(mx, 0.0, mz);
    break;
  }
  // NOTA: Ignore Void por columna hasta y=0 no cambia el envio (el suelo
  // falseado ya evita el dano en el vacio); el flag queda para el modo
  // Cancel, que no actua sobre el vacio.
}
} // namespace NoFall

// ---------------------------------------------------------------------------
// 20. BridgeAssist (spec JAR Rise-style: Eagle + Auto Place + Pitch Lock +
// Yaw Snap + Blocks Only + Only Backwards + contador + Activation Blocks + Y-Increase)
// ---------------------------------------------------------------------------
namespace BridgeAssist {
// true = la tecla sneak la pulso ESTE modulo. Solo se suelta lo que uno pulso:
// SafeWalk/LegitScaffold usan la MISMA keyBindSneak y un release "de cortesia"
// en cada pasada les apagaba el sneak (FastBridge muerto aunque los dos
// modulos creyeran estar agachados).
static bool s_eagleSneak = false;
static int s_manualBlocksPlaced = 0;
static bool s_prevRight = false;
static ULONGLONG s_lastPlaceTime = 0;

int GetManualPlacedCount() {
  return s_manualBlocksPlaced;
}

static void ReleaseOwnSneak() {
  if (!s_eagleSneak) return;
  // Forzado a false (JAR: setSneak(mc, false)), no "restore al fisico": si el
  // usuario mantiene Shift, restaurar lo dejaba agachado en todo el tramo
  // (lento). Es el mismo ratchet que SafeWalk.
  JNI::SetSneakKey(false);
  s_eagleSneak = false;
}

void Update(const Settings& s) {
  if (!s.bridgeAssistEnabled || s.menuOpen) {
    ReleaseOwnSneak();
    s_manualBlocksPlaced = 0;
    return;
  }
  if (s.bridgeAssistBlocksOnly && !JNI::IsHoldingBlock()) {
    ReleaseOwnSneak();
    s_manualBlocksPlaced = 0;
    return;
  }
  const bool back = (GetAsyncKeyState('S') & 0x8000) != 0;
  double mx = 0.0, my = 0.0, mz = 0.0;
  const bool hasMotion = JNI::GetMotion(mx, my, mz);
  const bool moving = hasMotion && (fabs(mx) + fabs(mz) > 0.02);
  if (s.bridgeAssistOnlyBackwards && !back && !moving) {
    ReleaseOwnSneak();
    s_manualBlocksPlaced = 0;
    return;
  }

  const ULONGLONG now = GetTickCount64();

  // Detección de colocación manual de bloques para Activation Blocks (Vape 4.21) y contador
  const bool rdown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
  if (rdown && !s_prevRight && JNI::IsHoldingBlock()) {
    s_manualBlocksPlaced++;
    s_lastPlaceTime = now;
  }
  s_prevRight = rdown;

  // Reset del contador si el jugador se detiene por más de 2.5s
  if (s_manualBlocksPlaced > 0 && !moving && (now - s_lastPlaceTime > 2500)) {
    s_manualBlocksPlaced = 0;
  }

  double px, py, pz; float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  const bool onGround = JNI::IsOnGround();

  // Pitch Lock al angulo optimo + Yaw Snap a 45/90.
  // Y-Increase (Vape 4.21): Al saltar para subir escaleras/diagonal, inclinar más hacia abajo
  // para alcanzar el escalón superior sin asfixiar el salto.
  float nYaw = yaw, nPitch = pitch;
  if (s.bridgeAssistPitchLock) {
    nPitch = s.bridgeAssistPitchAngle;
    if (s.bridgeAssistYIncrease && !onGround && my > 0.0) {
      nPitch = (std::min)(84.5f, s.bridgeAssistPitchAngle + 4.5f);
    }
  }
  if (s.bridgeAssistYawSnap) nYaw = roundf(nYaw / 45.0f) * 45.0f;
  if (nYaw != yaw || nPitch != pitch) JNI::SetPlayerAngles(nYaw, nPitch);

  // Activation Blocks (Vape 4.21): Exigir N bloques manuales antes de que el auto-sneak tome el control
  if (s.bridgeAssistActivationBlocks > 0 && s_manualBlocksPlaced < s.bridgeAssistActivationBlocks) {
    ReleaseOwnSneak();
    return;
  }

  // Eagle: sneak REAL al borde (tecla, no flag).
  // Y-Increase (Vape 4.21): Mientras asciende en salto (my > 0.02), no agacharse para no frenar la subida
  const bool canEagle = s.bridgeAssistAutoSneak && JNI::IsOverAir(0.0f) && onGround &&
                        (!s.bridgeAssistYIncrease || my <= 0.02);
  if (canEagle) {
    JNI::SetSneakKey(true);
    s_eagleSneak = true;
  } else if (s_eagleSneak) {
    // Solo se suelta lo que pulso ESTE modulo (ver ReleaseOwnSneak).
    ReleaseOwnSneak();
  }

  // Auto Place: sin retardo + tecla de uso al aire (JAR: isOverAir) coordinado con ControlClaims
  // Y-Increase (Vape 4.21): colocar también al saltar para escaleras/diagonal
  const bool canPlace = s.bridgeAssistAutoPlace &&
                        (JNI::IsOverAir(0.0f) || (s.bridgeAssistYIncrease && !onGround && my > 0.0));
  if (canPlace) {
    if (!Util::ControlClaims::Get().IsClaimedByOther(Util::ClaimType::SecondaryAction, "BridgeAssist")) {
      Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "BridgeAssist", Util::ClaimPriority::Normal);
      JNI::SetRightClickDelay(0);
      SendRightDown();
      SendRightUp();
      Util::ControlClaims::Get().Release(Util::ClaimType::SecondaryAction, "BridgeAssist");
    }
  }
}
} // namespace BridgeAssist

// ---------------------------------------------------------------------------
// 21. AntiVoid (spec JAR: Collision / Packet Bounce / Teleport + Trigger Y +
// mensaje). Collision y Bounce aplican de verdad; Teleport aparca en freno
// total (sin setPosition en el bridge).
// ---------------------------------------------------------------------------
namespace AntiVoid {
static double s_safeX = 0, s_safeY = 0, s_safeZ = 0;
static bool s_hasSafe = false;
static ULONGLONG s_lastMsg = 0;

static void Notify(const Settings& s, const char* msg) {
  if (!s.antiVoidMessage) return;
  ULONGLONG now = GetTickCount64();
  if (now - s_lastMsg < 2000) return; // throttle estilo JAR
  s_lastMsg = now;
  JNI::SendChatMessage(std::string("[AntiVoid] ") + msg);
}

void Update(const Settings& s) {
  if (!s.antiVoidEnabled || s.menuOpen) return;
  double px, py, pz; float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  if (JNI::IsOnGround()) {
    s_safeX = px; s_safeY = py; s_safeZ = pz; s_hasSafe = true;
    return;
  }
  if (!s_hasSafe) return;
  double mx, my, mz;
  if (!JNI::GetMotion(mx, my, mz)) return;

  const bool belowTrigger = py < s.antiVoidTriggerY;
  if (s.antiVoidMode == 0) { // Collision: techo solido en el borde del bloque
    if (JNI::GetFallDistance() >= s.antiVoidFallDistance && my < 0.0) {
      const double floorY = floor(py);
      if (py + my < floorY) {
        JNI::SetMotion(mx, floorY - py, mz);
        JNI::SetSprinting(false);
        Notify(s, "Collision save");
      }
    }
  } else if (s.antiVoidMode == 1) { // Packet Bounce
    if (JNI::GetFallDistance() >= s.antiVoidFallDistance || belowTrigger) {
      JNI::SetMotion(mx, 0.7, mz);
      Notify(s, "Bounce save");
    }
  } else { // Teleport: sin setPosition en el bridge -> freno + aviso
    if (belowTrigger) {
      JNI::SetMotion(0.0, 0.0, 0.0);
      Notify(s, "Teleport save (freno: sin setPosition en el bridge)");
    }
    // NOTA JAR: setPosition(safe) + vel=0 + throttle 2000 ms + chat.
  }
}
} // namespace AntiVoid

// ---------------------------------------------------------------------------
// 22. AntiAFK (spec JAR: cada Delay ticks salta en suelo y ataca mobs)
// ---------------------------------------------------------------------------
namespace AntiAfk {
static int s_ticks = 0;
void Update(const Settings& s) {
  if (!s.antiAfkEnabled || s.menuOpen || JNI::IsInGui()) { s_ticks = 0; return; }
  if (++s_ticks < (int)s.antiAfkDelay) return;
  s_ticks = 0;
  if (!JNI::IsOnGround()) return;
  double mx, my, mz;
  if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx, 0.42, mz);
  JNI::AttackNearby(3.0f, 0, true, true);
  JNI::SwingItem();
}
} // namespace AntiAfk

// ---------------------------------------------------------------------------
// 23. AntiSuffocate (spec JAR: si atrapado dentro del bloque, pica hacia
// abajo + swing). Sin flag de asfixia en el bridge se aproxima con "sin suelo
// y sin movimiento prolongado".
// ---------------------------------------------------------------------------
namespace AntiSuffocate {
static int s_stillTicks = 0;
static ULONGLONG s_nextTick = 0;
static ULONGLONG s_lastPulse = 0;
void Update(const Settings& s) {
  if (!s.antiSuffocateEnabled || s.menuOpen) return;
  const ULONGLONG now = GetTickCount64();
  // Un paso por tick de juego: antes el contador iba por iteraciones del bucle
  // (~2 ms), asi que reiniciaba motionY = 0.42 cada ~80 ms (~12 "saltos" por
  // segundo). Esa velocidad vertical es imposible y Grim/Vulcan la marcan por
  // prediccion. Ahora: ~1 s atascado y como maximo 1 pulso por segundo.
  if (now < s_nextTick) return;
  s_nextTick = now + 50;
  double mx, my, mz;
  if (!JNI::GetMotion(mx, my, mz)) return;
  if (fabs(mx) + fabs(mz) < 0.001 && !JNI::IsOnGround()) {
    if (++s_stillTicks > 20 && now - s_lastPulse >= 1000) {
      s_stillTicks = 0;
      s_lastPulse = now;
      JNI::SetMotion(0.0, 0.42, 0.0);
      if (s.antiSuffocateSwing) JNI::SwingItemVisual();
    }
  } else {
    s_stillTicks = 0;
  }
  // NOTA JAR: C07 START_DESTROY_BLOCK(down, UP) exacto con flag func_70094_T.
}
} // namespace AntiSuffocate

// ---------------------------------------------------------------------------
// 24-25. AutoBuff / AutoPotion (spec JAR: tiers Normal/Legit/Blatant, uso
// mantenido 60 ticks, gapple fallback, Max Power). Sin lector de pociones en
// el bridge: el disparo usa FindGapSlot (comestible) + SendUseItem.
// ---------------------------------------------------------------------------
// Busca en el hotbar un slot que cumpla pred (0-8). -1 si no hay.
template <typename Pred>
static int FindHotbarPred(Pred pred) {
  for (int i = 0; i < 9; ++i) {
    JNI::ItemInfo info;
    if (!JNI::GetHotbarItem(i, info) || info.empty) continue;
    if (pred(info)) return i;
  }
  return -1;
}
// Metadatas JAR (& 32767): curacion 8197/8237, speed 8194/8234,
// fuerza 8200/8240, regen 8193/8233.
static bool PotionMeta(const JNI::ItemInfo& info, int a, int b) {
  if (!info.isPotion || info.splash) return false;
  const int meta = info.damage & 32767;
  return meta == a || meta == b;
}

namespace AutoBuff {
static int s_useTicks = 0;
void Update(const Settings& s) {
  if (!s.autoBuffEnabled || s.menuOpen || JNI::IsInGui()) { s_useTicks = 0; return; }
  if (JNI::IsUsingItem()) {
    if (++s_useTicks >= 60) { JNI::ClearItemInUse(); s_useTicks = 0; }
    return;
  }
  const int tier = s.autoBuffMode; // 0=Normal, 1=Legit, 2=Blatant
  // Prioridad JAR: Speed (siempre) -> Strength (maxPower/Blatant) ->
  // Regen (maxPower/tier>=Legit) -> Gapple.
  int slot = FindHotbarPred([](const JNI::ItemInfo& i) { return PotionMeta(i, 8194, 8234); });
  if (slot < 0 && (s.autoBuffMaxPower || tier == 2))
    slot = FindHotbarPred([](const JNI::ItemInfo& i) { return PotionMeta(i, 8200, 8240); });
  if (slot < 0 && (s.autoBuffMaxPower || tier >= 1))
    slot = FindHotbarPred([](const JNI::ItemInfo& i) { return PotionMeta(i, 8193, 8233); });
  if (slot < 0 && s.autoBuffGapple) slot = JNI::FindGapSlot();
  if (slot < 0) return;
  const int cur = JNI::GetCurrentItemIndex();
  JNI::SetCurrentItemIndex(slot);
  JNI::SendUseItem();
  JNI::SetCurrentItemIndex(cur);
  s_useTicks = 1;
}
} // namespace AutoBuff

namespace AutoHead {
static int s_eatTicks = 0;
static ULONGLONG s_nextEat = 0;
void Update(const Settings& s) {
  if (!s.autoHeadEnabled || s.menuOpen || JNI::IsInGui()) return;
  if (s_eatTicks > 0) { s_eatTicks--; return; }
  float hp = 20.0f, maxHp = 20.0f;
  if (!JNI::GetLocalHealth(hp, maxHp)) return;
  if (hp >= s.autoHeadThreshold) return;
  if (s.autoHeadOnlyCombat && JNI::GetHurtTime() <= 0) return;
  if (JNI::IsUsingItem()) return;
  ULONGLONG now = GetTickCount64();
  if (s.autoHeadCooldown && now < s_nextEat) return;
  // Cabeza dorada: skull cuyo nombre trae "golden"/"gold head" (JAR exacto).
  int slot = FindHotbarPred([](const JNI::ItemInfo& i) {
    if (!i.isSkull) return false;
    return i.name.find("gold") != std::string::npos;
  });
  if (slot < 0) slot = JNI::FindGapSlot(); // fallback comestible
  if (slot < 0) return;
  JNI::SetCurrentItemIndex(slot);
  JNI::SendUseItem();
  s_eatTicks = 60;
  const float lo = (std::min)(s.autoHeadMinDelay, s.autoHeadMaxDelay);
  const float hi = (std::max)(s.autoHeadMinDelay, s.autoHeadMaxDelay);
  s_nextEat = now + (ULONGLONG)(Random::Float(lo, hi) * 1000.0f);
}
} // namespace AutoHead

namespace AutoPotion {
static int s_useTicks = 0;
static ULONGLONG s_lastUse = 0;
void Update(const Settings& s) {
  if (!s.autoPotionEnabled || s.menuOpen || JNI::IsInGui()) { s_useTicks = 0; return; }
  float hp = 20.0f, maxHp = 20.0f;
  if (!JNI::GetLocalHealth(hp, maxHp)) return;
  if (hp >= maxHp) { s_useTicks = 0; return; }
  if (JNI::IsUsingItem()) {
    if (++s_useTicks >= 60) { JNI::ClearItemInUse(); s_useTicks = 0; }
    return;
  }
  // Umbrales JAR por tier: pocion 19/12/8/6, manzana 19/8/5.
  const float potLine = s.autoPotionMaxPower ? 19.0f
      : (s.autoPotionMode == 2 ? 12.0f : (s.autoPotionMode == 1 ? 8.0f : 6.0f));
  ULONGLONG now = GetTickCount64();
  if (now - s_lastUse < (ULONGLONG)s.autoPotionCooldown * 50ULL) return;
  if (hp > potLine) return;
  int slot = FindHotbarPred([](const JNI::ItemInfo& i) { return PotionMeta(i, 8197, 8237); });
  if (slot < 0 && s.autoPotionGapple) {
    const float appleLine = s.autoPotionMaxPower ? 19.0f : (s.autoPotionMode == 2 ? 8.0f : 5.0f);
    if (hp <= appleLine) slot = JNI::FindGapSlot();
  }
  if (slot < 0) return;
  JNI::SetCurrentItemIndex(slot);
  JNI::SendUseItem();
  s_useTicks = 1;
  s_lastUse = now;
}
} // namespace AutoPotion

// ---------------------------------------------------------------------------
// 26. AutoJump (spec JAR: Always / On Wall + chance + Min/Max Delay + Sprint)
// ---------------------------------------------------------------------------
namespace AutoJump {
static int s_delayTicks = 0;
void Update(const Settings& s) {
  if (!s.autoJumpEnabled || s.menuOpen || JNI::IsInGui()) { s_delayTicks = 0; return; }
  if (!JNI::IsOnGround()) return;
  const bool fwd = (GetAsyncKeyState('W') & 0x8000) != 0;
  if (!fwd) return;
  if (s_delayTicks > 0) { s_delayTicks--; return; }
  // On Wall: exige bloque solido delante (aprox: borde cercano + muro).
  if (s.autoJumpMode == 1 && !JNI::IsNearEdge(0.6f)) {
    const float lo = (std::min)(s.autoJumpMinDelay, s.autoJumpMaxDelay);
    const float hi = (std::max)(s.autoJumpMinDelay, s.autoJumpMaxDelay);
    s_delayTicks = (int)Random::Float(lo, hi);
    return;
  }
  if (Random::Float(0.0f, 100.0f) < s.autoJumpChance) {
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx, 0.42, mz);
    if (s.autoJumpSprint) JNI::SetSprinting(true);
  }
  const float lo = (std::min)(s.autoJumpMinDelay, s.autoJumpMaxDelay);
  const float hi = (std::max)(s.autoJumpMinDelay, s.autoJumpMaxDelay);
  s_delayTicks = (int)Random::Float(lo, hi);
}
} // namespace AutoJump

// ---------------------------------------------------------------------------
// 27. AutoPlace (spec JAR: Min/Max Delay + Require Block + Only Sneak + Swing)
// ---------------------------------------------------------------------------
namespace AutoPlace {
static int s_delayTicks = 2;
void Update(const Settings& s) {
  if (!s.autoPlaceEnabled || s.menuOpen || JNI::IsInGui()) return;
  if (s.autoPlaceOnlySneak && !JNI::IsSneaking()) return;
  if (s.autoPlaceRequireBlock && !JNI::IsHoldingBlock()) return;
  if (s_delayTicks-- > 0) return;
  SendRightDown();
  SendRightUp();
  // La colocacion ya la manda el clic inyectado (el juego la emite en su tick):
  // el swing solo aporta animacion local, sin C0A fuera de orden.
  if (s.autoPlaceSwing) JNI::SwingItemVisual();
  const float lo = (std::min)(s.autoPlaceMinDelay, s.autoPlaceMaxDelay);
  const float hi = (std::max)(s.autoPlaceMinDelay, s.autoPlaceMaxDelay);
  s_delayTicks = (int)Random::Float(lo, hi);
}
} // namespace AutoPlace

// ---------------------------------------------------------------------------
// 28. FastUse (spec JAR: spam de C06 pos-look mientras se usa un item)
// ---------------------------------------------------------------------------
namespace FastUse {
void Update(const Settings& s) {
  if (!s.fastUseEnabled || s.menuOpen) return;
  if (!JNI::IsUsingItem()) return;
  JNI::BurstC03((int)s.fastUseSpeed);
  // NOTA JAR: C06PacketPlayerPosLook exacto por tick; BurstC03 es el tren de
  // paquetes de posicion del bridge con el mismo efecto de aceleracion.
}
} // namespace FastUse

// ---------------------------------------------------------------------------
// 29. AutoRespawn (spec JAR: al morir espera Delay y envia PERFORM_RESPAWN)
// Sin C16 en el bridge: el temporizador corre sobre hp<=0 y queda marcado.
// ---------------------------------------------------------------------------
namespace AutoRespawn {
static int s_pending = -1;
void Update(const Settings& s) {
  if (!s.autoRespawnEnabled) { s_pending = -1; return; }
  if (!JNI::IsLocalDead()) { s_pending = -1; return; }
  if (s_pending < 0) s_pending = (int)s.autoRespawnDelay;
  if (s_pending > 0) { s_pending--; return; }
  s_pending = -1;
  JNI::SendRespawnPacket(); // C16 PERFORM_RESPAWN
}
} // namespace AutoRespawn

// ---------------------------------------------------------------------------
// 31. NoJumpDelay (spec JAR: jumpTicks=0 salvo con Scaffold / solo combate)
// ---------------------------------------------------------------------------
namespace NoJumpDelay {
static ULONGLONG s_lastCombat = 0;
void Update(const Settings& s) {
  if (!s.noJumpDelayEnabled) return;
  if (JNI::GetHurtTime() > 0) s_lastCombat = GetTickCount64();
  if (s.noJumpDelayNotScaffold && (s.scaffoldEnabled || s.legitScaffoldEnabled)) return;
  if (s.noJumpDelayCombatOnly && GetTickCount64() - s_lastCombat > 3000) return;
  JNI::ClearJumpTicks(); // jumpTicks (field_70773_bE) = 0 por campo
}
} // namespace NoJumpDelay

// ---------------------------------------------------------------------------
// 32. NoRotate (spec JAR: Silent reescribe S08 con tu yaw/pitch; Cancel lo
// consume y confirma solo posicion). Exige pipeline de paquetes.
// ---------------------------------------------------------------------------
namespace NoRotate {
void Update(const Settings& s) {
  if (!s.noRotateEnabled) return;
  // NOTA JAR: handler "no_rotate" antes de packet_handler sobre S08.
  // Puente pendiente: SetRotationGuard(mode).
  (void)s;
}
} // namespace NoRotate

// ---------------------------------------------------------------------------
// 33. Potions (spec JAR: quita ceguera/nausea/fatiga/lentitud, limpia deb.
// malos y oculta particulas). Sin removePotionEffect en el bridge.
// ---------------------------------------------------------------------------
namespace Potions {
void Update(const Settings& s) {
  if (!s.potionsEnabled) return;
  // IDs 1.8.9: ceguera=15, nausea=9, fatiga minera=4, lentitud=2.
  std::vector<int> active;
  if (!JNI::GetActivePotionIds(active)) return;
  bool hasBlind = false, hasNausea = false, hasFatigue = false, hasSlow = false;
  for (int id : active) {
    if (id == 15) hasBlind = true;
    else if (id == 9) hasNausea = true;
    else if (id == 4) hasFatigue = true;
    else if (id == 2) hasSlow = true;
  }
  if (s.potionsAntiBlind && hasBlind) JNI::ClearPotionEffect(15);
  if (s.potionsAntiNausea && hasNausea) JNI::ClearPotionEffect(9);
  if (s.potionsAntiFatigue && hasFatigue) JNI::ClearPotionEffect(4);
  if (s.potionsAntiSlowness && hasSlow) JNI::ClearPotionEffect(2);
  if (s.potionsAutoClear) {
    // Debuffs negativos restantes (veneno=19, wither=20, debilidad=18,
    // hambre=17, lentitud si no se quito arriba).
    static const int kBad[] = { 2, 4, 7, 9, 15, 17, 18, 19, 20 };
    for (int id : active) {
      for (int b : kBad) {
        if (id == b) {
          const bool covered = (b == 15 && s.potionsAntiBlind) ||
                               (b == 9 && s.potionsAntiNausea) ||
                               (b == 4 && s.potionsAntiFatigue) ||
                               (b == 2 && s.potionsAntiSlowness);
          if (!covered) JNI::ClearPotionEffect(id);
          break;
        }
      }
    }
  }
  // NOTA: Hide Own Particles (DataWatcher obj 7 = 0) no tiene primitiva en
  // el bridge; el toggle persiste para cuando exista.
}
} // namespace Potions

// ---------------------------------------------------------------------------
// 34. MouseRawInput (spec JAR: MouseHelper 1000Hz + escala de sensibilidad)
// ---------------------------------------------------------------------------
namespace MouseRawInput {
void Update(const Settings& s) {
  if (!s.mouseRawEnabled) return;
  // NOTA JAR: sustituye mc.field_71417_B por CustomRawMouseHelper con
  // dx=round(dx*scale). Puente pendiente: SetRawMouseHelper(scale, bypass).
  (void)s;
}
} // namespace MouseRawInput

// ---------------------------------------------------------------------------
// 35. NameHider (spec JAR: "Player" en nombre propio, chat y placas)
// ---------------------------------------------------------------------------
namespace NameHider {
void Update(const Settings& s) {
  if (!s.nameHiderEnabled) return;
  // NOTA JAR: NameFormat + ChatReceived + RenderLiving.Pre cancelado.
  // Puente pendiente: SetNameMask("Player", self/chat/tags).
  (void)s;
}
} // namespace NameHider

// ---------------------------------------------------------------------------
// 36. InventorySync (spec JAR: reescribe transactionID con lastAction+1)
// ---------------------------------------------------------------------------
namespace InventorySync {
void Update(const Settings& s) {
  if (!s.inventorySyncEnabled) return;
  // NOTA JAR: inbound S32 + Container.transactionID por reflexion.
  // Puente pendiente: SyncTransactionIds().
  (void)s;
}
} // namespace InventorySync

// ---------------------------------------------------------------------------
// Update maestro de Player
// ---------------------------------------------------------------------------
void Update(const Settings& s) {
  FastPlace::Update(s);
  SpeedMine::Update(s);
  AutoTool::Update(s);
  RightClicker::Update(s);
  // Blink vive en Modules::Movement (spec JAR movement.Blink, opcion A).
  BlinkFall::Update(s);
  LegitScaffold::Update(s);
  Scaffold::Update(s);
  Clutch::Update(s);
  Safewalk::Update(s);
  BedBreaker::Update(s);
  // NoSlow, Timer e InvWalk ahora viven en SlinkyMovement.
  InvManager::Update(s);
  ChestStealer::Update(s);
  Stasis::Update(s);
  NoFall::Update(s);
  BridgeAssist::Update(s);
  AntiVoid::Update(s);
  AntiAfk::Update(s);
  AntiSuffocate::Update(s);
  AutoBuff::Update(s);
  AutoHead::Update(s);
  AutoJump::Update(s);
  AutoPotion::Update(s);
  AutoPlace::Update(s);
  FastUse::Update(s);
  AutoRespawn::Update(s);
  // FreeLook ahora vive en SlinkyVisual.
  // NoJumpDelay ahora vive en SlinkyMovement.
  NoRotate::Update(s);
  Potions::Update(s);
  MouseRawInput::Update(s);
  NameHider::Update(s);
  InventorySync::Update(s);
}

} // namespace Modules::Player
