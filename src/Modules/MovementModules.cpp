#include "Modules/MovementModules.h"
#include "Modules/SlinkyMovement.h"
#include "Render/Hooks.h"
#include "Util/Config.h"
#include "Util/Random.h"
#include "JNI_Bridge.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <string>

// ---------------------------------------------------------------------------
// MOVEMENT — port del JAR (net.enterprise.client.module.movement).
// Contrato de opciones/defaults/rangos: docs/jar/movement-modules.md.
//
// El bucle de modulos corre a ~500 Hz (Client::TickLoop), asi que los pulsos de
// tecla se REAFIRMAN en cada pasada: en 1.8 `KeyBinding.pressed` solo lo escribe
// el evento de teclado del juego (mismo motivo que SafeWalk).
// ---------------------------------------------------------------------------
namespace Modules::Movement {

// Foco del juego: manda la ventana enganchada; el chequeo por clase/titulo es
// respaldo antes de instalar el hook (mismo criterio que PlayerModules).
static bool IsMinecraftFocused() {
  if (Render::GameWindow() != nullptr) return Render::IsGameForeground();
  HWND fg = GetForegroundWindow();
  if (!fg) return false;
  char cls[256] = {}, title[256] = {};
  GetClassNameA(fg, cls, sizeof(cls));
  GetWindowTextA(fg, title, sizeof(title));
  if (std::string(cls).find("LWJGL") != std::string::npos) return true;
  if (std::string(cls).find("GLFW") != std::string::npos) return true;
  return std::string(title).find("Minecraft") != std::string::npos;
}

// ---------------------------------------------------------------------------
// 1. Sprint (JAR movement.Sprint — opcion "Omni Sprint")
//   isMoving = moveForward != 0 || moveStrafe != 0
//   if (omniSprint && isMoving && foodLevel > 6 && !isSprinting())
//       setSprinting(true)
//   KeyBinding.setKeyBindState(keyBindSprint.getKeyCode(), true)   // cada tick
// El JAR exige ademas inGameHasFocus y lleva un contador interno (lockTicks)
// como guarda tras cambios de foco; reafirmando el pulso cada pasada no hace
// falta (mientras el modulo esta activo nunca soltamos por nuestra cuenta).
// ---------------------------------------------------------------------------
namespace Sprint {
static bool s_pressed = false; // nuestro pulso sobre keyBindSprint

void Update(const Settings& s) {
  if (!s.sprintEnabled) {
    if (s_pressed) {
      // Devolver la tecla al estado del teclado (JAR: restoreSprint).
      const int phys = JNI::BoundKeyPhysicalState("keyBindSprint", "field_151444_V");
      JNI::SetSprintKey(phys == 1);
      s_pressed = false;
    }
    return;
  }
  if (!JNI::IsMinecraftFound() || s.menuOpen || JNI::IsInGui()) return;
  if (!IsMinecraftFocused()) return;

  if (s.sprintOmniSprint) {
    float fwd = 0.0f, strafe = 0.0f;
    if (JNI::GetMoveInput(fwd, strafe) && (fwd != 0.0f || strafe != 0.0f)) {
      const float food = JNI::GetFoodLevel();
      // Sin lectura de comida no se veta (fail-open, como el resto del cliente).
      if ((food < 0.0f || food > 6.0f) && !JNI::IsSprinting()) JNI::SetSprinting(true);
    }
  }
  JNI::SetSprintKey(true);
  s_pressed = true;
}
} // namespace Sprint

// ---------------------------------------------------------------------------
// 2. FastStop (JAR movement.FastStop — opcion "Ground Only")
// Puertas en el orden del JAR: currentScreen == null; groundOnly => onGround;
// hurtTime == 0; !isInWater() && !isInLava(); movimiento 0 en ambos ejes; y
// entonces motionX = 0 / motionZ = 0 (freno instantaneo).
// ---------------------------------------------------------------------------
namespace FastStop {
void Update(const Settings& s) {
  if (!s.fastStopEnabled) return;
  if (s.menuOpen || JNI::IsInGui()) return;
  if (s.fastStopGroundOnly && !JNI::IsOnGround()) return;
  if (JNI::GetHurtTime() > 0) return;
  if (JNI::IsInWater() || JNI::IsInLava()) return;
  float fwd = 0.0f, strafe = 0.0f;
  if (!JNI::GetMoveInput(fwd, strafe)) return;
  if (fwd != 0.0f || strafe != 0.0f) return;
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  if (mx * mx + mz * mz <= 4.0e-4) return; // sin inercia no se toca
  JNI::SetMotion(0.0, my, 0.0);
}
} // namespace FastStop

// ---------------------------------------------------------------------------
// 3. Step (JAR movement.Step — Mode Normal/Legit/Blatant + Max Power)
//   stepHeight(): maxPower -> min(2.5, 2.0) = 2.0
//                 Blatant  -> min(2.0, 2.0) = 2.0
//                 Legit    -> min(1.25, 2.0) = 1.25
//                 Normal   -> 1.0
//   onUpdate(): aplica la altura SOLO si el bloque en
//   BlockPos(floor(x), ceil(y), floor(z)).up(1) es cubo completo
//   (Block.isBlockNormalCube); si no, deja 0.6 (vanilla). onDisable -> 0.6.
// ---------------------------------------------------------------------------
namespace Step {
static float s_applied = 0.6f;

static float JarHeight(const Settings& s) {
  if (s.stepMaxPower) return (std::min)(2.5f, 2.0f);
  switch (s.stepMode) {
  case 2: return (std::min)(2.0f, 2.0f);   // Blatant
  case 1: return (std::min)(1.25f, 2.0f);  // Legit
  default: return 1.0f;                    // Normal
  }
}

void Update(const Settings& s) {
  if (!s.stepEnabled) {
    if (s_applied != 0.6f) { JNI::SetStepHeight(0.6f); s_applied = 0.6f; }
    return;
  }
  if (s.menuOpen || JNI::IsInGui()) return;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const int bx = (int)floor(px);
  const int bz = (int)floor(pz);
  const int by = (int)ceil(py) + 1; // BlockPos(ceil(y)).up(1) del JAR
  const float want = JNI::IsNormalCubeAt(bx, by, bz) ? JarHeight(s) : 0.6f;
  if (want != s_applied && JNI::SetStepHeight(want)) s_applied = want;
}
} // namespace Step

// ---------------------------------------------------------------------------
// 4. IceSpeed (JAR movement.IceSpeed — Slipperiness + Packed ice)
//   apply(): escribe Block.slipperiness de Blocks.ice (y packed_ice si el check
//   esta activo) con el slider (0.989 [0.96..1.05] paso 0.001); restore() al
//   apagar devuelve el vanilla 0.98. El JAR lo hace en onTick con un flag
//   `applied` para no reescribir el campo en cada tick.
// ---------------------------------------------------------------------------
namespace IceSpeed {
static bool s_applied = false;
static float s_value = 0.0f;
static bool s_packed = false;

void Update(const Settings& s) {
  if (!s.iceSpeedEnabled) {
    if (s_applied) {
      JNI::ResetIceSlipperiness();
      s_applied = false;
    }
    return;
  }
  if (!JNI::IsMinecraftFound()) return;
  if (!s_applied || s_value != s.iceSpeedSlipperiness || s_packed != s.iceSpeedPackedIce) {
    if (JNI::SetIceSlipperiness(s.iceSpeedSlipperiness, s.iceSpeedPackedIce)) {
      s_applied = true;
      s_value = s.iceSpeedSlipperiness;
      s_packed = s.iceSpeedPackedIce;
    }
  }
}
} // namespace IceSpeed

// ---------------------------------------------------------------------------
// 5. SnapTap (JAR movement.SnapTap — SOCD Both / Strafe (A/D) / Forward-Back)
// El JAR lee isKeyDown() de W/S/A/D guardando la marca de tiempo de la ultima
// pulsacion (forwardTime/backTime/leftTime/rightTime) y reescribe
// movementInput.moveForward/moveStrafe para que gane la tecla MAS RECIENTE
// cuando las dos opuestas estan pulsadas. Respeta movementInput.sneak
// (aplica el 0.3 vanilla del sigilo al valor escrito).
// Signos vanilla: moveForward W=+1/S=-1, moveStrafe A=+1/D=-1.
// ---------------------------------------------------------------------------
namespace SnapTap {
static bool s_lastW = false, s_lastS = false, s_lastA = false, s_lastD = false;
static ULONGLONG s_tW = 0, s_tS = 0, s_tA = 0, s_tD = 0;

void Update(const Settings& s) {
  if (!s.snapTapEnabled || s.menuOpen || JNI::IsInGui()) return;
  if (!IsMinecraftFocused()) return;
  const int w = JNI::BoundKeyPhysicalState("keyBindForward", "field_74351_w");
  const int b = JNI::BoundKeyPhysicalState("keyBindBack", "field_74368_y");
  const int l = JNI::BoundKeyPhysicalState("keyBindLeft", "field_74370_x");
  const int r = JNI::BoundKeyPhysicalState("keyBindRight", "field_74366_z");
  if (w < 0 || b < 0 || l < 0 || r < 0) return;
  const bool kW = w == 1, kS = b == 1, kA = l == 1, kD = r == 1;
  const ULONGLONG now = GetTickCount64();
  if (kW && !s_lastW) s_tW = now;
  if (kS && !s_lastS) s_tS = now;
  if (kA && !s_lastA) s_tA = now;
  if (kD && !s_lastD) s_tD = now;
  s_lastW = kW; s_lastS = kS; s_lastA = kA; s_lastD = kD;

  const bool axisFB = (s.snapTapMode == 0 || s.snapTapMode == 2);
  const bool axisLR = (s.snapTapMode == 0 || s.snapTapMode == 1);
  const float mult = JNI::IsSneaking() ? 0.3f : 1.0f;
  if (axisFB && kW && kS) JNI::SetMoveForward((s_tW >= s_tS ? 1.0f : -1.0f) * mult);
  if (axisLR && kA && kD) JNI::SetMoveStrafe((s_tA >= s_tD ? 1.0f : -1.0f) * mult);
}
} // namespace SnapTap

// ---------------------------------------------------------------------------
// 6. Timer (JAR movement.Timer — Mode Normal/Legit/Blatant + Max Power)
//   timerSpeed(): maxPower -> min(1.5, 1.3) = 1.3
//                 Blatant  -> 1.15
//                 Legit    -> 1.05
//                 Normal   -> 1.0
//   onUpdate (una vez por tick, como el JAR):
//     if (!alive) { speed = 1.0; tickDebt = 0; }
//     if (maxPower) { speed = timerSpeed(); }
//     else {
//       boolean restoring = isInWater() || hurtTime > 0 || restoreTicks > 0;
//       if (restoring) {         // "paga" la deuda frenando un pelin
//         if (tickDebt > 0) { speed = 0.95; tickDebt -= 0.05; }
//         else { speed = 1.0; tickDebt = 0; }
//         if (hurtTime > 0 || isInWater()) restoreTicks = 20; else --restoreTicks;
//       } else {
//         speed = timerSpeed();
//         if (speed > 1.0) { tickDebt += speed - 1.0; tickDebt = min(tickDebt, 20); }
//       }
//     }
//   onDisable -> speed 1.0, tickDebt 0, restoreTicks 0.
// La deuda y restoreTicks son POR TICK del juego (20 Hz), asi que el paso se
// limita a 50 ms aunque el bucle corra a ~500 Hz.
// ---------------------------------------------------------------------------
namespace Timer {
static float s_tickDebt = 0.0f;
static int s_restoreTicks = 0;
static bool s_active = false;
static ULONGLONG s_nextStep = 0;

static float JarSpeed(const Settings& s) {
  float v = s.timerMaxPower ? 1.5f
                            : (s.timerMode == 2 ? 1.15f : (s.timerMode == 1 ? 1.05f : 1.0f));
  if (v > 1.3f) v = 1.3f; // tope del JAR
  return v;
}

void Update(const Settings& s) {
  if (!s.timerEnabled) {
    if (s_active) {
      JNI::SetTimerSpeed(1.0f);
      s_tickDebt = 0.0f;
      s_restoreTicks = 0;
      s_active = false;
    }
    return;
  }
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return; // un paso por tick del juego (~20 Hz)
  s_nextStep = now + 50;
  s_active = true;

  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
    JNI::SetTimerSpeed(1.0f);
    s_tickDebt = 0.0f;
    return;
  }
  float hp = 20.0f, maxHp = 20.0f;
  const bool alive = JNI::GetLocalHealth(hp, maxHp) ? (hp > 0.0f) : true;
  if (!alive) {
    JNI::SetTimerSpeed(1.0f);
    s_tickDebt = 0.0f;
    return;
  }
  if (s.timerMaxPower) {
    JNI::SetTimerSpeed(JarSpeed(s));
    return;
  }
  const bool hurt = JNI::GetHurtTime() > 0;
  const bool water = JNI::IsInWater();
  if (water || hurt || s_restoreTicks > 0) {
    if (s_tickDebt > 0.0f) {
      JNI::SetTimerSpeed(0.95f);
      s_tickDebt -= 0.05f;
    } else {
      JNI::SetTimerSpeed(1.0f);
      s_tickDebt = 0.0f;
    }
    if (hurt || water) s_restoreTicks = 20;
    else if (s_restoreTicks > 0) --s_restoreTicks;
    return;
  }
  const float sp = JarSpeed(s);
  JNI::SetTimerSpeed(sp);
  if (sp > 1.0f) {
    s_tickDebt += sp - 1.0f;
    if (s_tickDebt > 20.0f) s_tickDebt = 20.0f;
  }
}
} // namespace Timer

