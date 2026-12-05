#include "Modules/CombatModules.h"
#include "Modules/SlinkyCombat.h"
#include "Util/I18n.h"
#include "Render/Hooks.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "Util/Random.h"
#include "Util/ControlClaims.h"
#include "Util/ProjectileMath.h"
#include "JNI_Bridge.h"
#include <windows.h>
#include <cmath>
#include <mutex>
#include <vector>
#include <algorithm>

namespace Modules::Combat {

namespace {
std::mutex g_boxMutex;
// Anillo de cajas: cada Push* ocupa el siguiente slot y recicla el mas viejo.
// Antes era UN solo slot y BackTrack (caja real + estela) se comia la de
// Hitboxes. 6 slots cubren: 4 fantasmas de estela + la caja real + la de
// Hitboxes sin que ninguna evicte a otra en la practica.
AdvantageBox g_boxes[Modules::Combat::kMaxAdvantageBoxes];
int g_boxNext = 0;
} // namespace

void PushAdvantageBox(double x, double y, double z, float halfW, float height,
                      unsigned long long durationMs) {
  PushAdvantageBoxStyled(x, y, z, halfW, height, durationMs, 0, false);
}

void PushAdvantageBoxColor(double x, double y, double z, float halfW, float height,
                           unsigned long long durationMs, int colorIdx) {
  PushAdvantageBoxStyled(x, y, z, halfW, height, durationMs, colorIdx, false);
}

void PushAdvantageBoxStyled(double x, double y, double z, float halfW, float height,
                            unsigned long long durationMs, int colorIdx, bool filled) {
  std::lock_guard<std::mutex> lock(g_boxMutex);
  AdvantageBox& g_box = g_boxes[g_boxNext];
  g_boxNext = (g_boxNext + 1) % kMaxAdvantageBoxes;
  g_box.active = true;
  g_box.x = x;
  g_box.y = y;
  g_box.z = z;
  g_box.halfW = halfW;
  g_box.height = height;
  g_box.untilMs = GetTickCount64() + durationMs;
  g_box.totalMs = (std::max)(1ULL, durationMs);
  g_box.colorIdx = (std::max)(0, (std::min)(4, colorIdx));
  g_box.filled = filled;
}

// Cajas vivas (las expiradas se limpian al pasar). out puede ser nullptr para
// solo contar. Devuelve cuantas se copiaron.
int GetAdvantageBoxes(AdvantageBox* out, int maxCount) {
  std::lock_guard<std::mutex> lock(g_boxMutex);
  const ULONGLONG now = GetTickCount64();
  int n = 0;
  for (int i = 0; i < kMaxAdvantageBoxes; ++i) {
    AdvantageBox& b = g_boxes[i];
    if (b.active && now >= b.untilMs) b.active = false;
    if (!b.active) continue;
    if (out && n < maxCount) out[n] = b;
    ++n;
  }
  return n;
}

AdvantageBox GetAdvantageBox() {
  AdvantageBox all[kMaxAdvantageBoxes];
  const int n = GetAdvantageBoxes(all, kMaxAdvantageBoxes);
  AdvantageBox best;
  unsigned long long bestUntil = 0;
  for (int i = 0; i < n; ++i) {
    if (all[i].untilMs >= bestUntil) {   // la que expira mas tarde = la ultima
      bestUntil = all[i].untilMs;
      best = all[i];
    }
  }
  return best;
}

// Foco del juego: usa la ventana real enganchada (Render::IsGameForeground) y
// cae al chequeo clasico por clase/titulo si aun no hay hook instalado. Antes
// el titulo tenia que contener "Minecraft": con clientes de launcher (o titulos
// personalizados) el modulo no hacia NADA y parecia roto.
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

static void SendMouseDown() {
  INPUT in = {};
  in.type = INPUT_MOUSE;
  in.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
  in.mi.dwExtraInfo = MouseInput::Tag();  // marca: es nuestro, no del usuario
  SendInput(1, &in, sizeof(INPUT));
  // Un DOWN inyectado ES un clic real del cliente: alimenta el contador de CPS
  // (AimAssist > Click aim) y marca que el sondeo del SO queda contaminado.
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

// ---------------------------------------------------------------------------
// Estado del raton usado por los modulos: SIEMPRE el fisico (lo que mantiene
// el usuario), nunca el que resulta de nuestras propias inyecciones.
// ---------------------------------------------------------------------------
static bool PhyDown(bool left) {
  return left ? MouseInput::LeftDown() : MouseInput::RightDown();
}

// ---------------------------------------------------------------------------
// Ayudas compartidas de combate (tick a ~500Hz)
// ---------------------------------------------------------------------------
static bool LButtonDown() { return PhyDown(true); }
static bool RButtonDown() { return PhyDown(false); }

// ¿El jugador PUEDE esprintar ahora mismo? (mismas condiciones que vanilla:
// item en uso -bloqueo de espada, comida, arco- o agua).
static bool CanSprintNow() { return !JNI::IsInWater() && !JNI::IsUsingItem(); }

// Restaurar el sprint tras un tap (WTap / SprintReset).
//
// `JNI::SetSprinting(true)` pasa por `EntityPlayerSP.setSprinting`, que ademas de
// la bandera del CLIENTE manda el C0B START_SPRINTING al servidor. Pero el propio
// juego revierte esa bandera en su tick cuando estas usando un item (bloqueo de
// espada, comida) o estas en agua, asi que el servidor ve START_SPRINTING seguido
// de STOP_SPRINTING en dos ticks mientras el movimiento real va a velocidad de
// caminar: el C0B desincronizado que documenta docs/jar/jumpreset-spec.md §7.4.
// Si no se restaura a mano, el juego la reactiva solo cuando el jugador vuelve a
// poder esprintar (exactamente la condicion de vanilla).
static void RestoreSprintSafe() {
  if (!CanSprintNow()) return;
  JNI::SetSprinting(true);
}

// C0B STOP/START_SPRINTING "silencioso" del modo Silent de WTap y del modo Packet
// de SprintReset: la bandera del CLIENTE se mueve junto al paquete para que el
// servidor y el cliente no se contradigan. Al RESTAURAR se aplica la misma puerta
// que RestoreSprintSafe (con el item en uso o en agua no se manda el START: ni el
// cliente puede esprintar ni el servidor debe creerlo). El STOP va siempre.
static void SilentSprintAction(bool sprint) {
  if (sprint && !CanSprintNow()) return;
  JNI::SendSprintAction(sprint);
  JNI::SetSprinting(sprint);
}

static float AngleDelta(float from, float to) {
  float d = to - from;
  while (d > 180.f) d -= 360.f;
  while (d < -180.f) d += 360.f;
  return d;
}

static double Dist3D(double ax, double ay, double az, double bx, double by, double bz) {
  const double dx = ax - bx, dy = ay - by, dz = az - bz;
  return sqrt(dx * dx + dy * dy + dz * dz);
}

// Gira hacia el punto con un factor 0..1 (1 = instantaneo).Vertical tambien
// ajusta el pitch. Devuelve false si no pudo leer al jugador local.
static bool AimAtPoint(double tx, double ty, double tz, float factor, bool vertical) {
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  const double dx = tx - px, dy = ty - py, dz = tz - pz;
  const float distH = (float)sqrt(dx * dx + dz * dz);
  if (distH < 0.05f) return false;
  const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
  const float tPitch = (float)(-atan2(dy, distH) * 180.0 / 3.14159265);
  const float nYaw = yaw + AngleDelta(yaw, tYaw) * factor;
  float nPitch = pitch;
  if (vertical) {
    nPitch = (std::max)(-90.0f, (std::min)(90.0f, pitch + (tPitch - pitch) * factor));
  }
  return JNI::SetPlayerAngles(nYaw, nPitch);
}

// Devuelve el input de movimiento al teclado fisico (WASD). Se usa desde
// varios modulos (TargetStrafe, KeepRange, AimAssist > Strafe increase), asi
// que se declara arriba y se define al final del bloque de combate.
static void RestoreMoveInput();

// Posicion del pecho del mejor objetivo en rango (para apuntar/golpear).
static bool ChestTarget(float range, float fov, double& tx, double& ty, double& tz) {
  if (!JNI::GetBestTarget(tx, ty, tz, range, fov)) return false;
  ty += 1.0; // de pies a pecho
  return true;
}

// ¿Hay que inyectar un DOWN para dejar el boton ABAJO en el juego?
//
// false cuando el juego YA lo tiene abajo: o lo bajo la pulsacion fisica del
// usuario (el WndProc la entrego) o nuestro ultimo evento fue un DOWN. Un DOWN
// de mas dentro de la misma pulsacion llega al juego como un DOWN duplicado
// (clickBlock sobre el mismo bloque) y puede tirar el contador de picado.
static bool NeedInjectedLeftDown() {
  return !MouseInput::PhysicalLeftDown() || MouseInput::LastInjectedLeftWasUp();
}

// ¿La mira apunta a un bloque alcanzable? Consulta JNI cacheada 10 ms.
//
// La usan los MOTORES DE CLIC con "Break Blocks": si la mira esta sobre un
// bloque, los clics generados no pueden golpear a nadie (el trazado choca antes
// con el bloque) y en cambio SI reinician el picado, porque en 1.8.9 cada
// LEFTUP llama a playerController.resetBlockRemoving() y tira curBlockDamageMP a
// cero. Sostener el boton es por tanto lo optimo: el picado arranca en el primer
// tick (IsHittingBlock aun es false en ese momento: el contador de dano solo
// sube despues de un tick con el boton abajo) y no se pierde ningun ataque.
static bool LookingAtBlockCached() {
  static ULONGLONG nextRead = 0;
  static bool cached = false;
  const ULONGLONG now = GetTickCount64();
  if (now >= nextRead) {
    cached = JNI::IsLookingAtBlock();
    nextRead = now + 10;
  }
  return cached;
}

// ---------------------------------------------------------------------------
// 1. LeftClicker (spec AutoClicker JAR: estilos Raven/Butterfly/SKid/Drag,
// CPS adaptativo, Hit Select por hurtTick, Damage Cancel, espera de primer
// golpe, No Click bloqueando, Swing siempre, Inventory fill).
// ---------------------------------------------------------------------------
namespace LeftClicker {
enum State { IDLE, HELD, RELEASED };
static State s_state = IDLE;
static ULONGLONG s_timer = 0;
static int s_burstRemaining = 0;
static int s_dragBursts = 0;
static int s_dragTarget = 4;
static int s_clickCount = 0;
static ULONGLONG s_tradeStart = 0;
static bool s_receivedDmg = false;
static ULONGLONG s_lastProcess = 0;
static ULONGLONG s_lastHurtRx = 0;
static int s_restMs = 0;  // espera tras el UP dentro del ciclo (estilo Raven)
static ULONGLONG s_lastClickAt = 0;  // instante del ultimo clic completado
// --- Diagnostico en vivo (panel HUD, ver LeftClickerDebug en CombatModules.h)
static LeftClickerDebug s_dbg;
static std::mutex s_dbgMtx;
static float Gauss() {
  // Gaussiana aproximada (-1..1) con 3 uniformes.
  return (Random::Float(0.0f, 1.0f) + Random::Float(0.0f, 1.0f) +
          Random::Float(0.0f, 1.0f) - 1.5f) * 0.6667f;
}
static void ResetClick() {
  if (s_state == HELD) SendMouseUp();
  s_state = IDLE;
  s_timer = 0;
  s_burstRemaining = 0;
  s_dragBursts = 0;
}
static void Tick(const Settings& s, LeftClickerDebug& d);
void Update(const Settings& s) {
  // Snapshot de diagnostico: se publica SIEMPRE (aunque el tick se corte) para
  // que el panel del HUD muestre tambien si el hilo de modulos sigue vivo.
  LeftClickerDebug d;
  d.menuOpen = s.menuOpen;
  d.focused = IsMinecraftFocused();
  d.inGui = JNI::IsInGui();
  d.weaponOk = JNI::IsHoldingWeapon();
  d.style = s.leftClickerStyle;
  d.clickEvent = s.leftClickerClickEvent;
  d.minCps = s.minCps;
  d.maxCps = s.maxCps;
  d.onlyWeapons = s.leftClickerOnlyWeapons;
  d.noBlocking = s.leftClickerNoBlocking;
  d.blockPause = s.leftClickerBlockPause;
  d.breakBlocks = s.breakBlocks;
  d.noRising = s.leftClickerNoRising;
  d.hitSelect = s.leftClickerHitSelect;
  d.waitFirst = s.leftClickerWaitFirst;
  d.hitLater = s.leftClickerHitLater;
  d.nowMs = GetTickCount64();
  d.lastUpdateMs = d.nowMs;
  d.state = (int)s_state;
  d.clicks = (unsigned long long)s_clickCount;
  d.lastClickAtMs = s_lastClickAt;
  Tick(s, d);
  std::lock_guard<std::mutex> lk(s_dbgMtx);
  s_dbg = d;
}

LeftClickerDebug GetDebug() {
  std::lock_guard<std::mutex> lk(s_dbgMtx);
  return s_dbg;
}

// Motor del modulo. d recibe el motivo de corte de cada tick (blockedGate).
static void Tick(const Settings& s, LeftClickerDebug& d) {
  if (!s.autoclickerEnabled) {
    ResetClick();
    d.blockedGate = 1;
    return;
  }
  // UN SOLO MOTOR DE CLIC: si AutoClickerV2 esta activo, este modulo no inyecta
  // nada. Antes los dos podian correr a la vez sobre el MISMO boton y sus
  // DOWN/UP se pisaban (el UP de uno soltaba el DOWN del otro) -> clics perdidos
  // y minado interrumpido. AutoClickerV2 (spec Vape 4.21) tiene prioridad.
  if (s.autoClickerV2Enabled) {
    ResetClick();
    d.blockedGate = 14;
    return;
  }
  if (s.menuOpen || !IsMinecraftFocused()) {
    // Soltar el boton fisico al abrir el menu o perder el foco: si no queda
    // pegado y sigue golpeando/minando solo.
    ResetClick();
    d.blockedGate = s.menuOpen ? 2 : 3;
    return;
  }
  // Inventario: bloquear salvo Inventory fill (clicar en GUIs permitido).
  if (JNI::IsInGui() && !s.leftClickerInventoryFill) {
    ResetClick();
    d.blockedGate = 4;
    return;
  }
  // Control Claims: si otro módulo prioritario (AutoGap, AutoRod, etc.) reclama el ataque, pausar clics
  if (Util::ControlClaims::Get().IsClaimedByOther(Util::ClaimType::PrimaryAction, "LeftClicker")) {
    ResetClick();
    d.blockedGate = 99;
    return;
  }
  if (s.leftClickerOnlyWeapons && !JNI::IsHoldingWeapon()) {
    ResetClick();
    d.blockedGate = 5;
    return;
  }

  // No Click While Rising: solo se clica con motionY <= 0, de modo que todos
  // los golpes salen como criticos (misma condicion que el test vanilla).
  if (s.leftClickerNoRising) {
    double rmx = 0.0, rmy = 0.0, rmz = 0.0;
    if (JNI::GetMotion(rmx, rmy, rmz) && rmy > 0.0) {
      if (s_state == HELD) { SendMouseUp(); s_state = IDLE; }
      d.blockedGate = 6;
      return;
    }
  }

  // Remove Click Delay: leftClickCounter y blockHitDelay a cero. Con mineria
  // se respeta para no romper el progreso de picado.
  if (s.leftClickerResetDelay && !(s.breakBlocks && JNI::IsHittingBlock())) {
    JNI::ClearClickDelay();
    JNI::ClearBlockDelay();
  }

  // Pausas con boton derecho (Pausar al bloquear / No click bloqueando).
  if ((s.leftClickerBlockPause || s.leftClickerNoBlocking) && RButtonDown()) {
    ResetClick();
    d.rDown = true;
    d.blockedGate = 7;
    return;
  }

  bool ldown = LButtonDown();
  if (s.leftClickerForceClick && JNI::IsLookingAtEntity()) ldown = true;
  d.physSeen = MouseInput::HasPhysicalState();
  d.physLeft = ldown;

  // Jitter de mira (yaw +- rand*jitter*0.45).
  if (ldown && s.jitter > 0) {
    double jpx, jpy, jpz;
    float jyaw, jpitch;
    if (JNI::GetLocalPlayer(jpx, jpy, jpz, jyaw, jpitch)) {
      const float jj = (float)s.jitter * 0.45f;
      JNI::SetPlayerAngles(jyaw + Random::Float(-jj, jj),
                           jpitch + Random::Float(-jj, jj) * 0.45f);
    }
  }

  ULONGLONG now = GetTickCount64();
  if (!ldown) {
    ResetClick();
    s_tradeStart = 0;
    s_receivedDmg = false;
    s_lastHurtRx = 0;
    d.blockedGate = 8;
    return;
  }

  // Cadencia del motor: Tick = como mucho una decision por tick vanilla
  // (50 ms); Render = cada llamada, como en el JAR.
  if (s.leftClickerClickEvent == 0) {
    if (now - s_lastProcess < 50) {
      d.tickGated = true;
      d.blockedGate = 13;
      return;
    }
  }
  s_lastProcess = now;

  // Break blocks (T("No interrumpir minería"): mientras el juego esta rompiendo
  // un bloque se MANTIENE el boton abajo para no cortar el progreso de picado.
  // Se consulta el estado real del PlayerController (curBlockDamageMP), nunca
  // un temporizador: mantener el clic pulsado un rato NO debe convertir el
  // autoclicker en un clic pegado que deja de clickear.
  if (s.breakBlocks && (JNI::IsHittingBlock() || LookingAtBlockCached())) {
    // Sostener sin inyectar un DOWN de mas (ver NeedInjectedLeftDown).
    if (s_state != HELD && NeedInjectedLeftDown()) SendMouseDown();
    s_state = HELD;
    d.hittingBlock = true;
    d.blockedGate = 9;
    return;
  }

  // Estado de trade para Esperar primer golpe / Hit Later In Trades.
  int hurt = 0, res = 0;
  const bool hasTarget = JNI::GetTargetCombat(4.5f, hurt, res);
  d.hasTarget = hasTarget;
  d.hurt = hurt;
  d.lookingEntity = JNI::IsLookingAtEntity();
  if (hasTarget) {
    if (s_tradeStart == 0) s_tradeStart = now;
    if (JNI::GetHurtTime() > 0) {
      s_receivedDmg = true;
      s_lastHurtRx = now;
    }
  } else {
    s_tradeStart = 0;
    s_receivedDmg = false;
  }
  if (s.leftClickerWaitFirst && hasTarget && !s_receivedDmg &&
      now - s_tradeStart < (ULONGLONG)s.leftClickerFirstDelay) {
    if (s_state == HELD) { SendMouseUp(); s_state = IDLE; }
    // El clic se CANCELA: el swing es puramente visual (paquete C0A fuera de
    // orden = check "Post animation" de Grim). Ver JNI::SwingItemVisual().
    if (s.leftClickerAlwaysSwing) JNI::SwingItemVisual();
    d.blockedGate = 10;
    return;
  }

  // Hit Later In Trades: tras recibir dano se retrasa el contraataque para que
  // el knockback recibido se resetee antes de golpear (estilo JAR).
  if (s.leftClickerHitLater && s_lastHurtRx != 0 &&
      now - s_lastHurtRx < (ULONGLONG)s.leftClickerHitLaterDelay) {
    if (s_state == HELD) { SendMouseUp(); s_state = IDLE; }
    if (s.leftClickerAlwaysSwing) JNI::SwingItemVisual();
    d.blockedGate = 11;
    return;
  }

  // Puerta HitSelect: objetivo en invulnerabilidad o ruleta de dano.
  if (s.leftClickerHitSelect && hasTarget && JNI::IsLookingAtEntity()) {
    if (hurt > 0 && hurt <= (int)s.leftClickerHurtTick) {
      // Dentro de ventana: dejar pasar (golpe valido).
    } else if (hurt > (int)s.leftClickerHurtTick) {
      if (Random::Float(0.0f, 100.0f) < s.leftClickerDamageCancel) {
        if (s_state == HELD) SendMouseUp();
        if (s.leftClickerAlwaysSwing) JNI::SwingItemVisual();
        s_state = IDLE;
        d.blockedGate = 12;
        return;
      }
    }
  }

  // CPS adaptativo: mirando entidad viva, elevar el rango (estilo JAR).
  float minC = (std::max)(1.0f, (std::min)(s.minCps, s.maxCps));
  float maxC = (std::max)(minC, (std::max)(s.minCps, s.maxCps));
  if (maxC > 30.0f) maxC = 30.0f;
  if (s.leftClickerAdaptive && hasTarget && JNI::IsLookingAtEntity() && hurt >= 0) {
    const float spread = maxC - minC;
    if (hurt <= 3 || hurt == 0) {
      minC = minC + spread * (0.3f + Random::Float(0.0f, 1.0f) * 0.25f);
      maxC = (std::min)(30.0f, maxC + (spread > 0.5f ? spread * 0.2f : 1.0f));
      if (minC > maxC) minC = maxC;
    }
  }

  const int style = s.leftClickerStyle;
  switch (s_state) {
  case IDLE: {
    SendMouseDown();
    s_state = HELD;
    int holdMs = 45;
    if (style == 1) {
      holdMs = Random::Int(30, 65);
    } else if (style == 3) {
      // Drag: microrafagas rapidas con pausas.
      if (s_dragBursts >= s_dragTarget) {
        s_dragBursts = 0;
        s_dragTarget = 4 + Random::Int(0, 3);
        holdMs = 55 + Random::Int(0, 34);
        s_state = RELEASED;
        s_timer = now + holdMs;
        SendMouseUp();
        s_clickCount++;
        s_lastClickAt = now;
        break;
      }
      s_dragBursts++;
      holdMs = 24 + Random::Int(0, 9);
    } else if (style == 2) {
      // SKid: press segun d2.
      const float d2 = 1.0f / Random::Float((std::max)(0.5f, minC - 0.02f), maxC);
      holdMs = (int)(d2 * 1000.0f * 0.5f);
      if (holdMs < 15) holdMs = 15;
      if (holdMs > 90) holdMs = 90;
    } else {
      // Raven: el ciclo completo vale 1000/CPS; el boton se mantiene abajo
      // ~50% del ciclo (20-60 ms, como una mano) y el resto es la espera hasta
      // el siguiente clic. Antes se sumaban las dos mitades y el CPS real
      // quedaba en ~2/3 del configurado.
      const float base = minC + (maxC - minC) * Random::Float(0.0f, 1.0f);
      const float target = (std::max)(1.0f, base + Gauss() * 0.4f);
      const int cycle = (std::max)(12, (int)(1000.0f / target));
      int press = (int)(cycle * 0.5f);
      if (press < 20) press = 20;
      if (press > 60) press = 60;
      if (press > cycle - 4) press = (std::max)(4, cycle - 4);
      holdMs = press;
      s_restMs = (std::max)(4, cycle - press);
    }
    s_timer = now + holdMs;
    break;
  }
  case HELD: {
    if (now >= s_timer) {
      SendMouseUp();
      s_state = RELEASED;
      s_clickCount++;
      s_lastClickAt = now;
      if (style == 1) {
        // Butterfly: rafagas de 1-3 con micro-rebote.
        if (s_burstRemaining <= 0) s_burstRemaining = Random::Int(1, 3);
        s_burstRemaining--;
        const int gapMs = (s_burstRemaining > 0) ? Random::Int(18, 38) : Random::Int(55, 95);
        s_timer = now + gapMs;
      } else if (style == 3) {
        s_timer = now + Random::Int(10, 25);
      } else if (style == 2) {
        const float d = 1.0f / Random::Float((std::max)(0.5f, minC - 0.2f), maxC);
        s_timer = now + (int)(d * 1000.0f * 0.5f);
      } else {
        // Raven: resto del ciclo (CPS estable) + decay jitter periodico.
        int rest = (s_restMs > 0) ? s_restMs : 18;
        if (s_clickCount % (45 + Random::Int(0, 29)) == 0) {
          rest += 14 + Random::Int(0, 8);
        }
        s_timer = now + rest;
      }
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
  d.state = (int)s_state;
}
} // namespace LeftClicker

// ---------------------------------------------------------------------------
// AutoClickerV2 (Spec Vape V4.21: Hold to Click + Randomization Normal/Extra/Extra+
// + Jitter + Limit Items + Inventory Fill + Trigger Mode + Hit Select + Break Blocks)
// ---------------------------------------------------------------------------
namespace AutoClickerV2 {
enum State { IDLE, HELD, RELEASED };
static State s_state = IDLE;
static ULONGLONG s_timer = 0;
static ULONGLONG s_breakTimer = 0;
static int s_clickCount = 0;
static int s_restMs = 0;
// true mientras el motor esta "sosteniendo" el boton porque el juego esta
// rompiendo un bloque (ver Break Blocks).
static bool s_breakHold = false;

static void ResetClick() {
  if (s_state == HELD) SendMouseUp();
  s_state = IDLE;
}

void Update(const Settings& s) {
  if (!s.autoClickerV2Enabled || s.menuOpen) {
    ResetClick();
    s_breakHold = false;
    return;
  }

  // Inventory Fill: Si estamos en inventario, clickear mientras se mantiene Shift
  if (JNI::IsInGui()) {
    s_breakHold = false;
    if (s.autoClickerV2InventoryFill && (GetAsyncKeyState(VK_SHIFT) & 0x8000) && LButtonDown()) {
      ULONGLONG now = GetTickCount64();
      if (now >= s_timer) {
        if (s_state == IDLE) {
          SendMouseDown();
          s_state = HELD;
          s_timer = now + (ULONGLONG)(1000.0f / (std::max)(1.0f, (s.autoClickerV2MinCPS + s.autoClickerV2MaxCPS) * 0.5f) * 0.5f);
        } else if (s_state == HELD) {
          SendMouseUp();
          s_state = RELEASED;
          s_timer = now + (ULONGLONG)(1000.0f / (std::max)(1.0f, (s.autoClickerV2MinCPS + s.autoClickerV2MaxCPS) * 0.5f) * 0.5f);
        } else {
          s_state = IDLE;
        }
      }
      return;
    }
    ResetClick();
    return;
  }

  // Hold to Click: requiere clic izquierdo físico sostenido
  const bool ldown = LButtonDown();
  if (s.autoClickerV2HoldToClick && !ldown) {
    ResetClick();
    s_breakHold = false;
    return;
  }

  // Limit Items: solo espadas / hachas
  if (s.autoClickerV2LimitItems && !JNI::IsHoldingWeapon()) {
    ResetClick();
    s_breakHold = false;
    return;
  }

  // Break Blocks: mientras el JUEGO esta rompiendo un bloque (curBlockDamageMP
  // > 0) o la MIRA apunta a un bloque alcanzable, el boton se MANTIENE abajo en
  // vez de ciclar.
  //
  // CAUSA REAL de "a veces puedo romper bloques y a veces no" (2026-09-23): el
  // codigo anterior hacia ResetClick() en cuanto veia IsHittingBlock(), o sea
  // inyectaba un LEFTUP en pleno picado. En 1.8.9 el UP llama a
  // playerController.resetBlockRemoving(), que pone curBlockDamageMP = 0: el
  // progreso del bloque se tiraba a la basura en cada ciclo del autoclicker. Si
  // por casualidad pasaban suficientes ticks con el boton abajo, el bloque
  // rompia; si no, nunca -> comportamiento erratico.
  // Ademas IsHittingBlock() llega TARDE para el primer bloque (el contador de
  // dano solo sube tras un tick con el boton abajo), asi que la intencion se
  // detecta con la mira: si apunta a un bloque, un clic no puede golpear a nadie
  // y lo unico que haria es reiniciar el picado (ver LookingAtBlockCached).
  // Ahora: se sostiene el boton (sin DOWN redundante si ya estaba) y, al TERMINAR
  // de picar, se espera BreakBlocksDelay ms antes de volver a generar clics (ese
  // es el sentido del ajuste, no "pausar mientras pica").
  ULONGLONG now = GetTickCount64();
  if (s.autoClickerV2BreakBlocks) {
    // Break Blocks Whitelist (Vape 4.21): con la opcion activa el motor solo cede
    // el clic a la mineria cuando el item en mano es pico/pala/hacha. Con espada u
    // otro item, mirar un bloque NO pausa los clics: en 1.8 mirar al suelo o a un
    // muro ya cuenta como "bloque", asi que sin whitelist se perdian clics en
    // plena pelea (y el rival pegado a un muro se come todos tus golpes).
    const bool mineEligible = !s.autoClickerV2BreakBlocksWhitelist || JNI::IsHoldingTool();
    if (mineEligible && (JNI::IsHittingBlock() || LookingAtBlockCached())) {
      if (s_state != HELD && NeedInjectedLeftDown()) {
        SendMouseDown();   // el ciclo pudo haber soltado el boton: reanudar el picado
      }
      s_state = HELD;
      s_breakHold = true;
      return;
    }
    if (s_breakHold) {
      s_breakHold = false;
      // El estado NO se toca: el boton sigue abajo en el juego (lo bajo la
      // pulsacion del usuario o nuestro hold), asi que el ciclo continua desde
      // donde estaba y el primer evento del motor tras la pausa sigue siendo un
      // UP/DOWN limpio, sin un DOWN duplicado.
      // La pausa es ALEATORIA alrededor del valor configurado (Vape: "sets a
      // random delay before switching to block break mode"): con un valor fijo la
      // reanudacion caia siempre en el mismo tick y se veia como un patron.
      const float d = s.autoClickerV2BreakBlocksDelay * Random::Float(0.6f, 1.4f);
      s_breakTimer = now + (ULONGLONG)((std::max)(1.0f, d));
    }
    if (now < s_breakTimer) return;   // solo pausa la GENERACION de clics
  } else {
    s_breakHold = false;
  }

  // Trigger Mode: solo clickear si estamos sobre una entidad
  if (s.autoClickerV2TriggerMode && !JNI::IsLookingAtEntity()) {
    ResetClick();
    return;
  }

  // Control Claims: ceder clic si un módulo prioritario (AutoGap, AutoRod) reclama PrimaryAction
  if (Util::ControlClaims::Get().IsClaimedByOther(Util::ClaimType::PrimaryAction, "AutoClickerV2")) {
    ResetClick();
    return;
  }

  // Hit Select (Vape 4.21): seleccionar golpes perfectos para combos.
  // Si el objetivo está en frames invulnerables altos (hurtTime > 3), esperar el flanco de vulnerabilidad.
  if (s.autoClickerV2HitSelect) {
    int targetHurt = 0;
    if (JNI::GetTargetHurtTime(4.5f, targetHurt) && targetHurt > 3) {
      ResetClick();
      return;
    }
  }

  // Jitter Aim: perturbaciones gaussianas sutiles para emular temblor natural de la mano
  if (s.autoClickerV2Jitter > 0.01f && ldown) {
    double px, py, pz; float yaw, pitch;
    if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      const float jAmt = s.autoClickerV2Jitter * 0.35f;
      JNI::SetPlayerAngles(yaw + Random::Float(-jAmt, jAmt),
                           pitch + Random::Float(-jAmt, jAmt) * 0.4f);
    }
  }

  // Motor de CPS y Randomization (Normal, Extra, Extra+)
  const float minC = (std::min)(s.autoClickerV2MinCPS, s.autoClickerV2MaxCPS);
  const float maxC = (std::max)(s.autoClickerV2MinCPS, s.autoClickerV2MaxCPS);

  switch (s_state) {
  case IDLE: {
    Util::ControlClaims::Get().TryClaim(Util::ClaimType::PrimaryAction, "AutoClickerV2", Util::ClaimPriority::Normal);
    SendMouseDown();
    s_state = HELD;

    float targetCps = minC + (maxC - minC) * Random::Float(0.0f, 1.0f);
    int holdMs = 25;
    int cycleMs = (int)(1000.0f / (std::max)(1.0f, targetCps));

    if (s.autoClickerV2Randomization == 0) {
      // Normal: distribución uniforme / gaussiana estándar
      holdMs = (int)(cycleMs * 0.45f + Random::Float(-4.0f, 4.0f));
      if (holdMs < 18) holdMs = 18;
      s_restMs = (std::max)(15, cycleMs - holdMs);
    } else if (s.autoClickerV2Randomization == 1) {
      // Extra: fatiga humana con micropausas
      holdMs = (int)(cycleMs * 0.40f + Random::Float(-6.0f, 6.0f));
      if (holdMs < 16) holdMs = 16;
      s_restMs = (std::max)(15, cycleMs - holdMs);
      if (s_clickCount % (30 + Random::Int(0, 20)) == 0) {
        s_restMs += Random::Int(25, 60);
      }
    } else {
      // Extra+: curva asimétrica de contracción muscular con picos de ráfaga
      const float dropChance = Random::Float(0.0f, 1.0f);
      if (dropChance < 0.15f) {
        holdMs = (int)(cycleMs * 0.28f);
        s_restMs = (std::max)(20, (int)(cycleMs * 0.72f));
      } else {
        holdMs = (int)(cycleMs * 0.45f + Random::Float(-8.0f, 8.0f));
        if (holdMs < 15) holdMs = 15;
        s_restMs = (std::max)(15, cycleMs - holdMs);
      }
    }

    s_timer = now + holdMs;
    break;
  }
  case HELD: {
    if (now >= s_timer) {
      SendMouseUp();
      s_state = RELEASED;
      s_clickCount++;
      s_timer = now + s_restMs;
      Util::ControlClaims::Get().Release(Util::ClaimType::PrimaryAction, "AutoClickerV2");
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
} // namespace AutoClickerV2

// ---------------------------------------------------------------------------
// 2. Velocity. Modos: Normal (escala H/V con chance), Grim Reduce (0.6x
// vanilla unos ticks mientras dura el hurt — indetectable porque el movimiento
// resultante es exactamente el que el servidor espera tras un golpe) y Polar
// Jump (salto en un hurtTime concreto del conteo). FOV direccional: con FOV
// bajo solo reacciona si el empuje te aleja de donde miras (golpe frontal).
// Delay: retiene la red entrante N ms al recibir (el KB llega tarde); con Air
// Only solo en el aire y libera al tocar suelo. La LIBERACION de esa retencion es
// lo PRIMERO que hace el tick, antes de los filtros de activacion (si no, un
// filtro que sale temprano la dejaba pegada: ver el comentario en Update).
// Kite (Vape 4.21): ESCALA el impulso recibido (Kite H/V %) cuando estas mirando
// al rival y el no te mira, una sola vez por golpe (ver KiteTriggered).
// ---------------------------------------------------------------------------
namespace Velocity {
static int s_lastHurt = 0;
static int s_grimLeft = 0;
static int s_polarAt = 7;
static bool s_holding = false;
static ULONGLONG s_holdUntil = 0;
static float s_forceChance = 100.0f;
static double s_pmx = 0.0, s_pmz = 0.0;
static int s_multiTicksLeft = 0;
static double s_decayH = 1.0;
static double s_decayV = 1.0;
// --- Aplicacion de las reducciones MULTI-TICK ---------------------------------
// Los contadores `s_grimLeft` y `s_multiTicksLeft` son TICKS de juego, pero se
// decrementaban por ITERACION del hilo de modulos (~2 ms): los "2 ticks" de
// Grim Reduce o el decay gradual de 3-5 ticks se aplicaban todos dentro del
// MISMO tick. Ejemplo real: reduccion objetivo del 40% en 3 ticks -> 3 multiplicaciones
// encadenadas en 4 ms = 6.4% de un golpe, o sea un knockback anulado de golpe ->
// "failed AntiKB" justo despues de aplicarse la velocidad (la captura del
// usuario). Ahora cada reduccion se aplica EXACTAMENTE una vez por tick.
static int s_lastApplyTick = -1;
// Red de seguridad por TIEMPO para el paso de tick: si `ticksExisted` no
// resuelve (jar ofuscado) `GameTick()` devuelve -1 y TODAS las iteraciones
// contaban como tick nuevo, o sea que el 0.6x de Grim Reduce y el decay
// multi-tick volvian a aplicarse a ~500 Hz (exactamente el bug que describe el
// comentario de arriba). Sin lectura valida se usa una puerta de 45 ms (~1 tick).
static ULONGLONG s_lastStepMs = 0;
static int s_ticksCache = -1;
static ULONGLONG s_ticksReadAt = 0;
static int GameTick() {
  const ULONGLONG now = GetTickCount64();
  if (now >= s_ticksReadAt) {   // cache corta: el tick dura 50 ms
    s_ticksCache = JNI::GetLocalTicks();
    s_ticksReadAt = now + 12;
  }
  return s_ticksCache;
}

// Gatillo del Kite Mode (Vape 4.21). El JAR escala el impulso recibido cuando
// estas mirando al rival y el NO te esta mirando; "Always Kite" quita la
// condicion de mirada ("Increase knockback regardless if not facing opponent").
// El objetivo se busca con `ChestTarget` (mismo Target distance/angle que el
// resto de modulos de combate) y "el rival te mira" se mide igual que en
// `Only When Targeted`: angulo entre su yaw y la direccion de el hacia ti.
static bool KiteTriggered(const Settings& s) {
  if (!s.velocityKiteMode) return false;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  double tx = 0.0, ty = 0.0, tz = 0.0;
  if (!ChestTarget(6.0f, s.velocityAlwaysKite ? 360.0f : 180.0f, tx, ty, tz)) return false;
  if (s.velocityAlwaysKite) return true;
  bool tBlocking = false, tUsing = false;
  float tYaw = 0.0f;
  if (JNI::GetTargetInfo(6.0f, tBlocking, tYaw, tUsing)) {
    const float yawToUs =
        (float)(atan2(pz - tz, px - tx) * 180.0 / 3.14159265 - 90.0);
    if (fabsf(AngleDelta(tYaw, yawToUs)) <= 35.0f) return false;  // te encara
  }
  return true;
}

void Update(const Settings& s) {
  if (!s.velocityEnabled) {
    if (s_holding) {
      JNI::SetIncomingHeld(false);
      s_holding = false;
    }
    s_lastHurt = 0;
    s_grimLeft = 0;
    s_multiTicksLeft = 0;
    s_lastApplyTick = -1;
    s_lastStepMs = 0;
    return;
  }

  ULONGLONG now = GetTickCount64();

  // LIBERAR LA RETENCION DE RED VA LO PRIMERO (2026-09-26).
  // Antes este bloque estaba DESPUES de los filtros de activacion: si el delay
  // (BackTrack/velocityDelayMs) ya habia retenido paquetes y en ese instante el
  // jugador cambiaba de item (Weapons only), despegaba del suelo (Grounded
  // only), se quedaba quieto (Moving only) o entraba en agua (Water check), el
  // `return` del filtro saltaba por encima de la liberacion y los paquetes
  // ENTRANTES quedaban retenidos indefinidamente. Sintoma reportado: "retrasos"
  // - el rival se veia congelado (posiciones y dano viejos) mientras durase la
  // condicion y al recuperarla llegaba todo de golpe en un solo tick.
  if (s_holding && (now >= s_holdUntil ||
                    (s.velocityAirOnly && JNI::IsOnGround()))) {
    JNI::SetIncomingHeld(false);
    s_holding = false;
  }

  // Water Check (Vape 4.21): no modificar velocidad dentro de agua para evitar flags de friccion
  if (s.velocityWaterCheck && JNI::IsInWater()) {
    s_multiTicksLeft = 0;
    s_grimLeft = 0;   // tampoco la reduccion de Grim debe sobrevivir al agua
    return;
  }
  if (s.velocityWeaponsOnly && !JNI::IsHoldingWeapon()) return;
  if (s.velocityOnlyGrounded && !JNI::IsOnGround()) return;
  if (s.velocityOnlyMoving) {
    double mmx, mmy, mmz;
    if (!JNI::GetMotion(mmx, mmy, mmz)) return;
    if (sqrt(mmx * mmx + mmz * mmz) < 0.05) return;
  }

  const int hurt = JNI::GetHurtTime();
  const bool newHit = (hurt > 0 && hurt > s_lastHurt);
  s_lastHurt = (hurt == 0) ? 0 : hurt;

  // Empuje ENTRANTE medido como el salto de motion entre dos muestras: el S12
  // se aplica entero en un tick, asi que el delta del tick del golpe es el KB
  // real recibido (no el movimiento propio del jugador).
  double smx = 0.0, smy = 0.0, smz = 0.0;
  const bool haveMotion = JNI::GetMotion(smx, smy, smz);
  const double dxm = smx - s_pmx, dzm = smz - s_pmz;
  const double inKb = haveMotion ? sqrt(dxm * dxm + dzm * dzm) : 99.0;
  s_pmx = smx;
  s_pmz = smz;

  // Grim Reduce: 0.6x por tick mientras dure el contador y haya hurt.
  const int gameTick = GameTick();
  bool tickStep;
  if (gameTick >= 0) {
    tickStep = (gameTick != s_lastApplyTick);
    s_lastApplyTick = gameTick;
  } else {
    // Sin `ticksExisted` (jar ofuscado): puerta de 45 ms medida en el reloj.
    tickStep = (now >= s_lastStepMs);
    if (tickStep) s_lastStepMs = now + 45;
  }
  if (s_grimLeft > 0 && tickStep) {
    if (hurt > 0) {
      double mx, my, mz;
      if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx * 0.6, my, mz * 0.6);
      if (--s_grimLeft <= 0) s_grimLeft = 0;
    } else {
      s_grimLeft = 0;
    }
  }

  // Multi-tick gradual dampening (Vape 4.21): atenua el empuje a lo largo de varios ticks consecutivos
  if (s_multiTicksLeft > 0 && tickStep) {
    if (hurt > 0) {
      double mx, my, mz;
      if (JNI::GetMotion(mx, my, mz)) {
        JNI::SetMotion(mx * s_decayH, (s_decayV < 1.0 && my > 0.0) ? my * s_decayV : my, mz * s_decayH);
      }
      if (--s_multiTicksLeft <= 0) s_multiTicksLeft = 0;
    } else {
      s_multiTicksLeft = 0;
    }
  }

  if (!newHit) {
    // Polar Jump: saltar cuando el conteo pasa por el punto sorteado.
    if (s.velocityMode == 2 && hurt == s_polarAt && JNI::IsOnGround()) {
      double mx, my, mz;
      if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx, 0.42, mz);
      s_polarAt = 7 + Random::Int(0, 2);
    }
    return;
  }

  // Only When Targeted: solo se reduce si el rival mas cercano te apunta.
  if (s.velocityOnlyTargeted) {
    bool tBlocking = false, tUsing = false;
    float tYaw = 0.0f;
    double px, py, pz;
    float pyaw, ppitch;
    if (!JNI::GetTargetInfo(6.0f, tBlocking, tYaw, tUsing) ||
        !JNI::GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
      return;
    }
    double tx = 0.0, ty = 0.0, tz = 0.0;
    if (!JNI::GetBestTarget(tx, ty, tz, 6.0f, 180.0f)) return;
    const float yawToUs =
        (float)(atan2(pz - tz, px - tx) * 180.0 / 3.14159265 - 90.0);
    if (fabsf(AngleDelta(tYaw, yawToUs)) > 35.0f) return;
  }

  // Puerta direccional: angulo entre tu mirada y el empuje. Golpe frontal =
  // empuje opuesto a la mirada (~180°). FOV 360 = siempre.
  if (s.velocityFov < 359.0f) {
    double mx, my, mz;
    float yaw, pitch;
    double px, py, pz;
    if (JNI::GetMotion(mx, my, mz) && JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      const double mh = sqrt(mx * mx + mz * mz);
      if (mh > 0.05) {
        const float yr = yaw * 3.14159265f / 180.0f;
        const double lx = -sin(yr), lz = cos(yr);
        double dot = (mx * lx + mz * lz) / mh; // +1 = a favor, -1 = en contra
        dot = (std::max)(-1.0, (std::min)(1.0, dot));
        const float ang = (float)(acos(dot) * 180.0 / 3.14159265); // 0..180
        if (ang < 180.0f - s.velocityFov) return; // lateral/espalda: pasar
      }
    }
  }

  // Jump Chance: sprint-jump en el tick exacto del impacto.
  if (s.velocityJumpChance > 0.0f &&
      Random::Float(0.0f, 100.0f) <= s.velocityJumpChance) {
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(mx * 1.1, 0.42, mz * 1.1);
  }

  // Delay de red: retener la entrada para que el KB llegue tarde.
  if (s.velocityDelayMs > 0.0f && !s_holding) {
    if (!s.velocityAirOnly || !JNI::IsOnGround()) {
      if (JNI::SetIncomingHeld(true)) {
        s_holding = true;
        s_holdUntil = now + (ULONGLONG)s.velocityDelayMs;
      }
    }
  }

  // Air Safety: en el aire, mitad de reduccion (menos flag en Vulcan).
  float hPct = s.velocityH, vPct = s.velocityV;
  if (s.velocityAirSafety && !JNI::IsOnGround()) {
    hPct = 100.0f - (100.0f - hPct) * 0.5f;
    vPct = 100.0f - (100.0f - vPct) * 0.5f;
  }
  // Min KB (bloques/tick): los empujes por debajo del umbral no se tocan.
  if (s.velocityMinKb > 0.0f && inKb < (double)s.velocityMinKb) return;
  // Explosions: una explosion (TNT/bola de fuego) llega con un salto vertical
  // muy superior al del golpe de un jugador (~0.4); en ese caso se aplican sus
  // propios multiplicadores (o se deja pasar si la opcion esta apagada).
  if (smy > 0.55) {
    if (!s.velocityExplosions) return;
    hPct = s.velocityExplosionH;
    vPct = s.velocityExplosionV;
  }
  // Max Power: parametros agresivos (reduccion total garantizada).
  if (s.velocityMaxPower) {
    hPct = 0.0f;
    vPct = 0.0f;
    s_forceChance = 100.0f;
  } else {
    s_forceChance = s.velocityChance;
  }
  const float chance = s_forceChance;
  // Kite Mode (Vape 4.21): el JAR ESCALA el impulso recibido cuando TU miras al
  // rival y el NO te mira ("Increases knockback while not facing opponent"), o
  // siempre si "Always Kite" esta activo:
  //     if (playerFacingTarget && !targetFacingPlayer && kiteMode) {
  //         horizontalScale = kiteHorizontal / 100;   // 120 % por defecto
  //         verticalScale   = kiteVertical / 100;
  //     }
  // CAUSA REAL de la inconsistencia (2026-09-26): aqui se escribia motionX/Z a
  // mano con una velocidad FIJA (0.36 * kiteH) en CADA iteracion del hilo de
  // modulos (~500 Hz) mientras hubiera un rival a 6 m. Eso no es kite, es
  // reescribir la fisica del jugador 500 veces por segundo, con tres efectos:
  //   1) la direccion del empuje la decidia el codigo, no el KB recibido -> el
  //      movimiento no correspondia a ningun paquete (Simulation / AntiKB);
  //   2) con Kite H < 100 te empujaba SIEMPRE, tambien sin haber recibido nada,
  //      asi que "activar Kite" te movia solo y el modulo parecia roto;
  //   3) pisaba el motion que acababan de escribir el resto de modulos en el
  //      mismo tick (JumpResetV2, KnockbackDelay, MoreKB) -> tirones.
  // Ahora es UNA sola vez por golpe, en el mismo instante en que se procesa el
  // KB (`newHit`) y sobre el impulso que de verdad se ha recibido: se multiplica
  // motionX/Z por Kite H % y motionY por Kite V % (100 % = no tocar nada).
  const bool kiteOn = newHit && KiteTriggered(s);
  if (kiteOn) {
    double kmx = 0.0, kmy = 0.0, kmz = 0.0;
    if (JNI::GetMotion(kmx, kmy, kmz)) {
      const double kh = (double)s.velocityKiteH / 100.0;
      const double kv = (double)s.velocityKiteV / 100.0;
      JNI::SetMotion(kmx * kh, (kv != 1.0) ? kmy * kv : kmy, kmz * kh);
    }
  } else if (s.velocityMode == 1) {
    // Grim Reduce: no escalar aqui; el contador de arriba aplica el 0.6x
    // vanilla durante N ticks (movimiento 100% esperado por el servidor).
    s_grimLeft = (std::max)(1, s.velocityGrimTicks);
    s_polarAt = 7 + Random::Int(0, 2);
  } else if (s.velocityMode == 2) {
    // Polar Jump: reduccion normal + salto programado en el conteo.
    JNI::ApplyVelocity(hPct, vPct, chance, s.velocityOnlyHurt);
    s_polarAt = 7 + Random::Int(0, 2);
  } else {
    if (s.velocityTicks > 1 && chance >= 99.0f) {
      const int numTicks = (std::max)(1, (std::min)(5, s.velocityTicks));
      const double targetH = (double)hPct / 100.0;
      const double targetV = (double)vPct / 100.0;
      s_decayH = std::pow((std::max)(0.001, targetH), 1.0 / (double)numTicks);
      s_decayV = std::pow((std::max)(0.001, targetV), 1.0 / (double)numTicks);
      double mx, my, mz;
      if (JNI::GetMotion(mx, my, mz)) {
        JNI::SetMotion(mx * s_decayH, (s_decayV < 1.0 && my > 0.0) ? my * s_decayV : my, mz * s_decayH);
      }
      s_multiTicksLeft = numTicks - 1;
    } else {
      JNI::ApplyVelocity(hPct, vPct, chance, s.velocityOnlyHurt);
    }
  }
}
} // namespace Velocity

// ---------------------------------------------------------------------------
// 3. Reach (golpes mas alla de los 3.0 m vanilla).
// El servidor 1.8 valida el ataque por distancia (laxa), no por la mira del
// cliente: si el objetivo esta dentro del alcance configurado se envia el
// ataque directo via PlayerControllerMP aunque el raycast vanilla no llegue.
// Solo actua mas alla de 3.05 m (dentro de eso el clic vanilla ya golpea y un
// paquete extra seria un doble hit detectable).
// ---------------------------------------------------------------------------
namespace Reach {
static ULONGLONG s_lastHit = 0;
static int s_comboStreak = 0;
static ULONGLONG s_lastComboHit = 0;
static double s_reachLx = 0.0, s_reachLz = 0.0;
static ULONGLONG s_reachLastT = 0;
static bool s_hasReachLast = false;
void Update(const Settings& s) {
  if (!s.reachEnabled || s.menuOpen) return;
  if (!LButtonDown()) return;
  // Filtros de activacion.
  if (s.reachWeaponOnly && !JNI::IsHoldingWeapon()) return;
  if (s.reachSprintOnly && !JNI::IsSprinting()) return;
  if (s.reachDisableInWater && JNI::IsInWater()) return;
  // NOTA (2026-09-23): la tirada de "Chance" NO va aqui. El modulo corre a la
  // cadencia del hilo de modulos (~500 Hz) mientras el ataque extendido solo
  // puede salir cada 100 ms: tirar por iteracion hacia que ~50 tiradas
  // decidieran un solo ataque, o sea que cualquier Chance por debajo de ~95 %
  // se comportara como 100 %. Ahora se tira UNA vez por ataque (ver abajo).
  if (s.reachMovingOnly) {
    double mmx, mmy, mmz;
    if (!JNI::GetMotion(mmx, mmy, mmz)) return;
    if (sqrt(mmx * mmx + mmz * mmz) < 0.05) return;
  }
  // Hit through blocks: apagado, el alcance extendido solo actua si la mira
  // vanilla ya ve al objetivo (no se golpea a traves de paredes o bloques).
  if (!s.reachHitThroughBlocks && !JNI::IsLookingAtEntity()) return;

  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, s.reachMax, 90.0f)) return;
  ULONGLONG nowT = GetTickCount64();
  // Extrapolacion: predecir 50 ms con la velocidad estimada (evita phantoms).
  if (s.reachExtrapolate && s_hasReachLast && nowT > s_reachLastT) {
    const double dt = (double)(nowT - s_reachLastT) / 1000.0;
    if (dt > 0.005 && dt < 0.5) {
      tx += (tx - s_reachLx) / dt * 0.05;
      tz += (tz - s_reachLz) / dt * 0.05;
    }
  }
  s_reachLx = tx;
  s_reachLz = tz;
  s_reachLastT = nowT;
  s_hasReachLast = true;
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  if (s.reachVerticalCheck && fabs(ty - py) > 1.8) return;

  // Misplace (Vape 4.21): correccion vectorial de la posicion hacia la mira del
  // jugador. `Disadvantage` (en el JAR es dependiente de Misplace) invierte el
  // sentido del desplazamiento: el rival "parece mas lejos" justo cuando te
  // pega, que es el truco con el que su autor pretende que sus golpes contra ti
  // se vean ilegitimos. Sin Misplace (>0) no hay nada que invertir.
  if (s.reachMisplace > 0.0f) {
    const double mSign = s.reachDisadvantage ? -1.0 : 1.0;
    const double mFactor = (std::min)(0.25, (double)s.reachMisplace) * mSign;
    tx -= (tx - px) * mFactor;
    tz -= (tz - pz) * mFactor;
  }

  const double dist = Dist3D(px, py + 1.6, pz, tx, ty + 1.0, tz);
  if (dist <= 3.05 || dist > (double)s.reachMax) return;

  // Trade Only: extender solo en intercambio (te pegan, pegas o te encaran).
  if (s.reachTradeOnly) {
    int th = 0;
    const bool trading = (JNI::GetHurtTime() > 0) ||
                         (JNI::GetTargetHurtTime(4.5f, th) && th > 0);
    if (!trading) return;
  }

  // Tolerancia de servidor (estilo Grave SafetyLimits): 3.0 + min(0.35,
  // max(0.12, ping/100*0.12)); mas alla no aceptan el golpe.
  const int ping = JNI::GetPingMs();
  const float tol = 3.0f + (std::min)(0.35f, (std::max)(0.12f, (float)ping / 100.0f * 0.12f));
  const float capMax = (std::min)(s.reachMax, (std::min)(3.6f, tol));
  const float capMin = (std::min)(s.reachMin, capMax);
  if (dist > (double)capMax) return;

  // Combo Lock: en racha (>=2 con ultimo hace <=15 ticks) el alcance sube al
  // tramo alto del rango para mantener el combo.
  ULONGLONG now = GetTickCount64();
  float effReach;
  if (s.reachComboLock && s_comboStreak >= 2 && now - s_lastComboHit <= 750) {
    effReach = capMin + (capMax - capMin) * Random::Float(0.65f, 1.0f);
  } else {
    effReach = (capMax - capMin < 0.001f)
        ? capMin : Random::Float(capMin, capMax);
  }
  if (dist > (double)effReach) return;

  if (now - s_lastHit < 100) return; // un ataque extendido cada 100 ms basta
  s_lastHit = now;

  // --- Chance Mode "Advanced" (Vape 4.21): decidir por VENTAJA --------------
  // El modo Advanced no tira a ciegas: extiende solo cuando el golpe de mas
  // alcance aporta algo. Concretamente:
  //   - chaining: el rival esta en hurtTime, el golpe encadena el combo
  //   - inCombo : venimos de conectar hace < 750 ms (seguimos con la iniciativa)
  //   - trading : nos acaban de golpear, el alcance extra empata el intercambio
  // Fuera de ahi el golpe se deja al vanilla: alargar por alargar suma paquetes
  // entre 3.0 y 3.6 m (justo lo que miden Grim/Vulcan) sin ganar el combo.
  if (s.reachChanceMode == 1) {
    int th = 0;
    const bool chaining = (JNI::GetTargetHurtTime(4.5f, th) && th > 0);
    const bool inCombo = (s_comboStreak >= 1 && now - s_lastComboHit <= 750);
    const bool trading = (JNI::GetHurtTime() > 0);
    if (!chaining && !inCombo && !trading) return;
  }

  // Chance: UNA tirada por ataque (ver nota del principio del modulo). Si falla,
  // el turno se consume igual (no se reintenta en las iteraciones siguientes).
  if (s.reachChance < 100.0f && Random::Float(0.0f, 100.0f) > s.reachChance) return;
  // Racha de combo: ataques separados <=750 ms encadenan (15 ticks de juego).
  s_comboStreak = (now - s_lastComboHit <= 750) ? (s_comboStreak + 1) : 1;
  s_lastComboHit = now;
  JNI::SwingItem();
  JNI::AttackEntityAt(tx, ty + 1.0, tz, 1.5f);
}
} // namespace Reach

// ---------------------------------------------------------------------------
// 4. Hitboxes (expande width/height reales de los jugadores cercanos para que
// el raycast vanilla los alcance mas facil). Se reaplica cada 250 ms porque
// las entidades entran/salen de rango, y se restaura a 0.6x1.8 al desactivar.
// "Margen extra" suma +0.15 m de ventaja sobre la expansion configurada.
// ---------------------------------------------------------------------------
namespace Hitboxes {
static ULONGLONG s_lastApply = 0;
static bool s_applied = false;
static int s_prevHurt = 0;
void Update(const Settings& s) {
  if (!s.hitboxesEnabled || s.menuOpen) {
    if (s_applied) {
      JNI::RestoreHitboxes();
      s_applied = false;
    }
    s_prevHurt = 0;
    return;
  }
  ULONGLONG now = GetTickCount64();
  // Expansion H/V con clamp de seguridad (0.35/0.25 estilo JAR) + margen.
  const float h = (std::min)(0.35f, s.hitboxesHorizontal) +
                  (s.hitboxesDrawAdvantage ? 0.15f : 0.0f);
  const float v = (std::min)(0.25f, s.hitboxesVertical);
  if (now - s_lastApply >= 250) {
    s_lastApply = now;
    // Modo 0=Enemigos (0.6+H, 1.8+V), 1=Propia (encoger).
    const int mode = (s.hitboxesMode == 1) ? 2 : 0;
    if (JNI::ApplyHitboxExpand(h, v, mode, s.hitboxesIncludeMobs)) {
      s_applied = true;
    }
  }
  if (s.hitboxesMode == 1) return; // propia: sin overlay de objetivo
  // Show Box: caja continua sobre el objetivo actual (se refresca cada tick
  // de apply con 300 ms de vida = trazado persistente).
  if (s.hitboxesShowBox) {
    double tx, ty, tz;
    if (JNI::GetBestTarget(tx, ty, tz, 8.0f, 180.0f)) {
      PushAdvantageBoxStyled(tx, ty, tz, (0.6f + h) * 0.5f, 1.8f + v, 300,
                             s.hitboxesBoxColor, s.hitboxesFilled);
    }
  }
  // Draw Advantage legado: al conectar, 400 ms extra.
  if (s.hitboxesDrawAdvantage) {
    int hurt = 0;
    if (JNI::GetTargetHurtTime(6.0f, hurt)) {
      if (hurt > 0 && s_prevHurt == 0) {
        double tx, ty, tz;
        if (JNI::GetBestTarget(tx, ty, tz, 6.0f, 180.0f)) {
          PushAdvantageBoxColor(tx, ty, tz, (0.6f + h) * 0.5f, 1.8f + v, 400,
                                s.hitboxesBoxColor);
        }
      }
      s_prevHurt = hurt;
    } else {
      s_prevHurt = 0;
    }
  }
}
} // namespace Hitboxes

// ---------------------------------------------------------------------------
// 5. AimAssist (Linear, Percentage, Human con amortiguación y lead)
// ---------------------------------------------------------------------------
namespace AimAssist {
static double s_lastTx = 0.0, s_lastTy = 0.0, s_lastTz = 0.0;
static ULONGLONG s_reactUntil = 0;
static bool s_hasTarget = false;
static ULONGLONG s_tickCount = 0;
static float s_noiseX = 0.0f, s_noiseY = 0.0f;
static ULONGLONG s_noiseAt = 0;
// Strafe increase: marca de T("estamos escribiendo el eje lateral") para devolver
// el control al teclado fisico en cuanto dejamos de asistir.
static bool s_strafed = false;
static void StrafeReset() {
  if (!s_strafed) return;
  RestoreMoveInput();
  s_strafed = false;
}
// GCD Sensitivity Patch: redondea el delta de angulos al paso real del raton
// (mismo efecto que mover el raton a mano). Apagado se aplica tal cual.
static void ApplyAngles(const Settings& s, float yaw, float pitch) {
  float y = yaw, p = pitch;
  if (s.aimGcdPatch) JNI::SnapToGcd(y, p);
  JNI::SetPlayerAngles(y, p);
}
void Update(const Settings& s) {
  if (!s.aimAssistEnabled || s.menuOpen) {
    s_hasTarget = false;
    StrafeReset();
    return;
  }
  if (s.aimOnlyClicking && !LButtonDown()) {
    s_hasTarget = false;
    StrafeReset();
    return;
  }
  if (s.aimWeaponsOnly && !JNI::IsHoldingWeapon()) {
    s_hasTarget = false;
    StrafeReset();
    return;
  }
  if (s.aimBreakStop && JNI::IsHittingBlock()) {
    s_hasTarget = false;
    StrafeReset();
    return;
  }

  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, s.aimRange, s.aimFov)) {
    s_hasTarget = false;
    StrafeReset();
    return;
  }
  if (!s.aimWhileOnTarget && JNI::IsLookingAtEntity()) {
    s_hasTarget = false;
    StrafeReset();
    return;
  }
  if (s.aimIgnoreTeammates && JNI::IsBestTargetTeammate(s.aimRange)) {
    s_hasTarget = false;
    StrafeReset();
    return;
  }

  ULONGLONG now = GetTickCount64();
  // Cadencia: Render = cada ~10 llamadas (~20 ms, tuning original); Tick =
  // cada llamada con factores reducidos.
  s_tickCount++;
  float frameMult = 1.0f;
  if (s.aimEventMode == 1) {
    if ((s_tickCount % 10) != 0) {
      s_hasTarget = true;
      s_lastTx = tx;
      s_lastTy = ty;
      s_lastTz = tz;
      return;
    }
  } else {
    frameMult = 0.12f;
  }

  // Reaccion: objetivo nuevo (>2 m de salto) = pausa antes de moverse.
  const double jump = s_hasTarget
      ? sqrt((tx - s_lastTx) * (tx - s_lastTx) + (tz - s_lastTz) * (tz - s_lastTz))
      : 999.0;
  if (!s_hasTarget || jump > 2.0) {
    double px0, py0, pz0;
    float yaw0, pitch0, dYaw0 = 999.0f;
    if (JNI::GetLocalPlayer(px0, py0, pz0, yaw0, pitch0)) {
      const float tYaw0 = (float)(atan2(tz - pz0, tx - px0) * 180.0 / 3.14159265 - 90.0);
      dYaw0 = fabsf(AngleDelta(yaw0, tYaw0));
    }
    const float react = s.aimHumanReactionMs * (dYaw0 <= 8.0f ? 0.5f : 1.0f);
    s_reactUntil = (react > 0.0f) ? now + (ULONGLONG)react : 0;
  }
  s_hasTarget = true;
  s_lastTx = tx;
  s_lastTy = ty;
  s_lastTz = tz;
  if (now < s_reactUntil) return;

  double px, py, pz;
  float curYaw, curPitch;
  if (!JNI::GetLocalPlayer(px, py, pz, curYaw, curPitch)) return;

  // Through block: el sondeo de objetivo no lanza raycast, asi que un enemigo
  // tapado por una pared solo se asiste si ya esta practicamente en la mira
  // (10 grados): apagar la opcion deja de engancharlo sin romper el apuntado
  // normal a traves de esquinas.
  if (!s.aimThroughBlock) {
    const float cYaw = (float)(atan2(tz - pz, tx - px) * 180.0 / 3.14159265 - 90.0);
    if (fabsf(AngleDelta(curYaw, cYaw)) > 10.0f) return;
  }

  // Strafe increase: mientras se asiste la mira se anade estrafeo lateral
  // hacia el lado del desvio (mantiene el momentum y disimula la ayuda).
  if (s.aimStrafeIncrease) {
    const float tYawS = (float)(atan2(tz - pz, tx - px) * 180.0 / 3.14159265 - 90.0);
    const float dS = AngleDelta(curYaw, tYawS);
    if (fabsf(dS) > 0.6f) {
      const float amp = (std::min)(1.0f, 0.35f + fabsf(dS) / 90.0f * 0.65f);
      JNI::SetMoveStrafe(dS > 0.0f ? amp : -amp);
      s_strafed = true;
    } else {
      StrafeReset();
    }
  } else {
    StrafeReset();
  }

  const int mode = s.aimAssistMode;
  if (mode == 2) {
    // ---- Rise Adaptive: tira al ojo*0.9, rapido lejos y suave al centrar.
    const double dx = tx - px, dy = (ty + 0.9) - (py + 1.62), dz = tz - pz;
    const float distH = (float)sqrt(dx * dx + dz * dz);
    if (distH < 0.05f) return;
    const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
    const float tPitch = (float)(-atan2(dy, distH) * 180.0 / 3.14159265);
    const float dYaw = AngleDelta(curYaw, tYaw);
    const float dPitch = tPitch - curPitch;
    const float speedFactor = (std::max)(0.2f, (std::min)(1.0f, fabsf(dYaw) / 35.0f));
    const float hRate = s.aimSpeed * 0.045f * speedFactor * frameMult;
    const float vRate = s.aimVertSpeed * 0.045f * speedFactor * frameMult;
    float nYaw = curYaw + dYaw * hRate + Random::Float(-0.04f, 0.04f);
    float nPitch = curPitch + (s.aimVertical ? dPitch * vRate : 0.0f);
    nPitch = (std::max)(-90.0f, (std::min)(90.0f, nPitch));
    const float cap = (std::max)(1.0f, s.aimHumanMaxSpeed);
    nYaw = curYaw + (std::max)(-cap, (std::min)(cap, nYaw - curYaw));
    if (s.aimHumanNoise > 0.0f) {
      const float energy = (std::min)(1.0f, fabsf(dYaw) * hRate / (std::max)(1.0f, cap));
      nYaw += Random::Float(-s.aimHumanNoise, s.aimHumanNoise) * energy;
    }
    ApplyAngles(s, nYaw, nPitch);
    return;
  }

  if (mode == 1) {
    // ---- Tejas: formula exacta con constantes anti-deteccion.
    if (s.aimBlatant) {
      const double bx = tx - px, by = ty - py, bz = tz - pz;
      const float bH = (float)sqrt(bx * bx + bz * bz);
      float nYaw = (float)(atan2(bz, bx) * 180.0 / 3.14159265 - 90.0);
      float nPitch = (bH > 0.05f)
          ? (float)(-atan2(by, bH) * 180.0 / 3.14159265) + s.aimPitchOffset
          : curPitch;
      nPitch = (std::max)(-90.0f, (std::min)(90.0f, nPitch));
      ApplyAngles(s, nYaw, nPitch);
      return;
    }
    const double dx = tx - px, dy = ty - py, dz = tz - pz;
    const float distH = (float)sqrt(dx * dx + dz * dz);
    if (distH < 0.05f) return;
    const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
    const float dYaw = AngleDelta(curYaw, tYaw);
    if (fabsf(dYaw) > 1.0f) {
      const float r1 = Random::Float(s.aimSpeed2Yaw - 1.47328f, s.aimSpeed2Yaw + 2.48293f);
      const float r2 = Random::Float(s.aimSpeed1Yaw - 4.723847f, s.aimSpeed1Yaw);
      const float step = -(dYaw * r1 / 100.0f + dYaw / (101.0f - r2));
      curYaw += step * frameMult;
    }
    float nPitch = curPitch;
    if (s.aimPitch) {
      const float tPitch = (float)(-atan2(dy, distH) * 180.0 / 3.14159265) + s.aimPitchOffset;
      const float dPitch = tPitch - curPitch;
      const float r1 = Random::Float(s.aimSpeed2Pitch - 1.47328f, s.aimSpeed2Pitch + 2.48293f);
      const float r2 = Random::Float(s.aimSpeed1Pitch - 4.723847f, s.aimSpeed1Pitch);
      nPitch = curPitch + (-(dPitch * r1 / 100.0f + dPitch / (101.0f - r2))) * frameMult;
      nPitch = (std::max)(-90.0f, (std::min)(90.0f, nPitch));
    } else if (s.aimVertical) {
      const float tPitch = (float)(-atan2(dy, distH) * 180.0 / 3.14159265);
      nPitch = curPitch + (tPitch - curPitch) *
                 (std::min)(1.0f, s.aimVertSpeed * 0.05f * frameMult);
      nPitch = (std::max)(-90.0f, (std::min)(90.0f, nPitch));
    }
    ApplyAngles(s, curYaw, nPitch);
    return;
  }

  // ---- Normal: apunta a esquinas de la caja (multipoint de bordes).
  {
    const double dx = tx - px, dy = ty - py, dz = tz - pz;
    const float distH = (float)sqrt(dx * dx + dz * dz);
    if (distH < 0.05f) return;
    // Caja aprox: semi-ancho angular atan(0.3/dist) alrededor del centro.
    const float tYawC = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
    const float halfW = (float)(atan(0.3 / (std::max)(0.3f, distH)) * 180.0 / 3.14159265);
    const float dC = AngleDelta(curYaw, tYawC);
    float nYaw = curYaw;
    if (fabsf(dC) > halfW) {
      const float d = (dC > 0.0f) ? (dC - halfW) : (dC + halfW);
      const float step = (std::max)(-s.aimSpeed, (std::min)(s.aimSpeed, d)) * frameMult;
      nYaw = curYaw + step;
    }
    float nPitch = curPitch;
    if (s.aimVertical) {
      const float pTop = (float)(-atan2((ty + 1.5) - py, distH) * 180.0 / 3.14159265);
      const float pBot = (float)(-atan2((ty + 0.4) - py, distH) * 180.0 / 3.14159265);
      const float loP = (std::min)(pTop, pBot), hiP = (std::max)(pTop, pBot);
      if (curPitch < loP || curPitch > hiP) {
        const float target = (fabsf(curPitch - loP) < fabsf(curPitch - hiP)) ? loP : hiP;
        const float d = target - curPitch;
        nPitch = curPitch + (std::max)(-s.aimVertSpeed, (std::min)(s.aimVertSpeed, d)) * frameMult;
        nPitch = (std::max)(-90.0f, (std::min)(90.0f, nPitch));
      }
    }
    // Ruido de esquinas +-0.15 cada 80-280 ms.
    if (now >= s_noiseAt) {
      s_noiseAt = now + Random::Int(80, 280);
      s_noiseX = Random::Float(-0.15f, 0.15f);
      s_noiseY = Random::Float(-0.15f, 0.15f);
    }
    nYaw += s_noiseX * frameMult;
    if (s.aimVertical) nPitch += s_noiseY * frameMult;
    ApplyAngles(s, nYaw, nPitch);
  }
}
} // namespace AimAssist

// ---------------------------------------------------------------------------
// 6. KillAura (Auto/Manual, Linear/Smooth/Acceleration, Strict Strafe)
// ---------------------------------------------------------------------------
namespace KillAura {
static ULONGLONG s_lastAttack = 0;
static double s_lastTx = 0.0, s_lastTy = 0.0, s_lastTz = 0.0;
static ULONGLONG s_lastSeen = 0;
static bool s_hasLast = false;
static bool s_activeNow = false;
bool IsActive() { return s_activeNow; }
void Update(const Settings& s) {
  s_activeNow = false;
  if (!s.killAuraEnabled || s.menuOpen) {
    s_hasLast = false;
    return;
  }
  if (s.killAuraOnlySword) {
    bool weapon = false, tool = false, block = false;
    JNI::GetHeldKind(weapon, tool, block);
    if (!weapon) {
      s_hasLast = false;
      return;
    }
  }
  if (s.killAuraRequireClick && !LButtonDown()) {
    s_hasLast = false;
    return;
  }

  double tx, ty, tz;
  if (!JNI::SelectTarget(s.killAuraTargetMode, s.killAuraRange, s.killAuraFov,
                         s.killAuraOnlyPlayers, s.killAuraIgnoreInvis,
                         tx, ty, tz)) {
    s_hasLast = false;
    return;
  }
  ty += 1.0; // pecho
  // Target Bone: 0=Closest (pecho), 1=Head, 2=Chest explicito.
  if (s.killAuraTargetBone == 1) ty += 0.65;      // cabeza (~1.65 m sobre pies)
  else if (s.killAuraTargetBone == 2) ty += 0.0;  // pecho

  ULONGLONG now = GetTickCount64();
  // Prediccion: anticipa N ticks (50 ms) segun la velocidad estimada.
  const float predTicks = (std::max)(0.0f, (std::min)(3.0f, s.killAuraPrediction));
  if (s_hasLast && predTicks > 0.0f && now > s_lastSeen) {
    const double dt = (double)(now - s_lastSeen) / 1000.0;
    if (dt > 0.005 && dt < 1.0) {
      const double lead = (double)predTicks * 0.05;
      tx += (tx - s_lastTx) / dt * lead;
      ty += (ty - s_lastTy) / dt * lead;
      tz += (tz - s_lastTz) / dt * lead;
    }
  }
  const bool newTarget = !s_hasLast ||
      (sqrt((tx - s_lastTx) * (tx - s_lastTx) +
            (tz - s_lastTz) * (tz - s_lastTz)) > 2.0);
  s_lastTx = tx;
  s_lastTy = ty;
  s_lastTz = tz;
  s_lastSeen = now;
  s_hasLast = true;

  double px, py, pz;
  float curYaw, curPitch;
  if (!JNI::GetLocalPlayer(px, py, pz, curYaw, curPitch)) return;
  s_activeNow = true;
  const double dx = tx - px, dy = ty - py, dz = tz - pz;
  const float distH = (float)sqrt(dx * dx + dz * dz);
  const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
  const float tPitch = (distH > 0.05f)
      ? (float)(-atan2(dy, distH) * 180.0 / 3.14159265) : curPitch;
  const float dYaw = AngleDelta(curYaw, tYaw);
  const float dPitch = tPitch - curPitch;

  // Rotacion: 0=Smooth (porcentaje), 1=Snap (directa), 2=None (sin girar).
  float nYaw = curYaw, nPitch = curPitch;
  if (s.killAuraRotation == 1) {
    nYaw = tYaw;
    nPitch = tPitch;
  } else if (s.killAuraRotation == 0) {
    const float k = (std::min)(1.0f, s.killAuraRotSpeed / 30.0f);
    nYaw = curYaw + dYaw * k;
    nPitch = curPitch + dPitch * k;
    // Micro-jitter por ruido configurado.
    nYaw += Random::Float(-s.killAuraRotNoise, s.killAuraRotNoise) * 0.25f;
    nPitch += Random::Float(-s.killAuraRotNoise, s.killAuraRotNoise) * 0.25f;
  }
  // Overshoot de apertura (estilo JAR): al fijar objetivo, pasarse segun
  // distancia*escala (tope max), con probabilidad y precision configuradas.
  if (newTarget && s.killAuraOvershoot && s.killAuraRotation != 2) {
    const float distRot = sqrtf(dYaw * dYaw + dPitch * dPitch);
    if (distRot >= 9.0f) {
      const float acc = (std::max)(0.4f, (std::min)(1.0f, s.killAuraAccuracy / 100.0f));
      if (Random::Float(0.0f, 100.0f) <= s.killAuraOverChance * (1.15f - acc * 0.35f)) {
        const float dist3 = (float)sqrt(dx * dx + dy * dy + dz * dz);
        const float scale = (s.killAuraOverScale <= 0.001f) ? 0.35f : s.killAuraOverScale;
        float base = (std::min)(s.killAuraOverMax, (std::max)(1.5f, dist3 * scale));
        base *= 0.9f + (1.0f - acc) * 0.35f;
        const float side = (Random::Float(0.0f, 1.0f) < 0.5f) ? 1.0f : -1.0f;
        nYaw += base * side + Random::Float(-0.25f, 0.25f) * base;
        nPitch += Random::Float(-0.15f, 0.15f) * base;
      }
    }
  }
  if (s.killAuraRotation != 2) {
    nPitch = (std::max)(-89.0f, (std::min)(89.0f, nPitch));
    // GCD Sensitivity Patch: pasos discretos de raton (como una mano real).
    if (s.killAuraGcdPatch) JNI::SnapToGcd(nYaw, nPitch);
    JNI::SetPlayerAngles(nYaw, nPitch);
  }

  if (s.killAuraStrictStrafe) JNI::SetSprinting(true);

  // CPS humanizado: re-roll entre 0.75x y 1.15x si aleatorio.
  float cps = (std::max)(1.0f, s.killAuraCps);
  if (s.killAuraRandomize) cps = cps * Random::Float(0.75f, 1.15f);
  const int delay = (int)(1000.0f / (std::max)(1.0f, cps));
  if (now - s_lastAttack >= (ULONGLONG)delay) {
    // Server Validate: el servidor 1.8 acepta golpes hasta 3.0 m + margen por
    // ping; mas alla el ataque no se envia (se sigue apuntando).
    if (s.killAuraServerValidate) {
      const int ping = JNI::GetPingMs();
      const float tol = 3.0f +
          (std::min)(0.35f, (std::max)(0.12f, (float)ping / 100.0f * 0.12f));
      if ((float)sqrt(dx * dx + dy * dy + dz * dz) > tol) return;
    }
    if (Random::Float(0.0f, 100.0f) > s.killAuraHitChance) {
      s_lastAttack = now;
      return;
    }
    s_lastAttack = now;
    // El clic inyectado de abajo hace que el JUEGO mande su propio swing en
    // orden (dentro del tick): un C0A extra desde aqui llegaria fuera de orden y
    // Grim lo marca ("Post animation"). Solo hace falta la animacion local.
    if (s.killAuraSwing) JNI::SwingItemVisual();
    SendMouseDown();
    SendMouseUp();
    JNI::AttackEntityAt(tx, ty, tz, 1.5f);
  }
}
} // namespace KillAura

// ---------------------------------------------------------------------------
// 7. AutoBlock.
//   Vanilla: fuerza el boton derecho en ciclos bloqueo/pausa para que los
//     ataques quepan en los huecos (el servidor ve caer el bloqueo).
//   Swap: alterna entre tu espada y una segunda del hotbar cada `timeMs`: el
//     servidor nunca ve terminar el uso y conserva la reduccion, y los golpes
//     salen en el tick del cambio. Sin segunda espada cae a Vanilla solo.
//   Extras: Pausa tras golpe (el flash rojo delata menos si no bloqueas
//     cubriendote justo al recibir), Optimizar ataques, Cancelar saltos,
//     Activacion por rango o pulsado.
// ---------------------------------------------------------------------------
namespace AutoBlock {
static ULONGLONG s_blockTimer = 0;
static bool s_isBlocked = false;
static int s_prevHurt = 0;
static ULONGLONG s_pauseUntil = 0;
static int s_swapSlot = -1; // segunda espada en modo Swap (-1 = sin ella)
static int s_homeSlot = -1;
static bool s_packetSwap = false; // bloqueo Grim por paquetes activo
static void Release() {
  if (s_packetSwap) {
    // Soltar el uso a ojos del servidor antes de volver al slot.
    JNI::SendReleaseUse();
    JNI::ClearItemInUse();
    s_packetSwap = false;
  }
  if (s_isBlocked) {
    SendRightUp();
    s_isBlocked = false;
  }
  if (s_swapSlot >= 0 && s_homeSlot >= 0) {
    JNI::SetCurrentItemIndex(s_homeSlot);
    s_swapSlot = -1;
    s_homeSlot = -1;
  }
  Util::ControlClaims::Get().Release(Util::ClaimType::SecondaryAction, "AutoBlock");
}
void Update(const Settings& s) {
  if (!s.autoBlockEnabled || s.menuOpen) {
    Release();
    s_prevHurt = 0;
    return;
  }
  // Ceder si una acción secundaria prioritaria (comer manzana dorada, lanzar perla o caña) está activa
  if (Util::ControlClaims::Get().IsClaimedByOther(Util::ClaimType::SecondaryAction, "AutoBlock")) {
    Release();
    return;
  }
  if (!JNI::IsHoldingWeapon()) {
    Release();
    return;
  }
  // Pulsado: exige clic izquierdo abajo ademas del rango.
  if (s.autoBlockActivate == 1 && !LButtonDown()) {
    Release();
    return;
  }

  double tx, ty, tz;
  bool inRange = JNI::GetBestTarget(tx, ty, tz, s.autoBlockRange, 180.0f);
  if (!inRange) {
    Release();
    return;
  }

  ULONGLONG now = GetTickCount64();

  // Pausa tras golpe: al recibir dano se suelta N ticks (parece reaccion).
  const int hurt = JNI::GetHurtTime();
  if (hurt > 0 && s_prevHurt == 0 && s.autoBlockPauseTicks > 0) {
    Release();
    s_pauseUntil = now + (ULONGLONG)((std::max)(0, s.autoBlockPauseTicks) * 50);
    s_blockTimer = s_pauseUntil;
  }
  s_prevHurt = hurt;
  if (now < s_pauseUntil) return;

  // Optimizar ataques / cancelar saltos (soltar con reintento programado).
  if (s_isBlocked && s.autoBlockOptimizeAttacks && LButtonDown()) {
    Release();
    s_blockTimer = now + 80;
  }
  if (s_isBlocked && s.autoBlockCancelJumps && !JNI::IsOnGround()) {
    Release();
    s_blockTimer = now + 150;
  }

  if (s.autoBlockMode == 0) { // Vanilla: pulsos bloqueo/pausa
    if (!s_isBlocked && now >= s_blockTimer) {
      SendRightDown();
      s_isBlocked = true;
      s_blockTimer = now + (int)s.autoBlockTimeMs;
    } else if (s_isBlocked && now >= s_blockTimer) {
      SendRightUp();
      s_isBlocked = false;
      s_blockTimer = now + (int)s.autoBlockReblockDelayMs;
    }
  } else if (s.autoBlockMode == 1) {
    // Swap por PAQUETES (estilo Grim): setItemInUse(72000) + danza de C09
    // entre espadas. El servidor nunca ve terminar el uso: reduccion
    // permanente y los golpes salen en el tick del cambio. Sin segunda espada
    // o sin paquetes, cae al ciclo Vanilla de abajo.
    const int cur = JNI::GetCurrentItemIndex();
    if (s_swapSlot < 0) {
      const int second = JNI::FindHotbarWeaponExcluding(cur);
      if (second >= 0) {
        s_homeSlot = cur;
        s_swapSlot = second;
      }
    }
    // Al atacar bloqueado: liberar (C07 + clear), dejar pasar el hit y
    // re-bloquear. Asi los golpes no se los come el uso.
    if (s_isBlocked && LButtonDown()) {
      JNI::SendReleaseUse();
      JNI::ClearItemInUse();
      SendRightUp();
      s_isBlocked = false;
      s_packetSwap = false;
      s_blockTimer = now + 80;
      return;
    }
    if (!s_isBlocked && now >= s_blockTimer) {
      bool packetOk = false;
      if (s_swapSlot >= 0) {
        // Danza: alternar espada cada ciclo (C09 automatico) + uso largo.
        const int want = (cur == s_homeSlot) ? s_swapSlot : s_homeSlot;
        if (want != cur) JNI::SetCurrentItemIndex(want);
        packetOk = JNI::SetItemInUse(72000);
      }
      if (packetOk) {
        s_packetSwap = true;
        s_isBlocked = true;
        s_blockTimer = now + (int)(std::max)(60.0f, s.autoBlockTimeMs);
      } else {
        // Fallback Vanilla de una tacada.
        s_packetSwap = false;
        SendRightDown();
        s_isBlocked = true;
        s_blockTimer = now + (int)s.autoBlockTimeMs;
      }
    } else if (s_isBlocked && now >= s_blockTimer && !s_packetSwap) {
      SendRightUp();
      s_isBlocked = false;
      s_blockTimer = now + (int)s.autoBlockReblockDelayMs;
    }
  } else {
    // Perfect Timing: bloquear cuando el swing del rival entra en ventana
    // (progreso 1..3 de 6), aguantar hasta que te alcanza o 95 ms.
    const int swing = JNI::GetTargetSwing(s.autoBlockRange);
    if (!s_isBlocked && swing >= 1 && swing <= 3 && now >= s_blockTimer) {
      SendRightDown();
      s_isBlocked = true;
      s_blockTimer = now + 95;
    } else if (s_isBlocked &&
               (now >= s_blockTimer || JNI::GetHurtTime() > 0)) {
      SendRightUp();
      s_isBlocked = false;
      s_blockTimer = now + 140;
    }
  }
}
} // namespace AutoBlock

// ---------------------------------------------------------------------------
// 8. KeepSprint (Ajusta la desaceleración vanilla de 0.6x post-hit)
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// 9. AntiFireball (spec JAR player.AntiFireball: golpea fireballs entrantes en
// rango+FOV con filtros de vuelo/puenteo, veto de items en mano y swing
// opcionalmente silencioso; sin KillAura a la vez).
// ---------------------------------------------------------------------------
namespace AntiFireball {
static ULONGLONG s_lastSwing = 0;
void Update(const Settings& s) {
  if (!s.antiFireballEnabled || s.menuOpen) return;

  double ex, ey, ez;
  if (!JNI::GetBestProjectile(ex, ey, ez, s.antiFireballRange, s.antiFireballFov)) return;

  // Filtros de estado (el JAR pausa en vuelo / puenteando salvo flag).
  // Sin primitiva de vuelo expuesta, el pause-en-vuelo se aproxima con
  // "en aire y sin suelo cerca": solo se aplica si el flag esta activo.
  if (s.antiFireballDisableScaffold && s.scaffoldEnabled) return;

  // Veto de items en mano: con bloques exige RotateWithBlocks, con
  // proyectiles (arco/caña/bola/huevo) exige RotateWithProjectiles.
  bool weapon = false, tool = false, block = false;
  JNI::GetHeldKind(weapon, tool, block);
  if (block && !s.antiFireballRotateBlocks && MouseInput::RightDown()) return;

  // Giro directo al proyectil (360° = omnidireccional, lo resuelve el bridge).
  double apx, apy, apz;
  float ayaw, apitch;
  if (JNI::GetLocalPlayer(apx, apy, apz, ayaw, apitch)) {
    const double adx = ex - apx, ady = (ey + 0.2) - apy, adz = ez - apz;
    const float adh = (float)sqrt(adx * adx + adz * adz);
    if (adh > 0.05f) {
      float tYaw = (float)(atan2(adz, adx) * 180.0 / 3.14159265 - 90.0);
      float tPitch = (float)(-atan2(ady, adh) * 180.0 / 3.14159265);
      JNI::SnapToGcd(tYaw, tPitch);
      JNI::SetPlayerAngles(tYaw, tPitch);
    }
  }

  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  if (Dist3D(px, py, pz, ex, ey, ez) > 3.6) return;

  ULONGLONG now = GetTickCount64();
  if (now - s_lastSwing < 150) return;
  s_lastSwing = now;
  if (!s.antiFireballSilentSwing) JNI::SwingItem();
  JNI::AttackEntityAt(ex, ey, ez, 1.5f);
  SendMouseDown();
  SendMouseUp();
}
} // namespace AntiFireball

// ---------------------------------------------------------------------------
// 10. BackTrack (apunta a la posicion que el objetivo tenia hace `delay` ms,
// dentro de `backtrackRange`). NOTA HONESTA: el backtrack completo de torneo
// retiene paquetes entrantes (capa de red); desde edicion de campos JNI eso
// no es posible, asi que este modulo implementa la mitad viable del cliente:
// historial de posiciones + punteria a la posicion retenida, que es donde el
// servidor (con su propia latencia) sigue viendo al rival. Con `chance` < 100
// solo entra en algunos intercambios.
// ---------------------------------------------------------------------------
namespace BackTrack {
// --- BackTrack del JAR (reescrito 2026-09-20) -------------------------------
// El JAR acumula la posicion REAL del servidor desde los S14PacketEntity de los
// rivales (`realServerPositions`), retiene el flujo segun el `Ping Window`,
// re-ataca con `Hit assist` (`lastAssistAttack`) y pinta la caja real mas la
// estela de fantasmas. Este puente no expone los S14 (no hay handler por
// paquete), asi que la "posicion real" se muestrea del propio objetivo en el
// momento en que se retiene la red: la ventana de retencion ES el Ping Window
// del JAR. Lo que se conserva tal cual del JAR: sus 6 ajustes, sus defaults y
// rangos, los 4 modos, el limite de 200 ms del hit assist y los dos renders.
struct Sample { double x, y, z; ULONGLONG t; };
static Sample s_hist[96];
static int s_count = 0;
static ULONGLONG s_lastSample = 0;
static ULONGLONG s_sessionStart = 0;  // inicio de la retencion activa
static ULONGLONG s_nextArmAt = 0;     // hueco anti-desync entre retenciones
static bool s_holding = false;
static bool s_prevClick = false;
static ULONGLONG s_lastAssist = 0;
static ULONGLONG s_lastGhost = 0;
static int s_ghostCursor = 0;

void Stop() {
  // Soltar la red retenida (si la retuvimos nosotros; el contador del puente
  // la mantiene si otro modulo tambien retiene).
  if (s_holding) {
    JNI::SetIncomingHeld(false);
    s_holding = false;
  }
  s_sessionStart = 0;
}

// Anillo de historial (~1 s a 10 ms por muestra).
static void PushSample(double x, double y, double z, ULONGLONG now) {
  if (s_count < 96) {
    s_hist[s_count++] = {x, y, z, now};
  } else {
    for (int i = 1; i < 96; ++i) s_hist[i - 1] = s_hist[i];
    s_hist[95] = {x, y, z, now};
  }
}
void Update(const Settings& s) {
  if (!s.backtrackEnabled || s.menuOpen) {
    Stop(); // incondicional: nunca dejar red retenida al salir
    s_count = 0;
    s_nextArmAt = 0;
    s_prevClick = false;
    return;
  }

  // --- Ajustes EXACTOS del JAR (con su clamp de rango) ---
  //   Mode            : 0=Normal 1=Legit 2=Blatant 3=Packet Blink (def Legit)
  //   Hit assist      : re-ataca la caja retenida (Blatant lo fuerza)
  //   Render Real Box : caja en la posicion del servidor
  //   Trail ghosts    : estela de fantasmas
  //   Max range       : 4..16 (def 8)   Ping Window: 50..1000 ms (def 220)
  const int   btMode    = (std::max)(0, (std::min)(3, s.backtrackTargetMode));
  const float btRange   = (std::max)(4.0f, (std::min)(16.0f, s.backtrackRange));
  const float btPingMs  = (std::max)(50.0f, (std::min)(1000.0f, s.backtrackDelay));
  const bool  btAssist  = s.backtrackHitAssist || btMode == 2;
  const bool  btNeedClk = (btMode == 1);   // Legit: solo mientras atacas

  ULONGLONG now = GetTickCount64();
  const bool click = LButtonDown();
  const bool swingEdge = click && !s_prevClick;
  s_prevClick = click;

  // Sin objetivo dentro de Max range no hay nada que retener ni que asistir.
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, btRange, 180.0f)) {
    if (s_sessionStart != 0) Stop();
    return;
  }

  // Muestreo del objetivo cada ~10 ms (anillo de ~1 s de historial).
  if (now - s_lastSample >= 10) {
    s_lastSample = now;
    PushSample(tx, ty, tz, now);
  }

  // --- Retencion: el modo decide cuando se retiene la red ---
  //   Normal       : en rango, sin exigir clic (no ataca solo si Hit assist OFF)
  //   Legit        : solo mientras el usuario ataca (o en el flanco del clic)
  //   Blatant      : como Normal y el Hit assist golpea siempre
  //   Packet Blink : retencion continua (lag puro) mientras haya objetivo
  const bool allowed = btNeedClk ? (click || swingEdge) : true;
  if (s_sessionStart == 0) {
    if (!allowed || now < s_nextArmAt) return;
    s_sessionStart = now;
    // Retencion REAL: congela las posiciones entrantes. El rival se queda donde
    // estaba y los golpes a la posicion retenida registran.
    if (JNI::SetIncomingHeld(true)) s_holding = true;
  }

  // El Ping Window es la vida de la retencion; al agotarse se suelta. Packet
  // Blink vuelve a armarse al instante; el resto espera el hueco anti-desync
  // (el ajuste heredado backtrackCooldownMs, sin UI desde el rewrite).
  if (now - s_sessionStart > (ULONGLONG)btPingMs) {
    Stop();
    s_nextArmAt = now + ((btMode == 3) ? 0ULL
                                       : (ULONGLONG)(std::max)(0.0f, s.backtrackCooldownMs));
    return;
  }

  // Posicion retenida: la mas reciente con al menos el Ping Window de
  // antiguedad; si aun no hay historial suficiente, la ultima conocida.
  const Sample* retained = nullptr;
  for (int i = s_count - 1; i >= 0; --i) {
    if (now - s_hist[i].t >= (ULONGLONG)btPingMs) {
      retained = &s_hist[i];
      break;
    }
  }
  if (!retained && s_count > 0) retained = &s_hist[s_count - 1];
  if (!retained) return;

  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const double dx = retained->x - px, dz = retained->z - pz;
  if (sqrt(dx * dx + dz * dz) > (double)btRange) return;

  // --- Hit assist (JAR: ataca la caja retenida, limitado a 200 ms) ---
  if (btAssist) {
    AimAtPoint(retained->x, retained->y + 1.0, retained->z, 0.7f, true);
    const double ex = retained->x - px, ey = (retained->y + 0.9) - (py + 1.62);
    const double ez = retained->z - pz;
    if (sqrt(ex * ex + ey * ey + ez * ez) <= 4.2 && now - s_lastAssist >= 200) {
      int th = 0;
      if (!JNI::GetTargetHurtTime(4.5f, th) || th <= 0) {
        s_lastAssist = now;
        JNI::SwingItem();
        JNI::AttackEntityAt(retained->x, retained->y + 1.0, retained->z, 1.5f);
      }
    }
  } else if (swingEdge) {
    // Sin Hit assist: al menos encara la caja retenida en el flanco del clic.
    AimAtPoint(retained->x, retained->y + 1.0, retained->z, 0.7f, true);
  }

  // --- Render del JAR: caja real (posicion del servidor) + estela ---
  if (s.backtrackRenderRealBox && s_count > 0) {
    const Sample& newest = s_hist[s_count - 1];
    PushAdvantageBoxStyled(newest.x, newest.y, newest.z, 0.35f, 1.8f, 120, 1, false);
  }
  if (s.backtrackTrail && s_count > 2 && now - s_lastGhost >= 90) {
    s_lastGhost = now;
    // Recorre el historial de viejo a nuevo saltando de 2 en 2: deja 4-5
    // fantasmas vivos a la vez con los 6 slots del anillo.
    if (s_ghostCursor >= s_count) s_ghostCursor = 0;
    const Sample& g = s_hist[s_ghostCursor];
    s_ghostCursor = (s_ghostCursor + 2) % s_count;
    PushAdvantageBoxStyled(g.x, g.y, g.z, 0.35f, 1.8f, 320, 4, false);
  }
}
} // namespace BackTrack

