#include "Modules/Modules.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "Util/Random.h"
#include "Util/ControlClaims.h"
#include "Util/InertialSmoother.h"
#include "JNI_Bridge.h"
#include <windows.h>
#include <cmath>
#include <algorithm>

namespace Modules::AimAssist {

// ---------------------------------------------------------------------------
// Cadencia CONTINUA (2026-09-23, reporte "la rotacion es muy entrecortada")
// ---------------------------------------------------------------------------
// El motor daba UN escalon de tamano fijo por periodo (10 ms en eventMode
// Render, 50 ms en Tick). A 60 FPS eso reparte mal: un frame ve 1 escalon y el
// siguiente 2, y la camara avanza a saltos -el "entrecortado"-. Ademas el
// escalon no miraba el tiempo real transcurrido, asi que el jitter del hilo de
// modulos (~500 Hz) se veia como velocidad angular irregular.
//
// Ahora el movimiento es CONTINUO: cada llamada aplica lo que corresponde al
// tiempo REAL transcurrido (`dt`), con la misma velocidad angular de antes pero
// repartida en trozos iguales. `kAimMinStepMs` es solo un suelo para no machacar
// JNI con el hilo a 500 Hz; la cadencia la define el dt, no el gate.
static constexpr ULONGLONG kAimMinStepMs = 4;
// Periodos nominales por modo de evento (documentales: el dt manda).
static constexpr double kAimPeriodTickMs = 50.0;
static constexpr double kAimPeriodRenderMs = 10.0;
static constexpr double kAimRiseRefMs = 20.0;  // referencia del modo Rise (JAR)

// ---------------------------------------------------------------------------
// AimAssist — port fiel del motor del JAR
// (`net.enterprise.client.module.combat.AimAssist`)
//
// Lo que hacia la version anterior y por que flagueaba:
//  - Apuntaba SIEMPRE al centro exacto del enemigo, cada paso, con paso
//    proporcional => micro-correcciones continuas y mira "pegada" (patron de
//    aimbot clasico).
//  - Convertia grados a "counts" de raton con un factor FIJO de 0.15 grados por
//    count. Eso solo es cierto con sensibilidad ~0.5: con sens 1.0 son 0.61
//    grados por count, asi que el giro real por tick salia hasta ~4x lo pedido
//    (los checks de Aim/velocidad de rotacion lo ven cantado).
//  - Ignoraba el modo Tejas y el Rise Adaptive (el modo por DEFECTO del JAR) y
//    el GCD patch estaba declarado pero no se usaba.
//
// Lo que hace el JAR (y ahora este modulo):
//  - getEnemy: el jugador de MENOR |fov| dentro de distancia/maxAngle (no el mas
//    cercano), con filtro de vision (Through block off) y de equipo.
//  - Normal: calcula el RECTANGULO (yaw/pitch) de la hitbox
//    (expand(-0.05,-0.9,-0.1).offset(0,0.405,0)), y solo mueve si la mira esta
//    FUERA de ese rango, con un paso MAXIMO constante (Horizontal/Vertical speed)
//    via rotMove = from + clamp(wrap(to-from), +-paso). Ruido de +-0.15 grados
//    regenerado cada 80..280 ms.
//  - Rise Adaptive: paso proporcional (delta * speed * 0.045 * distFactor *
//    timeFactor) con jitter de +-(0.5*0.08).
//  - Tejas: paso basado en el fov con randoms (Speed 1/2 yaw/pitch), pitch
//    opcional con offset en bloques, y Blatant mode = snap al centro.
//  - Escribe rotationYaw/rotationPitch directamente. Con GCD patch cuantiza el
//    delta a pasos reales de raton (f = sens*0.6+0.2, gcd = f^3*1.2) forzando
//    +-1 paso si el redondeo da 0 (nudgeFlip del JAR).
// ---------------------------------------------------------------------------

static ULONGLONG s_lastApplied = 0;  // ultima aplicacion: define el dt real del paso

static float Wrap180(float a) {
  while (a > 180.f) a -= 360.f;
  while (a < -180.f) a += 360.f;
  return a;
}
static float ClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// rotMove(to, from, step) -> from + clamp(wrap(to - from), +-step)
static float RotMove(float to, float from, float step) {
  float d = Wrap180(to - from);
  if (d > step) d = step;
  if (d < -step) d = -step;
  return from + d;
}

// refreshNoise(): +-0.15 grados, regenerado cada 80..280 ms (solo modo Normal).
static float s_yawNoise = 0.f;
static float s_pitchNoise = 0.f;
static ULONGLONG s_nextNoise = 0;
static void RefreshNoise() {
  const ULONGLONG now = GetTickCount64();
  if (s_nextNoise == 0 || now > s_nextNoise) {
    s_yawNoise = Random::Float(-0.15f, 0.15f);
    s_pitchNoise = Random::Float(-0.15f, 0.15f);
    s_nextNoise = now + (ULONGLONG)Random::Int(80, 280);
  }
}

// RotationUtil.applyGCD: cuantiza el delta a pasos reales de raton (la rotacion
// enviada queda siempre alineada a la rejilla de la sensibilidad).
//
// CAMBIO (2026-09-23): antes, si el redondeo daba 0 habiendo movimiento, se
// forzaba +-1 paso alternando signo (nudgeFlip del JAR). Con la cadencia
// continua eso se disparaba en cada llamada cuando la mira esta practicamente
// encima del objetivo y la rotacion OSCILABA +-1 count (jitter visible). Ahora
// la parte fraccionaria (< 1 count) se ACUMULA y se emite cuando completa un
// count: la rejilla se respeta igual, pero el apuntado converge suave y sin
// temblor. Si el delta total es 0 exacto no se toca nada.
static float s_remYaw = 0.f;    // deuda pendiente (< 1 count), en grados
static float s_remPitch = 0.f;
static void ApplyGcd(float& yaw, float curYaw, float& pitch, float curPitch) {
  float sens = -1.f;
  if (!JNI::GetSensitivity(sens) || sens < 0.f) return;
  const float f = sens * 0.6f + 0.2f;
  const float gcd = f * f * f * 1.2f;
  if (gcd <= 0.f) return;
  const float dYaw = ClampF(Wrap180(yaw - curYaw), -180.f, 180.f);
  const float dPitch = ClampF(Wrap180(pitch - curPitch), -90.f, 90.f);
  // Delta con la deuda de los pasos anteriores ya sumada.
  const float accYaw = dYaw + s_remYaw;
  const float accPitch = dPitch + s_remPitch;
  float qYaw = (accYaw == 0.f) ? 0.f : roundf(accYaw / gcd) * gcd;
  float qPitch = (accPitch == 0.f) ? 0.f : roundf(accPitch / gcd) * gcd;
  // Lo que no se puede enviar (fraccion de count) queda pendiente para el
  // siguiente paso; |deuda| <= gcd/2, asi que nunca se dispara sola.
  s_remYaw = accYaw - qYaw;
  s_remPitch = accPitch - qPitch;
  yaw = curYaw + qYaw;
  pitch = ClampF(curPitch + qPitch, -90.f, 90.f);
}

static float RandRange(double lo, double hi) {
  if (hi < lo) { const double t = lo; lo = hi; hi = t; }
  return Random::Float((float)lo, (float)hi);
}

// trackLeftClicks / isLeftClicking: el JAR cuenta PULSACIONES (ventana de 1 s) y
// considera "clickeando" si hubo un clic hace < 300 ms -o si el boton fisico
// esta abajo mientras su AutoClicker genera clics-.
//
// CAUSA REAL de "AimAssist funciona aunque solo mantenga el click" (2026-09-23):
// aqui se sondeaba GetAsyncKeyState(VK_LBUTTON) y, con el autoclicker activo, se
// devolvia directamente el ESTADO DEL BOTON. Mantener pulsado el click sin que
// se genere ningun clic cumplia la puerta, y ademas el sondeo se perdia los
// pulsos cortos inyectados (20-40 ms) y no contemplaba AutoClickerV2.
// Ahora la fuente es Util/MouseInput: registro de clics REALES (fisicos y
// generados por el cliente), asi "Click aim" depende de los clics/CPS de verdad.
static bool IsLeftClicking(const Settings& /*s*/) {
  if (!MouseInput::RecentLeftClick(300)) return false;
  return MouseInput::LeftClicksInWindow(1000) > 1;
}

// Target Lock (Vape 4.21 "Require mouse down"): el primer objetivo que aparece
// mientras se mantiene el clic se queda ENFOCADO hasta soltarlo. Sin esto, dos
// rivales cruzándose hacen que la mira cambie de uno a otro (se pierden golpes y
// el patrón se ve raro). Se guarda solo el entityId elegido: si deja de cumplir
// rango/ángulo, GetAimTargetBox simplemente no lo fija y la mira vuelve a elegir.
static int s_lockedTargetId = 0;

// Datos de un paso: jugador, objetivo (caja del JAR) y rotaciones objetivo.
struct AimCtx {
  double px, py, pz;
  float curYaw, curPitch;
  double ex, ey, ez;
  float eyeH;
  float minX, minY, minZ, maxX, maxY, maxZ;
  bool mouseOver;
  float fov;
  float tYaw, tPitch;   // getTargetRotations (centro de la caja de rotacion)
};

// getTargetRotations: yaw al enemigo y pitch a posY + eyeHeight*0.9, ambos
// reexpresados sobre la rotacion actual (current + wrap(target - current)).
// Con closestArea (Vape 4.21), proyecta y acota al punto más cercano de la hitbox AABB.
static void TargetRotations(const AimCtx& c, float& outYaw, float& outPitch, bool closestArea) {
  double targetX = c.ex;
  double targetY = c.ey + (double)c.eyeH * 0.9;
  double targetZ = c.ez;

  if (closestArea) {
    const double eyeY = c.py + 1.62;
    const double dx = c.ex - c.px;
    const double dz = c.ez - c.pz;
    const double dist = sqrt(dx * dx + dz * dz);
    if (dist > 0.01) {
      const float yr = c.curYaw * 3.141592653589793f / 180.0f;
      const float pr = c.curPitch * 3.141592653589793f / 180.0f;
      const double dirX = -sin(yr) * cos(pr);
      const double dirY = -sin(pr);
      const double dirZ = cos(yr) * cos(pr);
      const double aimPointX = c.px + dirX * dist;
      const double aimPointY = eyeY + dirY * dist;
      const double aimPointZ = c.pz + dirZ * dist;

      targetX = std::clamp(aimPointX, (double)c.minX, (double)c.maxX);
      targetY = std::clamp(aimPointY, (double)c.minY, (double)c.maxY);
      targetZ = std::clamp(aimPointZ, (double)c.minZ, (double)c.maxZ);
    }
  }

  const double tdx = targetX - c.px;
  const double tdz = targetZ - c.pz;
  const double distXZ = sqrt(tdx * tdx + tdz * tdz);
  const double tdy = targetY - (c.py + 1.62);
  outYaw = (float)(atan2(tdz, tdx) * 180.0 / 3.141592653589793) - 90.0f;
  outYaw = c.curYaw + Wrap180(outYaw - c.curYaw);
  outPitch = (float)(-atan2(tdy, distXZ) * 180.0 / 3.141592653589793);
  outPitch = c.curPitch + Wrap180(outPitch - c.curPitch);
}

// noAction() del JAR + recogida de datos. false = abortar este paso.
// (Tejas usa la opcion "Break blocks" y Normal/Rise "Check block break", igual
// que el JAR. El test de picado es playerController.isHittingBlock en vez del
// "mira a un bloque no aire" del JAR, que pausaria el apuntado constantemente.)
static bool Prepare(const Settings& s, bool useBreakBlocks, AimCtx& c) {
  if (s.aimWeaponsOnly && !JNI::IsHoldingSwordAxe()) return false;
  if (useBreakBlocks ? (s.aimBreakBlocks && JNI::IsHittingBlock())
                     : (s.aimBreakStop && JNI::IsHittingBlock())) return false;
  const bool clicking = IsLeftClicking(s);
  if (s.aimOnlyClicking && !clicking) return false;
  // Target Mode (Vape 4.21): se conserva el booleano historico "Threat Mode"
  // como atajo del modo 4 (amenaza) para no romper configuraciones guardadas.
  const int targetMode = s.aimThreatMode ? 4 : s.aimTargetMode;
  const bool locking = s.aimLockOnClick && clicking;
  const int lockId = locking ? s_lockedTargetId : 0;
  int outId = 0;
  if (!JNI::GetAimTargetBox(s.aimRange, s.aimFov, s.aimThroughBlock, s.aimIgnoreTeammates,
                            c.minX, c.minY, c.minZ, c.maxX, c.maxY, c.maxZ,
                            c.ex, c.ey, c.ez, c.eyeH, c.mouseOver, c.fov,
                            targetMode, lockId, &outId)) {
    s_lockedTargetId = 0;
    return false;
  }
  s_lockedTargetId = locking ? outId : 0;
  if (!JNI::GetLocalPlayer(c.px, c.py, c.pz, c.curYaw, c.curPitch)) return false;
  TargetRotations(c, c.tYaw, c.tPitch, s.aimClosestArea);
  return true;
}

// Modo Normal: caja de rotacion. Mueve solo si la mira esta FUERA del rango de
// yaw de la hitbox (sortYaw: primero la esquina mas cercana) y, si "Aim
// vertically", fuera del rango de pitch.
static void UpdateNormal(const Settings& s, AimCtx& c, float timeScale) {
  auto yawTo = [&](float x, float z) -> float {
    return (float)(atan2((double)z - c.pz, (double)x - c.px) * 180.0 / 3.141592653589793) - 90.0f;
  };
  // getPitch del JAR: se le pasa (0, y, 0), asi que la distancia horizontal sale
  // del origen del mundo. Es una peculiaridad del propio JAR; se replica igual.
  auto pitchTo = [&](float y) -> float {
    const double dx = 0.0 - c.px;
    const double dz = 0.0 - c.pz;
    const double dy = (double)y - (c.py + 1.62);
    const double dist = sqrt(dx * dx + dz * dz);
    return (float)(-atan2(dy, dist) * 180.0 / 3.141592653589793);
  };
  const float y1 = yawTo(c.minX, c.minZ);
  const float y2 = yawTo(c.maxX, c.maxZ);
  const float a1 = fabsf(Wrap180(y1 - c.curYaw));
  const float a2 = fabsf(Wrap180(y2 - c.curYaw));
  const float nearY = (a1 < a2) ? y1 : y2;
  const float farY = (a1 < a2) ? y2 : y1;
  const float p1 = pitchTo(c.minY);
  const float p2 = pitchTo(c.maxY);
  const float pitchMin = (std::min)(p1, p2);
  const float pitchMax = (std::max)(p1, p2);

  // Velocidades NOMINALES por periodo (1..20) escaladas al dt real: la mira
  // avanzara igual de rapido que antes pero sin escalones de 10/50 ms.
  if (timeScale <= 0.0f) return;
  double hSpeed = s.aimSpeed * (double)timeScale;      // "Horizontal speed" 1..20
  double vSpeed = s.aimVertSpeed * (double)timeScale;  // "Vertical speed" 1..20
  if (c.mouseOver) {
    // Ya estas mirando al objetivo: 0.85x, o inmovil si "Aim while on target" off.
    if (s.aimWhileOnTarget) { hSpeed *= 0.85; vSpeed *= 0.85; }
    else { hSpeed = 0.0; vSpeed = 0.0; }
  }
  if (s.aimStrafeIncrease) {
    // El JAR frena el apuntado segun el delta de raton del tick.
    int mdx = 0, mdy = 0;
    if (JNI::GetMouseDelta(mdx, mdy)) {
      const int ax = abs(mdx), ay = abs(mdy);
      if (ax > 100) hSpeed = 0.0;
      else hSpeed = (std::min)(hSpeed, (100.0 - ax) / 35.0 * (double)timeScale);
      if (ay > 100) vSpeed = 0.0;
      else vSpeed = (std::min)(vSpeed, (100.0 - ay) / 35.0 * (double)timeScale);
    }
  }
  bool moved = false;
  float yawOff = 0.f;
  float pitchOff = 0.f;
  if (nearY > c.curYaw) {
    moved = true;
    yawOff += RotMove(nearY, c.curYaw, (float)hSpeed) - c.curYaw;
  } else if (farY < c.curYaw) {
    moved = true;
    yawOff += RotMove(farY, c.curYaw, (float)hSpeed) - c.curYaw;
  }
  if (s.aimVertical) {
    if (pitchMin > c.curPitch) {
      moved = true;
      pitchOff += RotMove(pitchMin, c.curPitch, (float)vSpeed) - c.curPitch;
    } else if (pitchMax < c.curPitch) {
      moved = true;
      pitchOff += RotMove(pitchMax, c.curPitch, (float)vSpeed) - c.curPitch;
    }
  }
  if (!moved) return;
  float newYaw = c.curYaw + s_yawNoise + yawOff;
  float newPitch = c.curPitch + s_pitchNoise + pitchOff;
  if (s.aimGcdPatch) ApplyGcd(newYaw, c.curYaw, newPitch, c.curPitch);
  JNI::SetPlayerAngles(newYaw, s.aimVertical ? ClampF(newPitch, -90.f, 90.f) : c.curPitch);
}

// Modo Rise Adaptive (default del JAR): paso proporcional al delta con
// distFactor (mas lento cuanto menos falta) y jitter aleatorio de +-(0.5*0.08)
// en yaw. Ahora el paso se integra con el dt REAL como aproximacion exponencial
// (f = 1 - (1-k)^(dt/20 ms)): misma velocidad angular que el JAR por periodo de
// 20 ms, pero sin escalones y con el jitter tambien proporcional al tiempo.
static void UpdateRise(const Settings& s, AimCtx& c, float dtMs) {
  if (c.mouseOver && !s.aimWhileOnTarget) return;
  if (dtMs <= 0.0f) return;
  const float dYaw = Wrap180(c.tYaw - c.curYaw);
  const float dPitch = Wrap180(c.tPitch - c.curPitch);
  const float distFactor = (std::max)(0.2f, (std::min)(1.0f, fabsf(dYaw) / 35.0f));
  const float kH = ClampF(s.aimSpeed * 0.045f * distFactor, 0.0f, 1.0f);
  const float kV = ClampF(s.aimVertSpeed * 0.045f * distFactor, 0.0f, 1.0f);
  const float ref = (float)kAimRiseRefMs;
  const float fH = 1.0f - powf(1.0f - kH, dtMs / ref);
  const float fV = 1.0f - powf(1.0f - kV, dtMs / ref);
  const float jitter = (Random::Float(0.0f, 1.0f) - 0.5f) * 0.08f * (dtMs / ref);
  const float stepYaw = dYaw * fH + jitter;
  const float stepPitch = dPitch * fV;
  float newYaw = c.curYaw + stepYaw;
  float newPitch = c.curPitch + (s.aimVertical ? stepPitch : 0.f);
  if (s.aimGcdPatch) ApplyGcd(newYaw, c.curYaw, newPitch, c.curPitch);
  JNI::SetPlayerAngles(newYaw, s.aimVertical ? ClampF(newPitch, -90.f, 90.f) : c.curPitch);
}

// Modo Tejas: paso por fov con randoms (Speed 1/2). Blatant mode = snap al
// centro; "Aim pitch" activa la parte vertical con pitchOffSet en bloques.
static void UpdateTejas(const Settings& s, AimCtx& c, float timeScale) {
  if (s.aimBlatant) {
    const float p = c.tPitch + s.aimPitchOffset;
    JNI::SetPlayerAngles(c.tYaw, ClampF(p, -90.f, 90.f));
    return;
  }
  if (timeScale <= 0.0f) return;
  if (c.fov > 1.0f || c.fov < -1.0f) {
    const double spd = s.aimSpeed1Yaw;    // Speed 1 (yaw)
    const double comp = s.aimSpeed2Yaw;   // Speed 2 (yaw)
    const double r1 = RandRange(comp - 1.47328, comp + 2.48293);
    const double r2 = RandRange(spd - 4.723847, spd);
    // El paso del JAR vale para su periodo; se escala al dt real para no
    // convertir la cadencia en escalones (ver cabecera del archivo).
    const double step = -(((double)c.fov * r1) / 100.0 + (double)c.fov / (101.0 - r2)) *
                        (double)timeScale;
    float newYaw = (float)((double)c.curYaw + step);
    if (s.aimGcdPatch) ApplyGcd(newYaw, c.curYaw, c.curPitch, c.curPitch);
    JNI::SetPlayerAngles(newYaw, c.curPitch);
  }
  if (s.aimPitch) {
    // pitchFromEntity = pitch actual - pitch al punto de mira (offset en bloques).
    const double dy = (c.ey + (double)c.eyeH * 0.9 + (double)s.aimPitchOffset) - (c.py + 1.62);
    const double dx = c.ex - c.px;
    const double dz = c.ez - c.pz;
    const double distXZ = sqrt(dx * dx + dz * dz);
    const float pitchTo = (float)(-atan2(dy, distXZ) * 180.0 / 3.141592653589793);
    const double pToE = (double)c.curPitch - (double)pitchTo;
    if (pToE > 1.0 || pToE < -1.0) {
      const double spd = s.aimSpeed1Pitch;
      const double comp = s.aimSpeed2Pitch;
      const double r1 = RandRange(comp - 1.47328, comp + 2.48293);
      const double r2 = RandRange(spd - 4.723847, spd);
      const double step = -((pToE * r1) / 100.0 + pToE / (101.0 - r2)) * (double)timeScale;
      float newPitch = (float)((double)c.curPitch + step);
      if (s.aimGcdPatch) ApplyGcd(c.curYaw, c.curYaw, newPitch, c.curPitch);
      JNI::SetPlayerAngles(c.curYaw, ClampF(newPitch, -90.f, 90.f));
    }
  }
}

// Modo Inertial Physics (Vape 4.21): modelo inercial de resorte-amortiguador
// con detección de strafe del objetivo (strafeIncrease) para tracking humano y bypass.
static Util::InertialAngleSmoother s_inertialSmoother(0.28f, 0.38f);
static double s_prevEx = 0.0, s_prevEz = 0.0;
static ULONGLONG s_prevTargetTick = 0;

static void UpdateInertial(const Settings& s, AimCtx& c, float dtMs) {
  if (c.mouseOver && !s.aimWhileOnTarget) return;
  if (dtMs <= 0.0f) return;

  const ULONGLONG now = GetTickCount64();
  // dt normalizado a la referencia del modelo (20 ms). Antes se recalculaba con
  // el reloj entre pasos discretos de 10/50 ms; ahora llega el dt real de la
  // llamada, asi la inercia se integra de forma continua y no a escalones.
  const float dtFactor = std::clamp(dtMs / (float)kAimRiseRefMs, 0.05f, 2.5f);

  // Detección de strafe: si el enemigo cambia de posición rápido en XZ, acelerar respuesta
  float strafeMult = 1.0f;
  if (s_prevTargetTick != 0 && (now - s_prevTargetTick) < 150) {
    const double dt = (double)(now - s_prevTargetTick);
    const double vx = (c.ex - s_prevEx) / dt * 50.0;
    const double vz = (c.ez - s_prevEz) / dt * 50.0;
    const double targetSpeed = std::sqrt(vx * vx + vz * vz);
    if (s.aimStrafeIncrease && targetSpeed > 0.12) {
      strafeMult += (std::min)(1.5f, (float)(targetSpeed * 1.5));
    }
  }
  s_prevEx = c.ex;
  s_prevEz = c.ez;
  s_prevTargetTick = now;

  // Escalar parámetros con aimSpeed y aimVertSpeed
  const float response = std::clamp(0.18f + (s.aimSpeed * 0.015f), 0.1f, 0.65f);
  const float friction = std::clamp(0.48f - (s.aimSpeed * 0.008f), 0.2f, 0.6f);
  s_inertialSmoother.SetParameters(response, friction);

  float curY = c.curYaw;
  float curP = c.curPitch;

  s_inertialSmoother.Step(curY, curP, c.tYaw, c.tPitch, strafeMult, dtFactor);

  float newYaw = curY;
  float newPitch = s.aimVertical ? curP : c.curPitch;
  if (s.aimGcdPatch) ApplyGcd(newYaw, c.curYaw, newPitch, c.curPitch);
  JNI::SetPlayerAngles(newYaw, s.aimVertical ? ClampF(newPitch, -90.f, 90.f) : c.curPitch);
}

// processAim del JAR: puertas (noAction) -> un paso del modo -> espera al
// siguiente (Tick = 50 ms; Render = 10 ms). El ritmo se mantiene, pero el
// movimiento llega CONTINUO: cada llamada aplica el dt real transcurrido
// (ver cabecera), asi que la camara no avanza a escalones.
void Update(const Settings& s) {
  if (!s.aimAssistEnabled) {
    s_lastApplied = 0;
    s_nextNoise = 0;
    s_remYaw = 0.f;
    s_remPitch = 0.f;
    s_inertialSmoother.Reset();
    Util::ControlClaims::Get().Release(Util::ClaimType::Rotations, "AimAssist");
    return;
  }
  if (s.menuOpen) return;
  if (JNI::IsInGui()) return;

  // Si otro módulo (ej. RodAimbot, Blink, FastBow) tiene el control exclusivo de la cámara, ceder.
  if (Util::ControlClaims::Get().IsClaimedByOther(Util::ClaimType::Rotations, "AimAssist")) {
    return;
  }

  const ULONGLONG now = GetTickCount64();
  // Suelo de cadencia (no de tamano de paso): evita machacar JNI con el hilo de
  // modulos a ~500 Hz. El tamano del paso sale SIEMPRE del dt real.
  if (s_lastApplied != 0 && now - s_lastApplied < kAimMinStepMs) return;
  ULONGLONG dt = (s_lastApplied == 0) ? (ULONGLONG)kAimPeriodRenderMs : (now - s_lastApplied);
  s_lastApplied = now;
  if (dt < 1) dt = 1;
  if (dt > (ULONGLONG)kAimPeriodTickMs) dt = (ULONGLONG)kAimPeriodTickMs;  // tope: 1 tick
  const double period = (s.aimEventMode == 1) ? kAimPeriodRenderMs : kAimPeriodTickMs;
  const float dtMs = (float)dt;
  const float timeScale = (float)((double)dt / period);

  // El ruido +-0.15 solo lo usa el modo Normal (processAim del JAR llama a
  // refreshNoise() unicamente en esa rama).
  if (s.aimAssistMode == 0) RefreshNoise();

  AimCtx c;
  const bool useBreakBlocks = (s.aimAssistMode == 1);  // Tejas
  if (!Prepare(s, useBreakBlocks, c)) {
    Util::ControlClaims::Get().Release(Util::ClaimType::Rotations, "AimAssist");
    return;
  }

  // Reclamar control de rotaciones mientras se apunta
  Util::ControlClaims::Get().TryClaim(Util::ClaimType::Rotations, "AimAssist", Util::ClaimPriority::Normal, 80);

  switch (s.aimAssistMode) {
    case 0:  UpdateNormal(s, c, timeScale); break;
    case 1:  UpdateTejas(s, c, timeScale); break;
    case 2:  UpdateRise(s, c, dtMs); break;
    case 3:  UpdateInertial(s, c, dtMs); break;
    default: UpdateInertial(s, c, dtMs); break;
  }
}

} // namespace Modules::AimAssist