// ---------------------------------------------------------------------------
// 7. FastLadder (JAR movement.FastLadder — Speed 0.35 [0.15..0.8])
//   if (isOnLadder() && isCollidedHorizontally() && !isSneaking()
//       && moveForward > 0) motionY = speed
// ---------------------------------------------------------------------------
namespace FastLadder {
void Update(const Settings& s) {
  if (!s.fastLadderEnabled) return;
  if (s.menuOpen || JNI::IsInGui()) return;
  if (!JNI::IsOnLadder() || !JNI::IsCollidedHorizontally()) return;
  if (JNI::IsSneaking()) return;
  float fwd = 0.0f, strafe = 0.0f;
  if (!JNI::GetMoveInput(fwd, strafe)) return;
  if (fwd <= 0.0f) return;
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  JNI::SetMotion(mx, (double)s.fastLadderSpeed, mz);
}
} // namespace FastLadder

// ---------------------------------------------------------------------------
// 8. AntiPush (JAR movement.AntiPush — Mode Normal/Legit/Blatant + Max Power)
//   Recorre las entidades alrededor: si hay alguna a <= 1.2 bloques (el JAR
//   compara distancias al cuadrado contra 1.44) y el tier no es Normal (o esta
//   Max Power) sube entityCollisionReduction a 0.5 (Legit) / 1.0 (Blatant,
//   MaxPower: "anula por completo el empuje"). onDisable devuelve el original.
//   NOTA: la busqueda de "entidad cerca" usa el objetivo del bridge (jugadores).
// ---------------------------------------------------------------------------
namespace AntiPush {
static bool s_saved = false;
static float s_original = 0.0f;

void Update(const Settings& s) {
  if (!s.antiPushEnabled) {
    if (s_saved) {
      JNI::SetEntityCollisionReduction(s_original);
      s_saved = false;
    }
    return;
  }
  if (s.menuOpen || JNI::IsInGui()) return;
  if (!s.antiPushMaxPower && s.antiPushMode == 0) return; // Normal sin MaxPower: nada
  if (!s_saved && JNI::GetEntityCollisionReduction(s_original)) s_saved = true;
  double tx = 0.0, ty = 0.0, tz = 0.0;
  if (!JNI::GetBestTarget(tx, ty, tz, 1.2f, 180.0f)) return;
  const float value = (s.antiPushMode == 2 || s.antiPushMaxPower) ? 1.0f : 0.5f;
  JNI::SetEntityCollisionReduction(value);
}
} // namespace AntiPush