// ---------------------------------------------------------------------------
// 11. HitSelect (motor del Vape 4.21: gg.vape.module.combat.wtap.WTapSprintResetMode
//     + gg.vape.module.combat.HitSelect).
//
// El original NO es "un filtro de clics al azar": tiene DOS valores propios
// (`Preference` y `Chance`) y todo lo demas son gates que saca de su raycast
// extendido, de `RotationUtil` y del `AttackPacketTimingTracker`. Portado tal cual:
//
//  1) `velocityTicks` = 7 en cuanto entra un paquete de velocidad (S12) de TU
//     entidad, y se pone a 0 en cuanto tocas suelo. Sin interceptor, el S12 se
//     detecta por su efecto: el empuje reemplaza el motionX/Z de golpe (mismo
//     detector de 4 ms que usa JumpResetV2).
//  2) `Preference`:
//       KB reduction  -> mientras el contador vive el clic PASA TAL CUAL (el JAR
//                        sale sin cancelar): estas volando por el empuje y ahi no
//                        hay ventana que perder; filtrar solo retrasa el golpe.
//       Critical hits -> subiendo por el empuje (motionY > 0) el clic se CANCELA
//                        (todavia no habria critico) y cayendo en el aire se deja
//                        pasar (golpe en caida = critico). En suelo manda el
//                        filtro de ventana.
//  3) `Chance`: porcentaje de clics en los que el filtro entra en juego.
//  4) Gates del JAR: solo un objetivo vivo bajo el rayo, solo si te MUEVES hacia
//     el (`isMovingTowardTarget`) y solo dentro de la ventana vulnerable.
//
// Ventana vulnerable (equivalente al `AttackPacketTimingTracker` del JAR): en 1.8
// el golpe REGISTRA cuando `hurtResistantTime <= maxHurtResistantTime / 2`, o sea
// `res <= 10` de 20 ticks. El JAR usa `expectedHurtTime` (aprendido) con `+1` de
// margen por el viaje del paquete de ataque: aqui el margen se aplica igual, asi
// que se deja pasar con `res <= 11` y se cancela por encima (golpe en
// invulnerabilidad = CPS tirado y knockback regalado al rival).
//
// El resto de filtros del modulo (No Click While Rising, Wait First Hit, Hit
// Later In Trades, No click bloqueando, Damage/Missed cancel) se mantienen: son
// los que ya existian y siguen siendo combinables con el motor del JAR.
// ---------------------------------------------------------------------------
namespace HitSelect {
static ULONGLONG s_enabledAt = 0;
static bool s_received = false;
static ULONGLONG s_lastHurtRx = 0;
// --- Estado del motor del Vape (WTapSprintResetMode) ---
static int s_velocityTicks = 0;      // ticks que quedan del empuje recibido
static double s_pmx = 0.0, s_pmz = 0.0;
static bool s_haveMotion = false;
static ULONGLONG s_nextSample = 0;
static constexpr ULONGLONG kSampleMs = 4;
// El ruido entre ticks (friccion/gravedad) no llega a 0.05 bloques/tick y un KB
// real mete 0.1-1.5 de golpe: mismo umbral que el detector de JumpResetV2.
static constexpr double kKbDelta = 0.1;
// Ventana vulnerable de 1.8: `EntityLivingBase.attackEntityFrom` descarta el golpe
// mientras `hurtResistantTime > maxHurtResistantTime / 2` (20 / 2 = 10). Se mide
// sobre `res` (hurtResistantTime) y no sobre `hurtTime` para no depender del
// redondeo /2, igual que el Triggerbot de este cliente. El +1 es el margen del
// `AttackPacketTimingTracker` del JAR (ver cabecera).
static constexpr int kResWindow = 10;

// Vape `isMovingTowardTarget`: se compara el SIGNO del vector al rival con el
// signo de tu motion. Sin movimiento hacia el, el JAR no toca el clic (retenerlo
// mientras te alejas es justo lo que se siente como "el HitSelect no me deja
// pelear"). Fail-open si no se puede leer la posicion.
static bool MovingTowardTarget(float range, float fov, double mx, double mz) {
  double tx = 0.0, ty = 0.0, tz = 0.0;
  if (!JNI::GetBestTarget(tx, ty, tz, range, fov)) return true;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return true;
  const double dx = tx - px, dz = tz - pz;
  return (dx < 0.0) == (mx < 0.0) && (dz < 0.0) == (mz < 0.0);
}

void Update(const Settings& s) {
  if (!s.hitSelectEnabled || s.menuOpen) {
    s_enabledAt = 0;
    s_received = false;
    s_lastHurtRx = 0;
    s_velocityTicks = 0;
    s_haveMotion = false;
    return;
  }
  if (s_enabledAt == 0) s_enabledAt = GetTickCount64();
  const ULONGLONG now = GetTickCount64();

  // (0) Empuje recibido (S12 de nuestra entidad) detectado por su EFECTO en el
  //     motion. Alimenta el contador del JAR: `velocityTicks = 7` (configurable).
  //     Esto vive fuera de la tirada de Chance a proposito: el contador lo
  //     arranca el PAQUETE, no el clic.
  if (now >= s_nextSample) {
    s_nextSample = now + kSampleMs;
    double smx = 0.0, smy = 0.0, smz = 0.0;
    if (JNI::GetMotion(smx, smy, smz)) {
      if (s_haveMotion && s.hitSelectVelocityTicks > 0) {
        const double dx = smx - s_pmx, dz = smz - s_pmz;
        if (sqrt(dx * dx + dz * dz) >= kKbDelta) {
          s_velocityTicks = s.hitSelectVelocityTicks;
        }
      }
      s_pmx = smx;
      s_pmz = smz;
      s_haveMotion = true;
    }
  }

  // Sin Java-MouseEvent que cancelar: el filtro suelta el clic fisico (el
  // LeftClicker lo re-presiona en su siguiente ventana, ya filtrada).
  if (!LButtonDown()) {
    s_lastHurtRx = 0;
    return;
  }

  int hurt = 0, res = 0;
  const bool hasTarget = JNI::GetTargetCombat(4.5f, hurt, res);
  const bool aimedEntity = JNI::IsLookingAtEntity();
  bool cancel = false;

  // Chance (Vape `HitSelect.shouldTrigger`): fuera de la tirada el clic no se
  // filtra. El JAR envuelve TODO el motor en esa tirada, asi que los gates de
  // abajo solo corren cuando entra.
  const bool trigger = Random::Float(0.0f, 100.0f) <= s.hitSelectChance;
  double mx = 0.0, my = 0.0, mz = 0.0;
  const bool hasMotion = JNI::GetMotion(mx, my, mz);

  if (trigger) {
    // (1) Preference (motor del JAR).
    if (s_velocityTicks > 0) {
      --s_velocityTicks;
      if (JNI::IsOnGround()) s_velocityTicks = 0;  // el JAR limpia el contador al tocar suelo
      if (s.hitSelectPreference == 0) {
        // KB reduction: el original sale SIN cancelar -> el golpe entra ya.
        // Filtrar en pleno empuje solo retrasa el clic, asi que se deja pasar
        // y el filtro de ventana se reanuda cuando el contador se agota.
        return;
      }
      // Critical hits: subiendo por el empuje no habria critico -> se cancela;
      // cayendo (motionY <= 0) el golpe SI es critico -> se deja pasar.
      if (hasMotion && my > 0.0) {
        cancel = true;
      } else if (!JNI::IsOnGround()) {
        return;
      }
    }

    // (2) Gates del JAR: objetivo vivo bajo el rayo y acercandose a el.
    if (!cancel && hasTarget && aimedEntity) {
      if (s.hitSelectMoveToward && hasMotion &&
          !MovingTowardTarget(4.5f, 180.0f, mx, mz)) {
        return;   // alejandote: el JAR deja el clic intacto
      }
      // (3) Ventana vulnerable: por encima del margen el golpe se pierde en la
      //     invulnerabilidad del rival (`res` = hurtResistantTime).
      if (s.hitSelectSmartWindow && res > kResWindow + 1) cancel = true;
    }
  }

  // No Click While Rising: solo golpes con motionY <= 0 (criticos).
  if (s.hitSelectNoRising) {
    double rmx = 0.0, rmy = 0.0, rmz = 0.0;
    if (JNI::GetMotion(rmx, rmy, rmz) && rmy > 0.0) cancel = true;
  }

  // Esperar primer golpe: nada hasta recibir dano o pasar el retraso.
  if (s.hitSelectWaitFirst && hasTarget && !s_received &&
      now - s_enabledAt < (ULONGLONG)s.hitSelectFirstDelay) {
    cancel = true;
  }
  if (hurt > 0) s_received = true;
  if (JNI::GetHurtTime() > 0) s_lastHurtRx = now;
  // Hit Later In Trades: tras recibir dano se retrasa el contraataque para
  // que el knockback se resetee (misma spec que el AutoClicker del JAR).
  if (s.hitSelectHitLater && s_lastHurtRx != 0 &&
      now - s_lastHurtRx < (ULONGLONG)s.hitSelectHitLaterDelay) {
    cancel = true;
  }
  if (hasTarget && aimedEntity) {
    // Damage Cancel: objetivo en invulnerabilidad profunda.
    if (hurt > 7) {
      const float pct = s.hitSelectMaxPower ? 100.0f : s.hitSelectDamageCancel;
      if (pct > 0.0f && Random::Float(0.0f, 100.0f) < pct) cancel = true;
    }
  } else {
    // Missed Swing Cancel: clics al aire.
    const float pct = s.hitSelectMaxPower ? 100.0f : s.hitSelectMissedCancel;
    if (pct > 0.0f && Random::Float(0.0f, 100.0f) < pct) cancel = true;
  }
  // No click bloqueando: con item en uso (comida/pocion/arco) no golpear.
  if (!cancel && s.hitSelectNoBlocking && JNI::IsUsingItem()) cancel = true;

  if (cancel) {
    SendMouseUp();
    if (s.hitSelectAlwaysSwing) JNI::SwingItemVisual(); // solo visual cliente (sin C0A)
  }
}
} // namespace HitSelect

