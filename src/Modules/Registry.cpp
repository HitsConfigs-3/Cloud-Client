#include "Modules/Registry.h"
#include "Util/Config.h"
#include "Util/I18n.h"

namespace Modules {
namespace {

// ===========================================================================
// AJUSTES: COMBATE (18 Módulos)
// ===========================================================================
const SettingDefinition kLeftClickerSettings[] = {
  { T("CPS mínimo"), SettingKind::Float, nullptr, &Settings::minCps, nullptr, 1.0f, 60.0f, 1.0f, " cps" },
  { T("CPS máximo"), SettingKind::Float, nullptr, &Settings::maxCps, nullptr, 1.0f, 60.0f, 1.0f, " cps" },
  { "Estilo (0=Raven,1=Butterfly,2=SKid,3=Drag)", SettingKind::Integer, nullptr, nullptr, &Settings::leftClickerStyle, 0.0f, 3.0f, 1.0f, nullptr },
  { T("Jitter de mira"), SettingKind::Integer, nullptr, nullptr, &Settings::jitter, 0.0f, 3.0f, 1.0f, nullptr },
  { T("CPS adaptativo"), SettingKind::Boolean, &Settings::leftClickerAdaptive, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Hit Select", SettingKind::Boolean, &Settings::leftClickerHitSelect, nullptr, nullptr, 0, 0, 0, nullptr },
  { "HitSelect HurtTick", SettingKind::Float, nullptr, &Settings::leftClickerHurtTick, nullptr, 1.0f, 10.0f, 1.0f, " t" },
  { "Damage Cancel %", SettingKind::Float, nullptr, &Settings::leftClickerDamageCancel, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Esperar primer golpe"), SettingKind::Boolean, &Settings::leftClickerWaitFirst, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso primer golpe"), SettingKind::Float, nullptr, &Settings::leftClickerFirstDelay, nullptr, 50.0f, 2000.0f, 50.0f, " ms" },
  { T("No click bloqueando"), SettingKind::Boolean, &Settings::leftClickerNoBlocking, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Swing siempre", SettingKind::Boolean, &Settings::leftClickerAlwaysSwing, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::leftClickerOnlyWeapons, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("No interrumpir minería"), SettingKind::Boolean, &Settings::breakBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Comprobar inventario"), SettingKind::Boolean, &Settings::inventoryCheck, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Pausar al bloquear"), SettingKind::Boolean, &Settings::leftClickerBlockPause, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Evento de clic (0=Tick,1=Render)"), SettingKind::Integer, nullptr, nullptr, &Settings::leftClickerClickEvent, 0.0f, 1.0f, 1.0f, nullptr },
  { T("Golpear tarde en trades"), SettingKind::Boolean, &Settings::leftClickerHitLater, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso golpe tardío"), SettingKind::Float, nullptr, &Settings::leftClickerHitLaterDelay, nullptr, 20.0f, 500.0f, 10.0f, " ms" },
  { T("No clickear subiendo"), SettingKind::Boolean, &Settings::leftClickerNoRising, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Quitar delay de clic"), SettingKind::Boolean, &Settings::leftClickerResetDelay, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kAutoClickerV2Settings[] = {
  { T("CPS mínimo"), SettingKind::Float, nullptr, &Settings::autoClickerV2MinCPS, nullptr, 1.0f, 20.0f, 0.5f, " cps" },
  { T("CPS máximo"), SettingKind::Float, nullptr, &Settings::autoClickerV2MaxCPS, nullptr, 1.0f, 20.0f, 0.5f, " cps" },
  { "Randomization (0=Normal,1=Extra,2=Extra+)", SettingKind::Integer, nullptr, nullptr, &Settings::autoClickerV2Randomization, 0.0f, 2.0f, 1.0f, nullptr },
  { "Hold to Click", SettingKind::Boolean, &Settings::autoClickerV2HoldToClick, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Jitter", SettingKind::Float, nullptr, &Settings::autoClickerV2Jitter, nullptr, 0.0f, 5.0f, 0.1f, nullptr },
  { "Limit Items (Swords/Axes)", SettingKind::Boolean, &Settings::autoClickerV2LimitItems, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Inventory Fill (Shift)", SettingKind::Boolean, &Settings::autoClickerV2InventoryFill, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Trigger mode (Only Hovering)", SettingKind::Boolean, &Settings::autoClickerV2TriggerMode, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Hit select (Combo Engine)", SettingKind::Boolean, &Settings::autoClickerV2HitSelect, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Break blocks", SettingKind::Boolean, &Settings::autoClickerV2BreakBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Break blocks delay", SettingKind::Float, nullptr, &Settings::autoClickerV2BreakBlocksDelay, nullptr, 50.0f, 500.0f, 10.0f, " ms" },
  { "Break blocks whitelist (Tools)", SettingKind::Boolean, &Settings::autoClickerV2BreakBlocksWhitelist, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kVelocitySettings[] = {
  { "Horizontal", SettingKind::Float, nullptr, &Settings::velocityH, nullptr, 0.0f, 100.0f, 1.0f, " %" },
  { "Vertical", SettingKind::Float, nullptr, &Settings::velocityV, nullptr, 0.0f, 100.0f, 1.0f, " %" },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::velocityChance, nullptr, 0.0f, 100.0f, 1.0f, " %" },
  { T("Sólo al recibir daño"), SettingKind::Boolean, &Settings::velocityOnlyHurt, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Jump Chance", SettingKind::Float, nullptr, &Settings::velocityJumpChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::velocityWeaponsOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { "FOV direccional", SettingKind::Float, nullptr, &Settings::velocityFov, nullptr, 10.0f, 360.0f, 5.0f, "°" },
  { T("Retraso KB"), SettingKind::Float, nullptr, &Settings::velocityDelayMs, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Retraso solo en aire"), SettingKind::Boolean, &Settings::velocityAirOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Modo (0=Nrm,1=Grim,2=Polar)"), SettingKind::Integer, nullptr, nullptr, &Settings::velocityMode, 0.0f, 2.0f, 1.0f, nullptr },
  { "Ticks Grim Reduce", SettingKind::Integer, nullptr, nullptr, &Settings::velocityGrimTicks, 1.0f, 5.0f, 1.0f, " t" },
  { T("Solo en movimiento"), SettingKind::Boolean, &Settings::velocityOnlyMoving, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo en suelo"), SettingKind::Boolean, &Settings::velocityOnlyGrounded, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Seguridad aérea"), SettingKind::Boolean, &Settings::velocityAirSafety, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Min KB (bloques/tick)", SettingKind::Float, nullptr, &Settings::velocityMinKb, nullptr, 0.0f, 2.0f, 0.05f, nullptr },
  { T("Reducir explosiones"), SettingKind::Boolean, &Settings::velocityExplosions, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Explosión horizontal %"), SettingKind::Float, nullptr, &Settings::velocityExplosionH, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Explosión vertical %"), SettingKind::Float, nullptr, &Settings::velocityExplosionV, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Solo si te apuntan"), SettingKind::Boolean, &Settings::velocityOnlyTargeted, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Max power", SettingKind::Boolean, &Settings::velocityMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Water Check", SettingKind::Boolean, &Settings::velocityWaterCheck, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Multi-tick", SettingKind::Integer, nullptr, nullptr, &Settings::velocityTicks, 1.0f, 5.0f, 1.0f, " t" },
  { "Kite Mode", SettingKind::Boolean, &Settings::velocityKiteMode, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Kite Horizontal", SettingKind::Float, nullptr, &Settings::velocityKiteH, nullptr, 50.0f, 200.0f, 5.0f, " %" },
  { "Kite Vertical", SettingKind::Float, nullptr, &Settings::velocityKiteV, nullptr, 50.0f, 200.0f, 5.0f, " %" },
  { "Always Kite", SettingKind::Boolean, &Settings::velocityAlwaysKite, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kReachSettings[] = {
  { T("Reach mínimo"), SettingKind::Float, nullptr, &Settings::reachMin, nullptr, 3.0f, 3.6f, 0.05f, " m" },
  { T("Reach máximo"), SettingKind::Float, nullptr, &Settings::reachMax, nullptr, 3.0f, 3.6f, 0.05f, " m" },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::reachWeaponOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo en movimiento"), SettingKind::Boolean, &Settings::reachMovingOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo en sprint"), SettingKind::Boolean, &Settings::reachSprintOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo en trade"), SettingKind::Boolean, &Settings::reachTradeOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Combo Lock", SettingKind::Boolean, &Settings::reachComboLock, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Extrapolación"), SettingKind::Boolean, &Settings::reachExtrapolate, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Atravesar bloques"), SettingKind::Boolean, &Settings::reachHitThroughBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Chance Mode (0=Normal,1=Advanced)", SettingKind::Integer, nullptr, nullptr, &Settings::reachChanceMode, 0.0f, 1.0f, 1.0f, nullptr },
  { "Misplace", SettingKind::Float, nullptr, &Settings::reachMisplace, nullptr, 0.0f, 0.25f, 0.05f, " m" },
  { "Disadvantage", SettingKind::Boolean, &Settings::reachDisadvantage, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kHitboxesSettings[] = {
  { T("Modo (0=Enemigos, 1=Propia)"), SettingKind::Integer, nullptr, nullptr, &Settings::hitboxesMode, 0.0f, 1.0f, 1.0f, nullptr },
  { "Horizontal", SettingKind::Float, nullptr, &Settings::hitboxesHorizontal, nullptr, 0.0f, 1.0f, 0.05f, " m" },
  { "Vertical", SettingKind::Float, nullptr, &Settings::hitboxesVertical, nullptr, 0.0f, 1.0f, 0.05f, " m" },
  { T("Incluir criaturas"), SettingKind::Boolean, &Settings::hitboxesIncludeMobs, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Mostrar caja"), SettingKind::Boolean, &Settings::hitboxesShowBox, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Color caja (0-4)", SettingKind::Integer, nullptr, nullptr, &Settings::hitboxesBoxColor, 0.0f, 4.0f, 1.0f, nullptr },
  { "Relleno", SettingKind::Boolean, &Settings::hitboxesFilled, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kAimSettings[] = {
  { T("Modo (0=Normal,1=Tejas,2=Rise,3=Inertial)"), SettingKind::Integer, nullptr, nullptr, &Settings::aimAssistMode, 0.0f, 3.0f, 1.0f, nullptr },
  { T("Evento (0=Tick,1=Render)"), SettingKind::Integer, nullptr, nullptr, &Settings::aimEventMode, 0.0f, 1.0f, 1.0f, nullptr },
  { T("Sólo al hacer clic"), SettingKind::Boolean, &Settings::aimOnlyClicking, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ángulo máx."), SettingKind::Float, nullptr, &Settings::aimFov, nullptr, 1.0f, 360.0f, 5.0f, "°" },
  { "Distancia", SettingKind::Float, nullptr, &Settings::aimRange, nullptr, 1.0f, 8.0f, 0.1f, " m" },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::aimWeaponsOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ignorar equipo"), SettingKind::Boolean, &Settings::aimIgnoreTeammates, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Apuntar sobre objetivo"), SettingKind::Boolean, &Settings::aimWhileOnTarget, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Parar al picar"), SettingKind::Boolean, &Settings::aimBreakStop, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ajuste vertical"), SettingKind::Boolean, &Settings::aimVertical, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Vel. vertical", SettingKind::Float, nullptr, &Settings::aimVertSpeed, nullptr, 1.0f, 20.0f, 0.1f, "°" },
  { "Vel. horizontal", SettingKind::Float, nullptr, &Settings::aimSpeed, nullptr, 1.0f, 20.0f, 0.1f, "°" },
  { "Blatant (snap)", SettingKind::Boolean, &Settings::aimBlatant, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Aim pitch (Tejas)"), SettingKind::Boolean, &Settings::aimPitch, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Vel1 yaw", SettingKind::Float, nullptr, &Settings::aimSpeed1Yaw, nullptr, 5.0f, 100.0f, 1.0f, nullptr },
  { "Vel2 yaw", SettingKind::Float, nullptr, &Settings::aimSpeed2Yaw, nullptr, 2.0f, 97.0f, 1.0f, nullptr },
  { "Vel1 pitch", SettingKind::Float, nullptr, &Settings::aimSpeed1Pitch, nullptr, 5.0f, 100.0f, 1.0f, nullptr },
  { "Vel2 pitch", SettingKind::Float, nullptr, &Settings::aimSpeed2Pitch, nullptr, 2.0f, 97.0f, 1.0f, nullptr },
  { "Offset pitch", SettingKind::Float, nullptr, &Settings::aimPitchOffset, nullptr, -2.0f, 2.0f, 0.05f, nullptr },
  { T("A través de bloques"), SettingKind::Boolean, &Settings::aimThroughBlock, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Strafe increase", SettingKind::Boolean, &Settings::aimStrafeIncrease, nullptr, nullptr, 0, 0, 0, nullptr },
  { "GCD patch", SettingKind::Boolean, &Settings::aimGcdPatch, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Closest Area", SettingKind::Boolean, &Settings::aimClosestArea, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Threat Mode", SettingKind::Boolean, &Settings::aimThreatMode, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Target Mode (0=Dist,1=Yaw,2=HP,3=Armor,4=Threat)", SettingKind::Integer, nullptr, nullptr, &Settings::aimTargetMode, 0.0f, 4.0f, 1.0f, nullptr },
  { "Target lock (Require mouse down)", SettingKind::Boolean, &Settings::aimLockOnClick, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kKillAuraSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::killAuraRange, nullptr, 1.0f, 6.0f, 0.1f, " m" },
  { T("Modo objetivo (0=Cerca,1=Mira,2=Vida)"), SettingKind::Integer, nullptr, nullptr, &Settings::killAuraTargetMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Solo jugadores"), SettingKind::Boolean, &Settings::killAuraOnlyPlayers, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ignorar invisibles"), SettingKind::Boolean, &Settings::killAuraIgnoreInvis, nullptr, nullptr, 0, 0, 0, nullptr },
  { "FOV", SettingKind::Float, nullptr, &Settings::killAuraFov, nullptr, 10.0f, 360.0f, 5.0f, "°" },
  { "CPS", SettingKind::Float, nullptr, &Settings::killAuraCps, nullptr, 1.0f, 20.0f, 1.0f, " cps" },
  { T("Aleatorizar CPS"), SettingKind::Boolean, &Settings::killAuraRandomize, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Prob. golpe"), SettingKind::Float, nullptr, &Settings::killAuraHitChance, nullptr, 1.0f, 100.0f, 5.0f, " %" },
  { T("Animar swing"), SettingKind::Boolean, &Settings::killAuraSwing, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo espada"), SettingKind::Boolean, &Settings::killAuraOnlySword, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Requerir clic"), SettingKind::Boolean, &Settings::killAuraRequireClick, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rotación (0=Suave,1=Directa,2=No)"), SettingKind::Integer, nullptr, nullptr, &Settings::killAuraRotation, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Vel. rotación"), SettingKind::Float, nullptr, &Settings::killAuraRotSpeed, nullptr, 1.0f, 30.0f, 1.0f, "°" },
  { T("Ruido rotación"), SettingKind::Float, nullptr, &Settings::killAuraRotNoise, nullptr, 0.0f, 2.0f, 0.05f, "°" },
  { T("Predicción (ticks)"), SettingKind::Float, nullptr, &Settings::killAuraPrediction, nullptr, 0.0f, 3.0f, 1.0f, " t" },
  { "Overshoot", SettingKind::Boolean, &Settings::killAuraOvershoot, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Prob. overshoot", SettingKind::Float, nullptr, &Settings::killAuraOverChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { "Escala overshoot", SettingKind::Float, nullptr, &Settings::killAuraOverScale, nullptr, 0.0f, 0.6f, 0.01f, nullptr },
  { T("Overshoot máx."), SettingKind::Float, nullptr, &Settings::killAuraOverMax, nullptr, 2.0f, 20.0f, 0.5f, "°" },
  { T("Precisión"), SettingKind::Float, nullptr, &Settings::killAuraAccuracy, nullptr, 40.0f, 100.0f, 5.0f, " %" },
  { "Strict strafe", SettingKind::Boolean, &Settings::killAuraStrictStrafe, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Hueso objetivo (0=Cerca,1=Cabeza,2=Pecho)"), SettingKind::Integer, nullptr, nullptr, &Settings::killAuraTargetBone, 0.0f, 2.0f, 1.0f, nullptr },
  { "GCD patch", SettingKind::Boolean, &Settings::killAuraGcdPatch, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Validar servidor"), SettingKind::Boolean, &Settings::killAuraServerValidate, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kAutoBlockSettings[] = {
  { T("Rango activación"), SettingKind::Float, nullptr, &Settings::autoBlockRange, nullptr, 2.0f, 6.0f, 0.1f, " m" },
  { T("Modo (0=Vanilla, 1=Swap, 2=Perfect)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoBlockMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Tiempo bloqueo"), SettingKind::Float, nullptr, &Settings::autoBlockTimeMs, nullptr, 20.0f, 250.0f, 10.0f, " ms" },
  { T("Cancelar saltos"), SettingKind::Boolean, &Settings::autoBlockCancelJumps, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Optimizar ataques"), SettingKind::Boolean, &Settings::autoBlockOptimizeAttacks, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Pausa tras golpe (ticks)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoBlockPauseTicks, 0.0f, 20.0f, 1.0f, " t" },
  { T("Activación (0=Rango, 1=Pulsado)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoBlockActivate, 0.0f, 1.0f, 1.0f, nullptr },
};

const SettingDefinition kKeepSprintSettings[] = {
  { T("Modo (0=Grim Packet,1=W-Tap,2=Smooth,3=Motion Boost)"), SettingKind::Integer, nullptr, nullptr, &Settings::keepSprintMode, 0.0f, 3.0f, 1.0f, nullptr },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::keepSprintChance, nullptr, 1.0f, 100.0f, 1.0f, " %" },
  { T("Momento retenido"), SettingKind::Float, nullptr, &Settings::keepSprintMomentum, nullptr, 40.0f, 100.0f, 1.0f, " %" },
  { T("Frenado extra"), SettingKind::Float, nullptr, &Settings::keepSprintSlowPct, nullptr, 0.0f, 60.0f, 1.0f, " %" },
  { T("Sólo en suelo"), SettingKind::Boolean, &Settings::keepSprintGroundOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo golpes lejanos (>2.8m)"), SettingKind::Boolean, &Settings::keepSprintOnlyReduceReach, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Smart SprintSync", SettingKind::Boolean, &Settings::keepSprintSmartSync, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::keepSprintWeaponsOnly, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kAntiFireballSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::antiFireballRange, nullptr, 3.0f, 15.0f, 0.5f, " m" },
  { "FOV", SettingKind::Float, nullptr, &Settings::antiFireballFov, nullptr, 30.0f, 360.0f, 4.0f, "°" },
  { T("Pausar volando"), SettingKind::Boolean, &Settings::antiFireballDisableFlying, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Pausar puenteando"), SettingKind::Boolean, &Settings::antiFireballDisableScaffold, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rotar con bloques"), SettingKind::Boolean, &Settings::antiFireballRotateBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rotar con proyectiles"), SettingKind::Boolean, &Settings::antiFireballRotateProjectiles, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Swing silencioso"), SettingKind::Boolean, &Settings::antiFireballSilentSwing, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kBackTrackSettings[] = {
  { T("Retraso"), SettingKind::Float, nullptr, &Settings::backtrackDelay, nullptr, 20.0f, 400.0f, 10.0f, " ms" },
  { T("Distancia máxima"), SettingKind::Float, nullptr, &Settings::backtrackRange, nullptr, 3.0f, 6.0f, 0.1f, " m" },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::backtrackChance, nullptr, 10.0f, 100.0f, 5.0f, " %" },
  { T("Desactivar al recibir KB"), SettingKind::Boolean, &Settings::backtrackDisableOnKb, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::backtrackWeaponsOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Modo (0=Rango, 1=Ataque)"), SettingKind::Integer, nullptr, nullptr, &Settings::backtrackTargetMode, 0.0f, 1.0f, 1.0f, nullptr },
  { "Cooldown", SettingKind::Float, nullptr, &Settings::backtrackCooldownMs, nullptr, 0.0f, 2000.0f, 50.0f, " ms" },
  { T("Duración máx."), SettingKind::Float, nullptr, &Settings::backtrackMaxDurationMs, nullptr, 100.0f, 3000.0f, 50.0f, " ms" },
};

const SettingDefinition kHitSelectSettings[] = {
  { T("Cancelar por daño %"), SettingKind::Float, nullptr, &Settings::hitSelectDamageCancel, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Cancelar fallos %"), SettingKind::Float, nullptr, &Settings::hitSelectMissedCancel, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Esperar primer golpe"), SettingKind::Boolean, &Settings::hitSelectWaitFirst, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso primer golpe"), SettingKind::Float, nullptr, &Settings::hitSelectFirstDelay, nullptr, 100.0f, 3000.0f, 50.0f, " ms" },
  { T("No click bloqueando"), SettingKind::Boolean, &Settings::hitSelectNoBlocking, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Swing siempre", SettingKind::Boolean, &Settings::hitSelectAlwaysSwing, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Máxima potencia"), SettingKind::Boolean, &Settings::hitSelectMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Golpear tarde en trades"), SettingKind::Boolean, &Settings::hitSelectHitLater, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso golpe tardío"), SettingKind::Float, nullptr, &Settings::hitSelectHitLaterDelay, nullptr, 20.0f, 500.0f, 10.0f, " ms" },
  { T("No clickear subiendo"), SettingKind::Boolean, &Settings::hitSelectNoRising, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Preference (0=KB reduction, 1=Critical hits)", SettingKind::Integer, nullptr, nullptr, &Settings::hitSelectPreference, 0.0f, 1.0f, 1.0f, nullptr },
  { "Chance", SettingKind::Float, nullptr, &Settings::hitSelectChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { "Only in vulnerable window", SettingKind::Boolean, &Settings::hitSelectSmartWindow, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Only moving toward target", SettingKind::Boolean, &Settings::hitSelectMoveToward, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Ticks after knockback", SettingKind::Integer, nullptr, nullptr, &Settings::hitSelectVelocityTicks, 0.0f, 20.0f, 1.0f, " t" },
};

const SettingDefinition kPiercingSettings[] = {
  { T("Modo (0=HurtTime, 1=Health)"), SettingKind::Integer, nullptr, nullptr, &Settings::piercingMode, 0.0f, 1.0f, 1.0f, nullptr },
  { T("Ignorar amigos"), SettingKind::Boolean, &Settings::piercingIgnoreFriends, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ignorar bots"), SettingKind::Boolean, &Settings::piercingIgnoreBots, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kGhostHandSettings[] = {
  { T("Requerir (0=Cualquiera, 1=Tool, 2=Block)"), SettingKind::Integer, nullptr, nullptr, &Settings::ghostHandRequire, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Omitir entidad siempre"), SettingKind::Boolean, &Settings::ghostHandAlwaysSkip, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kDisplaceSettings[] = {
  { T("Ángulo de desvío"), SettingKind::Float, nullptr, &Settings::displaceAngle, nullptr, 10.0f, 60.0f, 1.0f, "°" },
  { T("Dirección (0=Izq, 1=Der, 2=Dyn)"), SettingKind::Integer, nullptr, nullptr, &Settings::displaceDirection, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::displaceWeaponsOnly, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kAttributeSwapSettings[] = {
  { T("Sólo armas"), SettingKind::Boolean, &Settings::attributeSwapWeaponsOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ticks de reset"), SettingKind::Integer, nullptr, nullptr, &Settings::attributeSwapResetTicks, 1.0f, 5.0f, 1.0f, " t" },
};

const SettingDefinition kSprintResetSettings[] = {
  { T("Modo (0=Legit,1=Blatant,2=Packet,3=STap,4=Sneak)"), SettingKind::Integer, nullptr, nullptr, &Settings::sprintResetMode, 0.0f, 4.0f, 1.0f, nullptr },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::sprintResetChance, nullptr, 10.0f, 100.0f, 5.0f, " %" },
  { "Cooldown (ticks)", SettingKind::Integer, nullptr, nullptr, &Settings::sprintResetCooldown, 1.0f, 20.0f, 1.0f, " t" },
  { T("Solo jugadores"), SettingKind::Boolean, &Settings::sprintResetPlayersOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Requerir golpe"), SettingKind::Boolean, &Settings::sprintResetRequireHit, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso post-golpe"), SettingKind::Float, nullptr, &Settings::sprintResetDelay, nullptr, 0.0f, 100.0f, 5.0f, " ms" },
  { T("Intervalo mínimo"), SettingKind::Float, nullptr, &Settings::sprintResetMinDelay, nullptr, 100.0f, 2000.0f, 50.0f, " ms" },
};

const SettingDefinition kAutoBurnSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::autoBurnRange, nullptr, 2.0f, 5.0f, 0.1f, " m" },
  { T("Método (0=Lava, 1=Fuego, 2=Ambos)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoBurnMethod, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Cambio automático"), SettingKind::Boolean, &Settings::autoBurnAutoSwitch, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("FOV de actuación"), SettingKind::Float, nullptr, &Settings::autoBurnFov, nullptr, 10.0f, 180.0f, 5.0f, "°" },
  { T("Apuntado automático"), SettingKind::Boolean, &Settings::autoBurnAutoAim, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso inicio (ticks)"), SettingKind::Float, nullptr, &Settings::autoBurnStartDelay, nullptr, 0.0f, 10.0f, 1.0f, " t" },
  { "Gracia (ms)", SettingKind::Float, nullptr, &Settings::autoBurnGraceMs, nullptr, 0.0f, 10000.0f, 100.0f, " ms" },
};

const SettingDefinition kAimBotSettings[] = {
  { T("Modo (0=Normal,1=Legit,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::aimBotTier, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Máxima potencia"), SettingKind::Boolean, &Settings::aimBotMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rango de tiro"), SettingKind::Float, nullptr, &Settings::aimBotRange, nullptr, 1.0f, 32.0f, 1.0f, " m" },
  { "FOV", SettingKind::Float, nullptr, &Settings::aimBotFov, nullptr, 20.0f, 180.0f, 5.0f, "°" },
  { "Ping", SettingKind::Float, nullptr, &Settings::aimBotPing, nullptr, 0.0f, 300.0f, 10.0f, " ms" },
  { T("Disparo automático"), SettingKind::Boolean, &Settings::aimBotAutoShoot, nullptr, nullptr, 0, 0, 0, nullptr },
};

// ===========================================================================
// AJUSTES: PLAYER (spec JAR net.enterprise.client.module.player)
// ===========================================================================
const SettingDefinition kFastPlaceSettings[] = {
  { T("Retraso"), SettingKind::Integer, nullptr, nullptr, &Settings::fastPlaceDelay, 0.0f, 4.0f, 1.0f, " ticks" },
  { T("Sólo bloques"), SettingKind::Boolean, &Settings::fastPlaceOnlyBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Omitir obsidiana"), SettingKind::Boolean, &Settings::fastPlaceSkipObsidian, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Omitir interactuables"), SettingKind::Boolean, &Settings::fastPlaceSkipInteractable, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Validar colocación"), SettingKind::Boolean, &Settings::fastPlacePlaceValidation, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Omitir caña"), SettingKind::Boolean, &Settings::fastPlaceSkipRod, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kFastBreakSettings[] = {
  { T("Modo (0=Packet,1=Damage,2=Vulcan,3=Hypixel)"), SettingKind::Integer, nullptr, nullptr, &Settings::fastBreakMode, 0.0f, 3.0f, 1.0f, nullptr },
  { T("Multiplicador velocidad"), SettingKind::Float, nullptr, &Settings::fastBreakSpeedMultiplier, nullptr, 1.0f, 3.0f, 0.05f, " x" },
  { T("Umbral de rotura"), SettingKind::Float, nullptr, &Settings::fastBreakThreshold, nullptr, 0.5f, 0.95f, 0.05f, nullptr },
  { T("Sin retardo de golpe"), SettingKind::Boolean, &Settings::fastBreakNoHitDelay, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso post-rotura"), SettingKind::Integer, nullptr, nullptr, &Settings::fastBreakDelay, 0.0f, 4.0f, 1.0f, " ticks" },
};

const SettingDefinition kAutoToolSettings[] = {
  { T("Sólo agachado (sneak)"), SettingKind::Boolean, &Settings::autoToolOnlySneaking, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Restaurar slot anterior"), SettingKind::Boolean, &Settings::autoToolSwitchBack, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Durabilidad mínima"), SettingKind::Float, nullptr, &Settings::autoToolMinDurability, nullptr, 0.0f, 100.0f, 5.0f, " %" },
};

const SettingDefinition kRightClickerSettings[] = {
  { "CPS", SettingKind::Float, nullptr, &Settings::rightCps, nullptr, 1.0f, 25.0f, 1.0f, " cps" },
  { T("Sólo bloques"), SettingKind::Boolean, &Settings::rightClickerOnlyBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kBlinkSettings[] = {
  { T("Retención máx"), SettingKind::Float, nullptr, &Settings::blinkMaxHoldMs, nullptr, 100.0f, 2000.0f, 50.0f, " ms" },
  { T("Desactivar al caer"), SettingKind::Boolean, &Settings::blinkDisableOnFall, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Modo (0=Out, 1=In, 2=Both)"), SettingKind::Integer, nullptr, nullptr, &Settings::blinkMode, 0.0f, 2.0f, 1.0f, nullptr },
  { "Teleport on disable", SettingKind::Boolean, &Settings::blinkTeleportOnDisable, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kLagRangeSettings[] = {
  { T("Distancia objetivo"), SettingKind::Float, nullptr, &Settings::lagRangeDistance, nullptr, 2.0f, 6.0f, 0.1f, " m" },
  { T("Retención máx"), SettingKind::Float, nullptr, &Settings::lagRangeMaxHoldMs, nullptr, 100.0f, 800.0f, 25.0f, " ms" },
  { T("Sólo armas"), SettingKind::Boolean, &Settings::lagRangeOnlyWeapons, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kBlinkFallSettings[] = {
  { T("Caída mínima"), SettingKind::Float, nullptr, &Settings::blinkFallMinDist, nullptr, 2.0f, 10.0f, 0.5f, " m" },
  { T("Retención máx"), SettingKind::Float, nullptr, &Settings::blinkFallMaxHoldMs, nullptr, 200.0f, 1500.0f, 50.0f, " ms" },
};

const SettingDefinition kLegitScaffoldSettings[] = {
  { T("Sneak en borde"), SettingKind::Boolean, &Settings::legitScaffoldShift, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo al mantener shift"), SettingKind::Boolean, &Settings::legitScaffoldOnShiftHold, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Shift mín"), SettingKind::Float, nullptr, &Settings::legitScaffoldMinShiftMs, nullptr, 0.0f, 2000.0f, 25.0f, " ms" },
  { T("Shift máx"), SettingKind::Float, nullptr, &Settings::legitScaffoldMaxShiftMs, nullptr, 0.0f, 2000.0f, 25.0f, " ms" },
  { T("Borde mín"), SettingKind::Float, nullptr, &Settings::legitScaffoldMinEdge, nullptr, 0.01f, 1.3f, 0.01f, " m" },
  { T("Borde máx"), SettingKind::Float, nullptr, &Settings::legitScaffoldMaxEdge, nullptr, 0.01f, 1.3f, 0.01f, " m" },
  { T("Condición pitch"), SettingKind::Boolean, &Settings::legitScaffoldPitchCond, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Pitch mín"), SettingKind::Float, nullptr, &Settings::legitScaffoldMinPitch, nullptr, -90.0f, 90.0f, 1.0f, "°" },
  { T("Pitch máx"), SettingKind::Float, nullptr, &Settings::legitScaffoldMaxPitch, nullptr, -90.0f, 90.0f, 1.0f, "°" },
  { T("Sólo en suelo"), SettingKind::Boolean, &Settings::legitScaffoldOnlyGround, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo con bloques"), SettingKind::Boolean, &Settings::legitScaffoldOnlyBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo tecla S"), SettingKind::Boolean, &Settings::legitScaffoldOnlyS, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kScaffoldSettings[] = {
  { T("Modo (0=Normal,1=God,2=Telly,3=Eagle)"), SettingKind::Integer, nullptr, nullptr, &Settings::scaffoldMode, 0.0f, 3.0f, 1.0f, nullptr },
  { T("Torre (0=Vanilla,1=NCP,2=Watchdog)"), SettingKind::Integer, nullptr, nullptr, &Settings::scaffoldTower, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Sprint (0=Legit,1=Off,2=Bypass)"), SettingKind::Integer, nullptr, nullptr, &Settings::scaffoldSprint, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Auto Switch a bloques"), SettingKind::Boolean, &Settings::scaffoldAutoSwitch, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Cambio silencioso"), SettingKind::Boolean, &Settings::scaffoldSilentSwitch, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso"), SettingKind::Float, nullptr, &Settings::scaffoldDelay, nullptr, 0.0f, 5.0f, 1.0f, " t" },
  { T("Anticheat (0=Vanilla,1=Grim)"), SettingKind::Integer, nullptr, nullptr, &Settings::scaffoldAnticheat, 0.0f, 1.0f, 1.0f, nullptr },
  { T("Enfriamiento Grim"), SettingKind::Float, nullptr, &Settings::scaffoldGrimCooldown, nullptr, 0.0f, 5.0f, 1.0f, " t" },
  { T("Chequeo raytrace"), SettingKind::Boolean, &Settings::scaffoldRaytrace, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Velocidad rotación"), SettingKind::Float, nullptr, &Settings::scaffoldRotationSpeed, nullptr, 10.0f, 180.0f, 5.0f, "°" },
  { T("Expansión"), SettingKind::Float, nullptr, &Settings::scaffoldExpand, nullptr, -1.0f, 1.0f, 0.1f, nullptr },
  { T("Corrección movimiento"), SettingKind::Boolean, &Settings::scaffoldMoveFix, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Caminata segura"), SettingKind::Boolean, &Settings::scaffoldSafeWalk, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo con bloques"), SettingKind::Boolean, &Settings::scaffoldOnlyBlocks, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo tecla S"), SettingKind::Boolean, &Settings::scaffoldOnlyS, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kClutchSettings[] = {
  { T("Caída mínima"), SettingKind::Float, nullptr, &Settings::clutchMinFall, nullptr, 1.0f, 15.0f, 0.5f, " m" },
  { T("Requerir sneak"), SettingKind::Boolean, &Settings::clutchRequireSneak, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rotar al colocar"), SettingKind::Boolean, &Settings::clutchRotate, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kSafewalkSettings[] = {
  { T("Sneak en borde"), SettingKind::Boolean, &Settings::safewalkShift, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Al mantener shift"), SettingKind::Boolean, &Settings::safewalkOnHold, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sneak al saltar"), SettingKind::Boolean, &Settings::safewalkShiftOnJump, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Shift mín"), SettingKind::Float, nullptr, &Settings::safewalkMinShiftMs, nullptr, 0.0f, 280.0f, 5.0f, " ms" },
  { T("Shift máx"), SettingKind::Float, nullptr, &Settings::safewalkMaxShiftMs, nullptr, 0.0f, 280.0f, 5.0f, " ms" },
  { T("Sólo bloques"), SettingKind::Boolean, &Settings::safewalkBlocksOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Mostrar conteo"), SettingKind::Boolean, &Settings::safewalkShowAmount, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Info (1=Total,2=Slot)"), SettingKind::Float, nullptr, &Settings::safewalkDisplayInfo, nullptr, 1.0f, 2.0f, 1.0f, nullptr },
  { T("Sólo mirando abajo"), SettingKind::Boolean, &Settings::safewalkLookDown, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Pitch mín"), SettingKind::Float, nullptr, &Settings::safewalkMinPitch, nullptr, 0.0f, 90.0f, 1.0f, "°" },
  { T("Pitch máx"), SettingKind::Float, nullptr, &Settings::safewalkMaxPitch, nullptr, 0.0f, 90.0f, 1.0f, "°" },
  { T("Modo rápido"), SettingKind::Boolean, &Settings::safewalkFastMode, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kBedBreakerSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::bedBreakerRange, nullptr, 1.0f, 6.0f, 0.1f, " m" },
  { T("Retraso mín"), SettingKind::Float, nullptr, &Settings::bedBreakerMinDelay, nullptr, 1.0f, 10.0f, 1.0f, " ms" },
  { T("Retraso máx"), SettingKind::Float, nullptr, &Settings::bedBreakerMaxDelay, nullptr, 1.0f, 20.0f, 1.0f, " ms" },
  { T("A través de paredes"), SettingKind::Boolean, &Settings::bedBreakerThroughWalls, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Swing", SettingKind::Boolean, &Settings::bedBreakerSwing, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rotación (0=Suave,1=Snap,2=No)"), SettingKind::Integer, nullptr, nullptr, &Settings::bedBreakerRotation, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Vel. rotación"), SettingKind::Float, nullptr, &Settings::bedBreakerRotSpeed, nullptr, 1.0f, 30.0f, 1.0f, nullptr },
  { T("Ruido rotación"), SettingKind::Float, nullptr, &Settings::bedBreakerRotNoise, nullptr, 0.0f, 2.0f, 0.05f, nullptr },
};

const SettingDefinition kNoSlowSettings[] = {
  { T("Bypass (0=Grim,1=GrimFood,2=Van,3=NCP,4=WD)"), SettingKind::Integer, nullptr, nullptr, &Settings::noSlowBypass, 0.0f, 4.0f, 1.0f, nullptr },
  { T("Filtro (0=Todo,1=Comida,2=Bloque,3=Arco)"), SettingKind::Integer, nullptr, nullptr, &Settings::noSlowItemFilter, 0.0f, 3.0f, 1.0f, nullptr },
  { T("Sólo en suelo"), SettingKind::Boolean, &Settings::noSlowGroundOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Intensidad"), SettingKind::Float, nullptr, &Settings::noSlowIntensity, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Mov. espada"), SettingKind::Float, nullptr, &Settings::noSlowSwordMotion, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Mov. comida"), SettingKind::Float, nullptr, &Settings::noSlowFoodMotion, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Mov. arco"), SettingKind::Float, nullptr, &Settings::noSlowBowMotion, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Aleatorizar"), SettingKind::Boolean, &Settings::noSlowRandomize, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kTimerSettings[] = {
  { T("Modo (0=Normal,1=Legit,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::timerMode, 0.0f, 2.0f, 1.0f, nullptr },
  { "Max Power", SettingKind::Boolean, &Settings::timerMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kFastLadderSettings[] = {
  { T("Velocidad"), SettingKind::Float, nullptr, &Settings::fastLadderSpeed, nullptr, 0.15f, 0.8f, 0.05f, "x" },
};
const SettingDefinition kAntiPushSettings[] = {
  { T("Modo (0=Normal,1=Legit,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::antiPushMode, 0.0f, 2.0f, 1.0f, nullptr },
  { "Max Power", SettingKind::Boolean, &Settings::antiPushMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kTerrainSpeedSettings[] = {
  { T("Modo (0=Watchdog,1=Legit)"), SettingKind::Integer, nullptr, nullptr, &Settings::terrainSpeedMode, 0.0f, 1.0f, 1.0f, nullptr },
};
const SettingDefinition kJumpResetSettings[] = {
  { T("Modo (0=Smart,1=Normal,2=Legit)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoJumpResetMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Probabilidad"), SettingKind::Float, nullptr, &Settings::autoJumpResetChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Sólo en suelo"), SettingKind::Boolean, &Settings::autoJumpResetGroundOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo en combate"), SettingKind::Boolean, &Settings::autoJumpResetOnlyCombat, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Cooldown"), SettingKind::Float, nullptr, &Settings::autoJumpResetCooldown, nullptr, 0.0f, 20.0f, 1.0f, " t" },
  { T("Guardar teclas"), SettingKind::Boolean, &Settings::autoJumpResetSaveMoveKeys, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Atacante jugador"), SettingKind::Boolean, &Settings::autoJumpResetReqPlayer, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Atacante con arma"), SettingKind::Boolean, &Settings::autoJumpResetReqWeapon, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Atacante esprintando"), SettingKind::Boolean, &Settings::autoJumpResetSprintingAttacker, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("No si el rival bloquea"), SettingKind::Boolean, &Settings::autoJumpResetDisableBlocking, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("No con vida baja"), SettingKind::Boolean, &Settings::autoJumpResetDisableLowHp, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Vida mínima"), SettingKind::Float, nullptr, &Settings::autoJumpResetLowHpPct, nullptr, 5.0f, 95.0f, 5.0f, " %" },
  { T("KB mínimo"), SettingKind::Float, nullptr, &Settings::autoJumpResetMinKb, nullptr, 0.0f, 0.5f, 0.01f, "" },
  { T("Reacción mín"), SettingKind::Float, nullptr, &Settings::autoJumpResetReactionMin, nullptr, 40.0f, 400.0f, 10.0f, " ms" },
  { T("Reacción máx"), SettingKind::Float, nullptr, &Settings::autoJumpResetReactionMax, nullptr, 40.0f, 400.0f, 10.0f, " ms" },
  { T("Cancelar KB"), SettingKind::Boolean, &Settings::autoJumpResetCancelKb, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Reducción KB"), SettingKind::Float, nullptr, &Settings::autoJumpResetKbReduction, nullptr, 10.0f, 100.0f, 5.0f, " %" },
  { T("Restaurar sprint"), SettingKind::Boolean, &Settings::autoJumpResetSprintRestore, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Max Power", SettingKind::Boolean, &Settings::autoJumpResetMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};

// VISUAL (spec JAR module.visual) - lote 1.
const SettingDefinition kCustomFovSettings[] = {
  { "FOV", SettingKind::Float, nullptr, &Settings::visualFov, nullptr, 30.0f, 130.0f, 1.0f, "°" },
  { "Dynamic sprint FOV", SettingKind::Boolean, &Settings::visualFovDynamic, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Sprint boost", SettingKind::Float, nullptr, &Settings::visualFovSprintBoost, nullptr, 0.0f, 30.0f, 1.0f, nullptr },
};
const SettingDefinition kZoomSettings[] = {
  { T("Start FOV"), SettingKind::Float, nullptr, &Settings::visualZoomStartFov, nullptr, 30.0f, 110.0f, 1.0f, "°" },
  { T("Min FOV"), SettingKind::Float, nullptr, &Settings::visualZoomMinFov, nullptr, 10.0f, 60.0f, 1.0f, "°" },
  { T("Scroll step"), SettingKind::Float, nullptr, &Settings::visualZoomStep, nullptr, 1.0f, 15.0f, 1.0f, nullptr },
};

// VISUAL lote 2: FullBright (reescritura), HurtCam, Ambience.
const SettingDefinition kFullBrightSettings[] = {
  { T("Modo (0=Gamma,1=Potion)"), SettingKind::Integer, nullptr, nullptr, &Settings::visualBrightMode, 0.0f, 1.0f, 1.0f, nullptr },
  { "Level", SettingKind::Float, nullptr, &Settings::visualBrightLevel, nullptr, 1.0f, 50.0f, 0.5f, nullptr },
  { T("Potion Visible"), SettingKind::Boolean, &Settings::visualBrightPotionVisible, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kHurtCamSettings[] = {
  { T("No Death Cam"), SettingKind::Boolean, &Settings::visualHurtCamNoDeathCam, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAmbienceSettings[] = {
  { T("Hora"), SettingKind::Float, nullptr, &Settings::visualAmbienceTime, nullptr, 0.0f, 24000.0f, 250.0f, nullptr },
  { T("Clima (0=Claro,1=Lluvia,2=Tormenta)"), SettingKind::Integer, nullptr, nullptr, &Settings::visualAmbienceWeather, 0.0f, 2.0f, 1.0f, nullptr },
};

// VISUAL lote 3: CoordsHUD y Watermark.
const SettingDefinition kCoordsHudSettings[] = {
  { T("Coords"), SettingKind::Boolean, &Settings::visualCoordsShowCoords, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Direction"), SettingKind::Boolean, &Settings::visualCoordsShowDirection, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Biome"), SettingKind::Boolean, &Settings::visualCoordsShowBiome, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("FPS"), SettingKind::Boolean, &Settings::visualCoordsShowFps, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("CPS"), SettingKind::Boolean, &Settings::visualCoordsShowCps, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Speed"), SettingKind::Boolean, &Settings::visualCoordsShowSpeed, nullptr, nullptr, 0, 0, 0, nullptr },
  { "X", SettingKind::Float, nullptr, &Settings::visualCoordsX, nullptr, 0.0f, 100.0f, 1.0f, nullptr },
  { "Y", SettingKind::Float, nullptr, &Settings::visualCoordsY, nullptr, 0.0f, 100.0f, 1.0f, nullptr },
  { T("Background"), SettingKind::Boolean, &Settings::visualCoordsBackground, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kWatermarkSettings[] = {
  { T("Style (0=Rise 6.9.5,1=Classic,2=Simple)"), SettingKind::Integer, nullptr, nullptr, &Settings::visualWmStyle, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Color (0=Cyan,1=Purple,2=Astolfo,3=Rainbow,4=Chroma)"), SettingKind::Integer, nullptr, nullptr, &Settings::visualWmColor, 0.0f, 4.0f, 1.0f, nullptr },
  { T("Show FPS"), SettingKind::Boolean, &Settings::visualWmShowFps, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Show BPS"), SettingKind::Boolean, &Settings::visualWmShowBps, nullptr, nullptr, 0, 0, 0, nullptr },
  { "X", SettingKind::Float, nullptr, &Settings::visualWmX, nullptr, 0.0f, 100.0f, 0.5f, nullptr },
  { "Y", SettingKind::Float, nullptr, &Settings::visualWmY, nullptr, 0.0f, 100.0f, 0.5f, nullptr },
  { T("Scale"), SettingKind::Float, nullptr, &Settings::visualWmScale, nullptr, 0.5f, 2.0f, 0.05f, nullptr },
};

// Players (antes ESP): modos ESP / Chams / Soul Particles sobre jugadores.
const SettingDefinition kPlayersSettings[] = {
  { "Opacity", SettingKind::Float, nullptr, &Settings::playersOpacity, nullptr, 0.0f, 100.0f, 1.0f, " %" },
  { "Range", SettingKind::Float, nullptr, &Settings::playersRange, nullptr, 8.0f, 128.0f, 2.0f, " m" },
  { "ESP Box", SettingKind::Boolean, &Settings::playersEspBox, nullptr, nullptr, 0, 0, 0, nullptr },
  { "ESP Health bar", SettingKind::Boolean, &Settings::playersEspHealth, nullptr, nullptr, 0, 0, 0, nullptr },
  { "ESP Health width", SettingKind::Float, nullptr, &Settings::playersEspHealthWidth, nullptr, 3.0f, 10.0f, 0.5f, " px" },
  { "ESP Corners", SettingKind::Boolean, &Settings::playersEspCorners, nullptr, nullptr, 0, 0, 0, nullptr },
  { "ESP Corners 3D", SettingKind::Boolean, &Settings::playersEspCorners3D, nullptr, nullptr, 0, 0, 0, nullptr },
  { "ESP Corners width", SettingKind::Float, nullptr, &Settings::playersEspCornersWidth, nullptr, 1.0f, 5.0f, 0.5f, " px" },
  { "ESP Ring", SettingKind::Boolean, &Settings::playersEspRing, nullptr, nullptr, 0, 0, 0, nullptr },
  { "ESP Hitbox", SettingKind::Boolean, &Settings::playersEspHitbox, nullptr, nullptr, 0, 0, 0, nullptr },
  { "ESP Hitbox 3D", SettingKind::Boolean, &Settings::playersEspHitbox3D, nullptr, nullptr, 0, 0, 0, nullptr },
  { "ESP Invisibles", SettingKind::Boolean, &Settings::playersEspInvis, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Chams", SettingKind::Boolean, &Settings::playersChamsEnabled, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Chams mode (0=Solid,1=Glow,2=Clouds,3=Aurora)", SettingKind::Integer, nullptr, nullptr, &Settings::playersChamsMode, 0.0f, 3.0f, 1.0f, nullptr },
  { "Soul Particles", SettingKind::Boolean, &Settings::playersSoulEnabled, nullptr, nullptr, 0, 0, 0, nullptr },
};

// VISUAL lote 4b: Tracers (reescritura del id 'tracers' con la spec del JAR).
const SettingDefinition kTracersSettings[] = {
  { T("Punto (0=Cabeza,1=Cuerpo,2=Pies)"), SettingKind::Integer, nullptr, nullptr, &Settings::tracersPoint, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Alcance"), SettingKind::Float, nullptr, &Settings::tracersRange, nullptr, 8.0f, 256.0f, 8.0f, nullptr },
  { T("Atraviesa paredes"), SettingKind::Boolean, &Settings::tracersThroughWalls, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo visibles"), SettingKind::Boolean, &Settings::tracersOnlyVisible, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ancho"), SettingKind::Float, nullptr, &Settings::tracersWidth, nullptr, 0.5f, 5.0f, 0.5f, nullptr },
  { T("Color (0=Verde,1=Rojo,2=Azul,3=Amarillo,4=Blanco,5=Aqua,6=Morado)"), SettingKind::Integer, nullptr, nullptr, &Settings::tracersColor, 0.0f, 6.0f, 1.0f, nullptr },
};

// VISUAL lote 4c: TargetESP.
const SettingDefinition kTargetEspSettings[] = {
  { T("Punto (0=Cabeza,1=Cuerpo,2=Pies)"), SettingKind::Integer, nullptr, nullptr, &Settings::targetEspPoint, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Alcance"), SettingKind::Float, nullptr, &Settings::targetEspRange, nullptr, 8.0f, 256.0f, 8.0f, nullptr },
  { T("Atraviesa paredes"), SettingKind::Boolean, &Settings::targetEspThroughWalls, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo visibles"), SettingKind::Boolean, &Settings::targetEspOnlyVisible, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ancho"), SettingKind::Float, nullptr, &Settings::targetEspWidth, nullptr, 0.5f, 5.0f, 0.5f, nullptr },
  { T("Color (0=Verde,1=Rojo,2=Azul,3=Amarillo,4=Blanco,5=Aqua,6=Morado)"), SettingKind::Integer, nullptr, nullptr, &Settings::targetEspColor, 0.0f, 6.0f, 1.0f, nullptr },
};

// VISUAL lote 4d: MobESP (spec JAR visual.MobESP).
const SettingDefinition kMobEspSettings[] = {
  { T("Hostile (monstruos)"), SettingKind::Boolean, &Settings::mobEspHostile, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Passive (animales)"), SettingKind::Boolean, &Settings::mobEspPassive, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Players (jugadores)"), SettingKind::Boolean, &Settings::mobEspPlayers, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::mobEspRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::mobEspR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::mobEspG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::mobEspB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::mobEspRange, nullptr, 5.0f, 100.0f, 5.0f, "bloques" },
};

// VISUAL lote 4d: ItemESP (spec JAR visual.ItemESP).
const SettingDefinition kItemEspSettings[] = {
  { T("Filled (relleno)"), SettingKind::Boolean, &Settings::itemEspFilled, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::itemEspRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::itemEspR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::itemEspG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::itemEspB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::itemEspRange, nullptr, 5.0f, 100.0f, 5.0f, "bloques" },
};

// VISUAL lote 4e: ChestESP (spec JAR visual.ChestESP).
const SettingDefinition kChestEspSettings[] = {
  { T("Modo"), SettingKind::Integer, nullptr, nullptr, &Settings::chestEspMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::chestEspRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Max Power"), SettingKind::Boolean, &Settings::chestEspMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Chest Red"), SettingKind::Float, nullptr, &Settings::chestEspR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Chest Green"), SettingKind::Float, nullptr, &Settings::chestEspG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Chest Blue"), SettingKind::Float, nullptr, &Settings::chestEspB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
};

// VISUAL lote 4f: BedESP (spec JAR visual.BedESP).
const SettingDefinition kBedEspSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::bedEspRange, nullptr, 2.0f, 30.0f, 1.0f, "bloques" },
  { T("Rate (escaneo)"), SettingKind::Float, nullptr, &Settings::bedEspRate, nullptr, 0.1f, 3.0f, 0.1f, "s" },
  { T("Solo la primera cama"), SettingKind::Boolean, &Settings::bedEspFirstOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::bedEspRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::bedEspR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::bedEspG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::bedEspB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Alpha"), SettingKind::Float, nullptr, &Settings::bedEspAlpha, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
};

// VISUAL lote 4f: SignESP (spec JAR visual.SignESP).
const SettingDefinition kSignEspSettings[] = {
  { T("Rainbow"), SettingKind::Boolean, &Settings::signEspRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::signEspR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::signEspG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::signEspB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::signEspRange, nullptr, 5.0f, 100.0f, 5.0f, "bloques" },
};

// VISUAL lote 4f: TNTTimer (spec JAR visual.TNTTimer).
const SettingDefinition kTntTimerSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::tntTimerRange, nullptr, 10.0f, 100.0f, 5.0f, "bloques" },
  { T("Background"), SettingKind::Boolean, &Settings::tntTimerBackground, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Color by time"), SettingKind::Boolean, &Settings::tntTimerColorByTime, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Altura del texto"), SettingKind::Float, nullptr, &Settings::tntTimerHeight, nullptr, 0.0f, 3.0f, 0.1f, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::tntTimerR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::tntTimerG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::tntTimerB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
};

// VISUAL lote 4g: KillEffect (spec JAR visual.KillEffect).
const SettingDefinition kKillEffectSettings[] = {
  { T("Lightning (rayo)"), SettingKind::Boolean, &Settings::killEffectLightning, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Blood Explosion (sangre)"), SettingKind::Boolean, &Settings::killEffectBlood, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Explosion (fuego)"), SettingKind::Boolean, &Settings::killEffectExplosion, nullptr, nullptr, 0, 0, 0, nullptr },
};

// VISUAL lote 4h: BreadCrumbs (spec JAR visual.BreadCrumbs).
const SettingDefinition kBreadCrumbsSettings[] = {
  { T("Trail Duration"), SettingKind::Float, nullptr, &Settings::breadCrumbsDuration, nullptr, 1.0f, 10.0f, 0.5f, "s" },
  { T("Line Width"), SettingKind::Float, nullptr, &Settings::breadCrumbsLineWidth, nullptr, 1.0f, 6.0f, 0.5f, "px" },
  { T("Smooth Splines (Catmull-Rom)"), SettingKind::Boolean, &Settings::breadCrumbsSmooth, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::breadCrumbsRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::breadCrumbsR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::breadCrumbsG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::breadCrumbsB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
};

// VISUAL lote 4h: PlayerTrail (spec JAR visual.PlayerTrail).
const SettingDefinition kPlayerTrailSettings[] = {
  { T("Fade"), SettingKind::Boolean, &Settings::playerTrailFade, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::playerTrailRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::playerTrailR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::playerTrailG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::playerTrailB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Line width"), SettingKind::Float, nullptr, &Settings::playerTrailLineWidth, nullptr, 0.5f, 8.0f, 0.5f, "px" },
  { T("Max points"), SettingKind::Float, nullptr, &Settings::playerTrailMaxPoints, nullptr, 10.0f, 500.0f, 10.0f, nullptr },
};

// VISUAL lote 4h: JumpCircles (spec JAR visual.JumpCircles).
const SettingDefinition kJumpCirclesSettings[] = {
  { T("Max Radius"), SettingKind::Float, nullptr, &Settings::jumpCirclesMaxRadius, nullptr, 1.0f, 5.0f, 0.2f, "m" },
  { T("Ring Width"), SettingKind::Float, nullptr, &Settings::jumpCirclesRingWidth, nullptr, 0.1f, 1.0f, 0.05f, "m" },
  { T("Fade Speed"), SettingKind::Float, nullptr, &Settings::jumpCirclesFadeSpeed, nullptr, 1.0f, 10.0f, 0.5f, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::jumpCirclesRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::jumpCirclesR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::jumpCirclesG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::jumpCirclesB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
};

// VISUAL lote 4i: Trajectories (spec JAR visual.Trajectories).
const SettingDefinition kTrajectoriesSettings[] = {
  { T("Line"), SettingKind::Boolean, &Settings::trajLine, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Points"), SettingKind::Boolean, &Settings::trajPoints, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Step size (no usado por el JAR)"), SettingKind::Float, nullptr, &Settings::trajStepSize, nullptr, 0.01f, 0.2f, 0.01f, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::trajR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::trajG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::trajB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Alpha"), SettingKind::Float, nullptr, &Settings::trajA, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
};

// VISUAL lote 4i: Explosions (spec JAR visual.Explosions).
const SettingDefinition kExplosionsSettings[] = {
  { T("Blast ring (inner)"), SettingKind::Boolean, &Settings::explosionsBlastRing, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Damage ring (outer)"), SettingKind::Boolean, &Settings::explosionsDamageRing, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("2D Mode"), SettingKind::Boolean, &Settings::explosions2D, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rainbow"), SettingKind::Boolean, &Settings::explosionsRainbow, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Red"), SettingKind::Float, nullptr, &Settings::explosionsR, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Green"), SettingKind::Float, nullptr, &Settings::explosionsG, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Blue"), SettingKind::Float, nullptr, &Settings::explosionsB, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
  { T("Alpha"), SettingKind::Float, nullptr, &Settings::explosionsA, nullptr, 0.0f, 255.0f, 1.0f, nullptr },
};

// VISUAL lote 4i: ItemPhysics (spec JAR visual.ItemPhysics).
const SettingDefinition kItemPhysicsSettings[] = {
  { T("Spin Speed"), SettingKind::Float, nullptr, &Settings::itemPhysicsSpinSpeed, nullptr, 0.1f, 3.0f, 0.1f, nullptr },
};

// VISUAL lote 4j: NoHurtCam (spec JAR visual.NoHurtCam).
const SettingDefinition kNoHurtCamSettings[] = {
  { T("Remove flash"), SettingKind::Boolean, &Settings::visualNoHurtCamRemoveFlash, nullptr, nullptr, 0, 0, 0, nullptr },
};

// VISUAL lote 4j: BedPlates (spec JAR visual.BedPlates).
const SettingDefinition kBedPlatesSettings[] = {
  { T("Distance"), SettingKind::Float, nullptr, &Settings::bedPlatesDistance, nullptr, 10.0f, 96.0f, 2.0f, "bloques" },
  { T("Scale"), SettingKind::Float, nullptr, &Settings::bedPlatesScale, nullptr, 0.5f, 2.5f, 0.1f, nullptr },
  { T("Show Plates"), SettingKind::Boolean, &Settings::bedPlatesShowPlates, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Show Defense"), SettingKind::Boolean, &Settings::bedPlatesShowDefense, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Show Best Tool"), SettingKind::Boolean, &Settings::bedPlatesShowTool, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Show Distance"), SettingKind::Boolean, &Settings::bedPlatesShowDistance, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Show 3D Bed Box"), SettingKind::Boolean, &Settings::bedPlatesShowBox, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Box Color (0=Team,1=Theme,2=Rainbow)"), SettingKind::Integer, nullptr, nullptr, &Settings::bedPlatesBoxColor, 0.0f, 2.0f, 1.0f, nullptr },
};

// VISUAL: Nametags (spec JAR visual.NameTags + diseno Cloud Client).
const SettingDefinition kNametagSettings[] = {
  { "Scale", SettingKind::Float, nullptr, &Settings::nametagScale, nullptr, 0.5f, 2.0f, 0.1f, "x" },
  { "Range", SettingKind::Float, nullptr, &Settings::nametagRange, nullptr, 8.0f, 128.0f, 2.0f, "m" },
  { "Color (0=Theme,1=Custom)", SettingKind::Integer, nullptr, nullptr, &Settings::nametagColorMode, 0.0f, 1.0f, 1.0f, nullptr },
  { "Glow", SettingKind::Boolean, &Settings::nametagGlow, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Health bar", SettingKind::Boolean, &Settings::nametagShowHealthBar, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Health numbers", SettingKind::Boolean, &Settings::nametagShowHealthNumber, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Show armor", SettingKind::Boolean, &Settings::nametagShowArmor, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Held item", SettingKind::Boolean, &Settings::nametagShowHeld, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Background", SettingKind::Boolean, &Settings::nametagBackground, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Hide vanilla", SettingKind::Boolean, &Settings::nametagHideVanilla, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Only visible", SettingKind::Boolean, &Settings::nametagOnlyVisible, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Show distance", SettingKind::Boolean, &Settings::nametagShowDistance, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kIndicatorsSettings[] = {
  { T("Solo amenazas directas"), SettingKind::Boolean, &Settings::indicatorsThreatOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rango de detección"), SettingKind::Float, nullptr, &Settings::indicatorsRange, nullptr, 10.0f, 96.0f, 2.0f, " m" },
};

const SettingDefinition kInvWalkSettings[] = {
  { T("Container (cofres/hornos)"), SettingKind::Boolean, &Settings::invMoveContainer, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Inventory (inventario)"), SettingKind::Boolean, &Settings::invMoveInventory, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Permitir sprint"), SettingKind::Boolean, &Settings::invMoveAllowSprint, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Permitir sneak"), SettingKind::Boolean, &Settings::invMoveAllowSneak, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Girar en GUI (flechas)"), SettingKind::Boolean, &Settings::invMoveRotateInGui, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Velocidad de giro"), SettingKind::Float, nullptr, &Settings::invMoveRotateSpeed, nullptr, 1.0f, 10.0f, 0.5f, "" },
};

const SettingDefinition kInvManagerSettings[] = {
  { T("Tirar basura"), SettingKind::Boolean, &Settings::invManagerDropTrash, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Tirar duplicados"), SettingKind::Boolean, &Settings::invManagerDropDuplicates, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ordenar hotbar"), SettingKind::Boolean, &Settings::invManagerSortHotbar, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Bloques máx"), SettingKind::Float, nullptr, &Settings::invManagerMaxBlocks, nullptr, 64.0f, 512.0f, 64.0f, nullptr },
  { T("Modo silencioso"), SettingKind::Boolean, &Settings::invManagerSilent, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso acción"), SettingKind::Float, nullptr, &Settings::invManagerActionDelay, nullptr, 30.0f, 500.0f, 10.0f, " ms" },
  { T("Jitter retraso"), SettingKind::Float, nullptr, &Settings::invManagerJitter, nullptr, 0.0f, 80.0f, 5.0f, " ms" },
};

const SettingDefinition kChestStealerSettings[] = {
  { T("Inicio mín"), SettingKind::Float, nullptr, &Settings::chestStealerMinStart, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Inicio máx"), SettingKind::Float, nullptr, &Settings::chestStealerMaxStart, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Robo mín"), SettingKind::Float, nullptr, &Settings::chestStealerMinSteal, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Robo máx"), SettingKind::Float, nullptr, &Settings::chestStealerMaxSteal, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Aleatorio"), SettingKind::Boolean, &Settings::chestStealerShuffle, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso gaussiano"), SettingKind::Boolean, &Settings::chestStealerGaussian, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Cierre auto"), SettingKind::Boolean, &Settings::chestStealerAutoClose, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Cerrar si inv lleno"), SettingKind::Boolean, &Settings::chestStealerAutoCloseFull, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Cierre mín"), SettingKind::Float, nullptr, &Settings::chestStealerMinClose, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Cierre máx"), SettingKind::Float, nullptr, &Settings::chestStealerMaxClose, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Ignorar basura"), SettingKind::Boolean, &Settings::chestStealerIgnoreTrash, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Modo silencioso"), SettingKind::Boolean, &Settings::chestStealerSilent, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kStasisSettings[] = {
  { T("Pausar por knockback"), SettingKind::Boolean, &Settings::stasisPauseForKb, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ticks de pulso físico"), SettingKind::Integer, nullptr, nullptr, &Settings::stasisPulseTicks, 5.0f, 50.0f, 5.0f, " t" },
};

// --- PLAYER nuevo (roster JAR) + movidos de otras categorías ---
const SettingDefinition kNoFallSettings[] = {
  { T("Modo (0=Packet,1=Edit,2=NoGround,3=Vulcan,4=Cancel)"), SettingKind::Integer, nullptr, nullptr, &Settings::noFallMode, 0.0f, 4.0f, 1.0f, nullptr },
  { T("Distancia caída"), SettingKind::Float, nullptr, &Settings::noFallDistance, nullptr, 0.5f, 15.0f, 0.1f, " m" },
  { T("Ignorar vacío"), SettingKind::Boolean, &Settings::noFallIgnoreVoid, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kBridgeAssistSettings[] = {
  { T("Sneak auto (Eagle)"), SettingKind::Boolean, &Settings::bridgeAssistAutoSneak, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Auto colocar"), SettingKind::Boolean, &Settings::bridgeAssistAutoPlace, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Bloqueo pitch"), SettingKind::Boolean, &Settings::bridgeAssistPitchLock, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ángulo pitch"), SettingKind::Float, nullptr, &Settings::bridgeAssistPitchAngle, nullptr, 60.0f, 88.0f, 0.5f, "°" },
  { T("Snap yaw 45°/90°"), SettingKind::Boolean, &Settings::bridgeAssistYawSnap, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo bloques"), SettingKind::Boolean, &Settings::bridgeAssistBlocksOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo hacia atrás"), SettingKind::Boolean, &Settings::bridgeAssistOnlyBackwards, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Contador bloques"), SettingKind::Boolean, &Settings::bridgeAssistShowCounter, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Bloques activación"), SettingKind::Integer, nullptr, nullptr, &Settings::bridgeAssistActivationBlocks, 0.0f, 5.0f, 1.0f, " blk" },
  { T("Subida Y (Stairs)"), SettingKind::Boolean, &Settings::bridgeAssistYIncrease, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAntiVoidSettings[] = {
  { T("Modo (0=Collision,1=Bounce,2=Teleport)"), SettingKind::Integer, nullptr, nullptr, &Settings::antiVoidMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Caída mínima"), SettingKind::Float, nullptr, &Settings::antiVoidFallDistance, nullptr, 2.0f, 15.0f, 1.0f, " m" },
  { T("Activar en Y"), SettingKind::Float, nullptr, &Settings::antiVoidTriggerY, nullptr, -30.0f, 20.0f, 1.0f, nullptr },
  { T("Avisar en chat"), SettingKind::Boolean, &Settings::antiVoidMessage, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAntiAfkSettings[] = {
  { T("Retraso"), SettingKind::Float, nullptr, &Settings::antiAfkDelay, nullptr, 20.0f, 500.0f, 10.0f, " t" },
};
const SettingDefinition kAntiSuffocateSettings[] = {
  { "Swing", SettingKind::Boolean, &Settings::antiSuffocateSwing, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAutoBuffSettings[] = {
  { T("Modo (0=Normal,1=Legit,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoBuffMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Gapple si no hay buffs"), SettingKind::Boolean, &Settings::autoBuffGapple, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Máxima potencia"), SettingKind::Boolean, &Settings::autoBuffMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAutoHeadSettings[] = {
  { T("Umbral de vida"), SettingKind::Float, nullptr, &Settings::autoHeadThreshold, nullptr, 2.0f, 20.0f, 1.0f, " hp" },
  { T("Sólo en combate"), SettingKind::Boolean, &Settings::autoHeadOnlyCombat, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Cooldown", SettingKind::Boolean, &Settings::autoHeadCooldown, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Retraso mín"), SettingKind::Float, nullptr, &Settings::autoHeadMinDelay, nullptr, 5.0f, 300.0f, 5.0f, " s" },
  { T("Retraso máx"), SettingKind::Float, nullptr, &Settings::autoHeadMaxDelay, nullptr, 5.0f, 300.0f, 5.0f, " s" },
};
const SettingDefinition kAutoJumpSettings[] = {
  { T("Modo (0=Siempre,1=En muro)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoJumpMode, 0.0f, 1.0f, 1.0f, nullptr },
  { T("Prob. salto"), SettingKind::Float, nullptr, &Settings::autoJumpChance, nullptr, 50.0f, 100.0f, 5.0f, " %" },
  { T("Retraso mín"), SettingKind::Float, nullptr, &Settings::autoJumpMinDelay, nullptr, 0.0f, 10.0f, 1.0f, " t" },
  { T("Retraso máx"), SettingKind::Float, nullptr, &Settings::autoJumpMaxDelay, nullptr, 0.0f, 20.0f, 1.0f, " t" },
  { T("Sprint auto"), SettingKind::Boolean, &Settings::autoJumpSprint, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAutoPotionSettings[] = {
  { T("Modo (0=Normal,1=Legit,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::autoPotionMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Manzana dorada"), SettingKind::Boolean, &Settings::autoPotionGapple, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Enfriamiento"), SettingKind::Float, nullptr, &Settings::autoPotionCooldown, nullptr, 20.0f, 200.0f, 5.0f, " t" },
  { T("Máxima potencia"), SettingKind::Boolean, &Settings::autoPotionMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAutoPlaceSettings[] = {
  { T("Retraso mín"), SettingKind::Float, nullptr, &Settings::autoPlaceMinDelay, nullptr, 1.0f, 10.0f, 1.0f, " ms" },
  { T("Retraso máx"), SettingKind::Float, nullptr, &Settings::autoPlaceMaxDelay, nullptr, 1.0f, 20.0f, 1.0f, " ms" },
  { T("Requerir bloque"), SettingKind::Boolean, &Settings::autoPlaceRequireBlock, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo agachado"), SettingKind::Boolean, &Settings::autoPlaceOnlySneak, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Swing", SettingKind::Boolean, &Settings::autoPlaceSwing, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kFastUseSettings[] = {
  { T("Velocidad"), SettingKind::Float, nullptr, &Settings::fastUseSpeed, nullptr, 1.0f, 24.0f, 1.0f, nullptr },
};
const SettingDefinition kAutoRespawnSettings[] = {
  { T("Retraso"), SettingKind::Float, nullptr, &Settings::autoRespawnDelay, nullptr, 0.0f, 100.0f, 5.0f, " ms" },
};
const SettingDefinition kNoJumpDelaySettings[] = {
  { T("No con Scaffold"), SettingKind::Boolean, &Settings::noJumpDelayNotScaffold, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Sólo en combate"), SettingKind::Boolean, &Settings::noJumpDelayCombatOnly, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kNoRotateSettings[] = {
  { T("Modo (0=Silent,1=Cancel)"), SettingKind::Integer, nullptr, nullptr, &Settings::noRotateMode, 0.0f, 1.0f, 1.0f, nullptr },
};
const SettingDefinition kPotionsSettings[] = {
  { T("Anti ceguera"), SettingKind::Boolean, &Settings::potionsAntiBlind, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Anti náusea"), SettingKind::Boolean, &Settings::potionsAntiNausea, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Anti fatiga"), SettingKind::Boolean, &Settings::potionsAntiFatigue, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Anti lentitud"), SettingKind::Boolean, &Settings::potionsAntiSlowness, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ocultar partículas"), SettingKind::Boolean, &Settings::potionsHideParticles, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Limpiar deb. auto"), SettingKind::Boolean, &Settings::potionsAutoClear, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kMouseRawSettings[] = {
  { T("Sensibilidad"), SettingKind::Float, nullptr, &Settings::mouseRawSensitivity, nullptr, 0.1f, 2.5f, 0.05f, " x" },
  { T("Sin aceleración Win"), SettingKind::Boolean, &Settings::mouseRawBypass, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kNameHiderSettings[] = {
  { T("Ocultar propio"), SettingKind::Boolean, &Settings::nameHiderSelf, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ocultar en chat"), SettingKind::Boolean, &Settings::nameHiderChat, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ocultar placas"), SettingKind::Boolean, &Settings::nameHiderTags, nullptr, nullptr, 0, 0, 0, nullptr },
};

const SettingDefinition kAntiBotsSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::antiBotsRange, nullptr, 5.0f, 100.0f, 5.0f, " m" },
};
const SettingDefinition kAutoArmorSettings[] = {
  { T("Retraso"), SettingKind::Float, nullptr, &Settings::autoArmorDelay, nullptr, 40.0f, 800.0f, 20.0f, " ms" },
  { T("Solo mejor"), SettingKind::Boolean, &Settings::autoArmorOnlyBetter, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAutoGapSettings[] = {
  { T("Vida %"), SettingKind::Float, nullptr, &Settings::autoGapHealth, nullptr, 1.0f, 50.0f, 1.0f, " %" },
  { T("Retraso"), SettingKind::Float, nullptr, &Settings::autoGapDelay, nullptr, 100.0f, 5000.0f, 100.0f, " ms" },
  { T("Solo en combate"), SettingKind::Boolean, &Settings::autoGapOnlyCombat, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAutoRodSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::autoRodRange, nullptr, 3.0f, 12.0f, 0.5f, " m" },
  { T("Retraso clic"), SettingKind::Float, nullptr, &Settings::autoRodDelay, nullptr, 50.0f, 1000.0f, 50.0f, " ms" },
  { T("Ignorar equipo"), SettingKind::Boolean, &Settings::autoRodIgnoreTeammates, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo con KillAura"), SettingKind::Boolean, &Settings::autoRodOnlyKillAura, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kAutoWeaponSettings[] = {
  { T("Retraso hover"), SettingKind::Float, nullptr, &Settings::autoWeaponHoverDelay, nullptr, 0.0f, 20.0f, 1.0f, " t" },
  { T("Ignorar equipo"), SettingKind::Boolean, &Settings::autoWeaponIgnoreTeam, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo con clic"), SettingKind::Boolean, &Settings::autoWeaponOnlyLMB, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kBlockHitSettings[] = {
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::blockHitChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::blockHitRange, nullptr, 1.0f, 6.0f, 0.05f, " m" },
  { T("Acción mín."), SettingKind::Float, nullptr, &Settings::blockHitActionMin, nullptr, 1.0f, 500.0f, 5.0f, " ms" },
  { T("Acción máx."), SettingKind::Float, nullptr, &Settings::blockHitActionMax, nullptr, 1.0f, 500.0f, 5.0f, " ms" },
  { T("Cada N mín."), SettingKind::Integer, nullptr, nullptr, &Settings::blockHitOnceMin, 1.0f, 10.0f, 1.0f, nullptr },
  { T("Cada N máx."), SettingKind::Integer, nullptr, nullptr, &Settings::blockHitOnceMax, 1.0f, 10.0f, 1.0f, nullptr },
  { T("Post mín."), SettingKind::Float, nullptr, &Settings::blockHitPostMin, nullptr, 0.0f, 500.0f, 5.0f, " ms" },
  { T("Post máx."), SettingKind::Float, nullptr, &Settings::blockHitPostMax, nullptr, 0.0f, 500.0f, 5.0f, " ms" },
  { T("Modo (0=PRE, 1=POST, 2=Rise)"), SettingKind::Integer, nullptr, nullptr, &Settings::blockHitMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Solo en combo"), SettingKind::Boolean, &Settings::blockHitOnlyCombo, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Con click derecho"), SettingKind::Boolean, &Settings::blockHitRMB, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo en trade"), SettingKind::Boolean, &Settings::blockHitTradeOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Re-sprint al soltar"), SettingKind::Boolean, &Settings::blockHitResprint, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("No huyendo"), SettingKind::Boolean, &Settings::blockHitNoChase, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Limitar lejos", SettingKind::Boolean, &Settings::blockHitFar, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Distancia lejos"), SettingKind::Float, nullptr, &Settings::blockHitFarDist, nullptr, 1.0f, 6.0f, 0.05f, " m" },
  { T("No esprintando"), SettingKind::Boolean, &Settings::blockHitNoSprint, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("No con poca vida"), SettingKind::Boolean, &Settings::blockHitLowHP, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Umbral vida"), SettingKind::Float, nullptr, &Settings::blockHitLowHPValue, nullptr, 5.0f, 95.0f, 5.0f, " %" },
  { T("No en aire"), SettingKind::Boolean, &Settings::blockHitAirborne, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Soltar al golpear"), SettingKind::Boolean, &Settings::blockHitAutoUnblock, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Timing perfecto", SettingKind::Boolean, &Settings::blockHitPerfect, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Swing disparo", SettingKind::Float, nullptr, &Settings::blockHitSwingAt, nullptr, 1.0f, 6.0f, 1.0f, "/10" },
  { T("Hold máximo"), SettingKind::Float, nullptr, &Settings::blockHitMaxHold, nullptr, 60.0f, 400.0f, 10.0f, " ms" },
  { "Rebloqueo", SettingKind::Float, nullptr, &Settings::blockHitReblockDelay, nullptr, 40.0f, 400.0f, 10.0f, " ms" },
  { T("Unblock por slot"), SettingKind::Boolean, &Settings::blockHitSlotSwap, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Requerir espada/hacha", SettingKind::Boolean, &Settings::blockHitRequireWeapon, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("No contra bloqueadores"), SettingKind::Boolean, &Settings::blockHitNoTargetBlocking, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Requerir que te mire"), SettingKind::Boolean, &Settings::blockHitRequireFacing, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Ángulo de cara"), SettingKind::Float, nullptr, &Settings::blockHitFacingAngle, nullptr, 15.0f, 90.0f, 5.0f, "°" },
  { T("Hold adaptativo"), SettingKind::Boolean, &Settings::blockHitAdaptiveHold, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kBlockHitV2Settings[] = {
  { T("Modo (0=Man,1=Pre,2=Auto,3=Lag,4=Fake)"), SettingKind::Integer, nullptr, nullptr, &Settings::blockHitV2Mode, 0.0f, 4.0f, 1.0f, nullptr },
  { T("Frec. (0=Cada,1=1de2,2=1de3,3=Trade)"), SettingKind::Integer, nullptr, nullptr, &Settings::blockHitV2Freq, 0.0f, 3.0f, 1.0f, nullptr },
  { T("Hold mín."), SettingKind::Float, nullptr, &Settings::blockHitV2MinHold, nullptr, 20.0f, 80.0f, 5.0f, " ms" },
  { T("Hold máx."), SettingKind::Float, nullptr, &Settings::blockHitV2MaxHold, nullptr, 60.0f, 150.0f, 5.0f, " ms" },
};
const SettingDefinition kBlockHitV3Settings[] = {
  { "Mode (0=Manual, 1=Auto, 2=Predict, 3=Lag)", SettingKind::Integer, nullptr, nullptr, &Settings::blockHitV3Mode, 0.0f, 3.0f, 1.0f, nullptr },
  { "Require mouse down", SettingKind::Boolean, &Settings::blockHitV3RequireMouseDown, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Require block to be pressed", SettingKind::Boolean, &Settings::blockHitV3RequireBlockDown, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Target distance", SettingKind::Float, nullptr, &Settings::blockHitV3TargetDistance, nullptr, 1.0f, 6.0f, 0.1f, " m" },
  { "Target angle", SettingKind::Float, nullptr, &Settings::blockHitV3TargetAngle, nullptr, 10.0f, 180.0f, 5.0f, "°" },
  { "Block duration", SettingKind::Float, nullptr, &Settings::blockHitV3Duration, nullptr, 20.0f, 150.0f, 5.0f, " ms" },
  { "Allowed items: Swords", SettingKind::Boolean, &Settings::blockHitV3OnlySword, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Allowed items: Food", SettingKind::Boolean, &Settings::blockHitV3AllowFood, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Allowed items: Potions", SettingKind::Boolean, &Settings::blockHitV3AllowPotions, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Lag delay (min)", SettingKind::Float, nullptr, &Settings::blockHitV3LagMin, nullptr, 0.0f, 300.0f, 5.0f, " ms" },
  { "Lag delay (max)", SettingKind::Float, nullptr, &Settings::blockHitV3LagMax, nullptr, 0.0f, 300.0f, 5.0f, " ms" },
  { "Ignore manual block", SettingKind::Boolean, &Settings::blockHitV3IgnoreManualBlock, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Server-side block (C08: NoSlow flag)", SettingKind::Boolean, &Settings::blockHitV3ServerSide, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kJumpResetV2Settings[] = {
  { "Chance", SettingKind::Float, nullptr, &Settings::jumpResetV2Chance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { "Accuracy", SettingKind::Float, nullptr, &Settings::jumpResetV2Accuracy, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { "Water check", SettingKind::Boolean, &Settings::jumpResetV2WaterCheck, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Only when targeting", SettingKind::Boolean, &Settings::jumpResetV2OnlyWhenTargeting, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Target distance", SettingKind::Float, nullptr, &Settings::jumpResetV2TargetDistance, nullptr, 1.0f, 6.0f, 0.1f, " m" },
  { "Ground only", SettingKind::Boolean, &Settings::jumpResetV2GroundOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Movement factor", SettingKind::Float, nullptr, &Settings::jumpResetV2MovementFactor, nullptr, 0.5f, 1.5f, 0.05f, "x" },
  { "Min KB (blocks/tick)", SettingKind::Float, nullptr, &Settings::jumpResetV2MinKb, nullptr, 0.0f, 1.5f, 0.05f, nullptr },
  { "KB reduction (anti-KB if >0)", SettingKind::Float, nullptr, &Settings::jumpResetV2KbReduction, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { "Jump boost check", SettingKind::Boolean, &Settings::jumpResetV2JumpBoostCheck, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kClickAssistSettings[] = {
  { T("Clics extra"), SettingKind::Integer, nullptr, nullptr, &Settings::clickAssistExtra, 0.0f, 3.0f, 1.0f, nullptr },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::clickAssistChance, nullptr, 10.0f, 100.0f, 5.0f, " %" },
  { T("Retraso"), SettingKind::Float, nullptr, &Settings::clickAssistDelay, nullptr, 10.0f, 80.0f, 5.0f, " ms" },
};
const SettingDefinition kComboModeSettings[] = {
  { "Tap (ms)", SettingKind::Float, nullptr, &Settings::comboModeTapMs, nullptr, 30.0f, 250.0f, 10.0f, " ms" },
  { "Cooldown", SettingKind::Float, nullptr, &Settings::comboModeCooldownMs, nullptr, 100.0f, 2000.0f, 50.0f, " ms" },
  { T("Solo espada"), SettingKind::Boolean, &Settings::comboModeOnlySword, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kComboStrafeSettings[] = {
  { T("Modo (0=Legit,1=Normal,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::comboStrafeMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Máxima potencia"), SettingKind::Boolean, &Settings::comboStrafeMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kCriticalsModSettings[] = {
  { T("Modo (0=Paq,1=Hop,2=Salto,3=Off,4=Vis)"), SettingKind::Integer, nullptr, nullptr, &Settings::criticalsModMode, 0.0f, 4.0f, 1.0f, nullptr },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::criticalsModChance, nullptr, 1.0f, 100.0f, 5.0f, " %" },
  { T("Retraso (ticks)"), SettingKind::Integer, nullptr, nullptr, &Settings::criticalsModDelay, 0.0f, 10.0f, 1.0f, " t" },
  { T("Solo en suelo"), SettingKind::Boolean, &Settings::criticalsModOnlyGrounded, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo en combate"), SettingKind::Boolean, &Settings::criticalsModOnlyCombat, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kDelayRemoverSettings[] = {
  { T("Quitar delay golpe"), SettingKind::Boolean, &Settings::delayRemoverHitDelay, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Inteligente", SettingKind::Boolean, &Settings::delayRemoverSmart, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Quitar delay rotura"), SettingKind::Boolean, &Settings::delayRemoverBreakDelay, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Quitar anim. swing"), SettingKind::Boolean, &Settings::delayRemoverSwingAnim, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kFastBowSettings[] = {
  { T("Carga mín. (ticks)"), SettingKind::Float, nullptr, &Settings::fastBowMinCharge, nullptr, 5.0f, 20.0f, 1.0f, " t" },
  { T("Solo apuntando"), SettingKind::Boolean, &Settings::fastBowOnlyAiming, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo con KillAura"), SettingKind::Boolean, &Settings::fastBowOnlyKillAura, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kHitflickSettings[] = {
  { T("Ángulo"), SettingKind::Float, nullptr, &Settings::hitflickAngle, nullptr, 15.0f, 180.0f, 5.0f, "°" },
  { T("Cada N"), SettingKind::Integer, nullptr, nullptr, &Settings::hitflickOnceEvery, 1.0f, 10.0f, 1.0f, nullptr },
  { T("Dirección (0=I,1=D,2=A,3=R)"), SettingKind::Integer, nullptr, nullptr, &Settings::hitflickDirection, 0.0f, 3.0f, 1.0f, nullptr },
};
const SettingDefinition kKBBoostSettings[] = {
  { T("Modo (0=Nrm,1=Legit,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::kbBoostMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Máxima potencia"), SettingKind::Boolean, &Settings::kbBoostMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kKeepRangeSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::keepRangeRange, nullptr, 0.0f, 6.0f, 0.1f, " m" },
  { T("Rango borde"), SettingKind::Float, nullptr, &Settings::keepRangeEdge, nullptr, 0.0f, 6.0f, 1.0f, " m" },
  { T("Modo (0=Stop, 1=Atrás)"), SettingKind::Integer, nullptr, nullptr, &Settings::keepRangeMode, 0.0f, 1.0f, 1.0f, nullptr },
  { "Combo inicio", SettingKind::Float, nullptr, &Settings::keepRangeCombo, nullptr, 0.0f, 6.0f, 1.0f, nullptr },
  { T("Respetar borde"), SettingKind::Boolean, &Settings::keepRangeDisableEdge, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kKnockbackDelaySettings[] = {
  { T("Retraso aire"), SettingKind::Float, nullptr, &Settings::kbDelayAir, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { T("Retraso suelo"), SettingKind::Float, nullptr, &Settings::kbDelayGround, nullptr, 0.0f, 500.0f, 10.0f, " ms" },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::kbDelayChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Solo espadas"), SettingKind::Boolean, &Settings::kbDelayOnlySwords, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Requerir objetivo"), SettingKind::Boolean, &Settings::kbDelayRequireTarget, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kMoreKBSettings[] = {
  { T("Modo (0-5, ver ayuda)"), SettingKind::Integer, nullptr, nullptr, &Settings::moreKbMode, 0.0f, 5.0f, 1.0f, nullptr },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::moreKbChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
};
const SettingDefinition kNoHitDelaySettings[] = {
  { T("Respetar minería"), SettingKind::Boolean, &Settings::noHitDelayDontMine, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kRegenSettings[] = {
  { T("Vida bajo"), SettingKind::Float, nullptr, &Settings::regenHealthBelow, nullptr, 1.0f, 20.0f, 1.0f, " hp" },
  { T("Paquetes"), SettingKind::Float, nullptr, &Settings::regenPackets, nullptr, 5.0f, 100.0f, 5.0f, nullptr },
  { T("Solo en suelo"), SettingKind::Boolean, &Settings::regenOnlyGrounded, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kRodAimbotSettings[] = {
  { T("Rango"), SettingKind::Float, nullptr, &Settings::rodAimbotRange, nullptr, 1.0f, 10.0f, 0.1f, " m" },
  { "FOV", SettingKind::Float, nullptr, &Settings::rodAimbotFov, nullptr, 10.0f, 180.0f, 5.0f, "°" },
  { T("Velocidad"), SettingKind::Float, nullptr, &Settings::rodAimbotSpeed, nullptr, 1.0f, 30.0f, 1.0f, nullptr },
  { "Aleatoriedad", SettingKind::Float, nullptr, &Settings::rodAimbotRandomness, nullptr, 0.0f, 1.5f, 0.05f, nullptr },
  { T("Predecir caída"), SettingKind::Boolean, &Settings::rodAimbotPredictDrop, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo jugadores"), SettingKind::Boolean, &Settings::rodAimbotOnlyPlayers, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo lanzando"), SettingKind::Boolean, &Settings::rodAimbotCastingOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Rotación (0=Suave,1=Directa)"), SettingKind::Integer, nullptr, nullptr, &Settings::rodAimbotRotation, 0.0f, 1.0f, 1.0f, nullptr },
};
const SettingDefinition kShiftTapSettings[] = {
  { "Ticks", SettingKind::Integer, nullptr, nullptr, &Settings::shiftTapTicks, 1.0f, 5.0f, 1.0f, " t" },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::shiftTapChance, nullptr, 10.0f, 100.0f, 5.0f, " %" },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::shiftTapRange, nullptr, 2.0f, 4.5f, 0.1f, " m" },
};
const SettingDefinition kSTapSettings[] = {
  { T("Acción mín."), SettingKind::Float, nullptr, &Settings::sTapActionMin, nullptr, 1.0f, 500.0f, 5.0f, " ms" },
  { T("Acción máx."), SettingKind::Float, nullptr, &Settings::sTapActionMax, nullptr, 1.0f, 500.0f, 5.0f, " ms" },
  { T("Cada N mín."), SettingKind::Integer, nullptr, nullptr, &Settings::sTapOnceMin, 1.0f, 10.0f, 1.0f, nullptr },
  { T("Cada N máx."), SettingKind::Integer, nullptr, nullptr, &Settings::sTapOnceMax, 1.0f, 10.0f, 1.0f, nullptr },
  { T("Post mín."), SettingKind::Float, nullptr, &Settings::sTapPostMin, nullptr, 0.0f, 500.0f, 5.0f, " ms" },
  { T("Post máx."), SettingKind::Float, nullptr, &Settings::sTapPostMax, nullptr, 0.0f, 500.0f, 5.0f, " ms" },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::sTapChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::sTapRange, nullptr, 1.0f, 6.0f, 0.05f, " m" },
  { T("Modo (0=PRE, 1=POST)"), SettingKind::Integer, nullptr, nullptr, &Settings::sTapMode, 0.0f, 1.0f, 1.0f, nullptr },
};
const SettingDefinition kSuperKBSettings[] = {
  { "Fuerza", SettingKind::Float, nullptr, &Settings::superKbStrength, nullptr, 0.1f, 2.0f, 0.05f, nullptr },
  { T("Solo espada"), SettingKind::Boolean, &Settings::superKbOnlySword, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Vertical", SettingKind::Boolean, &Settings::superKbVertical, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kTargetStrafeSettings[] = {
  { T("Rango máx."), SettingKind::Float, nullptr, &Settings::targetStrafeRange, nullptr, 1.0f, 10.0f, 0.5f, " m" },
  { T("Velocidad"), SettingKind::Float, nullptr, &Settings::targetStrafeSpeed, nullptr, 0.05f, 1.0f, 0.01f, nullptr },
  { T("Solo atacando"), SettingKind::Boolean, &Settings::targetStrafeOnlyAttacking, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo en movimiento"), SettingKind::Boolean, &Settings::targetStrafeOnlyMoving, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo con espacio"), SettingKind::Boolean, &Settings::targetStrafeSpaceOnly, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kThrowAuraSettings[] = {
  { T("Rango mín."), SettingKind::Float, nullptr, &Settings::throwAuraMinRange, nullptr, 2.0f, 10.0f, 0.2f, " m" },
  { T("Rango máx."), SettingKind::Float, nullptr, &Settings::throwAuraMaxRange, nullptr, 5.0f, 32.0f, 0.5f, " m" },
  { "Cooldown", SettingKind::Float, nullptr, &Settings::throwAuraCooldown, nullptr, 100.0f, 2000.0f, 25.0f, " ms" },
  { T("Volver al slot"), SettingKind::Boolean, &Settings::throwAuraSwitchBack, nullptr, nullptr, 0, 0, 0, nullptr },
  { T("Solo jugadores"), SettingKind::Boolean, &Settings::throwAuraOnlyPlayers, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kTickBaseSettings[] = {
  { "Ticks extra", SettingKind::Float, nullptr, &Settings::tickBaseExtraTicks, nullptr, 1.0f, 5.0f, 1.0f, " t" },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::tickBaseRange, nullptr, 3.0f, 6.0f, 0.1f, " m" },
  { "Cooldown", SettingKind::Float, nullptr, &Settings::tickBaseCooldown, nullptr, 4.0f, 20.0f, 1.0f, " t" },
};
const SettingDefinition kWTapSettings[] = {
  { T("Acción mín."), SettingKind::Float, nullptr, &Settings::wTapActionMin, nullptr, 1.0f, 500.0f, 5.0f, " ms" },
  { T("Acción máx."), SettingKind::Float, nullptr, &Settings::wTapActionMax, nullptr, 1.0f, 500.0f, 5.0f, " ms" },
  { T("Cada N mín."), SettingKind::Integer, nullptr, nullptr, &Settings::wTapOnceMin, 1.0f, 10.0f, 1.0f, nullptr },
  { T("Cada N máx."), SettingKind::Integer, nullptr, nullptr, &Settings::wTapOnceMax, 1.0f, 10.0f, 1.0f, nullptr },
  { T("Post mín."), SettingKind::Float, nullptr, &Settings::wTapPostMin, nullptr, 0.0f, 500.0f, 5.0f, " ms" },
  { T("Post máx."), SettingKind::Float, nullptr, &Settings::wTapPostMax, nullptr, 0.0f, 500.0f, 5.0f, " ms" },
  { "Probabilidad", SettingKind::Float, nullptr, &Settings::wTapChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
  { T("Rango"), SettingKind::Float, nullptr, &Settings::wTapRange, nullptr, 1.0f, 6.0f, 0.05f, " m" },
  { T("Modo (0=PRE, 1=POST, 2=Silent)"), SettingKind::Integer, nullptr, nullptr, &Settings::wTapMode, 0.0f, 2.0f, 1.0f, nullptr },
  { T("Preferencia (0=KB, 1=Críticos)"), SettingKind::Integer, nullptr, nullptr, &Settings::wTapPreference, 0.0f, 1.0f, 1.0f, nullptr },
  { "Select Hits", SettingKind::Boolean, &Settings::wTapSelectHits, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Release Delay", SettingKind::Float, nullptr, &Settings::wTapReleaseDelay, nullptr, 0.0f, 500.0f, 50.0f, " ms" },
  { "Re-press Delay", SettingKind::Float, nullptr, &Settings::wTapRepressDelay, nullptr, 0.0f, 500.0f, 50.0f, " ms" },
};

// ===========================================================================
// MOVEMENT (spec JAR net.enterprise.client.module.movement)
// ===========================================================================
const SettingDefinition kSprintSettings[] = {
  { "Omni Sprint", SettingKind::Boolean, &Settings::sprintOmniSprint, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kFastStopSettings[] = {
  { T("Sólo en suelo"), SettingKind::Boolean, &Settings::fastStopGroundOnly, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kStepSettings[] = {
  { T("Modo (0=Normal,1=Legit,2=Blatant)"), SettingKind::Integer, nullptr, nullptr, &Settings::stepMode, 0.0f, 2.0f, 1.0f, nullptr },
  { "Max Power", SettingKind::Boolean, &Settings::stepMaxPower, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kIceSpeedSettings[] = {
  { T("Deslizamiento"), SettingKind::Float, nullptr, &Settings::iceSpeedSlipperiness, nullptr, 0.96f, 1.05f, 0.001f, "x" },
  { "Packed ice", SettingKind::Boolean, &Settings::iceSpeedPackedIce, nullptr, nullptr, 0, 0, 0, nullptr },
};
const SettingDefinition kSnapTapSettings[] = {
  { T("Modo (0=Both,1=Strafe,2=W/S)"), SettingKind::Integer, nullptr, nullptr, &Settings::snapTapMode, 0.0f, 2.0f, 1.0f, nullptr },
};

const SettingDefinition kTriggerbotSettings[] = {
  { "CPS", SettingKind::Float, nullptr, &Settings::triggerbotCps, nullptr, 1.0f, 20.0f, 0.5f, " cps" },
  { "Mouse Over Delay", SettingKind::Float, nullptr, &Settings::triggerbotDelay, nullptr, 0.0f, 200.0f, 5.0f, " ms" },
  { "Extra Delay", SettingKind::Float, nullptr, &Settings::triggerbotExtraDelay, nullptr, -20.0f, 20.0f, 1.0f, " t" },
  { "Air Crits", SettingKind::Boolean, &Settings::triggerbotAirCrits, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Limit to Weapons", SettingKind::Boolean, &Settings::triggerbotWeaponsOnly, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Require Mouse Down", SettingKind::Boolean, &Settings::triggerbotRequireMouseDown, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Miss Chance", SettingKind::Float, nullptr, &Settings::triggerbotMissChance, nullptr, 0.0f, 100.0f, 1.0f, " %" },
  { "Select First Hit", SettingKind::Boolean, &Settings::triggerbotSelectFirstHit, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Shield Check", SettingKind::Boolean, &Settings::triggerbotShieldCheck, nullptr, nullptr, 0, 0, 0, nullptr },
  { "Early Hit Chance", SettingKind::Float, nullptr, &Settings::triggerbotEarlyHitChance, nullptr, 0.0f, 100.0f, 5.0f, " %" },
};

// ===========================================================================
// LISTA MAESTRA DE DEFINICIONES REGISTRADAS
// ===========================================================================
const Definition kDefinitions[] = {
  // COMBATE (17) - solo modulos integrados de Slinky
  { "aimassist",     "AimAssist",      T("asistencia de apuntado gradual"),     Category::Combat, &Settings::aimAssistEnabled,     &Settings::aimAssistKey,     kAimSettings, sizeof(kAimSettings) / sizeof(kAimSettings[0]) },
  { "autoblock",     "AutoBlock",      T("bloquea con espada al estar en rango"), Category::Combat, &Settings::autoBlockEnabled,     &Settings::autoBlockKey,     kAutoBlockSettings, sizeof(kAutoBlockSettings) / sizeof(kAutoBlockSettings[0]) },
  { "autoclicker",   "AutoClicker",    T("autoclicker del JAR"),                Category::Combat, &Settings::slinkyAutoClickerEnabled, &Settings::slinkyAutoClickerKey, nullptr, 0 },
  { "autoweapon",    "AutoWeapon",     T("mejor espada al apuntar"),            Category::Combat, &Settings::autoWeaponEnabled,   &Settings::autoWeaponKey,    kAutoWeaponSettings, sizeof(kAutoWeaponSettings) / sizeof(kAutoWeaponSettings[0]) },
  { "backtrack",     "Backtrack",      T("retiene posicion previa del objetivo"), Category::Combat, &Settings::backtrackEnabled,     &Settings::backtrackKey,     kBackTrackSettings, sizeof(kBackTrackSettings) / sizeof(kBackTrackSettings[0]) },
  { "criticals",     "Criticals",      T("criticos en cada ataque"),            Category::Combat, &Settings::criticalsModEnabled, &Settings::criticalsModKey, kCriticalsModSettings, sizeof(kCriticalsModSettings) / sizeof(kCriticalsModSettings[0]) },
  { "hitselect",     "HitSelect",      T("descarta ataques no optimos"),        Category::Combat, &Settings::hitSelectEnabled,      &Settings::hitSelectKey,      kHitSelectSettings, sizeof(kHitSelectSettings) / sizeof(kHitSelectSettings[0]) },
  { "hitboxes",      "Hitboxes",       T("expande la caja de colision enemiga"), Category::Combat, &Settings::hitboxesEnabled,      &Settings::hitboxesKey,      kHitboxesSettings, sizeof(kHitboxesSettings) / sizeof(kHitboxesSettings[0]) },
  { "knockbackdelay", "KnockbackDelay", T("retrasa knockback en trade"),        Category::Combat, &Settings::kbDelayEnabled,      &Settings::kbDelayKey,       kKnockbackDelaySettings, sizeof(kKnockbackDelaySettings) / sizeof(kKnockbackDelaySettings[0]) },
  { "knockbackdisplace", "KnockbackDisplace", T("empuja al enemigo en angulo diagonal"), Category::Combat, &Settings::displaceEnabled, &Settings::displaceKey, kDisplaceSettings, sizeof(kDisplaceSettings) / sizeof(kDisplaceSettings[0]) },
  { "lagrange",      "LagRange",       T("retiene paquetes entrantes en rango"), Category::Combat, &Settings::lagRangeEnabled,     &Settings::lagRangeKey,      kLagRangeSettings, sizeof(kLagRangeSettings) / sizeof(kLagRangeSettings[0]) },
  { "piercing",      "Piercing",       T("atraviesa amigos, bots y no-jugadores"), Category::Combat, &Settings::piercingEnabled,     &Settings::piercingKey,      kPiercingSettings, sizeof(kPiercingSettings) / sizeof(kPiercingSettings[0]) },
  { "reach",         "Reach",          T("extiende el alcance de golpe y bloques"), Category::Combat, &Settings::reachEnabled,         &Settings::reachKey,         kReachSettings, sizeof(kReachSettings) / sizeof(kReachSettings[0]) },
  { "sprintreset",   "SprintReset",    T("reinicio de sprint para maximizar knockback"), Category::Combat, &Settings::sprintResetEnabled, &Settings::sprintResetKey, kSprintResetSettings, sizeof(kSprintResetSettings) / sizeof(kSprintResetSettings[0]) },
  { "timerrange",    "TimerRange",     T("congela el timer para alcanzar"),     Category::Combat, &Settings::slinkyTimerRangeEnabled, &Settings::slinkyTimerRangeKey, nullptr, 0 },
  { "velocity",      "Velocity",       T("reduce o pospone el empuje recibido"), Category::Combat, &Settings::velocityEnabled,      &Settings::velocityKey,      kVelocitySettings, sizeof(kVelocitySettings) / sizeof(kVelocitySettings[0]) },
  { "weapons",       "Weapons",        T("items que cuentan como arma"),        Category::Combat, &Settings::slinkyWeaponsEnabled, &Settings::slinkyWeaponsKey, nullptr, 0 },
  { "ghosthand",     "GhostHand",      T("interactua con el bloque tras la entidad"), Category::Combat, &Settings::ghostHandEnabled, &Settings::ghostHandKey, nullptr, 0 },
  { "noitemrelease", "NoItemRelease",  T("no suelta el item al minar"), Category::Combat, &Settings::noItemReleaseEnabled, &Settings::noItemReleaseKey, nullptr, 0 },

  // PLAYER (20) - solo modulos integrados de Slinky (categoria UTILITY)
  { "antibot",       "AntiBot",        T("descarta jugadores bot del cliente"), Category::Player, &Settings::antiBotsEnabled,      &Settings::antiBotsKey,      nullptr, 0 },
  { "autopot",       "AutoPot",        T("pociones de curacion al bajar vida"),  Category::Player, &Settings::autoPotionEnabled,    &Settings::autoPotionKey,    nullptr, 0 },
  { "autorod",       "AutoRod",        T("usa la cana contra el objetivo"),      Category::Player, &Settings::autoRodEnabled,       &Settings::autoRodKey,       nullptr, 0 },
  { "autosoup",      "AutoSoup",       T("come sopa al bajar vida"),             Category::Player, &Settings::autoSoupEnabled,      &Settings::autoSoupKey,      nullptr, 0 },
  { "blink",         "Blink",          T("retencion/movimiento de paquetes"),    Category::Player, &Settings::blinkEnabled,         &Settings::blinkKey,         nullptr, 0 },
  { "blockin",       "BlockIn",        T("se encierra con bloques"),             Category::Player, &Settings::blockInEnabled,       &Settings::blockInKey,       nullptr, 0 },
  { "bridgeassist",  "BridgeAssist",   T("eagle + auto place + pitch lock"),     Category::Player, &Settings::bridgeAssistEnabled,  &Settings::bridgeAssistKey,  nullptr, 0 },
  { "cheststealer",  "ChestStealer",   T("roba cofres automaticamente"),         Category::Player, &Settings::chestStealerEnabled,  &Settings::chestStealerKey,  nullptr, 0 },
  { "clutch",        "Clutch",         T("te salva de caidas colocando bloques"),Category::Player, &Settings::clutchEnabled,        &Settings::clutchKey,        nullptr, 0 },
  { "debug",         "Debug",          T("avisos de estado en el chat"),         Category::Player, &Settings::debugEnabled,         &Settings::debugKey,         nullptr, 0 },
  { "fakelag",       "FakeLag",        T("retrasa paquetes de entrada/salida"),  Category::Player, &Settings::fakeLagEnabled,       &Settings::fakeLagKey,       nullptr, 0 },
  { "fastplace",     "FastPlace",      T("elimina el retardo de colocacion"),    Category::Player, &Settings::fastPlaceEnabled,     &Settings::fastPlaceKey,     nullptr, 0 },
  { "friends",       "Friends",        T("marca jugadores como amigos"),         Category::Player, &Settings::friendsEnabled,       &Settings::friendsKey,       nullptr, 0 },
  { "invmanager",    "InvManager",     T("equipa armadura y ordena inventario"), Category::Player, &Settings::invManagerEnabled,    &Settings::invManagerKey,    nullptr, 0 },
  { "nohitdelay",    "NoHitDelay",     T("quita el retardo de golpe"),           Category::Player, &Settings::noHitDelayEnabled,    &Settings::noHitDelayKey,    nullptr, 0 },
  { "nousedelay",    "NoUseDelay",     T("quita el retardo entre usos de item"), Category::Player, &Settings::noUseDelayEnabled,    &Settings::noUseDelayKey,    nullptr, 0 },
  { "pingfix",       "PingFix",        T("prioriza los keep-alive"),             Category::Player, &Settings::pingFixEnabled,       &Settings::pingFixKey,       nullptr, 0 },
  { "refill",        "Refill",         T("rellena pociones y sopa del hotbar"),  Category::Player, &Settings::refillEnabled,        &Settings::refillKey,        nullptr, 0 },
  { "teams",         "Teams",          T("trata colores de equipo como aliados"),Category::Player, &Settings::teamsEnabled,         &Settings::teamsKey,         nullptr, 0 },
  { "timer",         "Timer",          T("acelera el tick del cliente"),         Category::Player, &Settings::timerEnabled,         &Settings::timerKey,         nullptr, 0 },

  // MOVIMIENTO (10) - solo modulos integrados de Slinky
  { "fastaccel",     "FastAccel",     T("acelera hacia el limite de velocidad"), Category::Movement, &Settings::slinkyFastAccelEnabled, &Settings::slinkyFastAccelKey, nullptr, 0 },
  { "instantstop",   "InstantStop",   T("frena en seco al soltar W"),           Category::Movement, &Settings::fastStopEnabled,       &Settings::fastStopKey,       kFastStopSettings, sizeof(kFastStopSettings) / sizeof(kFastStopSettings[0]) },
  { "invwalk",       "InvWalk",       T("moverse con menus abiertos"),          Category::Movement, &Settings::invWalkEnabled,        &Settings::invWalkKey,        kInvWalkSettings, sizeof(kInvWalkSettings) / sizeof(kInvWalkSettings[0]) },
  { "keepsprint",    "KeepSprint",    T("conserva el impulso al golpear"),      Category::Movement, &Settings::keepSprintEnabled,     &Settings::keepSprintKey,     kKeepSprintSettings, sizeof(kKeepSprintSettings) / sizeof(kKeepSprintSettings[0]) },
  { "nojumpdelay",   "NoJumpDelay",   T("quita el retraso entre saltos"),       Category::Movement, &Settings::noJumpDelayEnabled,    &Settings::noJumpDelayKey,    kNoJumpDelaySettings, sizeof(kNoJumpDelaySettings) / sizeof(kNoJumpDelaySettings[0]) },
  { "noslow",        "NoSlow",        T("sin ralentizacion al usar items"),     Category::Movement, &Settings::noSlowEnabled,         &Settings::noSlowKey,         kNoSlowSettings, sizeof(kNoSlowSettings) / sizeof(kNoSlowSettings[0]) },
  { "nullmove",      "NullMove",      T("anula direcciones opuestas (SOCD)"),   Category::Movement, &Settings::slinkyNullMoveEnabled, &Settings::slinkyNullMoveKey, nullptr, 0 },
  { "speed",         "Speed",         T("velocidad de movimiento"),             Category::Movement, &Settings::speedEnabled,          &Settings::speedKey,          nullptr, 0 },
  { "sprint",        "Sprint",        T("auto-sprint con condiciones"),         Category::Movement, &Settings::sprintEnabled,         &Settings::sprintKey,         kSprintSettings, sizeof(kSprintSettings) / sizeof(kSprintSettings[0]) },
  { "strafe",        "Strafe",        T("redirige el movimiento lateral"),      Category::Movement, &Settings::slinkyStrafeEnabled,   &Settings::slinkyStrafeKey,   nullptr, 0 },

  // RENDER (15) - solo modulos integrados de Slinky (categoria RENDER)
  { "player_esp",    "PlayerESP",      T("cajas/health de jugadores por paredes"), Category::Visual, &Settings::playersEnabled, &Settings::playersKey, nullptr, 0 },
  { "chest_esp",     "ChestESP",       T("resalta cofres y contenedores"), Category::Visual, &Settings::chestEspEnabled, &Settings::chestEspKey, nullptr, 0 },
  { "item_esp",      "ItemESP",        T("cajas de objetos en el suelo"), Category::Visual, &Settings::itemEspEnabled, &Settings::itemEspKey, nullptr, 0 },
  { "block_esp",     "BlockESP",       T("resalta bloques configurados"), Category::Visual, &Settings::blockEspEnabled, &Settings::blockEspKey, nullptr, 0 },
  { "chams",         "Chams",          T("cuerpo a traves de paredes"), Category::Visual, &Settings::chamsEnabled, &Settings::chamsKey, nullptr, 0 },
  { "nametags",      "Nametags",       T("etiquetas propias con vida y equipo"), Category::Visual, &Settings::nametagEnabled, &Settings::nametagKey, nullptr, 0 },
  { "name_tags",     "NametagsV2",     T("etiquetas de Slinky (Name Tags)"), Category::Visual, &Settings::slinkyNameTagsV2Enabled, &Settings::slinkyNameTagsV2Key, nullptr, 0 },
  { "trajectories",  "Trajectories",   T("prediccion del arco al apuntar"), Category::Visual, &Settings::trajectoriesEnabled, &Settings::trajectoriesKey, nullptr, 0 },
  { "indicators",    "Indicators",     T("alerta perimetral de proyectiles"), Category::Visual, &Settings::indicatorsEnabled, &Settings::indicatorsKey, nullptr, 0 },
  { "freelook",      "FreeLook",       T("mira libre sin cambiar direccion"), Category::Visual, &Settings::freeLookEnabled, &Settings::freeLookKey, nullptr, 0 },
  { "nohurtcam",     "NoHurtCam",      T("quita el flash rojo al recibir dano"), Category::Visual, &Settings::visualNoHurtCamEnabled, &Settings::visualNoHurtCamKey, nullptr, 0 },
  { "antidebuff",    "AntiDebuff",     T("quita ceguera y nausea del cliente"), Category::Visual, &Settings::antiDebuffEnabled, &Settings::antiDebuffKey, nullptr, 0 },
  { "pointers",      "Pointers",       T("flechas hacia jugadores fuera de vista"), Category::Visual, &Settings::pointersEnabled, &Settings::pointersKey, nullptr, 0 },

  // WORLD (4) - solo modulos integrados de Slinky (categoria WORLD)
  { "safewalk",      "SafeWalk",       T("factor de movimiento seguro en suelo"), Category::World, &Settings::safewalkEnabled, &Settings::safewalkKey, nullptr, 0 },
  { "itemusefix",    "ItemUseFix",     T("arregla el uso de item tras romper"), Category::World, &Settings::itemUseFixEnabled, &Settings::itemUseFixKey, nullptr, 0 },
  { "autotool",      "AutoTool",       T("mejor herramienta al picar"), Category::World, &Settings::autoToolEnabled, &Settings::autoToolKey, nullptr, 0 },
  { "fastmine",      "FastMine",       T("rompe bloques mas rapido"), Category::World, &Settings::fastBreakEnabled, &Settings::fastBreakKey, nullptr, 0 },
};

} // namespace

const Definition* All() { return kDefinitions; }
std::size_t Count() { return sizeof(kDefinitions) / sizeof(kDefinitions[0]); }

const char* CategoryName(Category category) {
  switch (category) {
  case Category::Combat: return T("Combate");
  case Category::Movement: return T("Movimiento");
  case Category::Player: return "Player";
  case Category::Utility: return "Utilidad";
  case Category::Visual: return "Render";
  case Category::World: return "World";
  default: return "General";
  }
}

} // namespace Modules