// ---------------------------------------------------------------------------
// 9. KeepSprint (JAR movement.KeepSprint — 4 modos + 7 opciones)
//   onAttack(): gates groundOnly / chance / onlyReduceReach (>2.8m) / exigir
//   sprint o input adelante; luego por modo:
//     "Grim (Packet)"   -> if (isSprinting()) { setSprinting(false);
//                          pendingReSprint = true; }  (en el tick siguiente
//                          setSprinting(true) si Smart SprintSync)
//     "Legit (W-Tap)"   -> suelta la tecla W un tick y la devuelve
//     "Smooth Adaptive" -> motionX/Z *= 1.4166666666666667 (2.975/2.1)
//     "Motion Boost"    -> motionX/Z *= clamp(momentum/100, 0.6, 1.0) *
//                          (1 - slow/100)
//   El JAR recibe el golpe por AttackEntityEvent; aqui se detecta por el borde
//   de hurtTime del objetivo en rango (mismo criterio que el resto del cliente).
// ---------------------------------------------------------------------------
namespace KeepSprint {
static int s_prevHurt = 0;
static bool s_pendingReSprint = false;
static ULONGLONG s_reSprintAt = 0;
static bool s_wtap = false;
static ULONGLONG s_wtapUntil = 0;

static void Boost(double k) {
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx * k, my, mz * k);
}