// ---------------------------------------------------------------------------
// 12. Piercing (golpea a TODOS los objetivos en rango —jugadores y criaturas—
// en vez de solo al mejor: atraviesa la multitud. HurtTime omite objetivos en
// cooldown profundo; Health ataca primero a los de menos vida. El bonus
// ThroughBlocks extiende el rango efectivo tras muros).
// ---------------------------------------------------------------------------
namespace Piercing {
static ULONGLONG s_lastSweep = 0;
void Update(const Settings& s) {
  if (!s.piercingEnabled || s.menuOpen) return;
  if (s.piercingWeaponsOnly && !JNI::IsHoldingWeapon()) return;

  const float range = 3.2f + (std::max)(0.0f, s.piercingThroughBlocks);
  // Apunta al mejor para legitimar la rafaga.
  double tx, ty, tz;
  if (ChestTarget(range + 1.0f, 180.0f, tx, ty, tz)) {
    AimAtPoint(tx, ty, tz, 0.4f, false);
  }

  ULONGLONG now = GetTickCount64();
  if (now - s_lastSweep < 100) return;
  s_lastSweep = now;
  const int n = JNI::AttackNearby(range, s.piercingMode, s.piercingIgnoreBots,
                                  s.piercingIgnoreFriends);
  if (n > 0) JNI::SwingItem();
}
} // namespace Piercing

