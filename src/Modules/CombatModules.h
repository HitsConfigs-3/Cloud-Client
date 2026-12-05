#pragma once

struct Settings;

namespace Modules::Combat {

void Update(const Settings& s);

// --- Overlay de combate (hilo de modulos -> hilo de render) ----------------
// Caja wireframe para el Draw Advantage de Hitboxes: el modulo la publica al
// conectar un golpe y el HUD la dibuja proyectada hasta que expira.
struct AdvantageBox {
  bool active = false;
  double x = 0.0, y = 0.0, z = 0.0; // pies del objetivo al golpear
  float halfW = 0.5f;               // medio ancho expandido
  float height = 1.9f;              // alto expandido
  int colorIdx = 0;                 // 0=verde,1=rojo,2=azul,3=amarillo,4=blanco
  bool filled = false;              // Hitboxes > Filled (relleno translucido)
  unsigned long long untilMs = 0;   // expiracion (GetTickCount64)
  unsigned long long totalMs = 1;   // duracion para el fundido
};
void PushAdvantageBox(double x, double y, double z, float halfW, float height,
                      unsigned long long durationMs);
void PushAdvantageBoxColor(double x, double y, double z, float halfW, float height,
                           unsigned long long durationMs, int colorIdx);
// Variante con relleno (Hitboxes > Filled).
void PushAdvantageBoxStyled(double x, double y, double z, float halfW, float height,
                            unsigned long long durationMs, int colorIdx, bool filled);
AdvantageBox GetAdvantageBox();

// Anillo de cajas (2026-09-20). Antes habia UN solo slot y los modulos se
// pisaban entre si: en cuanto BackTrack dibuja la caja real + la estela de
// fantasmas del JAR, Hitboxes (que publica cada 250 ms) perdia la suya. Ahora
// hay kMaxAdvantageBoxes slots en round-robin y el HUD las pinta todas.
constexpr int kMaxAdvantageBoxes = 6;
int GetAdvantageBoxes(AdvantageBox* out, int maxCount);

// --- Diagnostico LeftClicker (panel HUD) -------------------------------------
// Snapshot del ultimo tick del modulo: muestra que puerta corto el tick y si
// el hilo de modulos sigue vivo. Solo se publica con "Diagnostico (HUD)" activo.
struct LeftClickerDebug {
  unsigned long long nowMs = 0, lastUpdateMs = 0;
  unsigned long long clicks = 0, lastClickAtMs = 0;
  int state = 0;          // 0=IDLE 1=HELD 2=RELEASED
  int style = 0, clickEvent = 0;
  float minCps = 0, maxCps = 0;
  bool menuOpen = false, focused = false, inGui = false, weaponOk = false;
  bool physSeen = false, physLeft = false, rDown = false;
  bool onlyWeapons = false, noBlocking = false, blockPause = false;
  bool breakBlocks = false, hittingBlock = false, noRising = false;
  bool hasTarget = false, lookingEntity = false;
  int hurt = 0;
  bool hitSelect = false, waitFirst = false, hitLater = false, tickGated = false;
  int blockedGate = 0;    // 0=paso, 1..14 = puerta que corto el tick
                          // (14 = AutoClickerV2 activo: un solo motor de clic)
};

// Submódulos individuales
namespace LeftClicker   { void Update(const Settings& s); LeftClickerDebug GetDebug(); }
namespace AutoClickerV2 { void Update(const Settings& s); }
namespace Velocity      { void Update(const Settings& s); }
namespace Reach         { void Update(const Settings& s); }
namespace Hitboxes      { void Update(const Settings& s); }
namespace AimAssist     { void Update(const Settings& s); }
namespace KillAura      { void Update(const Settings& s); bool IsActive(); }
namespace AutoBlock     { void Update(const Settings& s); }
namespace AntiFireball  { void Update(const Settings& s); }
namespace BackTrack     { void Update(const Settings& s); }
namespace HitSelect     { void Update(const Settings& s); }
namespace Piercing      { void Update(const Settings& s); }
namespace GhostHand     { void Update(const Settings& s); }
namespace Displace      { void Update(const Settings& s); }
namespace AttributeSwap { void Update(const Settings& s); }
namespace SprintReset   { void Update(const Settings& s); }
namespace AutoBurn      { void Update(const Settings& s); }
namespace AimBot        { void Update(const Settings& s); }
namespace AntiBots      { void Update(const Settings& s); }
namespace AutoArmor     { void Update(const Settings& s); }
namespace AutoGap       { void Update(const Settings& s); }
namespace AutoRod       { void Update(const Settings& s); }
namespace AutoWeapon    { void Update(const Settings& s); }
namespace BlockHit      { void Update(const Settings& s); }
namespace BlockHitV2    { void Update(const Settings& s); }
namespace BlockHitV3    { void Update(const Settings& s); bool IsServerBlocking(); }
namespace JumpResetV2   { void Update(const Settings& s); }
namespace ClickAssist   { void Update(const Settings& s); }
namespace ComboMode     { void Update(const Settings& s); }
namespace ComboStrafe   { void Update(const Settings& s); }
namespace Criticals     { void Update(const Settings& s); }
namespace DelayRemover  { void Update(const Settings& s); }
namespace FastBow       { void Update(const Settings& s); }
namespace Hitflick      { void Update(const Settings& s); }
namespace KBBoost       { void Update(const Settings& s); }
namespace KeepRange     { void Update(const Settings& s); }
namespace KnockbackDelay { void Update(const Settings& s); }
namespace MoreKB        { void Update(const Settings& s); }
namespace NoHitDelay    { void Update(const Settings& s); }
namespace Regen         { void Update(const Settings& s); }
namespace RodAimbot     { void Update(const Settings& s); }
namespace ShiftTap      { void Update(const Settings& s); }
namespace STap          { void Update(const Settings& s); }
namespace SuperKnockback { void Update(const Settings& s); }
namespace TargetStrafe  { void Update(const Settings& s); }
namespace ThrowAura     { void Update(const Settings& s); }
namespace TickBase      { void Update(const Settings& s); }
namespace WTap          { void Update(const Settings& s); }
namespace Triggerbot    { void Update(const Settings& s); }

} // namespace Modules::Combat