static void RestoreForward() {
  const int w = JNI::BoundKeyPhysicalState("keyBindForward", "field_74351_w");
  if (w >= 0) JNI::SetForwardKey(w == 1);
  s_wtap = false;
}

void Update(const Settings& s) {
  const ULONGLONG now = GetTickCount64();

  if (!s.keepSprintEnabled) {
    if (s_wtap) RestoreForward();
    s_pendingReSprint = false;
    s_prevHurt = 0;
    return;
  }
  if (s.menuOpen || JNI::IsInGui()) return;

  // Cola de la accion (el JAR lo hace en el tick siguiente).
  if (s_wtap && now >= s_wtapUntil) RestoreForward();
  if (s_pendingReSprint && now >= s_reSprintAt) {
    if (s.keepSprintSmartSync && !JNI::IsSprinting()) JNI::SetSprinting(true);
    s_pendingReSprint = false;
  }

  if (s.keepSprintWeaponsOnly && !JNI::IsHoldingWeapon()) return;
  if (s.keepSprintGroundOnly && !JNI::IsOnGround()) return;

  int hurt = 0;
  double tx = 0.0, ty = 0.0, tz = 0.0;
  const bool hasTarget = JNI::GetBestTarget(tx, ty, tz, 4.5f, 180.0f);
  bool hit = false;
  if (hasTarget && JNI::GetTargetHurtTime(4.5f, hurt)) {
    if (hurt > 0 && s_prevHurt == 0) hit = true;
    s_prevHurt = hurt;
  } else {
    s_prevHurt = 0;
  }
  if (!hit) return;
  if (Random::Float(0.0f, 100.0f) > s.keepSprintChance) return;

  if (s.keepSprintOnlyReduceReach) {
    double px = 0.0, py = 0.0, pz = 0.0;
    float yaw = 0.0f, pitch = 0.0f;
    if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
    const double dx = tx - px, dy = ty - py, dz = tz - pz;
    if (sqrt(dx * dx + dy * dy + dz * dz) < 2.8) return;
  }
  float fwd = 0.0f, strafe = 0.0f;
  const bool moving = JNI::GetMoveInput(fwd, strafe) && fwd > 0.0f;
  if (!JNI::IsSprinting() && !moving) return;

  switch (s.keepSprintMode) {
  case 0: // Grim (Packet)
    if (JNI::IsSprinting()) {
      JNI::SetSprinting(false);
      s_pendingReSprint = true;
      s_reSprintAt = now + 50;
    }
    break;
  case 1: // Legit (W-Tap)
    JNI::SetForwardKey(false);
    s_wtap = true;
    s_wtapUntil = now + 50;
    break;
  case 2: // Smooth Adaptive
    Boost(1.4166666666666667);
    if (s.keepSprintSmartSync && !JNI::IsSprinting()) JNI::SetSprinting(true);
    break;
  default: { // Motion Boost
    double k = (double)s.keepSprintMomentum / 100.0;
    if (k < 0.6) k = 0.6;
    if (k > 1.0) k = 1.0;
    k *= 1.0 - (double)s.keepSprintSlowPct / 100.0;
    Boost(k);
    if (s.keepSprintSmartSync && !JNI::IsSprinting()) JNI::SetSprinting(true);
    break;
  }
  }
}
} // namespace KeepSprint

// ---------------------------------------------------------------------------
// 11. TerrainSpeed (JAR movement.TerrainSpeed — Mode Watchdog/Legit)
//   La rama Legit del JAR esta VACIA (solo actua Watchdog). Watchdog:
//     LOSA  : bloque (x, y-0.5, z) == BlockSlab y no (Scaffold || Speed ||
//             KillAura) y sin tecla S -> offSlabTicks = 0; si no ++ y al llegar
//             a 1: motionX *= 0.9; motionZ *= 0.9
//     ESCAL.: bloque (x, y-0.5, z) == BlockStairs y !Scaffold && !Speed &&
//             !KillAura && W pulsada && posY == floor(posY) + 0.5
//             -> motionX *= 3.98; motionZ *= 3.98; offStairTicks = 0
//             si no: ++offStairTicks; al llegar a 1 -> motionX = motionZ = 0;
//             y si offStairTicks < 2 -> motionY = -0.0784 + soltar la tecla de
//             salto (el "salto falso" del JAR).
//   Sin primitiva de pociones no se aplica el veto de pocion de salto.
// ---------------------------------------------------------------------------
namespace TerrainSpeed {
static int s_offSlab = 0;
static int s_offStair = 0;

static bool OnSlabAt(double px, double py, double pz) {
  if (!JNI::IsBlockInstanceAt((int)floor(px), (int)floor(py - 0.5), (int)floor(pz),
                              "net/minecraft/block/BlockSlab"))
    return false;
  return py == floor(py) + 0.5;
}

static bool OnStairsAt(double px, double py, double pz) {
  return JNI::IsBlockInstanceAt((int)floor(px), (int)floor(py - 0.5), (int)floor(pz),
                                "net/minecraft/block/BlockStairs");
}

static void DampXZ(double k) {
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx * k, my, mz * k);
}