// ---------------------------------------------------------------------------
// 13. GhostHand (pica/coloca el bloque que hay DETRAS de una entidad sin
// golpearla: mientras se mina con la herramienta en mano y la mira da a una
// entidad, se anula el entityHit del mouseOver del tick para que el juego
// siga danando el bloque en vez de empezar a golpear al enemigo).
// ---------------------------------------------------------------------------
namespace GhostHand {
static bool s_prevR = false;
void Update(const Settings& s) {
  if (!s.ghostHandEnabled || s.menuOpen) {
    s_prevR = false;
    return;
  }

  // Cofres tras entidades: clic derecho con entidad delante abre el cofre de
  // detras (raycast manual + interact, estilo JAR).
  const bool r = RButtonDown();
  const bool rEdge = r && !s_prevR;
  s_prevR = r;
  if (rEdge && JNI::IsLookingAtEntity()) {
    JNI::SuppressEntityHit();
    JNI::InteractChest();
  }

  if (!LButtonDown()) return;

  bool weapon = false, tool = false, block = false;
  JNI::GetHeldKind(weapon, tool, block);
  const bool okRequire = (s.ghostHandRequire == 0) ||
                         (s.ghostHandRequire == 1 && tool) ||
                         (s.ghostHandRequire == 2 && block);
  if (!okRequire) return;
  if (!JNI::IsLookingAtEntity()) return;
  // Solo suprimir cuando de verdad se esta minando (o siempre, si se pidio).
  if (!s.ghostHandAlwaysSkip && !JNI::IsHittingBlock()) return;

  JNI::SuppressEntityHit();
}
} // namespace GhostHand

// ---------------------------------------------------------------------------
// 14. Displace (secuencia por pipeline: al presionar se CANCELA el clic,
// gira el yaw +-angulo, al tick siguiente ataca con el golpe ya desviado y
// restaura la mira. El servidor resuelve el hit con la rotacion del tick
// anterior, asi el rival vuela en diagonal. Sin la cancelacion el ataque
// saldria con la rotacion previa y el giro no serviria de nada).
// ---------------------------------------------------------------------------
namespace Displace {
enum Phase { IDLE, TURNED };
static Phase s_phase = IDLE;
static float s_originalYaw = 0.0f;
static float s_originalPitch = 0.0f;
static ULONGLONG s_attackAt = 0;
static ULONGLONG s_restoreAt = 0;
static bool s_fired = false;
static double s_tx = 0.0, s_ty = 0.0, s_tz = 0.0;
static bool s_prevClick = false;
static int s_side = 1;
static void Restore() {
  if (s_phase == TURNED) {
    JNI::SetPlayerAngles(s_originalYaw, s_originalPitch);
    s_phase = IDLE;
  }
}
void Update(const Settings& s) {
  if (!s.displaceEnabled || s.menuOpen) {
    Restore();
    s_prevClick = false;
    return;
  }
  if (s.displaceWeaponsOnly && !JNI::IsHoldingWeapon()) {
    Restore();
    s_prevClick = LButtonDown();
    return;
  }

  ULONGLONG now = GetTickCount64();
  const bool click = LButtonDown();
  const bool edge = click && !s_prevClick;
  s_prevClick = click;

  if (s_phase == TURNED) {
    if (!s_fired && now >= s_attackAt) {
      // Tick del ataque: golpear ya girado y soltar el clic original.
      s_fired = true;
      JNI::SwingItem();
      JNI::AttackEntityAt(s_tx, s_ty + 1.0, s_tz, 1.5f);
      SendMouseDown();
      SendMouseUp();
      s_restoreAt = now + ((s.displaceMode == 1) ? 60 : 120);
    }
    if (now >= s_restoreAt && s_restoreAt != 0) {
      Restore();
      s_restoreAt = 0;
    }
    // El clic fisico del usuario queda suprimido mientras dura el pipeline:
    // si sigue abajo al restaurar, el proximo edge arranca otro ciclo.
    if (click) SendMouseUp();
    return;
  }

  if (!edge) return;
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, 4.2f, 180.0f)) return;
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  if (s.displaceDirection == 2) s_side = -s_side; // dinamico: alterna
  const int dir = (s.displaceDirection == 1) ? 1 : (s.displaceDirection == 0 ? -1 : s_side);
  const float off = Random::Float(s.displaceAngle * 0.85f, s.displaceAngle * 1.15f) * (float)dir;
  s_originalYaw = yaw;
  s_originalPitch = pitch;
  s_tx = tx;
  s_ty = ty;
  s_tz = tz;
  SendMouseUp(); // cancela el ataque con la rotacion vieja
  JNI::SetPlayerAngles(yaw + off, pitch);
  s_phase = TURNED;
  s_attackAt = now + 50; // un tick de juego despues
  s_restoreAt = 0;
  s_fired = false;
}
} // namespace Displace

// ---------------------------------------------------------------------------
// 15. AttributeSwap (al conectar un golpe cambia al arma del hotbar con mejor
// knockback —primera espada/hacha distinta a la actual—, la mantiene
// `resetTicks` ticks de juego (~50 ms cada uno) y vuelve al slot original.
// Con cooldown entre swaps para no spamear paquetes de cambio).
// ---------------------------------------------------------------------------
namespace AttributeSwap {
static int s_prevHurt = 0;
static int s_origSlot = -1;
static ULONGLONG s_restoreAt = 0;
static ULONGLONG s_nextAllowed = 0;
static bool s_swapped = false;
void Update(const Settings& s) {
  if (!s.attributeSwapEnabled || s.menuOpen) {
    if (s_swapped && s_origSlot >= 0) {
      JNI::SetCurrentItemIndex(s_origSlot);
      s_swapped = false;
    }
    s_prevHurt = 0;
    s_origSlot = -1;
    return;
  }
  if (s.attributeSwapWeaponsOnly && !JNI::IsHoldingWeapon()) return;

  ULONGLONG now = GetTickCount64();
  if (s_swapped && now >= s_restoreAt) {
    JNI::SetCurrentItemIndex(s_origSlot);
    s_swapped = false;
    s_origSlot = -1;
  }

  int hurt = 0;
  const bool hasTarget = JNI::GetTargetHurtTime(4.5f, hurt);
  const bool landed = hasTarget && (hurt > 0 && s_prevHurt == 0);
  s_prevHurt = hasTarget ? hurt : 0;
  if (!landed || s_swapped || now < s_nextAllowed) return;

  const int cur = JNI::GetCurrentItemIndex();
  // Mejor encantamiento primero (Knockback > Fire > Sharpness); si no hay
  // encantadas, cualquier otra arma del hotbar.
  int weapon = JNI::FindHotbarEnchanted();
  if (weapon < 0) weapon = JNI::FindHotbarWeapon();
  if (weapon < 0 || weapon == cur) return;
  s_origSlot = cur;
  JNI::SetCurrentItemIndex(weapon);
  s_swapped = true;
  const int ticks = (std::max)(1, s.attributeSwapResetTicks);
  s_restoreAt = now + (ULONGLONG)(ticks * 50);
  s_nextAllowed = now + (ULONGLONG)(std::max)(50.0f, s.attributeSwapCooldown);
}
} // namespace AttributeSwap

// ---------------------------------------------------------------------------
// 16. SprintReset (al conectar un golpe, reinicia el sprint tras `delay` ms:
// WTap = soltar y retomar (mas KB), NoStop = forzar sprint siempre, Sneak =
// pulso de agachado). Con probabilidad por intercambio.
// ---------------------------------------------------------------------------
namespace SprintReset {
static int s_prevHurt = 0;
static ULONGLONG s_fireAt = 0;
static bool s_pending = false;
static ULONGLONG s_endAt = 0;
static bool s_active = false;
static bool s_sneakPulse = false;
static ULONGLONG s_lastReset = 0;
static int s_coolTicks = 0;
static void RestoreAll() {
  JNI::SetForwardKey((GetAsyncKeyState('W') & 0x8000) != 0);
  JNI::SetBackKey((GetAsyncKeyState('S') & 0x8000) != 0);
  RestoreSprintSafe();   // no forzar el sprint si el jugador no puede (agua/item)
}
void Update(const Settings& s) {
  if (!s.sprintResetEnabled || s.menuOpen) {
    if (s_active) {
      RestoreAll();
      if (s_sneakPulse) JNI::SetSneaking(false);
      s_active = false;
      s_sneakPulse = false;
    }
    s_pending = false;
    s_prevHurt = 0;
    s_coolTicks = 0;
    return;
  }
  if (s_coolTicks > 0) s_coolTicks--;

  ULONGLONG now = GetTickCount64();
  int hurt = 0, res = 0;
  // Players Only inherente: el puente solo escanea jugadores.
  const bool hasTarget = JNI::GetTargetCombat(4.5f, hurt, res);
  bool landed = hasTarget && (hurt > 0 && s_prevHurt == 0);
  s_prevHurt = hasTarget ? hurt : 0;
  // Require Hit: exige swing que conectaria (objetivo en rango ya valida).
  if (landed && s.sprintResetRequireHit && !LButtonDown()) landed = false;

  // Intervalo minimo + cooldown por ticks entre resets.
  if (landed && !s_pending && !s_active && s_coolTicks <= 0 &&
      now - s_lastReset >= (ULONGLONG)(std::max)(0.0f, s.sprintResetMinDelay) &&
      Random::Float(0.0f, 100.0f) <= s.sprintResetChance) {
    s_pending = true;
    s_fireAt = now + (ULONGLONG)(std::max)(0.0f, s.sprintResetDelay);
  }
  if (s_pending && now >= s_fireAt) {
    s_pending = false;
    s_active = true;
    s_lastReset = now;
    s_coolTicks = (std::max)(1, s.sprintResetCooldown);
    s_endAt = now + (ULONGLONG)Random::Float(35.0f, 65.0f);
    const int mode = s.sprintResetMode;
    if (mode == 0) {
      JNI::SetForwardKey(false); // Legit: soltar W de verdad
    } else if (mode == 1) {
      JNI::SetSprinting(false); // Blatant: solo flag, el juego lo retoma
    } else if (mode == 2) {
      // Packet: C0B STOP (+START al restaurar). Sin tocar teclas.
      // La bandera del CLIENTE se mueve con el paquete (SilentSprintAction): antes
      // solo se mandaba el C0B STOP y el cliente seguia esprintando al 130 %
      // mientras el servidor predecia velocidad de caminar, el mismo
      // desincronizado que se corrigio en el modo Silent de WTap (docs §7.4).
      SilentSprintAction(false);
    } else if (mode == 3) {
      JNI::SetBackKey(true); // STap
    } else {
      JNI::SetSneaking(true); // Sneak
      s_sneakPulse = true;
    }
  }
  if (s_active && now >= s_endAt) {
    const int mode = s.sprintResetMode;
    if (mode == 0) {
      JNI::SetForwardKey((GetAsyncKeyState('W') & 0x8000) != 0);
      RestoreSprintSafe();
    } else if (mode == 2) {
      // Restaurar: C0B START + bandera del cliente (con la puerta de "puede
      // esprintar": ni el cliente ni el servidor deben creerlo en agua / con item
      // en uso). Ver SilentSprintAction.
      SilentSprintAction(true);
    } else if (mode == 3) {
      JNI::SetBackKey((GetAsyncKeyState('S') & 0x8000) != 0);
      RestoreSprintSafe();
    } else {
      RestoreSprintSafe();
    }
    if (s_sneakPulse) {
      JNI::SetSneaking(false);
      s_sneakPulse = false;
    }
    s_active = false;
  }
}
} // namespace SprintReset

// ---------------------------------------------------------------------------
// 17. AutoBurn (coloca lava / prende fuego a los pies del rival: apunta al
// bloque bajo sus pies, cambia al material (lava primero, luego fuego segun
// el metodo), clic derecho de ~150 ms y vuelve al slot original. Sin material
// en el hotbar no hace nada).
// ---------------------------------------------------------------------------
namespace AutoBurn {
static ULONGLONG s_nextTry = 0;
static ULONGLONG s_releaseAt = 0;
static bool s_holding = false;
static int s_origSlot = -1;
static ULONGLONG s_slotSince = 0; // cuando entro el item a la mano
static double s_lastBurnX = 0.0, s_lastBurnZ = 0.0;
static ULONGLONG s_lastBurnAt = 0;
void Update(const Settings& s) {
  if (!s.autoBurnEnabled || s.menuOpen) {
    if (s_holding) {
      SendRightUp();
      s_holding = false;
    }
    if (s_origSlot >= 0) {
      JNI::SetCurrentItemIndex(s_origSlot);
      s_origSlot = -1;
    }
    s_slotSince = 0;
    return;
  }

  ULONGLONG now = GetTickCount64();
  if (s_holding) {
    if (now >= s_releaseAt) {
      SendRightUp();
      s_holding = false;
      // Recoger / volver al arma tras el pickup delay configurado.
      s_nextTry = now + (ULONGLONG)(std::max)(100.0f, s.autoBurnPickupDelay);
      if (s_origSlot >= 0) {
        JNI::SetCurrentItemIndex(s_origSlot);
        s_origSlot = -1;
      }
    }
    return;
  }
  if (now < s_nextTry) return;

  // No gastar un segundo item en quien ya esta ardiendo.
  bool burning = false;
  if (JNI::GetTargetBurning(s.autoBurnRange, burning) && burning) return;

  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, s.autoBurnRange, 180.0f)) return;

  // FOV de actuacion: cono permitido respecto a tu mira REAL. Sin auto-aim
  // solo actua si ya miras al bloque (nada de snaps que canta en Grim).
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const float wantYaw =
      (float)(atan2(tz - pz, tx - px) * 180.0 / 3.14159265 - 90.0);
  const float offYaw = fabsf(AngleDelta(yaw, wantYaw));
  if (offYaw > s.autoBurnFov) return;

  // Gracia: no repetir sobre el mismo quemado en la ventana.
  if (s.autoBurnGraceMs > 0.0f && now - s_lastBurnAt < (ULONGLONG)s.autoBurnGraceMs) {
    const double gdx = tx - s_lastBurnX, gdz = tz - s_lastBurnZ;
    if (sqrt(gdx * gdx + gdz * gdz) < 1.5) return;
  }

  int slot = JNI::GetCurrentItemIndex();
  if (s.autoBurnAutoSwitch) {
    const int burn = JNI::FindBurnSlot(s.autoBurnMethod);
    if (burn < 0) return; // sin lava/mechero a mano
    if (burn != slot) {
      s_origSlot = slot;
      JNI::SetCurrentItemIndex(burn);
      s_slotSince = now;
    }
  }
  // Start Delay: el item debe llevar N ticks en mano antes del clic.
  if (s_slotSince != 0 && now - s_slotSince < (ULONGLONG)(s.autoBurnStartDelay * 50.0f)) {
    return;
  }

  // Apuntar al bloque bajo los pies (un poco por debajo para dar al suelo).
  if (s.autoBurnAutoAim) {
    if (!AimAtPoint(tx, ty - 1.2, tz, 0.6f, true)) return;
  } else if (offYaw > 12.0f) {
    return; // sin auto-aim: exige mirar ya al sitio
  }
  SendRightDown();
  s_holding = true;
  s_releaseAt = now + 150;
  s_slotSince = 0;
  s_lastBurnX = tx;
  s_lastBurnZ = tz;
  s_lastBurnAt = now;
}
} // namespace AutoBurn

// ---------------------------------------------------------------------------
// 18. AimBot (arco/proyectiles: apunta con solucion balistica + prediccion por
// ping. Activation: 0=Toggle (modulo), 1=Hold (solo con clic derecho
// mantenido = arco tensado), 2=Always. El ping configurado anticipa al
// objetivo segun su velocidad estimada).
// ---------------------------------------------------------------------------
namespace AimBot {
static ULONGLONG s_drawStartTime = 0;
static double s_lastTx = 0.0, s_lastTy = 0.0, s_lastTz = 0.0;
static ULONGLONG s_lastSeen = 0;
static bool s_hasLast = false;
static bool s_drawing = false;

static int s_parkSlot = -1; // slot aparcado para cancelar sin disparar
static void ReleaseDraw() {
  if (s_drawing) {
    // Aparcar en otro slot cancela el tensado SIN soltar una flecha a media
    // carga (soltar el boton dispararia). Solo si hay a donde aparcar.
    if (s_parkSlot < 0) {
      const int cur = JNI::GetCurrentItemIndex();
      s_parkSlot = (cur == 0) ? 1 : 0;
    }
    JNI::SetCurrentItemIndex(s_parkSlot);
    SendRightUp();
    s_drawing = false;
    s_parkSlot = -1;
  }
  s_drawStartTime = 0;
  s_hasLast = false;
}

void Update(const Settings& s) {
  if (!s.aimBotEnabled || s.menuOpen) {
    ReleaseDraw();
    return;
  }
  // Hold: solo asistir con el arco en la mano (clic derecho tensando).
  if (s.aimBotMode == 1 && !RButtonDown()) {
    ReleaseDraw();
    return;
  }

  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, s.aimBotRange, s.aimBotFov)) {
    ReleaseDraw();
    return;
  }
  ty += 1.2; // pecho

  ULONGLONG now = GetTickCount64();
  // Prediccion por ping: velocidad estimada del objetivo * ping configurado.
  if (s_hasLast && s.aimBotPing > 0.0f && now > s_lastSeen) {
    const double dt = (double)(now - s_lastSeen) / 1000.0;
    if (dt > 0.005 && dt < 1.0) {
      const double lead = (double)s.aimBotPing / 1000.0;
      tx += (tx - s_lastTx) / dt * lead;
      ty += (ty - s_lastTy) / dt * lead;
      tz += (tz - s_lastTz) / dt * lead;
    }
  }
  s_lastTx = tx;
  s_lastTy = ty;
  s_lastTz = tz;
  s_lastSeen = now;
  s_hasLast = true;

  double px, py, pz;
  float curYaw, curPitch;
  if (!JNI::GetLocalPlayer(px, py, pz, curYaw, curPitch)) return;

  double dx = tx - px, dy = ty - py, dz = tz - pz;
  float distH = (float)sqrt(dx * dx + dz * dz);
  float targetYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);

  // Solver balistico con simulacion (estilo Grave): carga->velocidad,
  // prueba pitch de -8 a -77 en pasos de 3 con 70 ticks de vuelo
  // (drag 0.99, gravedad 0.05) y se queda con el menor fallo 3D.
  float pitch = curPitch;
  {
    // Carga real del arco (ticks tensando / 20); sin lectura, plena potencia.
    float charge = 1.0f;
    int bc = 0;
    if (JNI::GetBowCharge(bc) && bc > 0) {
      charge = (std::min)(1.0f, (float)bc / 20.0f);
    }
    const float vel = charge * 3.0f;
    if (vel > 0.5f && distH > 0.5f) {
      const float flight = distH / vel;
      const double predX = tx; // (el lead por ping ya se aplico arriba)
      const double predY = ty;
      const double predZ = tz;
      float bestMiss = 1e9f;
      for (float p = -8.0f; p >= -77.0f; p -= 3.0f) {
        const float pr = p * 3.14159265f / 180.0f;
        const float yr = targetYaw * 3.14159265f / 180.0f;
        double mx = -sin(yr) * cos(pr) * vel;
        double my = -sin(pr) * vel;
        double mz = cos(yr) * cos(pr) * vel;
        double sx = px, sy = py + 1.6, sz = pz;
        for (int t = 0; t < 70; ++t) {
          mx *= 0.99;
          mz *= 0.99;
          my = my * 0.99 - 0.05;
          sx += mx;
          sy += my;
          sz += mz;
          if (sy <= 0.0) break;
        }
        const double ex = sx - predX, ey = sy - predY, ez = sz - predZ;
        const float miss = (float)sqrt(ex * ex + ey * ey + ez * ez);
        if (miss < bestMiss) {
          bestMiss = miss;
          pitch = p;
        }
      }
    }
  }

  // Tiers estilo JAR: Normal 1.5°/tick, Legit 3°/tick, Blatant 8°/tick
  // (45° con Max Power). FOV efectivo por tier si el configurado es amplio.
  const int tier = s.aimBotTier;
  float maxStep = 3.0f;
  if (tier == 0) maxStep = 1.5f;
  else if (tier == 2) maxStep = 8.0f;
  if (s.aimBotMaxPower) maxStep = 45.0f;
  float tierFov = s.aimBotFov;
  if (tier == 0) tierFov = (std::min)(tierFov, 30.0f);
  else if (tier == 1) tierFov = (std::min)(tierFov, 60.0f);
  else tierFov = (std::min)(tierFov, 360.0f);
  const float dYaw = AngleDelta(curYaw, targetYaw);
  if (fabsf(dYaw) > tierFov) return; // fuera del cono del tier
  const float stepYaw = (std::max)(-maxStep, (std::min)(maxStep, dYaw));
  const float dPitch = pitch - curPitch;
  const float stepPitch = (std::max)(-maxStep, (std::min)(maxStep, dPitch));
  float nYaw = curYaw + stepYaw;
  float nPitch = curPitch + stepPitch;
  JNI::SnapToGcd(nYaw, nPitch);
  JNI::SetPlayerAngles(nYaw, nPitch);

  if (s.aimBotAutoShoot) {
    if (s_drawStartTime == 0) {
      // Con arco en otra ranura, cambiar a el antes de tensar.
      const int bow = JNI::FindHotbarBow();
      if (bow >= 0 && bow != JNI::GetCurrentItemIndex()) {
        JNI::SetCurrentItemIndex(bow); // el propio puente envia el C09
        return; // tensar a partir del proximo tick, ya con el arco en mano
      }
      s_drawStartTime = now;
      SendRightDown();
      s_drawing = true;
    } else {
      // Soltar a carga minima real (18 ticks) via stopUsingItem: disparo a
      // plena potencia sin el click fisico. Fallback 850 ms por tiempo.
      int charge = -1;
      JNI::GetBowCharge(charge);
      if ((charge >= 18 && JNI::StopUsingItem()) || now - s_drawStartTime >= 850) {
        SendRightUp();
        s_drawing = false;
        s_drawStartTime = 0;
      }
    }
  } else if (RButtonDown() && s_drawStartTime == 0) {
    // Release manual: arco tensado por ti; anotar cuando empezo para soltar
    // justo al estar apuntado (ver abajo).
    s_drawStartTime = now;
  }

  // Auto Release del tensado manual: si llevas >850 ms tensando y la mira ya
  // esta a <3° del angulo resuelto, soltar = flecha a plena carga al objetivo.
  if (!s.aimBotAutoShoot && RButtonDown() && s_drawStartTime != 0 &&
      now - s_drawStartTime >= 850) {
    if (fabsf(dYaw) < 3.0f && fabsf(pitch - curPitch) < 3.0f) {
      SendRightUp();
      s_drawStartTime = 0;
    }
  }
}
} // namespace AimBot

// ---------------------------------------------------------------------------
// Driver de taps compartido (WTap/STap/ShiftTap/MoreKB): ventana POST/PRE por
// flanco de hurtResistantTime, 1-de-N, chance, post-delay y ventana de accion.
// Devuelve true durante la ventana de accion.
// ---------------------------------------------------------------------------
struct TapState {
  int onceCount = 0;
  int onceTarget = 1;
  ULONGLONG postUntil = 0;
  ULONGLONG actionUntil = 0;
  bool inPost = false;
  bool inAction = false;
  int prevRes = 0;
};
static bool TapWindow(TapState& st, int hurt, int resistant, int mode /*0=PRE,1=POST*/,
                      float chancePct, int onceMin, int onceMax,
                      float postMin, float postMax, float actMin, float actMax,
                      ULONGLONG now) {
  const bool flank = (mode == 1) ? (st.prevRes == 0 && resistant > 0)
                                 : (st.prevRes > 0 && resistant == 0);
  st.prevRes = resistant;
  (void)hurt;
  if (flank) {
    if (++st.onceCount >= st.onceTarget) {
      st.onceCount = 0;
      st.onceTarget = Random::Int((std::max)(1, onceMin), (std::max)(onceMin, onceMax));
      if (!st.inPost && !st.inAction &&
          Random::Float(0.0f, 100.0f) <= chancePct) {
        st.inPost = true;
        st.postUntil = now + (ULONGLONG)Random::Float(postMin, postMax);
      }
    }
  }
  if (st.inPost && now >= st.postUntil) {
    st.inPost = false;
    st.inAction = true;
    st.actionUntil = now + (ULONGLONG)Random::Float(actMin, actMax);
  }
  if (st.inAction && now >= st.actionUntil) st.inAction = false;
  return st.inAction;
}

// ---------------------------------------------------------------------------
// MODULOS NUEVOS (roster JAR)
// ---------------------------------------------------------------------------

// AntiBots: elimina client-side (setDead) jugadores fuera de tab o invisibles.
namespace AntiBots {
static ULONGLONG s_last = 0;
void Update(const Settings& s) {
  if (!s.antiBotsEnabled || s.menuOpen) return;
  ULONGLONG now = GetTickCount64();
  if (now - s_last < 250) return; // cada 5 ticks como el original
  s_last = now;
  JNI::RemoveBots(s.antiBotsRange);
}
} // namespace AntiBots

// NoHitDelay: leftClickCounter a cero salvo minando.
namespace NoHitDelay {
void Update(const Settings& s) {
  if (!s.noHitDelayEnabled || s.menuOpen) return;
  if (s.noHitDelayDontMine && JNI::IsHittingBlock()) return;
  JNI::ClearClickDelay();
}
} // namespace NoHitDelay

// DelayRemover (MouseDelayFix de Vape 4.21): elimina el retraso artificial
// de leftClickCounter de la 1.8.9 y restaura el hit registration de 1.7.
namespace DelayRemover {
void Update(const Settings& s) {
  if (!s.delayRemoverEnabled || s.menuOpen) return;
  if (JNI::IsHittingBlock()) return; // Respetar picado de bloques
  if (s.delayRemoverHitDelay) {
    if (s.delayRemoverSmart) {
      int hurt = 0, res = 0;
      // Inteligente: solo si el golpe haria dano (fuera de invulnerabilidad).
      if (JNI::GetTargetCombat(4.5f, hurt, res) && res > 0) return;
    }
    JNI::ClearClickDelay();
  }
  if (s.delayRemoverBreakDelay && !JNI::IsLookingAtEntity()) {
    JNI::ClearBlockDelay();
  }
  if (s.delayRemoverSwingAnim) JNI::ClearSwing();
}
} // namespace DelayRemover

// Regen: rafaga de C03 con vida baja y comida alta.
namespace Regen {
void Update(const Settings& s) {
  if (!s.regenEnabled || s.menuOpen) return;
  if (s.regenOnlyGrounded && !JNI::IsOnGround()) return;
  float hp = 20.0f, maxHp = 20.0f;
  if (!JNI::GetLocalHealth(hp, maxHp) || hp > s.regenHealthBelow) return;
  JNI::BurstC03((int)s.regenPackets);
}
} // namespace Regen

// FastBow: suelta el arco al llegar a la carga minima apuntando a entidad.
namespace FastBow {
void Update(const Settings& s) {
  if (!s.fastBowEnabled || s.menuOpen) return;
  if (s.fastBowOnlyKillAura && !KillAura::IsActive()) return;
  int charge = -1;
  if (!JNI::GetBowCharge(charge) || charge < (int)s.fastBowMinCharge) return;
  if (s.fastBowOnlyAiming && !JNI::IsLookingAtEntity()) return;
  JNI::StopUsingItem();
}
} // namespace FastBow

// Hitflick: flick visual de yaw al clicar, restaura al frame siguiente.
namespace Hitflick {
static int s_hits = 0;
static bool s_flicking = false;
static float s_origYaw = 0.0f;
static bool s_prevClick = false;
void Update(const Settings& s) {
  if (!s.hitflickEnabled || s.menuOpen) {
    s_prevClick = false;
    return;
  }
  const bool click = LButtonDown();
  const bool edge = click && !s_prevClick;
  s_prevClick = click;
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  if (s_flicking) {
    // Restaurar al frame siguiente (tick de 500 Hz ~= frame a efectos).
    JNI::SetPlayerAngles(s_origYaw, pitch);
    s_flicking = false;
    return;
  }
  if (!edge || !JNI::IsLookingAtEntity()) return;
  if (++s_hits < s.hitflickOnceEvery) return;
  s_hits = 0;
  int dir = s.hitflickDirection;
  if (dir == 3) dir = Random::Int(0, 2);
  float target = yaw;
  if (dir == 0) target = yaw - s.hitflickAngle;
  else if (dir == 1) target = yaw + s.hitflickAngle;
  else target = yaw + 180.0f;
  s_origYaw = yaw;
  JNI::SetPlayerAngles(target, pitch);
  s_flicking = true;
}
} // namespace Hitflick

// ClickAssist: clics extra al flanco de pulsacion (simula debounce).
namespace ClickAssist {
static bool s_prevL = false, s_prevR = false;
static int s_left = 0, s_right = 0;
static ULONGLONG s_nextL = 0, s_nextR = 0;
void Update(const Settings& s) {
  if (!s.clickAssistEnabled || s.menuOpen) {
    s_prevL = s_prevR = false;
    s_left = s_right = 0;
    return;
  }
  if (JNI::IsInGui()) {
    s_prevL = s_prevR = false;
    return;
  }
  ULONGLONG now = GetTickCount64();
  const bool l = LButtonDown(), r = RButtonDown();
  if (l && !s_prevL) {
    bool w = true;
    if (w) {
      bool weapon = false, tool = false, block = false;
      JNI::GetHeldKind(weapon, tool, block);
      (void)tool;
      (void)block;
      // Weapon Only implicito: solo con clic izquierdo valido.
      if (weapon && Random::Float(0.0f, 100.0f) <= s.clickAssistChance) {
        s_left = s.clickAssistExtra;
        s_nextL = now + (ULONGLONG)s.clickAssistDelay + Random::Int(0, 10);
      }
    }
  }
  if (r && !s_prevR) {
    // Blocks Only: solo con bloque en mano (estilo JAR).
    bool weapon = false, tool = false, block = false;
    JNI::GetHeldKind(weapon, tool, block);
    if (block && Random::Float(0.0f, 100.0f) <= s.clickAssistChance) {
      s_right = s.clickAssistExtra;
      s_nextR = now + (ULONGLONG)s.clickAssistDelay + Random::Int(0, 10);
    }
  }
  s_prevL = l;
  s_prevR = r;
  if (s_left > 0 && now >= s_nextL) {
    s_left--;
    s_nextL = now + (ULONGLONG)s.clickAssistDelay + Random::Int(0, 10);
    SendMouseDown();
    SendMouseUp();
  }
  if (s_right > 0 && now >= s_nextR) {
    s_right--;
    s_nextR = now + (ULONGLONG)s.clickAssistDelay + Random::Int(0, 10);
    SendRightDown();
    SendRightUp();
  }
}
} // namespace ClickAssist

// ComboMode: suelta W al atacar (cooldown entre taps).
namespace ComboMode {
static ULONGLONG s_lastTap = 0;
static ULONGLONG s_releaseUntil = 0;
static bool s_prevClick = false;
void Update(const Settings& s) {
  if (!s.comboModeEnabled || s.menuOpen) {
    s_prevClick = false;
    return;
  }
  ULONGLONG now = GetTickCount64();
  if (now < s_releaseUntil) return; // W ya suelta
  if (s_releaseUntil != 0) {
    // Restaurar al estado fisico.
    JNI::SetForwardKey((GetAsyncKeyState('W') & 0x8000) != 0);
    s_releaseUntil = 0;
  }
  const bool click = LButtonDown();
  const bool edge = click && !s_prevClick;
  s_prevClick = click;
  if (!edge) return;
  if (s.comboModeOnlySword) {
    bool weapon = false, tool = false, block = false;
    JNI::GetHeldKind(weapon, tool, block);
    if (!weapon) return;
  }
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, 4.5f, 180.0f)) return;
  if (now - s_lastTap < (ULONGLONG)s.comboModeCooldownMs) return;
  s_lastTap = now;
  JNI::SetForwardKey(false);
  s_releaseUntil = now + (ULONGLONG)s.comboModeTapMs;
}
} // namespace ComboMode

// ComboStrafe: dirige tu motion hacia el golpeado al conectar swing.
namespace ComboStrafe {
static bool s_prevSwing = false;
void Update(const Settings& s) {
  if (!s.comboStrafeEnabled || s.menuOpen) {
    s_prevSwing = false;
    return;
  }
  const bool swing = LButtonDown();
  const bool edge = swing && !s_prevSwing;
  s_prevSwing = swing;
  if (!edge) return;
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, 6.0f, 180.0f)) return;
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const double dx = tx - px, dz = tz - pz;
  const double dist = sqrt(dx * dx + dz * dz);
  if (dist < 0.4 || dist > 16.0) return;
  double mx, my, mz;
  if (!JNI::GetMotion(mx, my, mz)) return;
  float speed = (float)sqrt(mx * mx + mz * mz);
  if (speed < 0.3f) speed = 0.3f;
  const float nx = (float)(dx / dist), nz = (float)(dz / dist);
  float authority = 0.3f;
  if (s.comboStrafeMode == 0) authority = 0.55f;
  else if (s.comboStrafeMode == 2) authority = 0.8f;
  if (s.comboStrafeMaxPower) authority = 1.0f;
  if (authority > 0.8f) authority = 0.8f;
  JNI::SetMotion(mx * (1.0 - authority) + nx * speed * authority, my,
                 mz * (1.0 - authority) + nz * speed * authority);
}
} // namespace ComboStrafe

// Criticals: criticos por paquetes, mini-hop, salto u offset.
namespace Criticals {
static ULONGLONG s_lastCrit = 0;
static bool s_prevClick = false;
void Update(const Settings& s) {
  if (!s.criticalsModEnabled || s.menuOpen) {
    s_prevClick = false;
    return;
  }
  if (s.criticalsModOnlyGrounded && !JNI::IsOnGround()) {
    s_prevClick = LButtonDown();
    return;
  }
  // Only In Combat: sin objetivo vivo cerca no se fuerza el critico.
  if (s.criticalsModOnlyCombat) {
    double ctx, cty, ctz;
    if (!JNI::GetBestTarget(ctx, cty, ctz, 4.5f, 180.0f)) {
      s_prevClick = LButtonDown();
      return;
    }
  }
  const bool click = LButtonDown();
  const bool edge = click && !s_prevClick;
  s_prevClick = click;
  if (!edge) return;
  ULONGLONG now = GetTickCount64();
  if (now - s_lastCrit < (ULONGLONG)(s.criticalsModDelay * 50)) return;
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, 4.5f, 180.0f)) return;
  if (Random::Float(0.0f, 100.0f) > s.criticalsModChance) return;
  bool done = false;
  if (s.criticalsModMode == 0) {
    done = JNI::SendCritPackets(); // C04 +0.0625, silencioso
  } else if (s.criticalsModMode == 1) {
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz)) { // Vulcan Min-Hop
      JNI::SetMotion(mx, 0.0625, mz);
      done = true;
    }
  } else if (s.criticalsModMode == 2) {
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz)) {
      JNI::SetMotion(mx, 0.42, mz);
      done = true;
    }
  } else if (s.criticalsModMode == 3) {
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz)) { // Offset 1e-15 ~ paquete minimo
      JNI::SetMotion(mx, my + 1.0e-15, mz);
      done = JNI::SendCritPackets();
    }
  } else {
    JNI::SwingItemVisual(); // Visual: solo particulas del cliente (sin paquete C0A)
    done = true;
  }
  if (done) s_lastCrit = now;
}
} // namespace Criticals

// KBBoost: suma motionY al objetivo al clicar (Normal/Legit/Blatant).
namespace KBBoost {
static bool s_prevClick = false;
void Update(const Settings& s) {
  if (!s.kbBoostEnabled || s.menuOpen) {
    s_prevClick = false;
    return;
  }
  const bool click = LButtonDown();
  const bool edge = click && !s_prevClick;
  s_prevClick = click;
  if (!edge) return;
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, s.kbBoostMaxPower ? 8.0f : 6.0f, 90.0f)) return;
  const float pop = s.kbBoostMaxPower ? 70.0f : 100.0f;
  if (s.kbBoostMode == 2 && !s.kbBoostMaxPower &&
      Random::Float(0.0f, 100.0f) > pop) return;
  float boost = 0.05f;
  if (s.kbBoostMode == 1) boost = 0.12f;
  else if (s.kbBoostMode == 2) boost = 0.22f;
  if (s.kbBoostMaxPower) boost *= 2.0f;
  if (boost > 0.16f) boost = 0.16f;
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  JNI::BoostTargetY(tx, ty, tz, 8.0f, boost);
}
} // namespace KBBoost

// SuperKnockback: sobrescribe el motion del objetivo (blatant).
namespace SuperKnockback {
static bool s_prevClick = false;
void Update(const Settings& s) {
  if (!s.superKbEnabled || s.menuOpen) {
    s_prevClick = false;
    return;
  }
  if (s.superKbOnlySword) {
    bool weapon = false, tool = false, block = false;
    JNI::GetHeldKind(weapon, tool, block);
    if (!weapon) {
      s_prevClick = LButtonDown();
      return;
    }
  }
  const bool click = LButtonDown();
  const bool edge = click && !s_prevClick;
  s_prevClick = click;
  if (!edge) return;
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, 4.5f, 180.0f)) return;
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  JNI::WriteTargetKB(tx, ty, tz, 4.5f, s.superKbStrength, s.superKbVertical, yaw);
}
} // namespace SuperKnockback

// KnockbackDelay: retiene la red entrante en trades (como Velocity Delay pero
// con ventana aire/suelo, chance, solo-espadas y objetivo requerido).
namespace KnockbackDelay {
static bool s_holding = false;
static ULONGLONG s_holdUntil = 0;
void Update(const Settings& s) {
  if (!s.kbDelayEnabled || s.menuOpen) {
    if (s_holding) {
      JNI::SetIncomingHeld(false);
      s_holding = false;
    }
    return;
  }
  ULONGLONG now = GetTickCount64();
  if (s_holding && now >= s_holdUntil) {
    JNI::SetIncomingHeld(false);
    s_holding = false;
  }
  if (s_holding) return;
  int hurt = JNI::GetHurtTime();
  static int s_prev = 0;
  const bool edge = (hurt > 0 && hurt > s_prev);
  s_prev = (hurt == 0) ? 0 : hurt;
  if (!edge) return;
  if (Random::Float(0.0f, 100.0f) > s.kbDelayChance) return;
  if (s.kbDelayOnlySwords) {
    bool weapon = false, tool = false, block = false;
    JNI::GetHeldKind(weapon, tool, block);
    if (!weapon) return;
  }
  if (s.kbDelayRequireTarget) {
    double tx, ty, tz;
    if (!JNI::GetBestTarget(tx, ty, tz, 4.5f, 180.0f)) return;
  }
  const float delay = JNI::IsOnGround() ? s.kbDelayGround : s.kbDelayAir;
  if (delay <= 0.0f) return;
  if (JNI::SetIncomingHeld(true)) {
    s_holding = true;
    s_holdUntil = now + (ULONGLONG)delay;
  }
}
} // namespace KnockbackDelay