void Update(const Settings& s) {
  if (!s.terrainSpeedEnabled) {
    s_offSlab = 0;
    s_offStair = 0;
    return;
  }
  if (s.menuOpen || JNI::IsInGui()) return;
  if (s.terrainSpeedMode != 0) return; // Legit: el JAR no hace nada
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  // Veto del JAR: nada con Scaffold o Speed activos o con objetivo de aura.
  if (s.scaffoldEnabled || s.speedEnabled || s.killAuraEnabled) return;

  // --- Losas -----------------------------------------------------------
  if (OnSlabAt(px, py, pz) && !(GetAsyncKeyState('S') & 0x8000)) {
    s_offSlab = 0;
  } else if (++s_offSlab == 1) {
    DampXZ(0.9);
  }

  // --- Escaleras -------------------------------------------------------
  float fwd = 0.0f, strafe = 0.0f;
  const bool forward = JNI::GetMoveInput(fwd, strafe) && fwd > 0.0f;
  if (OnStairsAt(px, py, pz) && forward && py == floor(py) + 0.5) {
    DampXZ(3.98);
    s_offStair = 0;
    return;
  }
  if (++s_offStair == 1) {
    double mx = 0.0, my = 0.0, mz = 0.0;
    if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(0.0, my, 0.0);
  }
  if (s_offStair < 2) {
    double mx = 0.0, my = 0.0, mz = 0.0;
    if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx, -0.0784, mz);
    JNI::SetJumpKey(false);
  }
}
} // namespace TerrainSpeed
// ---------------------------------------------------------------------------
// 10. InvMove (JAR movement.InvMove — Container/Inventory/Sprint/Sneak/Girar)
//   canInvMove(): la pantalla abierta debe estar permitida (contenedor o
//   inventario) segun las opciones. doInvMove(): reafirma las teclas de
//   movimiento segun el TECLADO (al abrir una GUI el juego las suelta con
//   unPressAllKeys, asi que hay que volver a pulsarlas). handleGuiRotation():
//   flechas para girar, a ritmo de tick con Rotate Speed.
// ---------------------------------------------------------------------------
namespace InvMove {
static bool s_synced = false;
static ULONGLONG s_nextRot = 0;

static bool ScreenAllowed(const Settings& s, const char* cls) {
  if (!cls) return false;
  const std::string c = cls;
  if (c.find("GuiInventory") != std::string::npos) return s.invMoveInventory;
  if (c.find("GuiContainer") != std::string::npos ||
      c.find("GuiChest") != std::string::npos ||
      c.find("GuiFurnace") != std::string::npos ||
      c.find("GuiDispenser") != std::string::npos ||
      c.find("GuiHopper") != std::string::npos ||
      c.find("GuiBrewing") != std::string::npos)
    return s.invMoveContainer;
  return false; // chat, pausa, etc.
}

// Devuelve las teclas al estado del teclado (JAR: noInvMove).
static void SyncKeys(const Settings& s) {
  const int w = JNI::BoundKeyPhysicalState("keyBindForward", "field_74351_w");
  const int b = JNI::BoundKeyPhysicalState("keyBindBack", "field_74368_y");
  const int l = JNI::BoundKeyPhysicalState("keyBindLeft", "field_74370_x");
  const int r = JNI::BoundKeyPhysicalState("keyBindRight", "field_74366_z");
  if (w >= 0) JNI::SetForwardKey(w == 1);
  if (b >= 0) JNI::SetBackKey(b == 1);
  if (l >= 0) JNI::SetLeftKey(l == 1);
  if (r >= 0) JNI::SetRightKey(r == 1);
  if (s.invMoveAllowSprint) {
    const int sp = JNI::BoundKeyPhysicalState("keyBindSprint", "field_151444_V");
    if (sp >= 0) JNI::SetSprintKey(sp == 1);
  }
  if (s.invMoveAllowSneak) {
    const int sn = JNI::BoundKeyPhysicalState("keyBindSneak", "field_74311_E");
    if (sn >= 0) JNI::SetSneakKey(sn == 1);
  }
}

void Update(const Settings& s) {
  if (!s.invWalkEnabled || !JNI::IsInGui() || !ScreenAllowed(s, JNI::ScreenClass())) {
    if (s_synced) {
      SyncKeys(s);
      s_synced = false;
    }
    return;
  }
  SyncKeys(s);
  s_synced = true;

  if (s.invMoveRotateInGui) {
    const ULONGLONG now = GetTickCount64();
    if (now < s_nextRot) return;
    s_nextRot = now + 50; // un paso por tick de juego
    double px = 0.0, py = 0.0, pz = 0.0;
    float yaw = 0.0f, pitch = 0.0f;
    if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
    const float step = s.invMoveRotateSpeed;
    float ny = yaw, np = pitch;
    if (GetAsyncKeyState(VK_LEFT) & 0x8000) ny -= step;
    if (GetAsyncKeyState(VK_RIGHT) & 0x8000) ny += step;
    if (GetAsyncKeyState(VK_UP) & 0x8000) np -= step;
    if (GetAsyncKeyState(VK_DOWN) & 0x8000) np += step;
    if (np > 90.0f) np = 90.0f;
    if (np < -90.0f) np = -90.0f;
    if (ny != yaw || np != pitch) JNI::SetPlayerAngles(ny, np);
  }
}
} // namespace InvMove