// MoreKB: resets con teclas/frenos (Legit, LegitSneak, LegitFast, Fast,
// Packet, STap) al flanco de golpe.
namespace MoreKB {
// --- MoreKB del JAR (reescrito 2026-09-20) ----------------------------------
// El JAR hace sprint-resets con parada de teclas: elige el modo, mantiene la
// tecla soltada un tiempo aleatorio entre Min y Max Re-press Delay, espera un
// hueco aleatorio entre Min y Max Delay Between y vuelve a pulsar. Aqui se
// conservan sus 8 modos, sus rangos y sus tres filtros de seguridad.
static bool s_holding = false;
static ULONGLONG s_holdUntil = 0;      // fin del re-press (soltar tecla)
static int s_prevHurt = 0;
static ULONGLONG s_nextTapAt = 0;      // Delay Between del JAR entre taps
static double s_prevTargetDist = -1.0; // distancia previa (Not While Runner)

// Save Move Keys: devuelve W/S al estado del teclado fisico.
static void RestoreMoveKeys() {
  JNI::SetForwardKey((GetAsyncKeyState('W') & 0x8000) != 0);
  JNI::SetBackKey((GetAsyncKeyState('S') & 0x8000) != 0);
}

// Aplica el re-press del modo elegido (indices EXACTOS del JAR).
static void ApplyMode(int mode) {
  switch (mode) {
  case 0: JNI::SetForwardKey(false); break;                                  // Legit
  case 1: JNI::SetSneaking(true); break;                                     // LegitSneak
  case 2: JNI::SetSprinting(false); break;                                   // LegitFast
  case 3: {                                                                  // Fast
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz)) JNI::SetMotion(0.0, my, 0.0);
    JNI::SetSprinting(false);
    break; }
  case 4: JNI::SetSprinting(false); break;                                   // Packet
  case 5:                                                                    // LegitBlock
    JNI::SetSneaking(true);
    JNI::SetForwardKey(false);
    break;
  case 6: JNI::SetSprinting(false); break;                                   // LegitInv
  default: JNI::SetBackKey(true); break;                                     // STap
  }
}

// Deshace el re-press (Save Move Keys decide si se restauran las teclas).
static void UndoMode(int mode, bool saveMoveKeys) {
  switch (mode) {
  case 1:                                  // LegitSneak
    JNI::SetSneaking(false);
    break;
  case 5:                                  // LegitBlock
    JNI::SetSneaking(false);
    if (saveMoveKeys) RestoreMoveKeys();
    break;
  case 0:                                  // Legit
  case 7:                                  // STap
    if (saveMoveKeys) RestoreMoveKeys();
    break;
  default:                                 // 2,3,4,6: solo el flag de sprint
    break;
  }
  RestoreSprintSafe();   // restaura el sprint del tap (no forzar si no puede)
}

void Update(const Settings& s) {
  const int mode = (std::max)(0, (std::min)(7, s.moreKbMode));
  // Rangos exactos del JAR (clamp por si el .cfg trae algo fuera de rango).
  const float rpLo = (std::max)(1.0f, (std::min)(10.0f, s.moreKbMinRePress));
  const float rpHi = (std::max)(rpLo, (std::min)(10.0f, s.moreKbMaxRePress));
  const float btLo = (std::max)(2.0f, (std::min)(13.0f, s.moreKbMinBetween));
  const float btHi = (std::max)(btLo, (std::min)(13.0f, s.moreKbMaxBetween));

  if (!s.moreKbEnabled || s.menuOpen) {
    if (s_holding) {
      UndoMode(mode, s.moreKbSaveMoveKeys);
      s_holding = false;
    }
    s_prevHurt = 0;
    s_prevTargetDist = -1.0;
    s_nextTapAt = 0;
    return;
  }

  ULONGLONG now = GetTickCount64();
  int hurt = 0, res = 0;
  const bool has = JNI::GetTargetCombat(4.0f, hurt, res);
  if (!has || hurt == 0) {
    s_prevHurt = 0;
    s_prevTargetDist = -1.0;
    return;
  }

  // Safety Filters > Players Only (el JAR solo mira jugadores) y Not While
  // Runner (no dispara si el rival se esta alejando).
  if (s.moreKbPlayersOnly || s.moreKbNotWhileRunner) {
    double tx, ty, tz;
    const bool isPlayer = JNI::SelectTarget(0, 4.0f, 180.0f, s.moreKbPlayersOnly, false,
                                            tx, ty, tz);
    if (s.moreKbPlayersOnly && !isPlayer) {
      s_prevHurt = res;
      return;
    }
    if (isPlayer) {
      double px, py, pz;
      float yaw, pitch;
      if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
        const double d = Dist3D(px, py, pz, tx, ty, tz);
        if (s.moreKbNotWhileRunner && s_prevTargetDist > 0.0 && d > s_prevTargetDist + 0.05) {
          s_prevTargetDist = d;   // se aleja = runner: no se le pega tap
          s_prevHurt = res;
          return;
        }
        s_prevTargetDist = d;
      }
    }
  }

  if (Random::Float(0.0f, 100.0f) > s.moreKbChance) {
    s_prevHurt = res;
    return;
  }

  // Trigger por golpe nuevo (flanco de hurt del objetivo).
  const bool landed = (hurt > 0 && s_prevHurt == 0);
  s_prevHurt = hurt;
  if (landed && !s_holding && now >= s_nextTapAt) {
    ApplyMode(mode);
    s_holding = true;
    // Re-press Delay: aleatorio entre Min y Max (ticks de 50 ms).
    const float rpTicks = (rpHi > rpLo) ? Random::Float(rpLo, rpHi) : rpLo;
    s_holdUntil = now + (ULONGLONG)(rpTicks * 50.0f);
    // Delay Between: hueco aleatorio hasta el siguiente tap.
    const float btTicks = (btHi > btLo) ? Random::Float(btLo, btHi) : btLo;
    s_nextTapAt = s_holdUntil + (ULONGLONG)(btTicks * 50.0f);
  }
  if (s_holding && now >= s_holdUntil) {
    UndoMode(mode, s.moreKbSaveMoveKeys);
    s_holding = false;
  }
}
} // namespace MoreKB

// WTap: suelta W en ventana POST (0->resistencia), PRE (resistencia->0) o
// Silent (C0B STOP/START sin tocar teclas).
namespace WTap {
static TapState s_tap;
static bool s_holding = false;
static void ReleaseWTap() {
  JNI::SetForwardKey((GetAsyncKeyState('W') & 0x8000) != 0);
  RestoreSprintSafe();   // no forzar el sprint si el jugador no puede (agua/item)
}
// Modo Silent: el JAR manda el C0B STOP/START_SPRINTING "sin tocar teclas", pero
// dejar al servidor creyendo que NO esprintas mientras el cliente SI esprinta es
// exactamente lo que detectan los checks de prediccion (el servidor simula tu
// movimiento al 100 % de velocidad de caminar y tu te mueves al 130 %): de ahi
// los "failed NoSlow / Simulation / Post" al usar WTap. Ahora el estado del
// CLIENTE tambien cambia (bandera de sprint), asi que el juego emite su propio
// C0B en el tick y en orden, y la prediccion vuelve a cuadrar. El espiritu del
// modo (no tocar la tecla W) se mantiene. Ver SilentSprintAction.
static void SilentSprint(bool sprint) { SilentSprintAction(sprint); }
// --- Release delay / Re-press delay (Vape 4.21, `WTap.java`) ----------------
// El JAR no suelta y repulsa en el mismo tick: marca `releasePending` en el
// golpe, espera `releaseDelay` (su releaseTimer) para soltar la W, y desde ahi
// espera `rePressDelay` (su rePressTimer) para volver a pulsarla, **solo si la
// tecla fisica sigue abajo** (`isPhysicalKeyDown`). Sus defaults son 0/0, o sea
// el tap minimo, pero con 100-250 ms el servidor ve un sprint-reset de verdad y
// tu sigues avanzando (es lo que encadena con BlockHitV3 sin perder el golpe).
static bool s_releaseArmed = false;    // tap disparado: esperando el Release delay
static ULONGLONG s_releaseAt = 0;
static ULONGLONG s_rePressAt = 0;      // 0 = no hay re-press programado

static void DoWTapRelease(const Settings& s, ULONGLONG now) {
  if (s.wTapMode == 2) SilentSprint(false);
  else JNI::SetForwardKey(false);
  s_holding = true;
  s_releaseArmed = false;
  s_rePressAt = now + (ULONGLONG)s.wTapRepressDelay;
}

static void DoWTapRestore(const Settings& s) {
  if (s.wTapMode == 2) SilentSprint(true);
  ReleaseWTap();   // re-pulsa W solo si la tecla fisica sigue pulsada
  s_holding = false;
  s_releaseArmed = false;
  s_rePressAt = 0;
}

// Salida del modulo (apagado, menu, sin objetivo, filtro): cerrar el tap SIN
// delays, para no dejar la W suelta esperando un re-press que ya no toca.
static void AbortWTap(const Settings& s) {
  s_releaseArmed = false;
  s_rePressAt = 0;
  if (s_holding) DoWTapRestore(s);
}
void Update(const Settings& s) {
  if (!s.wTapEnabled || s.menuOpen) {
    AbortWTap(s);
    s_tap = TapState();
    return;
  }
  const int mode = (s.wTapMode == 2) ? 1 : s.wTapMode; // Silent usa POST
  ULONGLONG now = GetTickCount64();
  int hurt = 0, res = 0;
  if (!JNI::GetTargetCombat(s.wTapRange, hurt, res)) {
    s_tap.prevRes = 0;
    AbortWTap(s);
    return;
  }

  // Select Hits (Vape 4.21): el WTap solo entra cuando el objetivo es VULNERABLE,
  // o sea cuando el toque sirve para encadenar: o acabamos de conectar (hurtTime
  // alto => tenemos la iniciativa) o su invulnerabilidad esta a punto de expirar
  // (<= 2 ticks => el proximo golpe va a entrar). En mitad de los i-frames el tap
  // solo te quita el sprint y la distancia para nada: puro riesgo sin premio.
  if (s.wTapSelectHits && !(hurt >= 6 || res <= 2)) {
    AbortWTap(s);
    return;
  }

  bool acting = TapWindow(s_tap, hurt, res, mode, s.wTapChance,
                                s.wTapOnceMin, s.wTapOnceMax, s.wTapPostMin,
                                s.wTapPostMax, s.wTapActionMin, s.wTapActionMax, now);

  // Preference (Vape 4.21): 1 = Críticos (coordina el sprint-reset durante la caída)
  if (s.wTapPreference == 1) {
    if (!JNI::IsOnGround()) {
      double mx, my, mz;
      if (JNI::GetMotion(mx, my, mz)) {
        if (my < -0.01) {
          // Fase descendente de salto: soltar sprint para conectar golpe crítico vanilla
          acting = true;
        } else if (my > 0.05) {
          // En subida: esperar a la fase de caída para no cancelar el crítico
          acting = false;
        }
      }
    }
  }

  // --- Release delay / Re-press delay (Vape 4.21) ---------------------------
  // El JAR separa los dos bordes del tap con sendos temporizadores (0-500 ms):
  // espera `Release delay` desde el golpe antes de soltar la W, y `Re-press
  // delay` desde que la suelta antes de volver a pulsarla. Con 0/0 la W se
  // suelta y se repulsa en el mismo hueco, o sea el tap clasico de un tick.
  if (acting) {
    if (!s_holding && !s_releaseArmed) {
      s_releaseArmed = true;
      s_releaseAt = now + (ULONGLONG)s.wTapReleaseDelay;
    }
    if (s_releaseArmed && now >= s_releaseAt) DoWTapRelease(s, now);
  } else {
    // Si la ventana se cierra antes de que venciera el Release delay, se
    // cancela el armado: dejarlo vivo bloquearia los taps siguientes.
    if (s_releaseArmed && !s_holding) s_releaseArmed = false;
    if (s_holding) {
      if (s_rePressAt == 0) s_rePressAt = now + (ULONGLONG)s.wTapRepressDelay;
      if (now >= s_rePressAt) DoWTapRestore(s);
    }
  }
}
} // namespace WTap

// STap: pulsa S en ventana POST/PRE.
namespace STap {
static TapState s_tap;
static bool s_holding = false;
void Update(const Settings& s) {
  if (!s.sTapEnabled || s.menuOpen) {
    if (s_holding) {
      JNI::SetBackKey((GetAsyncKeyState('S') & 0x8000) != 0);
      RestoreSprintSafe();   // no forzar el sprint si el jugador no puede
      s_holding = false;
    }
    s_tap = TapState();
    return;
  }
  ULONGLONG now = GetTickCount64();
  int hurt = 0, res = 0;
  if (!JNI::GetTargetCombat(s.sTapRange, hurt, res)) {
    s_tap.prevRes = 0;
    if (s_holding) {
      JNI::SetBackKey((GetAsyncKeyState('S') & 0x8000) != 0);
      s_holding = false;
    }
    return;
  }
  const bool acting = TapWindow(s_tap, hurt, res, s.sTapMode, s.sTapChance,
                                s.sTapOnceMin, s.sTapOnceMax, s.sTapPostMin,
                                s.sTapPostMax, s.sTapActionMin, s.sTapActionMax, now);
  if (acting && !s_holding) {
    JNI::SetBackKey(true);
    s_holding = true;
  } else if (!acting && s_holding) {
    JNI::SetBackKey((GetAsyncKeyState('S') & 0x8000) != 0);
    RestoreSprintSafe();   // no forzar el sprint si el jugador no puede
    s_holding = false;
  }
}
} // namespace STap

// ShiftTap: toque de sneak al golpear (corta el sprint vanilla).
namespace ShiftTap {
static TapState s_tap;
static bool s_holding = false;
void Update(const Settings& s) {
  if (!s.shiftTapEnabled || s.menuOpen) {
    if (s_holding) {
      JNI::SetSneaking(false);
      s_holding = false;
    }
    s_tap = TapState();
    return;
  }
  ULONGLONG now = GetTickCount64();
  int hurt = 0, res = 0;
  if (!JNI::GetTargetCombat(s.shiftTapRange, hurt, res)) {
    s_tap.prevRes = 0;
    if (s_holding) {
      JNI::SetSneaking(false);
      s_holding = false;
    }
    return;
  }
  // Trigger: swing fisico con objetivo en rango y conectable.
  const bool trigger = LButtonDown();
  const bool acting = trigger && TapWindow(s_tap, hurt, res, 1, s.shiftTapChance,
                                           1, 1, 0.0f, 0.0f,
                                           (float)s.shiftTapTicks * 50.0f,
                                           (float)s.shiftTapTicks * 50.0f + 20.0f, now);
  if (acting && !s_holding) {
    JNI::SetSneaking(true);
    s_holding = true;
  } else if (!acting && s_holding) {
    JNI::SetSneaking(false);
    s_holding = false;
  }
}
} // namespace ShiftTap

// RodAimbot: rota hacia el objetivo al usar cana (Smooth/Snap + drop).
namespace RodAimbot {
static int s_rodCache = -2;
static ULONGLONG s_rodCacheAt = 0;
void Update(const Settings& s) {
  if (!s.rodAimbotEnabled || s.menuOpen) return;
  if (JNI::IsInGui()) return;
  // Solo con la cana en mano (cache 500 ms: el scan es caro a 500 Hz).
  ULONGLONG now = GetTickCount64();
  if (s_rodCache == -2 || now - s_rodCacheAt > 500) {
    s_rodCache = JNI::FindRodSlot();
    s_rodCacheAt = now;
  }
  if (s_rodCache < 0 || s_rodCache != JNI::GetCurrentItemIndex()) return;
  double px, py, pz;
  float curYaw, curPitch;
  if (!JNI::GetLocalPlayer(px, py, pz, curYaw, curPitch)) return;
  double tx, ty, tz;
  // Solo jugadores o todo, segun ajuste (criaturas via SelectTarget).
  if (!JNI::SelectTarget(0, s.rodAimbotRange, s.rodAimbotFov,
                         s.rodAimbotOnlyPlayers, false, tx, ty, tz)) {
    return;
  }
  const double dx = tx - px, dy = (ty + 0.1) - (py + 1.62), dz = tz - pz;
  const float distH = (float)sqrt(dx * dx + dz * dz);
  if (distH < 0.05f) return;
  const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
  float tPitch = (float)(-atan2(dy, distH) * 180.0 / 3.14159265);
  if (s.rodAimbotPredictDrop) {
    float bPitch = tPitch;
    if (Util::ProjectileMath::CalculatePitch(
            Util::Vec3D(px, py + 1.62, pz),
            Util::Vec3D(tx, ty + 1.0, tz),
            Util::ProjectileMath::kRodVelocity,
            Util::ProjectileMath::kRodGravity,
            bPitch)) {
      tPitch = bPitch;
    } else {
      tPitch -= 4.0f + Random::Float(0.0f, 1.5f);
    }
  }
  // Solo lanzando: con ClickAssist... (aprox: boton derecho abajo = uso).
  if (s.rodAimbotCastingOnly && !RButtonDown() && !LButtonDown()) return;
  float nYaw, nPitch;
  if (s.rodAimbotRotation == 1) {
    nYaw = tYaw; // Directa
    nPitch = (std::max)(-90.0f, (std::min)(90.0f, tPitch));
  } else {
    const float k = (std::min)(1.0f, s.rodAimbotSpeed / 30.0f);
    nYaw = curYaw + AngleDelta(curYaw, tYaw) * k +
           Random::Float(-s.rodAimbotRandomness, s.rodAimbotRandomness);
    nPitch = curPitch + (tPitch - curPitch) * k;
    nPitch = (std::max)(-90.0f, (std::min)(90.0f, nPitch));
  }
  JNI::SnapToGcd(nYaw, nPitch);
  JNI::SetPlayerAngles(nYaw, nPitch);
}
} // namespace RodAimbot

// AutoRod: cambia a cana, rota con balistica real y usa con retraso coordinado.
namespace AutoRod {
static int s_homeSlot = -1;
static ULONGLONG s_nextClick = 0;
static void Cleanup() {
  if (s_homeSlot >= 0) {
    JNI::SetCurrentItemIndex(s_homeSlot);
    s_homeSlot = -1;
  }
  Util::ControlClaims::Get().Release(Util::ClaimType::Rotations, "AutoRod");
  Util::ControlClaims::Get().Release(Util::ClaimType::SecondaryAction, "AutoRod");
  Util::ControlClaims::Get().Release(Util::ClaimType::PrimaryAction, "AutoRod");
}
void Update(const Settings& s) {
  if (!s.autoRodEnabled || s.menuOpen) {
    Cleanup();
    return;
  }
  if (JNI::IsInGui()) return;
  if (s.autoRodOnlyKillAura && !KillAura::IsActive()) {
    Cleanup();
    return;
  }
  ULONGLONG now = GetTickCount64();
  double tx, ty, tz;
  const bool has = JNI::SelectTarget(0, s.autoRodRange, 180.0f, true, false, tx, ty, tz);
  if (!has) {
    Cleanup();
    return;
  }
  if (s.autoRodIgnoreTeammates && JNI::IsTeammateNear(tx, ty, tz, 1.5f)) return;
  const int rod = JNI::FindRodSlot();
  if (rod < 0) {
    Cleanup();
    return;
  }
  const int cur = JNI::GetCurrentItemIndex();
  if (s_homeSlot < 0) s_homeSlot = cur;
  if (cur != rod) JNI::SetCurrentItemIndex(rod);

  // Reclamar rotaciones y acción secundaria con alta prioridad para que AutoBlock / LeftClicker no interfieran
  Util::ControlClaims::Get().TryClaim(Util::ClaimType::Rotations, "AutoRod", Util::ClaimPriority::High, 120);
  Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "AutoRod", Util::ClaimPriority::High, 120);
  Util::ControlClaims::Get().TryClaim(Util::ClaimType::PrimaryAction, "AutoRod", Util::ClaimPriority::Normal, 120);

  // Rotacion con solver balistico para aterrizar el anzuelo
  double px, py, pz;
  float yaw, pitch;
  if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
    const double dx = tx - px, dy = (ty + 1.0) - (py + 1.62), dz = tz - pz;
    const float distH = (float)sqrt(dx * dx + dz * dz);
    if (distH > 0.05f) {
      const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
      float tPitch = 0.0f;
      if (!Util::ProjectileMath::CalculatePitch(
              Util::Vec3D(px, py + 1.62, pz),
              Util::Vec3D(tx, ty + 1.0, tz),
              Util::ProjectileMath::kRodVelocity,
              Util::ProjectileMath::kRodGravity,
              tPitch)) {
        tPitch = (float)(-atan2(dy, distH) * 180.0 / 3.14159265);
      }
      JNI::SetPlayerAngles(tYaw, (std::max)(-90.0f, (std::min)(90.0f, tPitch)));
    }
  }
  if (now >= s_nextClick) {
    s_nextClick = now + (ULONGLONG)(s.autoRodDelay * Random::Float(0.8f, 1.2f));
    JNI::SendUseItem();
    // El uso del item ya es el paquete de accion: el swing solo aporta la
    // animacion local (un C0A aqui llegaria fuera del orden del tick -> "Post").
    JNI::SwingItemVisual();
  }
}
} // namespace AutoRod

// ThrowAura: lanza bolas/huevos por paquetes (C05 + C09 + sendUseItem + C09).
namespace ThrowAura {
static ULONGLONG s_last = 0;
void Update(const Settings& s) {
  if (!s.throwAuraEnabled || s.menuOpen) return;
  if (JNI::IsInGui()) return;
  ULONGLONG now = GetTickCount64();
  if (now - s_last < (ULONGLONG)s.throwAuraCooldown) return;
  double tx, ty, tz;
  if (!JNI::SelectTarget(0, s.throwAuraMaxRange, 180.0f, s.throwAuraOnlyPlayers,
                         false, tx, ty, tz)) {
    return;
  }
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const double dx = tx - px, dy = ty - py, dz = tz - pz;
  if (sqrt(dx * dx + dz * dz) < (double)s.throwAuraMinRange) return;
  // Proyectil en hotbar: bola de nieve / huevo (o carga ignea).
  const int cur = JNI::GetCurrentItemIndex();
  int proj = JNI::FindThrowableSlot();
  if (proj < 0) proj = JNI::FindBurnSlot(1);
  if (proj < 0) return;
  if (proj != cur) JNI::SetCurrentItemIndex(proj);
  JNI::SendUseItem();
  JNI::SwingItemVisual();   // animacion local: el C0A sobraria (orden del tick)
  if (s.throwAuraSwitchBack && proj != cur) JNI::SetCurrentItemIndex(cur);
  s_last = now;
}
} // namespace ThrowAura

// TickBase: pulso corto de Timer rapido con objetivo en rango y bloqueo, con
// restauracion garantizada (si no, el juego quedaria acelerado).
namespace TickBase {
static int s_cool = 0;
static int s_pulseLeft = 0;
void Update(const Settings& s) {
  if (!s.tickBaseEnabled || s.menuOpen) {
    if (s_pulseLeft > 0) {
      JNI::SetTimerSpeed(1.0f);
      s_pulseLeft = 0;
    }
    s_cool = 0;
    return;
  }
  if (s_pulseLeft > 0) {
    if (--s_pulseLeft <= 0) JNI::SetTimerSpeed(1.0f);
    return;
  }
  if (s_cool > 0) {
    s_cool--;
    return;
  }
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, s.tickBaseRange, 180.0f)) return;
  if (!JNI::IsUsingItem()) return; // exige bloqueo/uso como el original
  JNI::SetTimerSpeed(1.0f + s.tickBaseExtraTicks * 0.25f);
  s_pulseLeft = 3; // ~3 ticks de tick-loop a 500 Hz
  s_cool = (int)s.tickBaseCooldown;
}
} // namespace TickBase

// Devuelve el input de movimiento al teclado fisico (WASD).
static void RestoreMoveInput() {
  const bool w = (GetAsyncKeyState('W') & 0x8000) != 0;
  const bool a = (GetAsyncKeyState('A') & 0x8000) != 0;
  const bool s = (GetAsyncKeyState('S') & 0x8000) != 0;
  const bool d = (GetAsyncKeyState('D') & 0x8000) != 0;
  JNI::SetMoveForward((w ? 1.0f : 0.0f) - (s ? 1.0f : 0.0f));
  JNI::SetMoveStrafe((d ? 1.0f : 0.0f) - (a ? 1.0f : 0.0f));
}

// TargetStrafe: orbita con A/D hacia el objetivo de KillAura (o cercano).
namespace TargetStrafe {
static int s_dir = 1;
static ULONGLONG s_lastFlip = 0;
void Update(const Settings& s) {
  if (!s.targetStrafeEnabled || s.menuOpen) {
    RestoreMoveInput();
    return;
  }
  if (s.targetStrafeOnlyAttacking && !LButtonDown()) {
    RestoreMoveInput();
    return;
  }
  if (s.targetStrafeSpaceOnly && !(GetAsyncKeyState(VK_SPACE) & 0x8000)) {
    RestoreMoveInput();
    return;
  }
  double mx0, my0, mz0;
  if (s.targetStrafeOnlyMoving) {
    if (!JNI::GetMotion(mx0, my0, mz0)) return;
    if (sqrt(mx0 * mx0 + mz0 * mz0) < 0.05) {
      RestoreMoveInput();
      return;
    }
  }
  double tx, ty, tz;
  if (!JNI::SelectTarget(0, s.targetStrafeRange, 180.0f, true, false, tx, ty, tz)) {
    RestoreMoveInput();
    return;
  }
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  // Anti-vacio: invertir la orbita al acercarse al borde (max 1 vez/500 ms).
  ULONGLONG tsNow = GetTickCount64();
  if (JNI::IsNearEdge(2.0f) && tsNow - s_lastFlip > 500) {
    s_dir = -s_dir;
    s_lastFlip = tsNow;
  }
  const double dx = tx - px, dz = tz - pz;
  const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
  const float diff = AngleDelta(yaw, tYaw);
  // Orbitar: strafe al lado que mantiene el angulo (duty por velocidad).
  const float duty = (std::max)(0.0f, (std::min)(1.0f, s.targetStrafeSpeed / 0.216f));
  const bool press = Random::Float(0.0f, 1.0f) < duty;
  const bool right = (diff < 0.0f) == (s_dir > 0);
  if (press) JNI::SetMoveStrafe(right ? 1.0f : -1.0f);
  else JNI::SetMoveStrafe(0.0f);
}
} // namespace TargetStrafe

// KeepRange: kiting (S-Tap) alejandose si estas demasiado cerca en combo.
namespace KeepRange {
static int s_comboTicks = 0;
void Update(const Settings& s) {
  if (!s.keepRangeEnabled || s.menuOpen) {
    s_comboTicks = 0;
    RestoreMoveInput();
    return;
  }
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, 10.0f, 180.0f)) {
    s_comboTicks = 0;
    RestoreMoveInput();
    return;
  }
  // Respetar borde: junto al vacio no kitear (caida segura).
  const bool nearEdge = s.keepRangeDisableEdge && JNI::IsNearEdge(s.keepRangeEdge);
  if (nearEdge) {
    s_comboTicks = 0;
    RestoreMoveInput();
    return;
  }
  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  int hurt = 0, res = 0;
  JNI::GetTargetCombat(10.0f, hurt, res);
  if (hurt > 0) s_comboTicks++;
  else if (JNI::GetHurtTime() > 0) s_comboTicks = 0;
  const double dx = tx - px, dz = tz - pz;
  const double dist = sqrt(dx * dx + dz * dz);
  const float want = s.keepRangeRange - ((hurt <= 7) ? 0.2f : 0.0f);
  if (dist > (double)want - 0.05 || s_comboTicks <= (int)(s.keepRangeCombo * 8.0f)) {
    RestoreMoveInput();
    return;
  }
  // Alejarse: atras si hay input, o anular el avance (Stop).
  const float awayYaw = (float)(atan2(-dz, -dx) * 180.0 / 3.14159265 - 90.0);
  if (s.keepRangeMode == 1) {
    // Backwards: input hacia atras puro.
    JNI::SetMoveForward(-1.0f);
    JNI::SetMoveStrafe(0.0f);
  } else {
    JNI::SetMoveForward(0.0f);
    JNI::SetMoveStrafe(0.0f);
  }
  (void)awayYaw;
}
} // namespace KeepRange

// AutoGap: come manzana dorada a poca vida (hotbar; clic derecho mantenido).
namespace AutoGap {
static ULONGLONG s_lastEat = 0;
static bool s_eating = false;
static void StopEating() {
  if (s_eating) {
    SendRightUp();
    s_eating = false;
  }
  Util::ControlClaims::Get().Release(Util::ClaimType::SecondaryAction, "AutoGap");
  Util::ControlClaims::Get().Release(Util::ClaimType::PrimaryAction, "AutoGap");
}
void Update(const Settings& s) {
  if (!s.autoGapEnabled || s.menuOpen) {
    StopEating();
    return;
  }
  ULONGLONG now = GetTickCount64();
  float hp = 20.0f, maxHp = 20.0f;
  if (!JNI::GetLocalHealth(hp, maxHp)) {
    StopEating();
    return;
  }
  if (hp / (std::max)(1.0f, maxHp) * 100.0f > s.autoGapHealth) {
    StopEating();
    return;
  }
  if (s.autoGapOnlyCombat && JNI::GetHurtTime() <= 0) {
    int th = 0;
    if (!JNI::GetTargetHurtTime(6.0f, th)) {
      StopEating();
      return;
    }
  }
  if (now - s_lastEat < (ULONGLONG)s.autoGapDelay) return;
  const int gap = JNI::FindGapSlot();
  if (gap < 0) {
    StopEating();
    return; // sin gaps en hotbar
  }
  const int cur = JNI::GetCurrentItemIndex();
  if (cur != gap) JNI::SetCurrentItemIndex(gap);

  // Reclamar uso secundario (Crítico) y primario (Alto para pausar LeftClicker)
  Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "AutoGap", Util::ClaimPriority::Critical, 200);
  Util::ControlClaims::Get().TryClaim(Util::ClaimType::PrimaryAction, "AutoGap", Util::ClaimPriority::High, 200);

  SendRightDown();
  s_eating = true;
  s_lastEat = now;
}
} // namespace AutoGap

// AutoArmor: equipa la mejor pieza (1 por ciclo, con retraso).
namespace AutoArmor {
void Update(const Settings& s) {
  if (!s.autoArmorEnabled || s.menuOpen) return;
  if (JNI::IsInGui()) return; // no pelear con el jugador en el inventario
  JNI::AutoEquipArmor((int)s.autoArmorDelay, s.autoArmorOnlyBetter);
}
} // namespace AutoArmor

// AutoWeapon: mejor arma al apuntar a entidad (con hover delay y equipo).
namespace AutoWeapon {
static double s_lx = 0.0, s_ly = 0.0, s_lz = 0.0;
static ULONGLONG s_hoverSince = 0;
static int s_homeSlot = -1;
void Update(const Settings& s) {
  if (!s.autoWeaponEnabled || s.menuOpen) {
    if (s_homeSlot >= 0) {
      JNI::SetCurrentItemIndex(s_homeSlot);
      s_homeSlot = -1;
    }
    s_hoverSince = 0;
    return;
  }
  if (s.autoWeaponOnlyLMB && !LButtonDown()) {
    if (s_homeSlot >= 0) {
      JNI::SetCurrentItemIndex(s_homeSlot);
      s_homeSlot = -1;
    }
    s_hoverSince = 0;
    return;
  }
  double tx, ty, tz;
  if (!JNI::GetBestTarget(tx, ty, tz, 4.5f, 180.0f)) {
    if (s_homeSlot >= 0) {
      JNI::SetCurrentItemIndex(s_homeSlot);
      s_homeSlot = -1;
    }
    s_hoverSince = 0;
    return;
  }
  if (s.autoWeaponIgnoreTeam &&
      (JNI::IsTeammateNear(tx, ty, tz, 1.5f) || JNI::IsBestTargetTeammate(4.5f))) {
    return;
  }
  ULONGLONG now = GetTickCount64();
  const double moved = sqrt((tx - s_lx) * (tx - s_lx) + (tz - s_lz) * (tz - s_lz));
  if (moved > 0.5) {
    s_lx = tx;
    s_ly = ty;
    s_lz = tz;
    s_hoverSince = now;
  }
  if (now - s_hoverSince < (ULONGLONG)(s.autoWeaponHoverDelay * 50.0f)) return;
  const int best = JNI::FindBestWeaponSlot();
  if (best < 0) return;
  const int cur = JNI::GetCurrentItemIndex();
  if (best == cur) {
    s_homeSlot = -1;
    return;
  }
  if (s_homeSlot < 0) s_homeSlot = cur;
  JNI::SetCurrentItemIndex(best);
}
} // namespace AutoWeapon

// BlockHit (spec JAR): block-hit en combo con condiciones (combo, RMB,
// trade, huida, lejos, sprint, vida, aire), ventana PRE/POST/Rise, timing
// perfecto por swing rival, re-sprint y unblock por slot (C09).
namespace BlockHit {
static int s_hitCount = 0;
static int s_onceTarget = 1;
static ULONGLONG s_postUntil = 0;
static ULONGLONG s_endAt = 0;
static ULONGLONG s_holdStart = 0;
static bool s_post = false;
static bool s_blocking = false;
static int s_prevR = 0;
// Antispam de C08 ("use item"): el servidor no debe ver dos bloqueos en el
// mismo tick ni rafagas. 150 ms = 3 ticks, ritmo humano.
static constexpr ULONGLONG kMinBlockIntervalMs = 150;
static ULONGLONG s_nextBlockAllowed = 0;
// Adaptive Hold: ritmo de golpes del rival aprendido por los flancos de
// hurtTime del jugador local (cada golpe recibido reinicia el contador).
static bool s_prevLocalHurt = false;
static ULONGLONG s_lastLocalHurt = 0;
static float s_enemyInterval = 500.0f;
static void Stop(const Settings& s) {
  if (s_blocking) {
    SendRightUp();
    s_blocking = false;
    Util::ControlClaims::Get().Release(Util::ClaimType::SecondaryAction, "BlockHit");
    if (s.blockHitResprint) JNI::SetSprinting(true);
  }
  s_post = false;
}
// Condiciones de permiso (estilo JAR conditionsAllow).
static bool Allowed(const Settings& s, double tx, double ty, double tz, int hurt) {
  if (s.blockHitRMB && !(LButtonDown() && RButtonDown())) return false;
  if (s.blockHitTradeOnly) {
    const bool trading = (hurt > 0) || (JNI::GetHurtTime() > 0);
    if (!trading) return false;
  }
  if (s.blockHitNoChase) {
    // Huyendo = velocidad opuesta a la direccion del objetivo.
    double mx, my, mz, px, py, pz;
    float yaw, pitch;
    if (JNI::GetMotion(mx, my, mz) && JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      const double sp = sqrt(mx * mx + mz * mz);
      if (sp >= 0.05) {
        const double dx = tx - px, dz = tz - pz;
        const double dl = sqrt(dx * dx + dz * dz);
        if (dl > 0.05 && (mx * dx + mz * dz) / (sp * dl) < 0.0) return false;
      }
    }
  }
  if (s.blockHitFar) {
    double px, py, pz;
    float yaw, pitch;
    if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      const double dx = tx - px, dz = tz - pz;
      if (sqrt(dx * dx + dz * dz) > (double)s.blockHitFarDist) return false;
    }
  }
  if (s.blockHitNoSprint && JNI::IsSprinting()) return false;
  if (s.blockHitLowHP) {
    float hp = 20.0f, maxHp = 20.0f;
    if (JNI::GetLocalHealth(hp, maxHp) &&
        hp / (std::max)(1.0f, maxHp) * 100.0f < s.blockHitLowHPValue) {
      return false;
    }
  }
  if (s.blockHitAirborne && !JNI::IsOnGround()) return false;
  return true;
}
void Update(const Settings& s) {
  if (!s.blockHitEnabled || s.menuOpen) {
    Stop(s);
    return;
  }
  // BlockHitV3 (spec Vape 4.21) tiene PRIORIDAD cuando los dos estan activos:
  // antes los dos peleaban por el MISMO boton derecho (cada uno reclamaba
  // SecondaryAction y el otro cedía por ControlClaims), asi que el bloqueo
  // entraba y salia segun quien iterase primero => RMB pulsado/soltado a
  // destiempo, doble C08 y freno de "using item" intermitente. La combinacion
  // tiene ahora un unico dueño (V3) y el legacy no toca nada: el ajuste del
  // usuario sigue intacto, solo cambia quien manda cuando se solapan.
  if (s.blockHitV3Enabled) {
    Stop(s);
    return;
  }
  if (Util::ControlClaims::Get().IsClaimedByOther(Util::ClaimType::SecondaryAction, "BlockHit")) {
    Stop(s);
    return;
  }
  bool weapon = false, tool = false, block = false;
  JNI::GetHeldKind(weapon, tool, block);
  // Require sword/axe: por defecto el block-hit solo actua con espada o hacha.
  if (s.blockHitRequireWeapon ? !weapon : block) {
    Stop(s);
    return;
  }
  ULONGLONG now = GetTickCount64();
  int hurt = 0, res = 0;
  const bool has = JNI::GetTargetCombat(s.blockHitRange, hurt, res);
  double tx = 0.0, ty = 0.0, tz = 0.0;
  if (has) JNI::GetBestTarget(tx, ty, tz, s.blockHitRange, 180.0f);
  if (!has || (s.blockHitOnlyCombo && hurt <= 0 && JNI::GetHurtTime() <= 0)) {
    Stop(s);
    s_prevR = res;
    return;
  }
  // Disable vs blocking targets: se omite mientras el rival mantiene el escudo.
  bool tBlocking = false, tUsing = false;
  float tYaw = 0.0f;
  const bool tInfo = JNI::GetTargetInfo(s.blockHitRange, tBlocking, tYaw, tUsing);
  (void)tUsing;
  if (s.blockHitNoTargetBlocking && tInfo && tBlocking) {
    if (!s_blocking) {
      s_prevR = res;
      return;
    }
  }
  if (s.blockHitRequireFacing && tInfo) {
    double px = 0.0, py = 0.0, pz = 0.0;
    float pyaw = 0.0f, ppitch = 0.0f;
    if (JNI::GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
      const float yawToUs =
          (float)(atan2(pz - tz, px - tx) * 180.0 / 3.14159265 - 90.0);
      if (fabsf(AngleDelta(tYaw, yawToUs)) > s.blockHitFacingAngle) {
        if (!s_blocking) {
          s_prevR = res;
          return;
        }
      }
    }
  }
  if (!Allowed(s, tx, ty, tz, hurt)) {
    if (!s_blocking) {
      s_prevR = res;
      return;
    }
  }
  const bool localHurt = JNI::GetHurtTime() > 0;
  if (localHurt && !s_prevLocalHurt) {
    if (s_lastLocalHurt != 0) {
      const float dtMs = (float)(now - s_lastLocalHurt);
      if (dtMs >= 150.0f && dtMs <= 1500.0f) {
        s_enemyInterval = s_enemyInterval * 0.7f + dtMs * 0.3f;
      }
    }
    s_lastLocalHurt = now;
  }
  s_prevLocalHurt = localHurt;
  // Auto-Unblock al golpear: soltar el bloqueo en tu propio swing.
  if (s_blocking && s.blockHitAutoUnblock && LButtonDown()) {
    Stop(s);
    s_endAt = now + 100; // 2 ticks sin rebloquear
    s_prevR = res;
    return;
  }
  // Timing perfecto: swing rival en ventana [swingAt/10].
  if (s.blockHitPerfect && !s_blocking && now >= s_endAt) {
    const int swing = JNI::GetTargetSwing(s.blockHitRange);
    if (swing >= (int)s.blockHitSwingAt && swing <= 6 && now >= s_nextBlockAllowed) {
      float hold = s.blockHitMaxHold;
      if (s.blockHitAdaptiveHold) {
        hold = (std::min)(hold, (std::max)(60.0f, s_enemyInterval * 0.6f));
      }
      Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "BlockHit", Util::ClaimPriority::Normal);
      SendRightDown();
      s_blocking = true;
      s_holdStart = now;
      s_endAt = now + (ULONGLONG)hold;
      s_nextBlockAllowed = now + kMinBlockIntervalMs;
      JNI::SetSprinting(false);
    }
  }
  if (s_blocking && s.blockHitPerfect &&
      ((JNI::GetHurtTime() > 0 && now - s_holdStart >= 25) || now >= s_endAt)) {
    Stop(s);
    s_endAt = now + (ULONGLONG)s.blockHitReblockDelay;
    s_prevR = res;
    return;
  }
  // Ventana PRE/POST/Rise por flanco de hurtResistant.
  const int mode = (s.blockHitMode == 2) ? 1 : s.blockHitMode;
  const bool flank = (mode == 1) ? (s_prevR == 0 && res > 0)
                                 : (s_prevR > 0 && res == 0);
  s_prevR = res;
  if (flank) {
    if (++s_hitCount >= s_onceTarget) {
      s_hitCount = 0;
      s_onceTarget = Random::Int((std::max)(1, s.blockHitOnceMin),
                                 (std::max)(s.blockHitOnceMin, s.blockHitOnceMax));
      if (Random::Float(0.0f, 100.0f) <= s.blockHitChance) {
        s_post = true;
        const float c = (s.blockHitPostMin + s.blockHitPostMax) * 0.5f;
        const float sd = (std::max)(1.0f, (s.blockHitPostMax - s.blockHitPostMin) * 0.25f);
        s_postUntil = now + (ULONGLONG)(std::max)(0.0f, c + Random::Float(-sd, sd));
      }
    }
  }
  if (s_post && now >= s_postUntil && now >= s_endAt && now >= s_nextBlockAllowed) {
    s_post = false;
    const float c = (s.blockHitActionMin + s.blockHitActionMax) * 0.5f;
    const float sd = (std::max)(1.0f, (s.blockHitActionMax - s.blockHitActionMin) * 0.25f);
    s_endAt = now + (ULONGLONG)(std::max)(10.0f, c + Random::Float(-sd, sd));
    Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "BlockHit", Util::ClaimPriority::Normal);
    SendRightDown();
    s_blocking = true;
    s_holdStart = now;
    s_nextBlockAllowed = now + kMinBlockIntervalMs;
    JNI::SetSprinting(false);
  }
  if (s_blocking && !s.blockHitPerfect && now >= s_endAt) {
    Stop(s);
  }
}
} // namespace BlockHit

// BlockHitV2: Unificado (Vape 4.21): Delega centralizadamente a BlockHit para respetar ControlClaims.
namespace BlockHitV2 {
void Update(const Settings& s) {
  if (s.blockHitV2Enabled && !s.blockHitEnabled) {
    Settings sCopy = s;
    sCopy.blockHitEnabled = true;
    BlockHit::Update(sCopy);
  }
}
} // namespace BlockHitV2

// ---------------------------------------------------------------------------
// BlockHitV3 (Spec Vape V4.21: Manual/Auto Mode + Target Distance + Target Angle
// + Duration + Delay + Require Mouse Down + Require Block Down + Allowed Items)
// ---------------------------------------------------------------------------
namespace BlockHitV3 {
static bool s_blocking = false;
static bool s_packetBlock = false;   // el bloqueo activo vive SOLO server-side (C08/C07)
static ULONGLONG s_blockStart = 0;
static ULONGLONG s_blockUntil = 0;
static ULONGLONG s_nextBlock = 0;
static int s_lastTargetHurt = 0;

static void Stop(const Settings& s) {
  if (s_blocking) {
    if (s_packetBlock) {
      // El bloqueo del modo Lag vive solo en el servidor: se cierra con el C07.
      // Si el usuario esta bloqueando de verdad (RMB) y "Ignore manual block" esta
      // apagado, su bloqueo manda y no se envia el C07 (seria deshacerle el suyo).
      // El bloqueo del usuario (RMB + using item) es dueño del estado server-side:
      // mandar el C07 ahi cerraria SU uso. Con "Ignore manual block" apagado ya se
      // respetaba, pero con el encendido (el default) un C07 sobre un uso real
      // dejaba al servidor viendote sin bloqueo hasta soltar y volver a pulsar.
      const bool userOwns = RButtonDown() && (JNI::IsUsingItem() || !s.blockHitV3IgnoreManualBlock);
      if (!userOwns) JNI::SendReleaseUse();
      s_packetBlock = false;
      s_blockStart = 0;
    } else {
      SendRightUp();
    }
    s_blocking = false;
    Util::ControlClaims::Get().Release(Util::ClaimType::SecondaryAction, "BlockHitV3");
  }
}

// Bloqueo que existe SOLO server-side (modo Lag): el servidor cree que estas
// usando un item (C08 sin C07) y por tanto espera el movimiento frenado al 20 %
// de 1.8. Cualquier modulo que en esa ventana escriba fisica "a full" (el salto
// del JumpResetV2 es el caso tipico: su impulso NO esta frenado) produce justo el
// `failed NoSlow` que documenta docs/jar/jumpreset-spec.md §7.2. Lo consulta
// JumpResetV2 para no saltar dentro de la ventana.
bool IsServerBlocking() { return s_packetBlock; }

// Arranca el bloqueo por el camino que NO frena el movimiento del cliente.
//
// Con RMB real el CLIENTE entra en estado "using item" y `EntityPlayerSP
// .onLivingUpdate` multiplica el movimiento por 0.2 mientras dure: eso es lo que
// se siente como "si bloqueo mucho tiempo no puedo acercarme al enemigo". El
// camino del JAR (C08 a mano con `SendUseItemBlock`) bloquea SOLO en el
// servidor: misma reduccion de dano, cero freno local. Si la reflexion del C08
// no resuelve (jar ofuscado) se cae al RMB de siempre.
//
// SOLO SI `Server-side block` ESTA ACTIVO (default OFF). El C08 es evidencia
// server-side, no un paquete escondido: el servidor predice el freno de "using
// item" (movementInput * 0.2) y, si no frenas, la discrepancia es un flag de
// NoSlow/Simulation (la misma senal que mide el modo Lag, §8.4 del spec). Con RMB
// real el cliente SI frena y esa senal es cero; el coste es velocidad.
//
// Si el usuario YA esta bloqueando de verdad (RMB + using item) no se manda
// nada: su bloqueo ya cubre el server-side y un C08 extra reiniciaria su uso.
// Devuelve true si el modulo tiene un bloqueo vivo (propio o del usuario).
static bool StartBlock(const Settings& s) {
  if (RButtonDown() && JNI::IsUsingItem()) return false;  // bloqueo del usuario: no tocar
  if (s.blockHitV3ServerSide && JNI::SendUseItemBlock()) {
    s_packetBlock = true;   // bloqueo 100 % server-side (mecanica del Vape)
    return true;
  }
  SendRightDown();
  s_packetBlock = false;
  return true;
}

void Update(const Settings& s) {
  if (!s.blockHitV3Enabled || s.menuOpen || JNI::IsInGui()) {
    Stop(s);
    return;
  }

  // Allowed Items: espadas, comida, pociones (Vape 4.21)
  bool itemAllowed = false;
  if (s.blockHitV3OnlySword && JNI::IsHoldingSword()) itemAllowed = true;
  if (s.blockHitV3AllowFood && JNI::IsHoldingFood()) itemAllowed = true;
  if (s.blockHitV3AllowPotions && JNI::IsHoldingPotion()) itemAllowed = true;
  if (!s.blockHitV3OnlySword && !s.blockHitV3AllowFood && !s.blockHitV3AllowPotions) itemAllowed = true;
  if (!itemAllowed) {
    Stop(s);
    return;
  }

  // Require Mouse Down: requiere estar atacando (LMB físico)
  const bool ldown = LButtonDown();
  if (s.blockHitV3RequireMouseDown && !ldown) {
    Stop(s);
    return;
  }

  // Require Block Down: en modo manual, o si la opción está activa, requiere RMB físico
  const bool rdown = RButtonDown();
  if (s.blockHitV3RequireBlockDown && !rdown) {
    Stop(s);
    return;
  }

  // Target Check: distancia y ángulo hacia el rival
  double tx = 0.0, ty = 0.0, tz = 0.0;
  if (!ChestTarget(s.blockHitV3TargetDistance, s.blockHitV3TargetAngle, tx, ty, tz)) {
    if (s.blockHitV3Mode != 0) { // Auto/Predict: sin objetivo no hay nada que bloquear
      Stop(s);
      return;
    }
  }

  ULONGLONG now = GetTickCount64();

  // Control Claims: ceder si un módulo prioritario (AutoGap, AutoRod) reclama SecondaryAction
  if (Util::ControlClaims::Get().IsClaimedByOther(Util::ClaimType::SecondaryAction, "BlockHitV3")) {
    Stop(s);
    return;
  }

  // -------------------------------------------------------------------------
  // ATAQUE REAL (2026-09-23) - requerido por TODOS los modos automaticos
  // -------------------------------------------------------------------------
  // Sintoma reportado: "BlockHitV3 se activa incluso cuando no estoy golpeando a
  // un enemigo y me termina ralentizando cuando intento acercarme al enemigo".
  //
  // CAUSA REAL: los modos Predict y Lag se conformaban con estar EN RANGO y que
  // el rival tuviera `hurtTime` (aunque el golpe NO fuera nuestro: lo pudo haber
  // hecho otro jugador) o con que nosotros tuvieramos `hurtTime` (aunque fuera
  // por dano de caida, fuego, veneno...). Bloquear con la espada deja el
  // movementInput al 20 % (el juego aplica el freno de "using item" de 1.8), asi
  // que un bloqueo preventivo MIENTRAS te acercas te frena justo en la
  // aproximacion: el peor momento posible, y ademas es RMB gratis que no aporta
  // nada porque el rival todavia no esta atacando.
  //
  // El JAR solo bloquea cuando el intercambio existe de verdad. Aqui se exige el
  // mismo conjunto de disparadores, todos de ataque valido:
  //   - landed  : el hurtTime del rival ARRANCA (o ACABA de arrancar) mientras mi
  //               mira esta sobre una entidad en rango => el golpe es mio.
  //   - incoming: el rival esta ejecutando la animacion de ataque (su swing) =>
  //               bloqueo defensivo, que es justo cuando aporta.
  //   - traded  : tengo hurtTime Y hay rival en rango (no vale caerse).
  //
  // DOS CORRECCIONES (2026-09-26):
  //  1) `landed` solo miraba el FLANCO (`hurtTime` de 0 a >0). En un combo real
  //     los golpes entran cada 10-13 ticks, asi que el `hurtTime` del rival
  //     NUNCA vuelve a 0 entre golpes y el flanco no se dispara: pasado el PRIMER
  //     golpe del intercambio `landed` dejaba de ser cierto y el modo Auto se
  //     quedaba mudo justo cuando mas se pelea (el bloqueo solo podia salir por
  //     `traded`/`incoming`). Eso es lo que se veia como "a veces bloquea y a
  //     veces no" en el mismo combo. Ahora tambien cuenta el golpe RECIEN
  //     aplicado (`targetHurt >= 9` = el tick del impacto y el siguiente, mismo
  //     criterio que usa JumpResetV2 para "dano fresco").
  //  2) `realAttack` exigia `ldown` SIEMPRE, asi que "Require mouse down"
  //     apagado no cambiaba absolutamente nada (ajuste muerto: el modulo seguia
  //     necesitando el clic fisico). Ahora el clic solo se exige si el ajuste
  //     esta activo; cuando lo esta ya se ha salido mas arriba, asi que el
  //     comportamiento con el default (ajuste ON) es identico.
  int targetHurt = 0;
  const bool hasTargetHurt = JNI::GetTargetHurtTime(s.blockHitV3TargetDistance, targetHurt);
  const bool targetHurtFresh = hasTargetHurt && targetHurt >= 9;   // impacto de este tick
  const bool targetDamaged = hasTargetHurt && targetHurt > 0 &&
                             (s_lastTargetHurt == 0 || targetHurtFresh);
  s_lastTargetHurt = targetHurt;
  int swingProgress = 0;
  const bool incoming = JNI::GetTargetSwing(s.blockHitV3TargetDistance,
                                            s.blockHitV3TargetAngle, swingProgress) &&
                        swingProgress > 0;
  const bool landed = targetDamaged && JNI::IsLookingAtEntity();
  const bool traded = JNI::GetHurtTime() > 0 && hasTargetHurt;
  const bool realAttack = (landed || incoming || traded) &&
                          (s.blockHitV3RequireMouseDown ? ldown : true);

  if (s.blockHitV3Mode == 0) {
    // --- Modo Manual (Vape 4.21) ---
    // El usuario mantiene RMB para cubrirse. Al presionar LMB para golpear, se suelta
    // el bloqueo momentáneamente durante el swing para que el ataque C02 se registre sin
    // ralentización de bloqueo ni retraso de 1.8.9, y se rebloquea inmediatamente.
    if (rdown) {
      if (ldown && s_blocking) {
        // Soltar el bloqueo para que el ataque C02 entre sin el freno de 1.8.
        // ANTES se hacia `SendRightUp()` a pelo: sin liberar el reclamo de
        // ControlClaims y sin marcar el fin del bloqueo, el reclamo seguia vivo
        // hasta su timeout (250 ms) y durante ese rato los demas modulos de
        // accion secundaria (AutoBlock, Auto, BridgeAssist) cedian el paso a un
        // bloqueo que YA no existia -> se veia como "bloquear/desbloquear se
        // queda pegado" al encadenar golpes con RMB pulsado.
        Stop(s);
        s_nextBlock = now + (ULONGLONG)s.blockHitV3Duration;
      } else if (!s_blocking && now >= s_nextBlock) {
        Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "BlockHitV3", Util::ClaimPriority::Normal);
        SendRightDown();
        s_blocking = true;
      }
    } else {
      Stop(s);
    }
  } else if (s.blockHitV3Mode == 2) {
    // --- Modo Predict (Vape 4.21) ---
    // "Predicts incoming attacks and initiates block hits in advance": el
    // disparador es el SWING del rival, no nuestro clic. Reaccionar al dano llega
    // siempre un tick tarde (el S19 ya trae el golpe hecho), asi que el unico
    // momento en el que bloquear sirve de verdad es ANTES: en cuanto el rival
    // empieza la animacion de ataque dentro de distancia/angulo se levanta el
    // bloqueo y se mantiene "Block duration" ms, que cubre el tick del impacto.
    // Se respeta "Delay between blocks" para no dejar RMB pulsado: bloquear de
    // forma permanente con la espada frena el movimiento y es lo que mas canta.
    if (!s_blocking && incoming && realAttack && now >= s_nextBlock) {
      // Predict es el modo donde el freno dolia mas: con RMB el cliente iba al
      // 20 % justo mientras te acercas. Con `Server-side block` activo,
      // StartBlock manda el C08 a mano (bloqueo real server-side, sin freno
      // local); con el default (OFF) bloquea con RMB, como el original.
      // El reclamo del control va DESPUES de arrancar: si StartBlock no bloquea
      // (el usuario ya esta bloqueando de verdad) no se deja el Secundario
      // reclamado 250 ms, que haria ceder a AutoBlock/AutoGap sin motivo.
      if (!StartBlock(s)) return;
      Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "BlockHitV3", Util::ClaimPriority::Normal);
      s_blocking = true;
      s_blockUntil = now + (ULONGLONG)s.blockHitV3Duration;
      // "Delay between blocks" se cuenta DESDE EL FIN DEL BLOQUEO (igual que en
      // el modo Lag, que usa windowMs + delay). Antes era `now + delay`, o sea
      // desde el INICIO: con Duration > Delay (el caso normal, p.ej. 300/100) el
      // ajuste no llegaba a morder nunca y dos bloqueos podian encadenarse sin
      // hueco -> RMB pulsado de forma casi permanente y el freno de "using item"
      // siempre encima.
      s_nextBlock = s_blockUntil + (ULONGLONG)s.blockHitV3Delay;
    }
    if (s_blocking && now >= s_blockUntil) Stop(s);
  } else if (s.blockHitV3Mode == 3) {
    // --- Modo Lag (Vape 4.21, mecanismo verificado en su bytecode) ----------
    // Como lo hace el Vape (clase gg/vape/module/combat/BlockHit.class extraida
    // del Vape421Native.dll): su BlockHit CANCELA todo paquete saliente
    // C07PacketPlayerDigging RELEASE_USE_ITEM mientras llevas espada/comida/
    // pocion, o sea que el SERVIDOR nunca ve que sueltas el bloqueo y sigue
    // reduciendo dano aunque en el cliente ya no estes bloqueando ("makes you
    // block for longer serverside", guia oficial del foro de Vape). Su motor de
    // lag (gg/vape/module/world/fakelag/LegacyFakeLagCombatPacketQueueMode)
    // arranca SOLO al enviar un ATAQUE contra una entidad viva y con el hurtTime
    // del rival dentro de la ventana que va a entrar:
    //     hurtTime > 0 && hurtTime <= ceil(delay / 50)
    // y usa `delay + rand(0..100) ms` como ventana.
    //
    // Aqui se reproduce SIN interceptar paquetes (no tenemos ese primitivo): se
    // manda el C08 a mano con SendUseItemBlock() y el estado del CLIENTE no se
    // toca, asi que el juego nunca genera su propio C07 y el servidor queda
    // bloqueado hasta que lo cerremos con SendReleaseUse(). Mismo efecto y mismo
    // perfil de riesgo que el original.
    //
    // POR QUE EL ORIGINAL NO FLAGUEA (las 3 claves, copiadas tal cual):
    //  1) Solo bloquea cuando SIRVE: rival dentro de Target distance/angle y
    //     golpe inminente o intercambio real. La propia guia lo dice: "won't
    //     block when it isn't useful, such as if someone is running away
    //     from/not facing you". Un bloqueo largo al azar es lo que delata.
    //  2) El delay esta ACOTADO y es aleatorio dentro de un rango (no periodico).
    //     La senal que mide un anticheat es la duracion del bloqueo server-side:
    //     en el foro, ">50ms flags autoblock" en un mod cliente de Hypixel, y
    //     100 ms es el techo recomendado para closet (150+ para semi-blatant).
    //  3) El intervalo entre bloqueos respeta "Delay between blocks" y la ventana
    //     lleva el +rand del Vape, asi que dos huecos nunca son identicos.
    if (s_packetBlock && s_blockStart != 0 && now - s_blockStart > 1000) {
      Stop(s);   // red de seguridad: nunca dejar al servidor bloqueado sin limite
      return;
    }
    const int lagExtra = (int)Random::Float(s.blockHitV3LagMin,
                                            (std::max)(s.blockHitV3LagMin, s.blockHitV3LagMax));
    const int windowMs = (int)s.blockHitV3Duration + lagExtra;
    const int windowTicks = (int)ceil((double)windowMs / 50.0);
    const bool vulnerable = hasTargetHurt && targetHurt > 0 && targetHurt <= windowTicks;
    const bool useful = realAttack && (vulnerable || incoming || traded);

    if (!s_blocking) {
      if (!useful || now < s_nextBlock) return;
      // "Ignore manual block" apagado: si ya estas bloqueando con RMB de verdad,
      // el bloqueo es tuyo y no se manda un C08 extra (evita doble estado).
      if (!s.blockHitV3IgnoreManualBlock && rdown) return;
      Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "BlockHitV3", Util::ClaimPriority::Normal);
      if (JNI::SendUseItemBlock()) {
        s_packetBlock = true;   // bloqueo 100 % server-side (mecanica del Vape)
      } else {
        // Sin reflexion del C08 (jar ofuscado): se cae al bloqueo normal por RMB.
        SendRightDown();
        s_packetBlock = false;
      }
      s_blocking = true;
      s_blockStart = now;
      s_blockUntil = now + (ULONGLONG)windowMs;
      s_nextBlock = now + (ULONGLONG)windowMs + (ULONGLONG)s.blockHitV3Delay;
    } else if (now >= s_blockUntil) {
      Stop(s);
    }
  } else {
    // --- Modo Auto / Automatic (Vape 4.21) ---
    // Bloqueo automatico mientras el intercambio existe. Disparadores (union):
    //   landed  : acabo de conectar (el rival entra en hurtTime con mi mira encima).
    //   traded  : me han dado y hay rival en rango.
    //   incoming: el rival esta ejecutando su swing DENTRO de distancia/angulo.
    //
    // `incoming` es el unico PREDICTIVO y el que de verdad reduce dano: el C02 del
    // rival llega al servidor 1-2 ticks despues del inicio de su animacion, asi
    // que bloqueando desde el swing el bloqueo ya esta vivo cuando el golpe se
    // resuelve. Antes el modo Auto NO lo usaba (`landed || traded` son ambos
    // reactivos): el bloqueo salia despues del impacto, que es exactamente lo que
    // se siente como "no bloquea tan bien". Por eso, cuando el disparo es
    // `incoming`, la ventana se estira a 2 ticks como minimo: 45 ms (1 tick)
    // pueden quedarse cortos y el impacto entraria justo al cerrar el bloqueo.
    const bool predictive = incoming && !landed && !traded;
    const ULONGLONG windowMs = (ULONGLONG)(predictive
        ? (std::max)(s.blockHitV3Duration, 100.0f)
        : s.blockHitV3Duration);
    if (!s_blocking && realAttack && now >= s_nextBlock) {
      // Bloqueo: `Server-side block` (default OFF) usa el C08 a mano y no frena
      // la aproximacion; apagado, StartBlock bloquea con RMB como el original.
      // (Reclamo del control DESPUES de arrancar, ver el modo Predict.)
      if (!StartBlock(s)) return;
      Util::ControlClaims::Get().TryClaim(Util::ClaimType::SecondaryAction, "BlockHitV3", Util::ClaimPriority::Normal);
      s_blocking = true;
      s_blockUntil = now + windowMs;
      // Igual que en Predict/Lag: el delay se cuenta desde el FIN del bloqueo
      // (ver el comentario del modo Predict).
      s_nextBlock = s_blockUntil + (ULONGLONG)s.blockHitV3Delay;
    }

    if (s_blocking && now >= s_blockUntil) {
      Stop(s);
    }
  }
}
} // namespace BlockHitV3