// ---------------------------------------------------------------------------
// 12. Blink (JAR movement.Blink — opcion "Teleport on disable")
// OPCION A (acordada): no se puede retener los paquetes SALIENTES que el JAR
// intercepta con un ChannelDuplexHandler inyectado en el pipeline de Netty, asi
// que se conserva el comportamiento de nuestro cliente y se añade la opcion del
// JAR: al apagar, un unico teleport al endpoint registrado (en lugar de
// reenviar el rastro de paquetes). Se registra la posicion en cada pasada
// mientras esta activo.
// ---------------------------------------------------------------------------
namespace Blink {
static bool s_active = false;
static bool s_hasPoint = false;
static double s_x = 0.0, s_y = 0.0, s_z = 0.0;

void Update(const Settings& s) {
  if (!s.blinkEnabled) {
    if (s_active && s.blinkTeleportOnDisable && s_hasPoint) {
      JNI::SetPlayerPosition(s_x, s_y, s_z);
      JNI::SetMotion(0.0, 0.0, 0.0);
    }
    s_active = false;
    s_hasPoint = false;
    return;
  }
  if (s.blinkDisableOnFall && JNI::GetFallDistance() > 3.0f) {
    s_active = true; // en caida larga no se actualiza el endpoint
    return;
  }
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  s_x = px;
  s_y = py;
  s_z = pz;
  s_hasPoint = true;
  s_active = true;
}
} // namespace Blink

// ---------------------------------------------------------------------------
// 13. JumpReset (port del JAR movement.JumpReset)
//   Flujo del JAR: onUpdate (1 paso por tick) -> damp del KB -> sprint restore
//   al aterrizar -> releaseJumpKey -> salto programado de Legit -> (Smart) pico
//   de velocidad >= Min KB -> borde de hurtTime -> tryReset / tryLegitReset.
//   - isMeleeHurt: atacante real (getAITarget), golpe <= 10 ticks, distancia
//     <= 7 m y el atacante golpeando/herido hace poco (o golpe <= 2 ticks).
//   - conditionsAllow: Require player attacker / sword-axe / Only vs sprinting /
//     Disable vs blocking / Disable at low health (esta ultima vive aqui).
//   - tryReset/tryPacketReset: cooldown en ticks y passChance (chance % y ademas
//     el JAR descarta 1 de cada 5). tryLegitReset: retardo gaussiano
//     (media = (min+max)/2, sigma = max(1, (max-min)/4)) que se dispara en el
//     onUpdate siguiente.
//   - doReset: tecla de SALTO (release en 1..2 ticks, 0 con Max Power) y, SOLO
//     si Cancel Knockback esta activo, amortiguacion del KB en 3 ticks
//     (factor = pow(1 - reduccion/100, 1/3); con Max Power anula de golpe).
//   - Smart: el JAR reacciona al paquete S12 de velocidad (PacketInterceptor).
//     Sin interceptor se replica con el pico de motion horizontal del tick
//     (misma magnitud y mismo umbral Min KB). Documentado como aproximacion.
// ---------------------------------------------------------------------------
namespace JumpReset {
// Estado equivalente a los campos del JAR.
static int s_trackedId = -2147483647 - 1;
static int s_prevHurt = 0;
static int s_ticks = 0;             // ticksExisted del ultimo paso
static int s_lastResetTick = -100;
static int s_jumpReleaseTick = -100;
static int s_suppressUntil = -100;
static int s_dampingTicks = 0;
static double s_dampingFactor = 1.0;
static bool s_pendingSprint = false;
static bool s_wasAirborne = false;
static bool s_jumpHeld = false;
static long long s_legitJumpAtMs = -1;
static float s_prevSpeed = -1.0f;   // para el pico de motion del modo Smart (KB)
static int s_lastProcessedTick = -1;  // ultimo tick con la amortiguacion aplicada
static ULONGLONG s_nextStep = 0;

static double Rand01() { return (double)Random::Float(0.0f, 1.0f); }

// nextGaussian del JAR (Box-Muller sobre uniformes).
static double Gauss() {
  double u1 = Rand01();
  if (u1 < 1e-9) u1 = 1e-9;
  const double u2 = Rand01();
  return sqrt(-2.0 * log(u1)) * cos(2.0 * 3.141592653589793 * u2);
}

static float HorizSpeed() {
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return -1.0f;
  return (float)sqrt(mx * mx + mz * mz);
}

// pressJumpKey: tecla de salto a true y release en 1..2 ticks (0 con Max Power).
static void PressJump(const Settings& s) {
  JNI::SetJumpKey(true);
  s_jumpHeld = true;
  s_jumpReleaseTick = s_ticks + 1 + (s.autoJumpResetMaxPower ? 0 : (int)(Rand01() * 2.0));
}

// releaseJumpKey: restaura la tecla al estado FISICO (Save Move Keys del JAR).
static void ReleaseJump() {
  if (s_jumpReleaseTick < 0 || s_ticks < s_jumpReleaseTick) return;
  s_jumpReleaseTick = -100;
  const int phys = JNI::BoundKeyPhysicalState("keyBindJump", "field_74314_A");
  JNI::SetJumpKey(phys > 0);
  s_jumpHeld = false;
}

// restoreSprint: si el jugador lleva sprint (o W) pulsado -> sprint + sprinting.
static void RestoreSprint() {
  const int spr = JNI::BoundKeyPhysicalState("keyBindSprint", "field_151444_V");
  const int fwd = JNI::BoundKeyPhysicalState("keyBindForward", "field_74351_w");
  if (spr <= 0 && fwd <= 0) return;
  JNI::SetSprintKey(true);
  JNI::SetSprinting(true);
}

// passChance: chance % y ademas el JAR descarta 1 de cada 5 (nextInt(100) < 20).
static bool PassChance(const Settings& s) {
  if (Rand01() * 100.0 >= (double)s.autoJumpResetChance) return false;
  return (int)(Rand01() * 100.0) >= 20;
}

// conditionsAllow: condiciones sobre el ATACANTE (el JAR las evalua solo sin
// Max Power). disableLowHp vive aqui, no en las puertas previas.
static bool ConditionsAllow(const Settings& s, float hpPct, bool hasAtt,
                            bool attPlayer, bool attWeapon, bool attSprint, bool attBlocking) {
  if (!hasAtt) return true;
  if (s.autoJumpResetReqPlayer && !attPlayer) return false;
  if (s.autoJumpResetReqWeapon && !attWeapon) return false;
  if (s.autoJumpResetSprintingAttacker && !attSprint) return false;
  if (s.autoJumpResetDisableBlocking && attPlayer && attBlocking) return false;
  if (s.autoJumpResetDisableLowHp && hpPct < s.autoJumpResetLowHpPct) return false;
  return true;
}

// doReset: salto + (solo si Cancel Knockback) amortiguacion del KB + sprint.
// NOTA (2026-09-23): la amortiguacion vive en el bucle del Update y se aplica
// UNA vez por tick de juego (ver el bloque "Amortiguacion del KB"). Con
// Max Power el factor es 0 -> ESR (cancelacion total en el tick del golpe): es
// el modo deliberadamente blatant del JAR, asi que su uso espera flags de AntiKB.
static void DoReset(const Settings& s) {
  PressJump(s);
  if (s.autoJumpResetCancelKb) {
    double f = s.autoJumpResetMaxPower ? 0.0 : (1.0 - (double)s.autoJumpResetKbReduction / 100.0);
    if (f < 0.0) f = 0.0;
    if (f > 1.0) f = 1.0;
    if (s.autoJumpResetMaxPower) {
      double mx = 0.0, my = 0.0, mz = 0.0;
      if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx * f, my, mz * f);
    } else {
      s_dampingFactor = pow(f, 1.0 / 3.0);  // JAR: pow(f, 0.3333) en 3 ticks
      s_dampingTicks = 3;
    }
  }
  if (s.autoJumpResetSprintRestore) {
    s_pendingSprint = true;
    s_wasAirborne = false;
  }
}