// ---------------------------------------------------------------------------
// JumpResetV2 (Spec Vape V4.21 VelocityPacketReceiveMode Engine:
// Chance + Accuracy + Water Check + Only When Targeting + Ground Only + Movement Factor)
//
// CAUSA REAL de las alertas (2026-09-23: "Grim > failed Simulation / AntiKB"):
// el reset se hacia ESCRIBIENDO la fisica del jugador:
//     SetMotion(mx * factor, 0.42, mz * factor)
//  1) `motionY = 0.42` es el salto, pero puesto a mano: la tecla de salto nunca
//     se pulsa y el cliente queda con una velocidad vertical que su propio
//     tick no justifica -> el servidor predice otra cosa y salta Simulation.
//  2) Escalar motionX/Z es reducir el knockback recibido -> AntiKB. Con el
//     factor por defecto (1.0) el propio salto artificial ya bastaba para
//     descuadrar la prediccion.
//  3) Se hacia desde el hilo de modulos (~500 Hz) sin mirar el tick, asi que
//     podia aplicarse varias veces dentro del mismo tick o a mitad de tick.
//
// Arreglo: se pulsa la TECLA DE SALTO de verdad (como el JumpReset del JAR),
// una sola vez por tick de juego, y se suelta al tick siguiente. El salto es
// entonces 100% vanilla (impulso + boost de sprint calculados por el cliente
// en su tick), que es justo la mecanica que reduce el KB sin inventar fisica.
// El escalado de motionX/Z queda como opcion EXPLICITA: solo se aplica si el
// usuario mueve "Movement factor" fuera de 1.0 (1.0 = sin tocar la fisica).
//
// TIMING (2026-09-23, 2º reporte: "en vez de saltar bien salta a lo pendejo"):
// el motor se llama VelocityPacketReceiveMode, o sea que el disparo real es el
// PAQUETE de velocidad. La version anterior esperaba al flanco de hurtTime con
// una puerta de 45 ms, asi que el salto podia caer 1-2 ticks DESPUES del KB: no
// reseteaba nada y encima era un salto raro para el servidor. Ahora el evento de
// dano se arma con el S19 (hurtTime) o con el propio S12 (detectado por el salto
// de motionX/Z entre muestras de 4 ms) y se dispara UNA vez por golpe, en cuanto
// aparece el primer indicio: la tecla queda pulsada antes del tick siguiente, que
// es el MISMO tick en el que el KB entra en juego.
// Ademas no se salta con un item en uso (bloqueo/comida/pocion): ahi el servidor
// predice el movimiento frenado y el impulso del salto no lo esta (flags NoSlow +
// Simulation de Grim).
// ---------------------------------------------------------------------------
namespace JumpResetV2 {
static int s_prevHurt = 0;
static bool s_pendingJump = false;
static ULONGLONG s_jumpTime = 0;
static int s_jumpReleaseTick = -1; // tick en el que hay que soltar la tecla
static bool s_jumpHeld = false;
static ULONGLONG s_lastJumpAt = 0; // refractario entre resets (150 ms)
static ULONGLONG s_nextStep = 0;   // puerta de muestreo fino (4 ms)
// --- Deteccion del evento de dano / paquete de velocidad ----------------------
// El JAR de Vape 4.21 se llama "VelocityPacketReceiveMode": su disparo es el
// PAQUETE de velocidad (S12), no un sondeo por tick. Sin interceptor se detecta
// por su efecto (salto de motionX/Z entre dos muestras) y/o por el flanco de
// hurtTime (S19). El evento se ARMA con el dano y se dispara UNA vez.
static double s_pmx = 0.0, s_pmz = 0.0, s_pmy = 0.0;   // motion del ultimo muestreo
static bool s_haveMotion = false;
static bool s_eventArmed = false;         // hay un dano sin resolver
static bool s_eventFired = false;         // ya se salto por ese dano
static int s_eventTick = -1;              // tick en el que se detecto el dano
// Cadencia de muestreo (ms) y umbral del "salto de motion" que delata un KB.
// El ruido entre ticks (friccion/gravedad) no llega a 0.05 bloques/tick; un KB
// real mete 0.1-1.5 de golpe (mismo orden que el Min KB del JumpReset del JAR).
static constexpr ULONGLONG kJumpResetSampleMs = 4;
static constexpr double kKbDeltaMin = 0.1;

// Pulsa la tecla de salto (salto vanilla, sin escribir motionY) y programa el
// soltado para el tick siguiente: una pulsacion humana de 1 tick.
static void PressJump() {
  JNI::SetJumpKey(true);
  s_jumpHeld = true;
  const int ticks = JNI::GetLocalTicks();
  s_jumpReleaseTick = (ticks >= 0) ? ticks + 1 : -1;
}

static void ReleaseJumpIfDue() {
  if (!s_jumpHeld) return;
  const int ticks = JNI::GetLocalTicks();
  if (s_jumpReleaseTick >= 0 && ticks >= 0 && ticks < s_jumpReleaseTick) return;
  // Devolver la tecla a lo que tiene el teclado fisico (Save Moves del JAR):
  // si el usuario la tiene pulsada, no se le quita.
  const int phys = JNI::BoundKeyPhysicalState("keyBindJump", "field_74314_A");
  JNI::SetJumpKey(phys > 0);
  s_jumpHeld = false;
  s_jumpReleaseTick = -1;
}

// Salto del reset: tecla de salto real (vanilla). NO se escribe motionY (eso era
// el bug de Simulation): el salto lo calcula el tick del cliente. La reduccion
// del empuje va aparte, en ApplyKbReduction().
static void DoJump(const Settings& s) {
  (void)s;
  PressJump();
  s_lastJumpAt = GetTickCount64();
}

// Reduccion del retroceso: es lo que hace de verdad el Vape 4.21 cuando llega el
// S12 de nuestra entidad (`VelocityPacketReceiveMode#handleVelocityPacket` ->
// `motionX/Y/Z = paquete/8000`, y al confirmarse en el tick lo pone a 0 y salta).
// Se aplica el mismo primitivo, pero de forma gradual y en el MISMO instante en
// que el empuje entra en el motion del cliente (el detector de 4 ms), no un tick
// despues: asi el KB no llega a integrarse en el movimiento del tick.
//
//   keep = (1 - KB reduction) * Movement factor
//     KB reduction 100 % -> keep 0  = el original (no te empujan).
//     KB reduction   0 % -> no se toca la fisica (solo salta, comportamiento
//                          anterior con Movement factor = 1).
//     Movement factor 1  -> no altera la cuenta (compatibilidad con configs viejas).
//
// RIESGO ASUMIDO Y EXPLICITO: esto es un ANTI-KNOCKBACK. El S12 es evidencia
// server-side y el servidor SIMULA tu movimiento: por definicion no hay paquete
// que esconda el empuje que no aplicaste (mismo diagnostico que la cabecera de
// este modulo). Por eso el default es 0 % y por eso, cuando se usa, se escribe el
// motion UNA sola vez por tick de juego (`GetLocalTicks`): el hilo de modulos
// itera a ~500 Hz y editar la fisica varias veces dentro del mismo tick era el
// punto 3 del bug de 2026-09-23 ("Grim > failed Simulation").
static void ApplyKbReduction(const Settings& s) {
  const float keep = ((100.0f - s.jumpResetV2KbReduction) / 100.0f) *
                     s.jumpResetV2MovementFactor;
  if (keep >= 0.999f) return;   // nada que reducir: no se toca el motion
  const int tick = JNI::GetLocalTicks();
  static int appliedTick = -1;
  if (tick >= 0) {
    if (tick == appliedTick) return;  // una edicion por tick, como el propio juego
    appliedTick = tick;
  }
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  JNI::SetMotion(mx * keep, my, mz * keep);
}

// Jump Boost activo (Vape: `player.i(PotionRegistry.Z)`). En 1.8 el efecto es el
// id 8. Con el activo el JAR NO resetea: el salto ya es alto y el reset no aporta
// nada al combo, solo suma un salto raro. El efecto no cambia mas rapido que unos
// cientos de ms, asi que se cachea y no se machaca JNI en cada iteracion.
static bool HasJumpBoost() {
  static ULONGLONG nextRead = 0;
  static bool cached = false;
  const ULONGLONG now = GetTickCount64();
  if (now >= nextRead) {
    nextRead = now + 500;
    std::vector<int> ids;
    cached = JNI::GetActivePotionIds(ids) &&
             std::find(ids.begin(), ids.end(), 8) != ids.end();
  }
  return cached;
}

// Gate del trigger. Devuelve:
//   0 = NO consumido: el evento sigue armado y la ventana de dano puede reabrirse
//       (mismos `return false` que antes).
//   1 = consumido SIN salto: la tirada de probabilidad fallo o el momento no
//       sirve (ya subiendo, refractario, jump boost). Una tirada por golpe, como
//       en el JAR: no una por iteracion del bucle de 500 Hz.
//   2 = consumido CON salto programado (inmediato o con micro-retraso humano).
//
// `kbEvent` indica que el disparo fue el PROPIO paquete de velocidad (el empuje
// acaba de entrar en el motion). Solo entonces se aplica la reduccion: si el
// disparo viene del S19 (hurtTime) el empuje todavia no esta en la fisica, y
// tocar el motion ahi solo recortaria movimiento legitimo.
static int TryFire(const Settings& s, bool kbEvent) {
  // Water Check (Vape 4.21): no saltar si estamos en agua
  if (s.jumpResetV2WaterCheck && JNI::IsInWater()) return 0;
  // Ground Only: debe estar estrictamente en suelo para absorber el KB
  if (s.jumpResetV2GroundOnly && !JNI::IsOnGround()) return 0;
  // Con un ITEM EN USO (bloqueo con espada, comida, pocion, arco) no se salta.
  // El servidor predice el movimiento frenado por el uso del item
  // (movementInput * 0.2) y el impulso del salto NO esta frenado: saltar en ese
  // estado es el escenario tipico de los flags NoSlow + Simulation de Grim
  // ("failed NoSlow x0.0" de la captura). Y no aporta nada: con el freno de uso,
  // el KB se aplica igual.
  if (JNI::IsUsingItem()) return 0;
  // Bloqueo SOLO server-side del BlockHitV3 (modo Lag): el servidor cree que
  // estas bloqueando aunque el cliente no lo sepa, asi que `IsUsingItem()` no lo
  // detecta. Es el MISMO escenario NoSlow/Simulation: el servidor espera el
  // movimiento frenado al 20 % y el impulso del salto no esta frenado. El reset
  // se deja sin consumir (la ventana del Lag es de 1-2 ticks), asi que si el
  // intercambio sigue abierto el salto sale en cuanto se cierra el bloqueo.
  if (BlockHitV3::IsServerBlocking()) return 0;
  // Jump Boost (Vape): con el efecto activo el JAR no resetea. Consumido: el
  // salto no aporta y reintentarlo dentro del mismo golpe no cambia nada.
  if (s.jumpResetV2JumpBoostCheck && HasJumpBoost()) return 1;
  // Ya estamos SUBIENDO (salto en curso, motionY > 0 y sin suelo bajo los pies):
  // saltar otra vez no resetea nada, gasta el impulso y es el "salta a lo pendejo"
  // que se ve raro en las replays. Se consume el evento para no reintentarlo.
  double rmx = 0.0, rmy = 0.0, rmz = 0.0;
  if (JNI::GetMotion(rmx, rmy, rmz) && rmy > 0.02 && !JNI::IsOnGround()) return 1;
  // Refractario: dos reset seguidos en <150 ms solo pueden venir de la ventana de
  // dano parpadeando (multi-hit o trade), y ahi el segundo salto es basura.
  const ULONGLONG nowT = GetTickCount64();
  if (s_lastJumpAt != 0 && nowT - s_lastJumpAt < 150) return 1;
  // Only When Targeting (Vape 4.21): solo si estamos cara a cara
  if (s.jumpResetV2OnlyWhenTargeting) {
    double tx = 0.0, ty = 0.0, tz = 0.0;
    if (!ChestTarget(s.jumpResetV2TargetDistance, 70.0f, tx, ty, tz)) return 0;
  }
  if (Random::Float(0.0f, 100.0f) > s.jumpResetV2Chance) return 1;  // consumido
  // Reduccion del empuje: mismo instante que el JAR (cuando el S12 ya esta en el
  // motion y el tick todavia no lo ha integrado).
  if (kbEvent) ApplyKbReduction(s);
  if (Random::Float(0.0f, 100.0f) <= s.jumpResetV2Accuracy) {
    DoJump(s);                       // salto inmediato (tecla real, mismo tick)
  } else {
    // Micro-retraso humano: el salto tardio vale menos, pero mantiene la varianza
    s_pendingJump = true;
    s_jumpTime = GetTickCount64() + (ULONGLONG)Random::Int(30, 60);
  }
  return 2;
}

void Update(const Settings& s) {
  ReleaseJumpIfDue();   // el soltado del salto va SIEMPRE, aunque el modulo se apague

  if (!s.jumpResetV2Enabled || s.menuOpen || JNI::IsInGui()) {
    s_pendingJump = false;
    s_eventArmed = false;
    s_eventFired = false;
    s_haveMotion = false;
    return;
  }

  // Muestreo fino: el motor del JAR es "VelocityPacketReceiveMode", o sea
  // reaccionar AL PAQUETE de velocidad. Cuanto antes se pulse la tecla, antes la
  // aplica el juego: si se pulsa dentro del tick en el que llega el KB, el salto
  // cae en el MISMO tick en el que el KB entra en juego (reset real) en vez de
  // 1-2 ticks despues, que es un salto inutil y ademas sospechoso.
  // (Antes habia una puerta de 45 ms; 4 ms deja el coste JNI en el mismo orden
  // que otros modulos de combate y el timing queda dentro del tick de sobra.)
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;
  s_nextStep = now + kJumpResetSampleMs;
  const int ticks = JNI::GetLocalTicks();

  const int hurt = JNI::GetHurtTime();

  // (1) Nuevo daño: hurtTime sube (S19 de estado) o entra en la ventana 9-10
  //     desde abajo. Se ARMA el evento y se deja sin disparar.
  const bool newDamage = (hurt > s_prevHurt) ||
                         ((hurt == 9 || hurt == 10) && s_prevHurt < 9);
  if (newDamage) {
    s_eventArmed = true;
    s_eventFired = false;
    s_eventTick = ticks;
    // Base del detector de KB: el motion justo antes del golpe.
    double bmx = 0.0, bmy = 0.0, bmz = 0.0;
    if (JNI::GetMotion(bmx, bmy, bmz)) { s_pmx = bmx; s_pmz = bmz; s_haveMotion = true; }
  }
  if (hurt == 0 && s_prevHurt == 0) {   // la ventana de daño se cerro
    s_eventArmed = false;
    s_eventFired = false;
  }
  s_prevHurt = hurt;

  // (2) Paquete de velocidad de NUESTRA entidad detectado por su efecto: un KB
  //     mete 0.1-1.5 bloques/tick de motionX/Z de golpe, mientras que el ruido
  //     entre ticks (friccion/gravedad) no llega a 0.05. Es el camino mas
  //     temprano y no necesita interceptor de paquetes.
  bool kbEvent = false;
  double kbMag = 0.0;                 // magnitud del salto de motion (empuje)
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (JNI::GetMotion(mx, my, mz)) {
    if (s_haveMotion) {
      const double dx = mx - s_pmx, dz = mz - s_pmz, dy = my - s_pmy;
      kbMag = sqrt(dx * dx + dz * dz);
      // Vape `unsuitableVelocity`: `(motionX == 0 && motionZ == 0) || motionY < 0`
      // sobre el paquete. Aqui el paquete no se ve, asi que el equivalente son los
      // deltas: un empuje puramente vertical hacia abajo (o nulo) no es un golpe
      // que se pueda resetear, y con el (tolerancia de gravedad -0.02) no se
      // descartan los KBs normales, que llegan con motionY positivo.
      const bool unsuitable = (fabs(dx) < 1e-4 && fabs(dz) < 1e-4) || dy < -0.02;
      kbEvent = (kbMag >= kKbDeltaMin) && !unsuitable;
    }
    s_pmx = mx;
    s_pmz = mz;
    s_pmy = my;
    s_haveMotion = true;
  }

  // (3) Disparo: el primer indicio del golpe (S19 o S12), UNA vez por evento y
  //     solo si es fresco (<= 2 ticks). El resto de puertas vive en TryFire.
  if (s_eventArmed && !s_eventFired && (newDamage || kbEvent)) {
    const bool fresh = (ticks < 0 || s_eventTick < 0 || (ticks - s_eventTick) <= 2);
    // Min KB (Vape 4.21): cuando el indicio es el propio PAQUETE de velocidad, el
    // empuje tiene que superar el umbral configurado para que el salto aporte algo
    // (golpes de raspón/empujones de mob no se resetean con un salto). Con el S19
    // (hurtTime) no se exige: ese camino ya confirma el daño y es el que permite
    // saltar en el MISMO tick en que entra el KB.
    const bool kbOk = (kbMag >= (double)s.jumpResetV2MinKb);
    if (fresh && (newDamage || (kbEvent && kbOk))) {
      // 0 = sigue sin resolverse (agua/suelo/item/server-block/targeting): el
      // evento queda armado para el siguiente indicio dentro de la misma ventana.
      if (TryFire(s, kbEvent) != 0) s_eventFired = true;
    }
  }

  // Salto programado (Accuracy < 100).
  if (s_pendingJump && now >= s_jumpTime) {
    s_pendingJump = false;
    if (!s.jumpResetV2GroundOnly || JNI::IsOnGround()) DoJump(s);
  }
}
} // namespace JumpResetV2

// ---------------------------------------------------------------------------
// Triggerbot (Spec Vape 4.21: Mouse-over delay + Air Crits + Extra Delay ticks + Weapons only)
// ---------------------------------------------------------------------------
namespace Triggerbot {
static ULONGLONG s_lookingSince = 0;
static ULONGLONG s_nextClick = 0;
static ULONGLONG s_resWindowAt = 0;      // cuando se abrio la ventana de dano del rival
static int s_prevSelfHurt = 0;           // flanco de dano propio (Select first hit)
static bool s_waitingFirstHit = false;
static ULONGLONG s_selectAt = 0;
static bool s_earlyRolled = false;       // Early hit chance: tirada 1 vez por turno
static int s_earlyTicks = 0;             // ticks de adelanto de este turno (0 = ninguno)

// Umbral de invulnerabilidad por debajo del cual el golpe ENTRA (vanilla 1.8,
// `EntityLivingBase.attackEntityFrom`: descarta el golpe mientras
// `hurtResistantTime > maxHurtResistantTime / 2`, o sea > 10 de 20). Es el
// "attack cooldown" que el JAR consulta con `AttackCooldownUtil.isAttackReady`:
// clickear por encima de ese umbral es el clic que el servidor tira a la basura
// (causa de "el triggerbot clickea pero no pega").
constexpr int kVanillaResLimit = 10;

void Update(const Settings& s) {
  if (!s.triggerbotEnabled || s.menuOpen || JNI::IsInGui()) {
    s_lookingSince = 0;
    // El estado de selección y de turno no sobrevive a un apagado: si no, al
    // reactivar el modulo seguiria "esperando a que te golpeen" del turno viejo.
    s_waitingFirstHit = false;
    s_earlyRolled = false;
    s_earlyTicks = 0;
    s_resWindowAt = 0;
    return;
  }

  // Comprobar si requiere mantener clic izquierdo (closet mode)
  if (s.triggerbotRequireMouseDown && !LButtonDown()) {
    s_lookingSince = 0;
    return;
  }

  // Filtro de armas: solo espada o hacha
  if (s.triggerbotWeaponsOnly && !JNI::IsHoldingSwordAxe()) {
    s_lookingSince = 0;
    return;
  }

  ULONGLONG now = GetTickCount64();

  // Mirando a una entidad
  if (!JNI::IsLookingAtEntity()) {
    s_lookingSince = 0;
    return;
  }

  if (s_lookingSince == 0) {
    s_lookingSince = now;
  }

  // Mouse over delay (simulación de reacción humana)
  if (now - s_lookingSince < (ULONGLONG)s.triggerbotDelay) {
    return;
  }

  // Cooldown de clics entre ataques
  if (now < s_nextClick) {
    return;
  }

  // Early hit chance (Vape 4.21): el JAR sortea los ticks de adelanto UNA vez
  // por turno (al pulsar) y son `2 + nextInt(2)`. Aqui el turno es el hueco de
  // `s_nextClick`, asi que la tirada se guarda hasta que el clic sale: tirar
  // por iteracion a ~500 Hz convertiria un 20 % en un 100 % (la misma trampa
  // que ya se corrigio en Reach).
  if (!s_earlyRolled) {
    s_earlyRolled = true;
    s_earlyTicks = (s.triggerbotEarlyHitChance > 0.0f &&
                    Random::Float(0.0f, 100.0f) < s.triggerbotEarlyHitChance)
                       ? (2 + Random::Int(0, 1)) : 0;
  }

  // Air Crits: si estamos en el aire, solo atacar en fase de caída (motionY <= 0)
  if (s.triggerbotAirCrits && !JNI::IsOnGround()) {
    double mx = 0.0, my = 0.0, mz = 0.0;
    if (JNI::GetMotion(mx, my, mz)) {
      if (my > 0.0) {
        // En ascenso de salto: esperar a descender para conectar golpe crítico garantizado
        return;
      }
    }
  }

  // Shield check (Vape 4.21): no atacar a quien esta bloqueando. En el JAR se
  // desactiva solo si su HitSwap lleva un hacha alternativa; nosotros no
  // tenemos HitSwap, asi que el check manda. Fail-open: si el puente no puede
  // describir al objetivo, no se bloquea el modulo.
  if (s.triggerbotShieldCheck) {
    bool tBlocking = false, tUsing = false;
    float tYaw = 0.0f;
    if (JNI::GetTargetInfo(4.5f, tBlocking, tYaw, tUsing) && (tBlocking || tUsing)) return;
  }

  // Select first hit (Vape 4.21): esperar a que el rival te golpee a TI antes de
  // disparar, con la gracia de 1 s de su `updateSelectGrace` (si en ese segundo
  // no llega el golpe se deja de esperar, en vez de quedarse mudo para siempre).
  // El premio es arrancar el trade con la iniciativa del hurtTime.
  const int selfHurt = JNI::GetHurtTime();
  if (s.triggerbotSelectFirstHit) {
    if (!s_waitingFirstHit) {
      s_waitingFirstHit = true;
      s_selectAt = now;
    } else if (selfHurt > 0 && s_prevSelfHurt <= 0) {
      s_waitingFirstHit = false;   // ya me golpeo: turno abierto
    } else if (now - s_selectAt > 1000) {
      s_waitingFirstHit = false;   // gracia agotada
    }
    if (s_waitingFirstHit) {
      s_prevSelfHurt = selfHurt;
      return;
    }
  }
  s_prevSelfHurt = selfHurt;

  // --- Gate de cooldown real (`AttackCooldownUtil.isAttackReady`) ------------
  // Antes el modulo gastaba el clic en cuanto la mira caia sobre el rival, sin
  // mirar si el servidor iba a descartarlo por invulnerabilidad. Ahora el clic
  // sale solo si el golpe puede entrar:
  //   Extra Delay < 0 -> adelanta |extra| ticks la ventana (early attack)
  //   Extra Delay > 0 -> espera esos ticks DESPUES de abrirse la ventana
  //   Early hit chance -> suma sus 2-3 ticks de adelanto a los turnos elegidos
  // Los dos ajustes son los del JAR ("Negative values will attack before
  // cooldown is complete"), pero medidos sobre hurtResistantTime, que es lo que
  // decide si el golpe entra, en vez de sobre hurtTime.
  int hurt = 0, res = 0;
  if (JNI::GetTargetCombat(4.5f, hurt, res)) {
    const int extra = (int)lroundf(s.triggerbotExtraDelay);
    int limit = kVanillaResLimit;
    if (extra < 0) limit += -extra;
    if (s_earlyTicks > 0) limit += s_earlyTicks;
    if (res > limit) {
      s_resWindowAt = 0;
      return;
    }
    if (extra > 0) {
      if (s_resWindowAt == 0) s_resWindowAt = now;
      if (now - s_resWindowAt < (ULONGLONG)(extra * 50)) return;
    } else if (s_resWindowAt == 0) {
      s_resWindowAt = now;
    }
  }

  // Miss chance (probabilidad estocástica de perdonar el ataque)
  if (s.triggerbotMissChance > 0.0f && Random::Float(0.0f, 100.0f) < s.triggerbotMissChance) {
    float cps = (s.triggerbotCps > 1.0f) ? s.triggerbotCps : 12.0f;
    float interval = 1000.0f / cps;
    interval = Random::Humanized(interval, interval * 0.15f);
    s_nextClick = now + (ULONGLONG)interval;
    return;
  }

  // Enviar clic
  INPUT in[2] = {};
  in[0].type = INPUT_MOUSE;
  in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
  in[0].mi.dwExtraInfo = MouseInput::Tag();
  in[1].type = INPUT_MOUSE;
  in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
  in[1].mi.dwExtraInfo = MouseInput::Tag();
  SendInput(2, in, sizeof(INPUT));

  MouseInput::NoteLeftClick();
  MouseInput::NoteInjectedLeftEvent(true);
  MouseInput::NoteInjectedLeftEvent(false);

  // El turno se cierra al disparar: el adelanto y el reloj de la ventana se
  // vuelven a sortear en el turno siguiente.
  s_earlyRolled = false;
  s_earlyTicks = 0;
  s_resWindowAt = 0;

  float cps = (s.triggerbotCps > 1.0f) ? s.triggerbotCps : 12.0f;
  float interval = 1000.0f / cps;
  interval = Random::Humanized(interval, interval * 0.15f);
  s_nextClick = now + (ULONGLONG)interval;
}
} // namespace Triggerbot

// ---------------------------------------------------------------------------
// Update maestro de combate
// ---------------------------------------------------------------------------
void Update(const Settings& s) {
  // Solo los 19 modulos de combate integrados desde Slinky.
  SlinkyCombat::Update(s);
}

} // namespace Modules::Combat