// Puertas comunes del JAR (groundOnly / onlyInCombat se saltan con Max Power).
static bool CommonGates(const Settings& s, bool onGround, bool inCombat) {
  if (s.autoJumpResetGroundOnly && !s.autoJumpResetMaxPower && !onGround) return false;
  if (s.autoJumpResetOnlyCombat && !inCombat && !s.autoJumpResetMaxPower) return false;
  return true;
}

// tryPacketReset: camino del paquete de velocidad (el JAR lo dispara desde su
// PacketInterceptor). Aqui lo dispara el pico de motion del modo Smart.
static void TryPacketReset(const Settings& s, bool onGround, bool inCombat) {
  if (!CommonGates(s, onGround, inCombat)) return;
  if (!s.autoJumpResetMaxPower) {
    if ((double)(s_ticks - s_lastResetTick) < (double)s.autoJumpResetCooldown) return;
    if (!PassChance(s)) return;
  }
  DoReset(s);
  s_lastResetTick = s_ticks;
  s_suppressUntil = s_ticks + 3;
}

// tryReset (Smart/Normal): exige dano valido y respeto de cooldown/chance.
static void TryReset(const Settings& s, bool onGround, bool inCombat, bool validDamage) {
  if (!CommonGates(s, onGround, inCombat)) return;
  if (!s.autoJumpResetMaxPower) {
    if (!validDamage) { s_lastResetTick = s_ticks; return; }
    if ((double)(s_ticks - s_lastResetTick) < (double)s.autoJumpResetCooldown) return;
    if (!PassChance(s)) return;
  }
  DoReset(s);
  s_lastResetTick = s_ticks;
}

// tryLegitReset: programa el salto con retardo gaussiano
// (media = (min+max)/2, sigma = max(1, (max-min)/4), clampeado a [min, max]).
static void TryLegitReset(const Settings& s, bool onGround, bool inCombat, bool validDamage) {
  if (!CommonGates(s, onGround, inCombat)) return;
  if (!s.autoJumpResetMaxPower) {
    if (!validDamage) return;
    if ((double)(s_ticks - s_lastResetTick) < (double)s.autoJumpResetCooldown) return;
    if (!PassChance(s)) return;
  }
  double lo = s.autoJumpResetReactionMin;
  double hi = s.autoJumpResetReactionMax;
  if (hi < lo) { const double t = lo; lo = hi; hi = t; }
  const double mean = (lo + hi) / 2.0;
  const double sd = (std::max)(1.0, (hi - lo) / 4.0);
  double delay = mean + Gauss() * sd;
  if (delay < lo) delay = lo;
  if (delay > hi) delay = hi;
  s_legitJumpAtMs = (long long)GetTickCount64() + (long long)delay;
  s_lastResetTick = s_ticks;
}

void Update(const Settings& s) {
  const ULONGLONG now = GetTickCount64();
  if (!s.autoJumpResetEnabled) {
    // Reset tracking del JAR (onDisable/resetTracking).
    if (s_jumpHeld) { JNI::SetJumpKey(false); s_jumpHeld = false; }
    s_jumpReleaseTick = -100;
    s_trackedId = -2147483647 - 1;
    s_prevHurt = 0;
    s_lastResetTick = -100;
    s_suppressUntil = -100;
    s_dampingTicks = 0;
    s_pendingSprint = false;
    s_wasAirborne = false;
    s_legitJumpAtMs = -1;
    s_prevSpeed = -1.0f;
    s_lastProcessedTick = -1;
    return;
  }
  if (s.menuOpen || JNI::IsInGui()) return;
  if (now < s_nextStep) return;   // un paso por tick de juego (~20 Hz)
  s_nextStep = now + 50;

  int ticks = 0, selfId = 0, hurt = 0, lastAtk = 0;
  bool hasAtt = false, attPlayer = false, attSwing = false, attHurt = false;
  bool attWeapon = false, attSprint = false, attBlocking = false;
  double dist = 0.0;
  if (!JNI::GetAttackInfo(ticks, selfId, hurt, lastAtk, hasAtt, attPlayer, dist,
                          attSwing, attHurt, attWeapon, attSprint, attBlocking)) {
    s_trackedId = -2147483647 - 1;
    s_prevHurt = 0;
    return;
  }
  s_ticks = ticks;
  const bool onGround = JNI::IsOnGround();
  // isInCombat del JAR: hurtTime > 0 o (hay atacante y su golpe <= 60 ticks).
  const bool inCombat = (hurt > 0) || (hasAtt && (ticks - lastAtk) <= 60);

  // 1) Amortiguacion del KB (motionX/Z *= factor durante N ticks).
  //
  // CAUSA REAL de "failed AntiKB" (2026-09-23): el contador se decrementaba por
  // ITERACION del hilo de modulos (~2 ms), no por tick de juego, asi que los 3
  // ticks del JAR se aplicaban en ~6 ms. Resultado: pow(f, 1/3) tres veces
  // seguidas = f entero en un solo tick, o sea el knockback recibido anulado de
  // golpe (75-100%). El servidor predice el KB que aplica y ve al cliente
  // moverse una fraccion -> alerta AntiKB en CADA golpe.
  // Ahora: exactamente UNA aplicacion por tick de juego (ticksExisted), que es
  // el reparto gradual del JAR.
  if (s_dampingTicks > 0 && ticks != s_lastProcessedTick) {
    double mx = 0.0, my = 0.0, mz = 0.0;
    if (JNI::GetMotion(mx, my, mz))
      JNI::SetMotion(mx * s_dampingFactor, my, mz * s_dampingFactor);
    --s_dampingTicks;
  }
  // El tick queda marcado aunque luego se corte el paso: asi ninguna rama de
  // abajo puede aplicar dos amortiguaciones dentro del mismo tick.
  s_lastProcessedTick = ticks;
  // 2) Sprint restaurado al volver a tocar suelo (pendingSprintRestore/wasAirborne).
  if (s_pendingSprint && s_wasAirborne && onGround) {
    s_pendingSprint = false;
    s_wasAirborne = false;
    RestoreSprint();
  }
  if (s_pendingSprint && !onGround) s_wasAirborne = true;
  // 3) Soltar la tecla de salto del reset anterior.
  ReleaseJump();
  // 4) Salto programado del modo Legit (legitJumpAtMs).
  if (s_legitJumpAtMs >= 0) {
    if ((long long)now >= s_legitJumpAtMs) {
      s_legitJumpAtMs = -1;
      DoReset(s);
      s_lastResetTick = s_ticks;
      s_suppressUntil = s_ticks + 3;
    }
    return;  // mientras espera la reaccion no evalua el borde de daño
  }

  // 5) Smart: el JAR reacciona al paquete de velocidad (S12) si su magnitud
  //    horizontal >= Min KB; sin interceptor se detecta su efecto: el pico de
  //    motion horizontal del tick.
  const float sp = HorizSpeed();
  if (sp >= 0.0f) {
    if (s.autoJumpResetMode == 0 && s_prevSpeed >= 0.0f &&
        sp - s_prevSpeed >= s.autoJumpResetMinKb)
      TryPacketReset(s, onGround, inCombat);
    s_prevSpeed = sp;
  }

  // 6) Tracking por jugador (respawn/cambio de mundo) + borde de hurtTime.
  if (s_trackedId != selfId) {
    s_trackedId = selfId;
    s_prevHurt = hurt;
    return;
  }
  if (hurt > s_prevHurt && s_ticks >= s_suppressUntil) {
    // Deteccion universal de dano (Vape 4.21):
    // Si hay atacante rastreado se evaluan condiciones de combate; si no (servidores
    // multijugador que no sincronizan lastAttacker), se valida combate o proximidad de rival.
    const bool meleeHurt = hasAtt ? ((ticks - lastAtk) <= 10 && dist <= 7.0 &&
                                    (attSwing || attHurt || (ticks - lastAtk) <= 2))
                                  : inCombat;
    float hp = 20.0f, maxHp = 20.0f;
    if (!JNI::GetLocalHealth(hp, maxHp) || maxHp <= 0.0f) maxHp = 20.0f;
    const float hpPct = hp * 100.0f / (std::max)(1.0f, maxHp);
    bool condAllow = true;
    if (hasAtt) {
      condAllow = ConditionsAllow(s, hpPct, hasAtt, attPlayer, attWeapon,
                                  attSprint, attBlocking);
    } else if (s.autoJumpResetReqPlayer) {
      double dtx, dty, dtz;
      condAllow = JNI::GetBestTarget(dtx, dty, dtz, 6.0f, 180.0f);
    }
    const bool validDamage = meleeHurt && condAllow;
    if (s.autoJumpResetMode == 2) TryLegitReset(s, onGround, inCombat, validDamage);
    else TryReset(s, onGround, inCombat, validDamage);
  }
  s_prevHurt = hurt;
}
} // namespace JumpReset

// ---------------------------------------------------------------------------
// Dispatcher (lotes 1 y 2).
// ---------------------------------------------------------------------------
void Update(const Settings& s) {
  SlinkyMovement::Update(s);
}

} // namespace Modules::Movement
