#include "Util/Config.h"
#include "Modules/SlinkyCombat.h"
#include "Modules/SlinkyMovement.h"
#include "Modules/SlinkyPlayer.h"
#include "Modules/SlinkyVisual.h"
#include "Modules/SlinkyWorld.h"
#include "Util/Json.h"
#include "Util/ModuleList.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

// ===========================================================================
//  TABLA DE CAMPOS PERSISTIDOS  (fuente de verdad unica)
// ---------------------------------------------------------------------------
// Antes, Save() y Load() eran dos listas escritas a mano: al anadir un modulo
// o una subconfiguracion habia que acordarse de tocar las dos, y cuando no se
// hacia el ajuste NO se guardaba (RightClicker, killAuraMinCps/killAuraFov,
// noSlow*, invManager*, chestStealer*, aimBot*, ... 117 campos, ademas del
// keybind del RightClicker) o se guardaba pero no se volvia a leer nunca
// (uiScale, uiGlow, glowIntensity, blurIntensity, themeBaseColor, hud*,
// backgroundNoise, animatedHaze, reduceMotion, las posiciones de las ventanas).
//
// Ahora hay UNA entrada por campo con: la clave del archivo (se conservan los
// nombres historicos, asi las configs viejas siguen cargando), como se
// escribe, como se lee (con limites opcionales) y como entra en la huella del
// estado que usa el autoguardado. Anadir un campo nuevo = UNA linea mas.
//
// Campos que NO se persisten a proposito: menuOpen y selfDestruct (son estado
// de la sesion, no preferencias).
// ===========================================================================
namespace Config {
namespace {

inline bool ParseBool(const std::string& v) { return v == "1" || v == "true"; }

// El autoguardado escribe desde el hilo de modulos y los botones del menu
// desde el hilo de render: el archivo se serializa con un mutex para que dos
// guardados simultaneos nunca se pisen (el .tmp es el mismo para todos).
std::mutex& SaveMutex() {
  static std::mutex m;
  return m;
}

// Huella FNV-1a de un valor: detecta cambios sin comparar campo a campo.
inline void HashBytes(size_t& h, const void* data, size_t n) {
  const unsigned char* p = static_cast<const unsigned char*>(data);
  for (size_t i = 0; i < n; ++i) {
    h ^= p[i];
    h *= 1099511628211ull;
  }
}
template <typename T>
inline void HashVal(size_t& h, const T& v) { HashBytes(h, &v, sizeof(T)); }

struct Field {
  const char* key;
  void (*write)(std::ostream&, const Settings&);
  bool (*read)(Settings&, const std::string&);
  void (*hash)(size_t&, const Settings&);
};

// --- Macros de campo -------------------------------------------------------
// `member` es siempre un miembro directo de Settings (los layouts entran como
// clickGuiLayout.x). `lo`/`hi` acotan lo que se acepta al leer un archivo
// editado a mano o escrito por una version con otro rango.
#define FB(key, member)                                                                      \
  { key,                                                                                     \
    [](std::ostream& f, const Settings& s) { f << key "=" << (s.member ? 1 : 0) << "\n"; }, \
    [](Settings& s, const std::string& v) { s.member = ParseBool(v); return true; },         \
    [](size_t& h, const Settings& s) { HashVal(h, s.member ? 1u : 0u); } }

#define FI(key, member)                                                                      \
  { key,                                                                                     \
    [](std::ostream& f, const Settings& s) { f << key "=" << s.member << "\n"; },           \
    [](Settings& s, const std::string& v) { s.member = std::atoi(v.c_str()); return true; }, \
    [](size_t& h, const Settings& s) { HashVal(h, s.member); } }

#define FIC(key, member, lo, hi)                            \
  { key,                                                    \
    [](std::ostream& f, const Settings& s) {               \
      f << key "=" << s.member << "\n";                     \
    },                                                      \
    [](Settings& s, const std::string& v) {                 \
      const int x = std::atoi(v.c_str());                   \
      s.member = (x < (lo) ? (lo) : (x > (hi) ? (hi) : x)); \
      return true;                                          \
    },                                                      \
    [](size_t& h, const Settings& s) { HashVal(h, s.member); } }

#define FF(key, member)                                 \
  { key,                                                \
    [](std::ostream& f, const Settings& s) {           \
      f << key "=" << s.member << "\n";                 \
    },                                                  \
    [](Settings& s, const std::string& v) {             \
      s.member = (float)std::atof(v.c_str());           \
      return true;                                      \
    },                                                  \
    [](size_t& h, const Settings& s) { HashVal(h, s.member); } }

#define FC(key, member, lo, hi)                             \
  { key,                                                    \
    [](std::ostream& f, const Settings& s) {               \
      f << key "=" << s.member << "\n";                     \
    },                                                      \
    [](Settings& s, const std::string& v) {                 \
      const float x = (float)std::atof(v.c_str());          \
      s.member = (float)(x < (lo) ? (lo) : (x > (hi) ? (hi) : x)); \
      return true;                                          \
    },                                                      \
    [](size_t& h, const Settings& s) { HashVal(h, s.member); } }

// Los layouts son cuatro floats: entran por las mismas reglas que FF.
#define FL(key, member) FF(key, member)

#define FS(key, member)                                                                   \
  { key,                                                                                  \
    [](std::ostream& f, const Settings& s) { f << key "=" << s.member << "\n"; },        \
    [](Settings& s, const std::string& v) {                                               \
      if (!v.empty()) s.member = v;                                                       \
      return true;                                                                        \
    },                                                                                    \
    [](size_t& h, const Settings& s) { HashBytes(h, s.member.data(), s.member.size()); } }

// ---------------------------------------------------------------------------
// UNA ENTRADA POR CAMPO DE Settings. El orden sigue el del struct.
// ---------------------------------------------------------------------------
const Field kFields[] = {
    FI("menuKey", menuKey),
    FIC("menuOpenMode", menuOpenMode, 0, 1),
    FF("uiScale", uiScale),
    FB("uiAnimations", uiAnimations),
    FB("uiGlow", uiGlow),
    FB("themeDarkMode", themeDarkMode),
    FIC("themeMode", themeMode, 0, 2),
    FC("glassOpacity", glassOpacity, 0.12, 0.9),
    FC("glassSaturation", glassSaturation, 0.5, 2),
    FC("glassBorderOpacity", glassBorderOpacity, 0.03, 0.7),
    FC("glassShadowIntensity", glassShadowIntensity, 0, 1),
    FB("hudWatermark", hudWatermark),
    FB("hudArrayList", hudArrayList),
    FB("hudKeystrokes", hudKeystrokes),
    FB("hudInfo", hudInfo),
    FB("hudToasts", hudToasts),
    FIC("notifMode", notificationMode, 0, 1),
    FB("diAlwaysOn", dynamicIslandAlwaysOn),
    FB("diShowTime", dynamicIslandShowTime),
    FB("diShowPing", dynamicIslandShowPing),
    FB("diClockBold", dynamicIslandClockBold),
    FB("diShowNotifs", dynamicIslandShowNotifications),
    FIC("diPanelStyle", dynamicIslandPanelStyle, 0, 1),
    FB("diGlow", dynamicIslandGlow),
    FB("diSpringPop", dynamicIslandSpringPop),
    FIC("diScale", dynamicIslandScale, 0, 2),
    FS("diCustomText", dynamicIslandCustomText),
    FB("diShowCustomText", dynamicIslandShowCustomText),
    FIC("diCatIcon", dynamicIslandCategoryIcon, 0, 1),
    FIC("diSpinner", dynamicIslandSpinnerStyle, 0, 1),
    FB("diCompactMode", dynamicIslandCompactMode),
    FIC("diClockPingPos", dynamicIslandClockPingPlacement, 0, 1),
    FB("hudMovable", hudMovable),
    FF("hudWatermarkX", hudWatermarkX),
    FF("hudWatermarkY", hudWatermarkY),
    FF("hudKsX", hudKsX),
    FF("hudKsBottom", hudKsBottom),
    FF("hudAlX", hudAlX),
    FF("hudAlY", hudAlY),
    // --- CLOUD MUSIC (reproductor del cliente) ---
    FB("musWidget", musicShowWidget),
    FB("musMovable", musicMovable),
    FF("musWidgetX", musicWidgetX),
    FF("musWidgetY", musicWidgetY),
    FF("musWidgetGlowPct", musicWidgetGlow),
    FIC("musLyricFont", musicLyricFont, 0, 2),
    FF("musLyricGlow", musicLyricGlow),
    FB("musSourceOpen", musicSourceOpen),
    FB("musTitleOnCover", musicTitleOnCover),
    FB("musCoverTextCentered", musicCoverTextCentered),
    FB("musAdaptiveColors", musicAdaptiveColors),
    FB("musLyricGlowWhite", musicLyricGlowWhite),
    FB("musLyricFollow", musicLyricFollow),
    FIC("musWidgetStyle", musicWidgetStyle, 0, 1),
    FIC("musCover", musicCoverSize, 0, 2),
    FB("musShowCover", musicShowCover),
    FB("musShowTitle", musicShowTitle),
    FB("musShowArtist", musicShowArtist),
    FB("musShowLyrics", musicShowLyrics),
    FIC("musLyricLines", musicLyricLines, 1, 3),
    FB("musShowProgress", musicShowProgress),
    FB("musShowTimes", musicShowTimes),
    FB("musShowControls", musicShowControls),
    FC("musVolume", musicVolume, 0.0f, 1.0f),
    FB("musShuffle", musicShuffle),
    FIC("musRepeat", musicRepeat, 0, 2),
    FB("musIsland", musicIslandEnabled),
    FIC("musIslandStyle", musicIslandStyle, 0, 1),
    FS("musLastDir", musicLastDir),
    // --- CLOUD MUSIC · fuente Spotify ---
    FIC("musSource", musicSource, 0, 1),
    FS("musSpotifyClientId", musicSpotifyClientId),
    FS("musSpotifyRefreshEnc", musicSpotifyRefreshEnc),
    FB("musSpotifyAutoOpen", musicSpotifyAutoOpen),
    // --- CLOUD MUSIC · isla ---
    FB("musIslandCover", musicIslandCover),
    FB("musIslandShowTitle", musicIslandShowTitle),
    FB("musIslandProgress", musicIslandProgress),
    FB("musIslandHideClock", musicIslandHideClock),
    FF("alScale", alScale),
    FIC("alOrder", alOrder, 0, 3),
    FIC("alAlign", alAlign, 0, 2),
    FIC("alStyle", alStyle, 0, 1),
    FC("alOpacity", alOpacity, 0.0f, 1.0f),
    FC("alRowH", alRowH, 14.0f, 34.0f),
    FC("alGap", alGap, 0.0f, 10.0f),
    FC("alMinW", alMinW, 70.0f, 200.0f),
    FB("alIcon", alIcon),
    FB("alAccentBar", alAccentBar),
    FB("alThemeColors", alThemeColors),
    FB("alShadow", alShadow),
    FB("alBorder", alBorder),
    FB("alCounter", alCounter),
    FB("hudAlDetails", hudAlDetails),
    FS("alHidden", alHiddenModules),
    FB("espBox", espBox),
    FI("themeBaseColor", themeBaseColor),
    FF("accentR", customAccentColor[0]),
    FF("accentG", customAccentColor[1]),
    FF("accentB", customAccentColor[2]),
    FF("windowRounding", windowRounding),
    FF("glowIntensity", glowIntensity),
    FF("blurIntensity", blurIntensity),
    FB("backgroundBlur", backgroundBlur),
    FB("backgroundNoise", backgroundNoise),
    FB("animatedHaze", animatedHaze),
    FB("uiSounds", uiSounds),
    FC("uiSoundVolume", uiSoundVolume, 0, 1),
    FB("rewindEnabled", rewindEnabled),
    FIC("rewindClipSeconds", rewindClipSeconds, 15, 120),
    FIC("rewindFps", rewindFps, 5, 15),
    FIC("rewindQuality", rewindQuality, 60, 95),
    FIC("rewindRes", rewindRes, 0, 2),
    FIC("rewindBufferSeconds", rewindBufferSeconds, 30, 300),
    FI("rewindRecKey", rewindRecKey),
    FI("rewindClipKey", rewindClipKey),
    FI("rewindShotKey", rewindShotKey),
    FB("rewindIndicator", rewindIndicator),
    FB("rewindAutoClip", rewindAutoClip),
    FIC("rewindDiskCapMb", rewindDiskCapMb, 0, 20000),
    FIC("soundPack", soundPack, 0, 7),
    FB("reduceMotion", reduceMotion),
    FB("uiRainbow", uiRainbow),
    FB("themeGradient", themeGradient),
    FIC("themeGradApply", themeGradApply, 0, 2),
    FF("themeGradBr", themeGradB[0]),
    FF("themeGradBg", themeGradB[1]),
    FF("themeGradBb", themeGradB[2]),
    FC("themeGradAngle", themeGradAngle, 0.0f, 360.0f),
    FB("themeGradChroma", themeGradChroma),
    FC("themeGradChromaSpeed", themeGradChromaSpeed, 0.1f, 2.0f),
    FIC("accentEditMode", accentEditMode, 0, 1),
    FC("uiAnimSpeed", uiAnimSpeed, 0.5, 2),
    FB("uiConfirmActions", uiConfirmActions),
    FB("uiTooltips", uiTooltips),
    FB("catPagination", catPagination),
    FIC("uiLanguage", uiLanguage, 0, 1),
    FB("moduleManager", moduleManager),
    FIC("mmView", mmView, 0, 2),
    FC("noiseAmount", noiseAmount, 0, 100),
    FC("vignette", vignette, 0, 100),
    FF("navR", navColor[0]),
    FF("navG", navColor[1]),
    FF("navB", navColor[2]),
    FIC("navPreset", navPreset, 0, 8),
    FB("navFollowsAccent", navFollowsAccent),
    FB("autoclicker", autoclickerEnabled),
    FI("autoclickerKey", autoclickerKey),
    FI("leftClickerMode", leftClickerMode),
    FF("minCps", minCps),
    FF("maxCps", maxCps),
    FB("leftOnly", leftOnly),
    FB("breakBlocks", breakBlocks),
    FB("invCheck", inventoryCheck),
    FI("jitter", jitter),
    FB("leftClickerOnlyWeapons", leftClickerOnlyWeapons),
    FB("leftClickerForceClick", leftClickerForceClick),
    FB("leftClickerBlockPause", leftClickerBlockPause),
    FI("leftClickerStyle", leftClickerStyle),
    FB("leftClickerAdaptive", leftClickerAdaptive),
    FB("leftClickerHitSelect", leftClickerHitSelect),
    FF("leftClickerHurtTick", leftClickerHurtTick),
    FF("leftClickerDamageCancel", leftClickerDamageCancel),
    FB("leftClickerWaitFirst", leftClickerWaitFirst),
    FF("leftClickerFirstDelay", leftClickerFirstDelay),
    FB("leftClickerNoBlocking", leftClickerNoBlocking),
    FB("leftClickerAlwaysSwing", leftClickerAlwaysSwing),
    FB("leftClickerInventoryFill", leftClickerInventoryFill),
    FI("leftClickerClickEvent", leftClickerClickEvent),
    FB("leftClickerHitLater", leftClickerHitLater),
    FF("leftClickerHitLaterDelay", leftClickerHitLaterDelay),
    FB("leftClickerNoRising", leftClickerNoRising),
    FB("leftClickerResetDelay", leftClickerResetDelay),
    FB("leftClickerDebug", leftClickerDebug),
    FB("autoClickerV2", autoClickerV2Enabled),
    FI("autoClickerV2Key", autoClickerV2Key),
    FF("autoClickerV2MinCPS", autoClickerV2MinCPS),
    FF("autoClickerV2MaxCPS", autoClickerV2MaxCPS),
    FI("autoClickerV2Randomization", autoClickerV2Randomization),
    FB("autoClickerV2HoldToClick", autoClickerV2HoldToClick),
    FF("autoClickerV2Jitter", autoClickerV2Jitter),
    FB("autoClickerV2LimitItems", autoClickerV2LimitItems),
    FB("autoClickerV2InventoryFill", autoClickerV2InventoryFill),
    FB("autoClickerV2TriggerMode", autoClickerV2TriggerMode),
    FB("autoClickerV2HitSelect", autoClickerV2HitSelect),
    FB("autoClickerV2BreakBlocks", autoClickerV2BreakBlocks),
    FF("autoClickerV2BreakBlocksDelay", autoClickerV2BreakBlocksDelay),
    FB("autoClickerV2BreakBlocksWhitelist", autoClickerV2BreakBlocksWhitelist),
    FB("velocity", velocityEnabled),
    FI("velocityKey", velocityKey),
    FF("velH", velocityH),
    FF("velV", velocityV),
    FF("velChance", velocityChance),
    FB("velOnlyHurt", velocityOnlyHurt),
    FB("velocityWeaponsOnly", velocityWeaponsOnly),
    FF("velocityFov", velocityFov),
    FF("velocityJumpChance", velocityJumpChance),
    FF("velocityDelayMs", velocityDelayMs),
    FB("velocityAirOnly", velocityAirOnly),
    FI("velocityMode", velocityMode),
    FI("velocityGrimTicks", velocityGrimTicks),
    FB("velocityOnlyMoving", velocityOnlyMoving),
    FB("velocityOnlyGrounded", velocityOnlyGrounded),
    FB("velocityAirSafety", velocityAirSafety),
    FF("velocityMinKb", velocityMinKb),
    FB("velocityExplosions", velocityExplosions),
    FF("velocityExplosionH", velocityExplosionH),
    FF("velocityExplosionV", velocityExplosionV),
    FB("velocityOnlyTargeted", velocityOnlyTargeted),
    FB("velocityMaxPower", velocityMaxPower),
    FB("velocityKiteMode", velocityKiteMode),
    FF("velocityKiteH", velocityKiteH),
    FF("velocityKiteV", velocityKiteV),
    FB("velocityAlwaysKite", velocityAlwaysKite),
    FB("velocityWaterCheck", velocityWaterCheck),
    FI("velocityTicks", velocityTicks),
    FB("reach", reachEnabled),
    FI("reachKey", reachKey),
    FF("reachDist", reachDistance),
    FF("reachMin", reachMin),
    FF("reachMax", reachMax),
    FF("reachBlock", reachBlock),
    FB("reachComboLock", reachComboLock),
    FB("reachTradeOnly", reachTradeOnly),
    FB("reachMovingOnly", reachMovingOnly),
    FB("reachSprintOnly", reachSprintOnly),
    FB("reachWeaponOnly", reachWeaponOnly),
    FB("reachExtrapolate", reachExtrapolate),
    FB("reachHitThroughBlocks", reachHitThroughBlocks),
    FB("reachVerticalCheck", reachVerticalCheck),
    FB("reachDisableInWater", reachDisableInWater),
    FF("reachChance", reachChance),
    FF("reachMisplace", reachMisplace),
    FB("reachDisadvantage", reachDisadvantage),
    FI("reachChanceMode", reachChanceMode),
    FB("hitboxes", hitboxesEnabled),
    FI("hitboxesKey", hitboxesKey),
    FI("hitboxesMode", hitboxesMode),
    FF("hitboxesExpand", hitboxesExpand),
    FB("hitboxesDrawAdvantage", hitboxesDrawAdvantage),
    FB("hitboxesIncludeMobs", hitboxesIncludeMobs),
    FF("hitboxesHorizontal", hitboxesHorizontal),
    FF("hitboxesVertical", hitboxesVertical),
    FB("hitboxesShowBox", hitboxesShowBox),
    FI("hitboxesBoxColor", hitboxesBoxColor),
    FB("hitboxesFilled", hitboxesFilled),
    FB("aim", aimAssistEnabled),
    FI("aimKey", aimAssistKey),
    FI("aimAssistMode", aimAssistMode),
    FI("aimEventMode", aimEventMode),
    FF("aimRange", aimRange),
    FF("aimSpeed", aimSpeed),
    FF("aimFov", aimFov),
    FB("aimVert", aimVertical),
    FB("aimInv", aimInvisibles),
    FB("aimClick", aimOnlyClicking),
    FB("aimWeaponsOnly", aimWeaponsOnly),
    FB("aimIgnoreTeammates", aimIgnoreTeammates),
    FB("aimThroughBlock", aimThroughBlock),
    FB("aimWhileOnTarget", aimWhileOnTarget),
    FB("aimStrafeIncrease", aimStrafeIncrease),
    FB("aimBreakStop", aimBreakStop),
    FB("aimGcdPatch", aimGcdPatch),
    FF("aimVertSpeed", aimVertSpeed),
    FB("aimBlatant", aimBlatant),
    FB("aimPitch", aimPitch),
    FF("aimSpeed1Yaw", aimSpeed1Yaw),
    FF("aimSpeed2Yaw", aimSpeed2Yaw),
    FF("aimSpeed1Pitch", aimSpeed1Pitch),
    FF("aimSpeed2Pitch", aimSpeed2Pitch),
    FF("aimPitchOffset", aimPitchOffset),
    FB("aimBreakBlocks", aimBreakBlocks),
    FF("aimHumanDamping", aimHumanDamping),
    FF("aimHumanLead", aimHumanLead),
    FF("aimHumanMaxSpeed", aimHumanMaxSpeed),
    FF("aimHumanNoise", aimHumanNoise),
    FF("aimHumanReactionMs", aimHumanReactionMs),
    FB("aimClosestArea", aimClosestArea),
    FB("aimThreatMode", aimThreatMode),
    FI("aimTargetMode", aimTargetMode),
    FB("aimLockOnClick", aimLockOnClick),
    FB("killAura", killAuraEnabled),
    FI("killAuraKey", killAuraKey),
    FF("killAuraRange", killAuraRange),
    FI("killAuraTargetMode", killAuraTargetMode),
    FB("killAuraOnlyPlayers", killAuraOnlyPlayers),
    FB("killAuraIgnoreInvis", killAuraIgnoreInvis),
    FB("killAuraThroughWalls", killAuraThroughWalls),
    FF("killAuraFov", killAuraFov),
    FF("killAuraCps", killAuraCps),
    FB("killAuraRandomize", killAuraRandomize),
    FF("killAuraHitChance", killAuraHitChance),
    FB("killAuraSwing", killAuraSwing),
    FB("killAuraOnlySword", killAuraOnlySword),
    FB("killAuraRequireClick", killAuraRequireClick),
    FI("killAuraRotation", killAuraRotation),
    FF("killAuraRotSpeed", killAuraRotSpeed),
    FF("killAuraRotNoise", killAuraRotNoise),
    FF("killAuraPrediction", killAuraPrediction),
    FB("killAuraOvershoot", killAuraOvershoot),
    FF("killAuraOverChance", killAuraOverChance),
    FF("killAuraOverScale", killAuraOverScale),
    FF("killAuraOverMax", killAuraOverMax),
    FF("killAuraAccuracy", killAuraAccuracy),
    FB("killAuraStrictStrafe", killAuraStrictStrafe),
    FB("killAuraGcdPatch", killAuraGcdPatch),
    FI("killAuraTargetBone", killAuraTargetBone),
    FB("killAuraServerValidate", killAuraServerValidate),
    FI("killAuraMovementFix", killAuraMovementFix),
    FI("killAuraAttackMode", killAuraAttackMode),
    FF("killAuraMinCps", killAuraMinCps),
    FF("killAuraMaxCps", killAuraMaxCps),
    FI("killAuraRotMode", killAuraRotMode),
    FB("killAuraWeaponsOnly", killAuraWeaponsOnly),
    FB("autoBlock", autoBlockEnabled),
    FI("autoBlockKey", autoBlockKey),
    FI("autoBlockMode", autoBlockMode),
    FI("autoBlockActivate", autoBlockActivate),
    FF("autoBlockRange", autoBlockRange),
    FF("autoBlockTimeMs", autoBlockTimeMs),
    FF("autoBlockReblockDelayMs", autoBlockReblockDelayMs),
    FB("autoBlockCancelJumps", autoBlockCancelJumps),
    FB("autoBlockOptimizeAttacks", autoBlockOptimizeAttacks),
    FI("autoBlockPauseTicks", autoBlockPauseTicks),
    FB("keepSprint", keepSprintEnabled),
    FI("keepSprintKey", keepSprintKey),
    FI("keepSprintMode", keepSprintMode),
    FF("keepSprintChance", keepSprintChance),
    FF("keepSprintMomentum", keepSprintMomentum),
    FF("keepSprintSlowPct", keepSprintSlowPct),
    FB("keepSprintGroundOnly", keepSprintGroundOnly),
    FB("keepSprintOnlyReduceReach", keepSprintOnlyReduceReach),
    FB("keepSprintSmartSync", keepSprintSmartSync),
    FB("keepSprintWeaponsOnly", keepSprintWeaponsOnly),
    FB("antiFireball", antiFireballEnabled),
    FI("antiFireballKey", antiFireballKey),
    FF("antiFireballRange", antiFireballRange),
    FF("antiFireballFov", antiFireballFov),
    FB("antiFireballDisableFlying", antiFireballDisableFlying),
    FB("antiFireballDisableScaffold", antiFireballDisableScaffold),
    FB("antiFireballRotateBlocks", antiFireballRotateBlocks),
    FB("antiFireballRotateProjectiles", antiFireballRotateProjectiles),
    FB("antiFireballSilentSwing", antiFireballSilentSwing),
    FB("backtrack", backtrackEnabled),
    FI("backtrackKey", backtrackKey),
    FF("backtrackDelay", backtrackDelay),
    FF("backtrackRange", backtrackRange),
    FF("backtrackChance", backtrackChance),
    FB("backtrackWeaponsOnly", backtrackWeaponsOnly),
    FB("backtrackDisableOnKb", backtrackDisableOnKb),
    FI("backtrackTargetMode", backtrackTargetMode),
    FF("backtrackCooldownMs", backtrackCooldownMs),
    FF("backtrackMaxDurationMs", backtrackMaxDurationMs),
    FB("backtrackHitAssist", backtrackHitAssist),
    FB("backtrackRenderRealBox", backtrackRenderRealBox),
    FB("backtrackTrail", backtrackTrail),
    FB("hitSelect", hitSelectEnabled),
    FI("hitSelectKey", hitSelectKey),
    FI("hitSelectMode", hitSelectMode),
    FB("hitSelectFakeSwing", hitSelectFakeSwing),
    FF("hitSelectDamageCancel", hitSelectDamageCancel),
    FF("hitSelectMissedCancel", hitSelectMissedCancel),
    FB("hitSelectWaitFirst", hitSelectWaitFirst),
    FF("hitSelectFirstDelay", hitSelectFirstDelay),
    FB("hitSelectNoBlocking", hitSelectNoBlocking),
    FB("hitSelectAlwaysSwing", hitSelectAlwaysSwing),
    FB("hitSelectMaxPower", hitSelectMaxPower),
    FB("hitSelectHitLater", hitSelectHitLater),
    FF("hitSelectHitLaterDelay", hitSelectHitLaterDelay),
    FB("hitSelectNoRising", hitSelectNoRising),
    FI("hitSelectPreference", hitSelectPreference),
    FF("hitSelectChance", hitSelectChance),
    FB("hitSelectSmartWindow", hitSelectSmartWindow),
    FB("hitSelectMoveToward", hitSelectMoveToward),
    FI("hitSelectVelocityTicks", hitSelectVelocityTicks),
    FB("piercing", piercingEnabled),
    FI("piercingKey", piercingKey),
    FI("piercingMode", piercingMode),
    FB("piercingWeaponsOnly", piercingWeaponsOnly),
    FB("piercingIgnoreFriends", piercingIgnoreFriends),
    FB("piercingIgnoreBots", piercingIgnoreBots),
    FF("piercingThroughBlocks", piercingThroughBlocks),
    FB("ghostHand", ghostHandEnabled),
    FI("ghostHandKey", ghostHandKey),
    FI("ghostHandRequire", ghostHandRequire),
    FB("ghostHandAlwaysSkip", ghostHandAlwaysSkip),
    FB("displace", displaceEnabled),
    FI("displaceKey", displaceKey),
    FI("displaceMode", displaceMode),
    FI("displaceDirection", displaceDirection),
    FF("displaceAngle", displaceAngle),
    FB("displaceWeaponsOnly", displaceWeaponsOnly),
    FB("attributeSwap", attributeSwapEnabled),
    FI("attributeSwapKey", attributeSwapKey),
    FB("attributeSwapWeaponsOnly", attributeSwapWeaponsOnly),
    FI("attributeSwapResetTicks", attributeSwapResetTicks),
    FF("attributeSwapCooldown", attributeSwapCooldown),
    FB("sprintReset", sprintResetEnabled),
    FI("sprintResetKey", sprintResetKey),
    FI("sprintResetMode", sprintResetMode),
    FF("sprintResetChance", sprintResetChance),
    FI("sprintResetCooldown", sprintResetCooldown),
    FB("sprintResetPlayersOnly", sprintResetPlayersOnly),
    FB("sprintResetRequireHit", sprintResetRequireHit),
    FF("sprintResetDelay", sprintResetDelay),
    FF("sprintResetMinDelay", sprintResetMinDelay),
    FB("autoBurn", autoBurnEnabled),
    FI("autoBurnKey", autoBurnKey),
    FI("autoBurnMethod", autoBurnMethod),
    FF("autoBurnRange", autoBurnRange),
    FB("autoBurnAutoSwitch", autoBurnAutoSwitch),
    FF("autoBurnPickupDelay", autoBurnPickupDelay),
    FF("autoBurnFov", autoBurnFov),
    FB("autoBurnAutoAim", autoBurnAutoAim),
    FF("autoBurnStartDelay", autoBurnStartDelay),
    FF("autoBurnGraceMs", autoBurnGraceMs),
    FB("aimBot", aimBotEnabled),
    FI("aimBotKey", aimBotKey),
    FI("aimBotMode", aimBotMode),
    FI("aimBotTier", aimBotTier),
    FB("aimBotMaxPower", aimBotMaxPower),
    FF("aimBotSpeed", aimBotSpeed),
    FF("aimBotRange", aimBotRange),
    FF("aimBotFov", aimBotFov),
    FF("aimBotPing", aimBotPing),
    FB("aimBotAutoShoot", aimBotAutoShoot),
    FB("antiBots", antiBotsEnabled),
    FI("antiBotsKey", antiBotsKey),
    FF("antiBotsRange", antiBotsRange),
    FF("autoArmorDelay", autoArmorDelay),
    FB("autoArmorOnlyBetter", autoArmorOnlyBetter),
    FB("autoGap", autoGapEnabled),
    FI("autoGapKey", autoGapKey),
    FF("autoGapHealth", autoGapHealth),
    FF("autoGapDelay", autoGapDelay),
    FB("autoGapOnlyCombat", autoGapOnlyCombat),
    FB("autoRod", autoRodEnabled),
    FI("autoRodKey", autoRodKey),
    FF("autoRodRange", autoRodRange),
    FF("autoRodDelay", autoRodDelay),
    FB("autoRodIgnoreTeammates", autoRodIgnoreTeammates),
    FB("autoRodOnlyKillAura", autoRodOnlyKillAura),
    FB("autoWeapon", autoWeaponEnabled),
    FI("autoWeaponKey", autoWeaponKey),
    FF("autoWeaponHoverDelay", autoWeaponHoverDelay),
    FB("autoWeaponIgnoreTeam", autoWeaponIgnoreTeam),
    FB("autoWeaponOnlyLMB", autoWeaponOnlyLMB),
    FB("blockHit", blockHitEnabled),
    FI("blockHitKey", blockHitKey),
    FF("blockHitChance", blockHitChance),
    FF("blockHitRange", blockHitRange),
    FF("blockHitActionMin", blockHitActionMin),
    FF("blockHitActionMax", blockHitActionMax),
    FI("blockHitOnceMin", blockHitOnceMin),
    FI("blockHitOnceMax", blockHitOnceMax),
    FF("blockHitPostMin", blockHitPostMin),
    FF("blockHitPostMax", blockHitPostMax),
    FI("blockHitMode", blockHitMode),
    FB("blockHitOnlyCombo", blockHitOnlyCombo),
    FB("blockHitRMB", blockHitRMB),
    FB("blockHitTradeOnly", blockHitTradeOnly),
    FB("blockHitResprint", blockHitResprint),
    FB("blockHitNoChase", blockHitNoChase),
    FB("blockHitFar", blockHitFar),
    FF("blockHitFarDist", blockHitFarDist),
    FB("blockHitNoSprint", blockHitNoSprint),
    FB("blockHitLowHP", blockHitLowHP),
    FF("blockHitLowHPValue", blockHitLowHPValue),
    FB("blockHitAirborne", blockHitAirborne),
    FB("blockHitAutoUnblock", blockHitAutoUnblock),
    FB("blockHitPerfect", blockHitPerfect),
    FF("blockHitSwingAt", blockHitSwingAt),
    FF("blockHitMaxHold", blockHitMaxHold),
    FF("blockHitReblockDelay", blockHitReblockDelay),
    FB("blockHitSlotSwap", blockHitSlotSwap),
    FB("blockHitRequireWeapon", blockHitRequireWeapon),
    FB("blockHitNoTargetBlocking", blockHitNoTargetBlocking),
    FB("blockHitRequireFacing", blockHitRequireFacing),
    FF("blockHitFacingAngle", blockHitFacingAngle),
    FB("blockHitAdaptiveHold", blockHitAdaptiveHold),
    FB("blockHitV2", blockHitV2Enabled),
    FI("blockHitV2Key", blockHitV2Key),
    FI("blockHitV2Mode", blockHitV2Mode),
    FI("blockHitV2Freq", blockHitV2Freq),
    FF("blockHitV2MinHold", blockHitV2MinHold),
    FF("blockHitV2MaxHold", blockHitV2MaxHold),
    FB("blockHitV3", blockHitV3Enabled),
    FI("blockHitV3Key", blockHitV3Key),
    FI("blockHitV3Mode", blockHitV3Mode),
    FF("blockHitV3LagMin", blockHitV3LagMin),
    FF("blockHitV3LagMax", blockHitV3LagMax),
    FB("blockHitV3IgnoreManualBlock", blockHitV3IgnoreManualBlock),
    FB("blockHitV3RequireMouseDown", blockHitV3RequireMouseDown),
    FB("blockHitV3RequireBlockDown", blockHitV3RequireBlockDown),
    FF("blockHitV3TargetDistance", blockHitV3TargetDistance),
    FF("blockHitV3TargetAngle", blockHitV3TargetAngle),
    FF("blockHitV3Duration", blockHitV3Duration),
    FF("blockHitV3Delay", blockHitV3Delay),
    FB("blockHitV3OnlySword", blockHitV3OnlySword),
    FB("blockHitV3AllowFood", blockHitV3AllowFood),
    FB("blockHitV3AllowPotions", blockHitV3AllowPotions),
    FB("blockHitV3ServerSide", blockHitV3ServerSide),
    FB("clickAssist", clickAssistEnabled),
    FI("clickAssistKey", clickAssistKey),
    FI("clickAssistExtra", clickAssistExtra),
    FF("clickAssistChance", clickAssistChance),
    FF("clickAssistDelay", clickAssistDelay),
    FB("comboMode", comboModeEnabled),
    FI("comboModeKey", comboModeKey),
    FF("comboModeTapMs", comboModeTapMs),
    FF("comboModeCooldownMs", comboModeCooldownMs),
    FB("comboModeOnlySword", comboModeOnlySword),
    FB("comboStrafe", comboStrafeEnabled),
    FI("comboStrafeKey", comboStrafeKey),
    FI("comboStrafeMode", comboStrafeMode),
    FB("comboStrafeMaxPower", comboStrafeMaxPower),
    FB("criticalsMod", criticalsModEnabled),
    FI("criticalsModKey", criticalsModKey),
    FI("criticalsModMode", criticalsModMode),
    FF("criticalsModChance", criticalsModChance),
    FI("criticalsModDelay", criticalsModDelay),
    FB("criticalsModOnlyGrounded", criticalsModOnlyGrounded),
    FB("criticalsModOnlyCombat", criticalsModOnlyCombat),
    FB("delayRemover", delayRemoverEnabled),
    FI("delayRemoverKey", delayRemoverKey),
    FB("delayRemoverHitDelay", delayRemoverHitDelay),
    FB("delayRemoverSmart", delayRemoverSmart),
    FB("delayRemoverBreakDelay", delayRemoverBreakDelay),
    FB("delayRemoverSwingAnim", delayRemoverSwingAnim),
    FB("fastBow", fastBowEnabled),
    FI("fastBowKey", fastBowKey),
    FF("fastBowMinCharge", fastBowMinCharge),
    FB("fastBowOnlyAiming", fastBowOnlyAiming),
    FB("fastBowOnlyKillAura", fastBowOnlyKillAura),
    FB("hitflick", hitflickEnabled),
    FI("hitflickKey", hitflickKey),
    FF("hitflickAngle", hitflickAngle),
    FI("hitflickOnceEvery", hitflickOnceEvery),
    FI("hitflickDirection", hitflickDirection),
    FB("kbBoost", kbBoostEnabled),
    FI("kbBoostKey", kbBoostKey),
    FI("kbBoostMode", kbBoostMode),
    FB("kbBoostMaxPower", kbBoostMaxPower),
    FB("keepRange", keepRangeEnabled),
    FI("keepRangeKey", keepRangeKey),
    FF("keepRangeRange", keepRangeRange),
    FF("keepRangeEdge", keepRangeEdge),
    FI("keepRangeMode", keepRangeMode),
    FF("keepRangeCombo", keepRangeCombo),
    FB("keepRangeDisableEdge", keepRangeDisableEdge),
    FB("kbDelay", kbDelayEnabled),
    FI("kbDelayKey", kbDelayKey),
    FF("kbDelayAir", kbDelayAir),
    FF("kbDelayGround", kbDelayGround),
    FF("kbDelayChance", kbDelayChance),
    FB("kbDelayOnlySwords", kbDelayOnlySwords),
    FB("kbDelayRequireTarget", kbDelayRequireTarget),
    FB("moreKb", moreKbEnabled),
    FI("moreKbKey", moreKbKey),
    FI("moreKbMode", moreKbMode),
    FF("moreKbChance", moreKbChance),
    FF("moreKbMinRePress", moreKbMinRePress),
    FF("moreKbMaxRePress", moreKbMaxRePress),
    FF("moreKbMinBetween", moreKbMinBetween),
    FF("moreKbMaxBetween", moreKbMaxBetween),
    FB("moreKbPlayersOnly", moreKbPlayersOnly),
    FB("moreKbNotWhileRunner", moreKbNotWhileRunner),
    FB("moreKbSaveMoveKeys", moreKbSaveMoveKeys),
    FB("noHitDelay", noHitDelayEnabled),
    FI("noHitDelayKey", noHitDelayKey),
    FB("noHitDelayDontMine", noHitDelayDontMine),
    FB("regen", regenEnabled),
    FI("regenKey", regenKey),
    FF("regenHealthBelow", regenHealthBelow),
    FF("regenPackets", regenPackets),
    FB("regenOnlyGrounded", regenOnlyGrounded),
    FB("rodAimbot", rodAimbotEnabled),
    FI("rodAimbotKey", rodAimbotKey),
    FF("rodAimbotRange", rodAimbotRange),
    FF("rodAimbotFov", rodAimbotFov),
    FF("rodAimbotSpeed", rodAimbotSpeed),
    FF("rodAimbotRandomness", rodAimbotRandomness),
    FB("rodAimbotPredictDrop", rodAimbotPredictDrop),
    FB("rodAimbotOnlyPlayers", rodAimbotOnlyPlayers),
    FB("rodAimbotCastingOnly", rodAimbotCastingOnly),
    FI("rodAimbotRotation", rodAimbotRotation),
    FB("shiftTap", shiftTapEnabled),
    FI("shiftTapKey", shiftTapKey),
    FI("shiftTapTicks", shiftTapTicks),
    FF("shiftTapChance", shiftTapChance),
    FF("shiftTapRange", shiftTapRange),
    FB("sTap", sTapEnabled),
    FI("sTapKey", sTapKey),
    FF("sTapActionMin", sTapActionMin),
    FF("sTapActionMax", sTapActionMax),
    FI("sTapOnceMin", sTapOnceMin),
    FI("sTapOnceMax", sTapOnceMax),
    FF("sTapPostMin", sTapPostMin),
    FF("sTapPostMax", sTapPostMax),
    FF("sTapChance", sTapChance),
    FF("sTapRange", sTapRange),
    FI("sTapMode", sTapMode),
    FB("superKb", superKbEnabled),
    FI("superKbKey", superKbKey),
    FF("superKbStrength", superKbStrength),
    FB("superKbOnlySword", superKbOnlySword),
    FB("superKbVertical", superKbVertical),
    FB("targetStrafe", targetStrafeEnabled),
    FI("targetStrafeKey", targetStrafeKey),
    FF("targetStrafeRange", targetStrafeRange),
    FF("targetStrafeSpeed", targetStrafeSpeed),
    FB("targetStrafeOnlyAttacking", targetStrafeOnlyAttacking),
    FB("targetStrafeOnlyMoving", targetStrafeOnlyMoving),
    FB("targetStrafeSpaceOnly", targetStrafeSpaceOnly),
    FB("throwAura", throwAuraEnabled),
    FI("throwAuraKey", throwAuraKey),
    FF("throwAuraMinRange", throwAuraMinRange),
    FF("throwAuraMaxRange", throwAuraMaxRange),
    FF("throwAuraCooldown", throwAuraCooldown),
    FB("throwAuraSwitchBack", throwAuraSwitchBack),
    FB("throwAuraOnlyPlayers", throwAuraOnlyPlayers),
    FB("tickBase", tickBaseEnabled),
    FI("tickBaseKey", tickBaseKey),
    FF("tickBaseExtraTicks", tickBaseExtraTicks),
    FF("tickBaseRange", tickBaseRange),
    FF("tickBaseCooldown", tickBaseCooldown),
    FB("wTap", wTapEnabled),
    FI("wTapKey", wTapKey),
    FF("wTapActionMin", wTapActionMin),
    FF("wTapActionMax", wTapActionMax),
    FI("wTapOnceMin", wTapOnceMin),
    FI("wTapOnceMax", wTapOnceMax),
    FF("wTapPostMin", wTapPostMin),
    FF("wTapPostMax", wTapPostMax),
    FF("wTapChance", wTapChance),
    FF("wTapRange", wTapRange),
    FI("wTapMode", wTapMode),
    FI("wTapPreference", wTapPreference),
    FB("wTapSelectHits", wTapSelectHits),
    FC("wTapReleaseDelay", wTapReleaseDelay, 0.0f, 500.0f),
    FC("wTapRepressDelay", wTapRepressDelay, 0.0f, 500.0f),
    FB("triggerbot", triggerbotEnabled),
    FI("triggerbotKey", triggerbotKey),
    FF("triggerDelay", triggerbotDelay),
    FF("triggerExtraDelay", triggerbotExtraDelay),
    FB("triggerAirCrits", triggerbotAirCrits),
    FB("triggerWeaponsOnly", triggerbotWeaponsOnly),
    FB("triggerRequireMouseDown", triggerbotRequireMouseDown),
    FF("triggerMissChance", triggerbotMissChance),
    FB("triggerSelectFirstHit", triggerbotSelectFirstHit),
    FB("triggerShieldCheck", triggerbotShieldCheck),
    FC("triggerEarlyHitChance", triggerbotEarlyHitChance, 0.0f, 100.0f),
    FF("triggerCps", triggerbotCps),
    FB("speed", speedEnabled),
    FI("speedKey", speedKey),
    FF("speedValue", speedValue),
    FB("fly", flyEnabled),
    FI("flyKey", flyKey),
    FB("sprint", sprintEnabled),
    FI("sprintKey", sprintKey),
    FB("noFall", noFallEnabled),
    FI("noFallKey", noFallKey),
    FI("noFallMode", noFallMode),
    FF("noFallDistance", noFallDistance),
    FB("noFallIgnoreVoid", noFallIgnoreVoid),
    FB("bridgeAssist", bridgeAssistEnabled),
    FI("bridgeAssistKey", bridgeAssistKey),
    FB("bridgeAssistAutoSneak", bridgeAssistAutoSneak),
    FB("bridgeAssistAutoPlace", bridgeAssistAutoPlace),
    FB("bridgeAssistPitchLock", bridgeAssistPitchLock),
    FF("bridgeAssistPitchAngle", bridgeAssistPitchAngle),
    FB("bridgeAssistYawSnap", bridgeAssistYawSnap),
    FB("bridgeAssistBlocksOnly", bridgeAssistBlocksOnly),
    FB("bridgeAssistOnlyBackwards", bridgeAssistOnlyBackwards),
    FB("bridgeAssistShowCounter", bridgeAssistShowCounter),
    FI("bridgeAssistActivationBlocks", bridgeAssistActivationBlocks),
    FB("bridgeAssistYIncrease", bridgeAssistYIncrease),
    FB("autoJumpReset", autoJumpResetEnabled),
    FI("autoJumpResetKey", autoJumpResetKey),
    FI("autoJumpResetMode", autoJumpResetMode),
    FF("autoJumpResetChance", autoJumpResetChance),
    FB("autoJumpResetGroundOnly", autoJumpResetGroundOnly),
    FB("autoJumpResetOnlyCombat", autoJumpResetOnlyCombat),
    FF("autoJumpResetCooldown", autoJumpResetCooldown),
    FB("autoJumpResetSaveMoveKeys", autoJumpResetSaveMoveKeys),
    FB("autoJumpResetReqPlayer", autoJumpResetReqPlayer),
    FB("autoJumpResetReqWeapon", autoJumpResetReqWeapon),
    FB("autoJumpResetSprintingAttacker", autoJumpResetSprintingAttacker),
    FB("autoJumpResetDisableBlocking", autoJumpResetDisableBlocking),
    FB("autoJumpResetDisableLowHp", autoJumpResetDisableLowHp),
    FF("autoJumpResetLowHpPct", autoJumpResetLowHpPct),
    FF("autoJumpResetMinKb", autoJumpResetMinKb),
    FF("autoJumpResetReactionMin", autoJumpResetReactionMin),
    FF("autoJumpResetReactionMax", autoJumpResetReactionMax),
    FB("autoJumpResetCancelKb", autoJumpResetCancelKb),
    FF("autoJumpResetKbReduction", autoJumpResetKbReduction),
    FB("autoJumpResetSprintRestore", autoJumpResetSprintRestore),
    FB("autoJumpResetMaxPower", autoJumpResetMaxPower),
    FB("jumpResetV2", jumpResetV2Enabled),
    FI("jumpResetV2Key", jumpResetV2Key),
    FF("jumpResetV2Chance", jumpResetV2Chance),
    FF("jumpResetV2Accuracy", jumpResetV2Accuracy),
    FB("jumpResetV2WaterCheck", jumpResetV2WaterCheck),
    FB("jumpResetV2OnlyWhenTargeting", jumpResetV2OnlyWhenTargeting),
    FF("jumpResetV2TargetDistance", jumpResetV2TargetDistance),
    FB("jumpResetV2GroundOnly", jumpResetV2GroundOnly),
    FF("jumpResetV2MovementFactor", jumpResetV2MovementFactor),
    FF("jumpResetV2MinKb", jumpResetV2MinKb),
    FF("jumpResetV2KbReduction", jumpResetV2KbReduction),
    FB("jumpResetV2JumpBoostCheck", jumpResetV2JumpBoostCheck),
    FB("fastPlace", fastPlaceEnabled),
    FI("fastPlaceKey", fastPlaceKey),
    FI("fastPlaceDelay", fastPlaceDelay),
    FB("fastPlaceOnlyBlocks", fastPlaceOnlyBlocks),
    FB("fastPlaceSkipObsidian", fastPlaceSkipObsidian),
    FB("fastPlaceSkipInteractable", fastPlaceSkipInteractable),
    FB("fastPlacePlaceValidation", fastPlacePlaceValidation),
    FB("fastPlaceSkipRod", fastPlaceSkipRod),
    FB("fastBreak", fastBreakEnabled),
    FI("fastBreakKey", fastBreakKey),
    FI("fastBreakMode", fastBreakMode),
    FF("fastBreakSpeed", fastBreakSpeedMultiplier),
    FF("fastBreakThreshold", fastBreakThreshold),
    FB("fastBreakNoHitDelay", fastBreakNoHitDelay),
    FI("fastBreakDelay", fastBreakDelay),
    FB("autoTool", autoToolEnabled),
    FI("autoToolKey", autoToolKey),
    FB("autoToolSwitchBack", autoToolSwitchBack),
    FB("autoToolOnlySneaking", autoToolOnlySneaking),
    FF("autoToolMinDurability", autoToolMinDurability),
    FB("rightClicker", rightClickerEnabled),
    FI("rightClickerKey", rightClickerKey),
    FI("rightClickerMode", rightClickerMode),
    FF("rightCps", rightCps),
    FF("rightMinCps", rightMinCps),
    FF("rightMaxCps", rightMaxCps),
    FB("rightClickerOnlyBlocks", rightClickerOnlyBlocks),
    FB("blink", blinkEnabled),
    FI("blinkKey", blinkKey),
    FI("blinkMode", blinkMode),
    FF("blinkMaxHold", blinkMaxHoldMs),
    FB("blinkDisableOnFall", blinkDisableOnFall),
    FB("lagRange", lagRangeEnabled),
    FI("lagRangeKey", lagRangeKey),
    FF("lagRangeDist", lagRangeDistance),
    FB("lagRangeOnlyWeapons", lagRangeOnlyWeapons),
    FB("lagRangeBlockOnBlink", lagRangeBlockOnBlink),
    FF("lagRangeMaxHoldMs", lagRangeMaxHoldMs),
    FB("blinkFall", blinkFallEnabled),
    FI("blinkFallKey", blinkFallKey),
    FF("blinkFallMinDist", blinkFallMinDist),
    FI("blinkFallAirTicks", blinkFallAirTicks),
    FF("blinkFallMaxHoldMs", blinkFallMaxHoldMs),
    FB("legitScaffold", legitScaffoldEnabled),
    FI("legitScaffoldKey", legitScaffoldKey),
    FB("legitScaffoldShift", legitScaffoldShift),
    FB("legitScaffoldOnShiftHold", legitScaffoldOnShiftHold),
    FB("legitScaffoldSprint", legitScaffoldSprint),
    FF("legitScaffoldMinShiftMs", legitScaffoldMinShiftMs),
    FF("legitScaffoldMaxShiftMs", legitScaffoldMaxShiftMs),
    FF("legitScaffoldMinEdge", legitScaffoldMinEdge),
    FF("legitScaffoldMaxEdge", legitScaffoldMaxEdge),
    FB("legitScaffoldPitchCond", legitScaffoldPitchCond),
    FF("legitScaffoldMinPitch", legitScaffoldMinPitch),
    FF("legitScaffoldMaxPitch", legitScaffoldMaxPitch),
    FB("legitScaffoldOnlyGround", legitScaffoldOnlyGround),
    FB("legitScaffoldOnlyBlocks", legitScaffoldOnlyBlocks),
    FB("legitScaffoldOnlyS", legitScaffoldOnlyS),
    FB("scaffold", scaffoldEnabled),
    FI("scaffoldKey", scaffoldKey),
    FI("scaffoldMode", scaffoldMode),
    FI("scaffoldTower", scaffoldTower),
    FI("scaffoldSprint", scaffoldSprint),
    FF("scaffoldDelay", scaffoldDelay),
    FB("scaffoldAutoSwitch", scaffoldAutoSwitch),
    FB("scaffoldSilentSwitch", scaffoldSilentSwitch),
    FI("scaffoldAnticheat", scaffoldAnticheat),
    FF("scaffoldGrimCooldown", scaffoldGrimCooldown),
    FB("scaffoldRaytrace", scaffoldRaytrace),
    FF("scaffoldRotationSpeed", scaffoldRotationSpeed),
    FF("scaffoldExpand", scaffoldExpand),
    FB("scaffoldMoveFix", scaffoldMoveFix),
    FB("scaffoldSafeWalk", scaffoldSafeWalk),
    FB("scaffoldOnlyBlocks", scaffoldOnlyBlocks),
    FB("scaffoldOnlyS", scaffoldOnlyS),
    FB("clutch", clutchEnabled),
    FI("clutchKey", clutchKey),
    FF("clutchMinFall", clutchMinFall),
    FB("clutchRequireSneak", clutchRequireSneak),
    FB("clutchRotate", clutchRotate),
    FB("safewalk", safewalkEnabled),
    FI("safewalkKey", safewalkKey),
    FB("safewalkShift", safewalkShift),
    FB("safewalkOnHold", safewalkOnHold),
    FB("safewalkShiftOnJump", safewalkShiftOnJump),
    FF("safewalkMinShiftMs", safewalkMinShiftMs),
    FF("safewalkMaxShiftMs", safewalkMaxShiftMs),
    FB("safewalkBlocksOnly", safewalkBlocksOnly),
    FB("safewalkShowAmount", safewalkShowAmount),
    FF("safewalkDisplayInfo", safewalkDisplayInfo),
    FB("safewalkLookDown", safewalkLookDown),
    FF("safewalkMinPitch", safewalkMinPitch),
    FF("safewalkMaxPitch", safewalkMaxPitch),
    FB("safewalkFastMode", safewalkFastMode),
    // MOVEMENT (spec JAR module.movement)
    FB("sprintOmniSprint", sprintOmniSprint),
    FB("fastStop", fastStopEnabled),
    FI("fastStopKey", fastStopKey),
    FB("fastStopGroundOnly", fastStopGroundOnly),
    FB("step", stepEnabled),
    FI("stepKey", stepKey),
    FI("stepMode", stepMode),
    FB("stepMaxPower", stepMaxPower),
    FB("iceSpeed", iceSpeedEnabled),
    FI("iceSpeedKey", iceSpeedKey),
    FF("iceSpeedSlipperiness", iceSpeedSlipperiness),
    FB("iceSpeedPackedIce", iceSpeedPackedIce),
    FB("snapTap", snapTapEnabled),
    FI("snapTapKey", snapTapKey),
    FI("snapTapMode", snapTapMode),
    FB("bedBreaker", bedBreakerEnabled),
    FI("bedBreakerKey", bedBreakerKey),
    FF("bedBreakerRange", bedBreakerRange),
    FF("bedBreakerMinDelay", bedBreakerMinDelay),
    FF("bedBreakerMaxDelay", bedBreakerMaxDelay),
    FB("bedBreakerThroughWalls", bedBreakerThroughWalls),
    FB("bedBreakerSwing", bedBreakerSwing),
    FI("bedBreakerRotation", bedBreakerRotation),
    FF("bedBreakerRotSpeed", bedBreakerRotSpeed),
    FF("bedBreakerRotNoise", bedBreakerRotNoise),
    FB("noSlow", noSlowEnabled),
    FI("noSlowKey", noSlowKey),
    FI("noSlowBypass", noSlowBypass),
    FI("noSlowItemFilter", noSlowItemFilter),
    FB("noSlowGroundOnly", noSlowGroundOnly),
    FF("noSlowIntensity", noSlowIntensity),
    FF("noSlowSwordMotion", noSlowSwordMotion),
    FF("noSlowFoodMotion", noSlowFoodMotion),
    FF("noSlowBowMotion", noSlowBowMotion),
    FB("noSlowRandomize", noSlowRandomize),
    FB("timer", timerEnabled),
    FI("timerKey", timerKey),
    FI("timerMode", timerMode),
    FB("timerMaxPower", timerMaxPower),
    FB("fastLadder", fastLadderEnabled),
    FI("fastLadderKey", fastLadderKey),
    FF("fastLadderSpeed", fastLadderSpeed),
    FB("antiPush", antiPushEnabled),
    FI("antiPushKey", antiPushKey),
    FI("antiPushMode", antiPushMode),
    FB("antiPushMaxPower", antiPushMaxPower),
    FB("terrainSpeed", terrainSpeedEnabled),
    FI("terrainSpeedKey", terrainSpeedKey),
    FI("terrainSpeedMode", terrainSpeedMode),
    FB("blinkTeleportOnDisable", blinkTeleportOnDisable),
    FB("invWalk", invWalkEnabled),
    FI("invWalkKey", invWalkKey),
    FI("invWalkMode", invWalkMode),
    FI("invWalkStopDuration", invWalkStopDuration),
    FB("invWalkCancelOpenPacket", invWalkCancelOpenPacket),
    FB("invMoveContainer", invMoveContainer),
    FB("invMoveInventory", invMoveInventory),
    FB("invMoveAllowSprint", invMoveAllowSprint),
    FB("invMoveAllowSneak", invMoveAllowSneak),
    FB("invMoveRotateInGui", invMoveRotateInGui),
    FF("invMoveRotateSpeed", invMoveRotateSpeed),
    FB("invManager", invManagerEnabled),
    FI("invManagerKey", invManagerKey),
    FB("invManagerDropTrash", invManagerDropTrash),
    FB("invManagerDropDuplicates", invManagerDropDuplicates),
    FB("invManagerSortHotbar", invManagerSortHotbar),
    FF("invManagerMaxBlocks", invManagerMaxBlocks),
    FB("invManagerSilent", invManagerSilent),
    FF("invManagerActionDelay", invManagerActionDelay),
    FF("invManagerJitter", invManagerJitter),
    FB("chestStealer", chestStealerEnabled),
    FI("chestStealerKey", chestStealerKey),
    FF("chestStealerMinStart", chestStealerMinStart),
    FF("chestStealerMaxStart", chestStealerMaxStart),
    FF("chestStealerMinSteal", chestStealerMinSteal),
    FF("chestStealerMaxSteal", chestStealerMaxSteal),
    FB("chestStealerShuffle", chestStealerShuffle),
    FB("chestStealerAutoClose", chestStealerAutoClose),
    FB("chestStealerAutoCloseFull", chestStealerAutoCloseFull),
    FF("chestStealerMinClose", chestStealerMinClose),
    FF("chestStealerMaxClose", chestStealerMaxClose),
    FB("chestStealerIgnoreTrash", chestStealerIgnoreTrash),
    FB("chestStealerGaussian", chestStealerGaussian),
    FB("chestStealerSilent", chestStealerSilent),
    FB("stasis", stasisEnabled),
    FI("stasisKey", stasisKey),
    FB("stasisPauseForKb", stasisPauseForKb),
    FI("stasisPulseTicks", stasisPulseTicks),
    FB("antiAfk", antiAfkEnabled),
    FI("antiAfkKey", antiAfkKey),
    FF("antiAfkDelay", antiAfkDelay),
    FB("antiSuffocate", antiSuffocateEnabled),
    FI("antiSuffocateKey", antiSuffocateKey),
    FB("antiSuffocateSwing", antiSuffocateSwing),
    FB("autoBuff", autoBuffEnabled),
    FI("autoBuffKey", autoBuffKey),
    FI("autoBuffMode", autoBuffMode),
    FB("autoBuffGapple", autoBuffGapple),
    FB("autoBuffMaxPower", autoBuffMaxPower),
    FB("autoHead", autoHeadEnabled),
    FI("autoHeadKey", autoHeadKey),
    FF("autoHeadThreshold", autoHeadThreshold),
    FB("autoHeadOnlyCombat", autoHeadOnlyCombat),
    FB("autoHeadCooldown", autoHeadCooldown),
    FF("autoHeadMinDelay", autoHeadMinDelay),
    FF("autoHeadMaxDelay", autoHeadMaxDelay),
    FB("autoJump", autoJumpEnabled),
    FI("autoJumpKey", autoJumpKey),
    FI("autoJumpMode", autoJumpMode),
    FF("autoJumpChance", autoJumpChance),
    FF("autoJumpMinDelay", autoJumpMinDelay),
    FF("autoJumpMaxDelay", autoJumpMaxDelay),
    FB("autoJumpSprint", autoJumpSprint),
    FB("autoPotion", autoPotionEnabled),
    FI("autoPotionKey", autoPotionKey),
    FI("autoPotionMode", autoPotionMode),
    FB("autoPotionGapple", autoPotionGapple),
    FF("autoPotionCooldown", autoPotionCooldown),
    FB("autoPotionMaxPower", autoPotionMaxPower),
    FB("autoPlace", autoPlaceEnabled),
    FI("autoPlaceKey", autoPlaceKey),
    FF("autoPlaceMinDelay", autoPlaceMinDelay),
    FF("autoPlaceMaxDelay", autoPlaceMaxDelay),
    FB("autoPlaceRequireBlock", autoPlaceRequireBlock),
    FB("autoPlaceOnlySneak", autoPlaceOnlySneak),
    FB("autoPlaceSwing", autoPlaceSwing),
    FB("fastUse", fastUseEnabled),
    FI("fastUseKey", fastUseKey),
    FF("fastUseSpeed", fastUseSpeed),
    FB("autoRespawn", autoRespawnEnabled),
    FI("autoRespawnKey", autoRespawnKey),
    FF("autoRespawnDelay", autoRespawnDelay),
    FB("freeLook", freeLookEnabled),
    FI("freeLookKey", freeLookKey),
    FB("noJumpDelay", noJumpDelayEnabled),
    FI("noJumpDelayKey", noJumpDelayKey),
    FB("noJumpDelayNotScaffold", noJumpDelayNotScaffold),
    FB("noJumpDelayCombatOnly", noJumpDelayCombatOnly),
    FB("noRotate", noRotateEnabled),
    FI("noRotateKey", noRotateKey),
    FI("noRotateMode", noRotateMode),
    FB("potions", potionsEnabled),
    FI("potionsKey", potionsKey),
    FB("potionsAntiBlind", potionsAntiBlind),
    FB("potionsAntiNausea", potionsAntiNausea),
    FB("potionsAntiFatigue", potionsAntiFatigue),
    FB("potionsAntiSlowness", potionsAntiSlowness),
    FB("potionsHideParticles", potionsHideParticles),
    FB("potionsAutoClear", potionsAutoClear),
    FB("mouseRaw", mouseRawEnabled),
    FI("mouseRawKey", mouseRawKey),
    FF("mouseRawSensitivity", mouseRawSensitivity),
    FB("mouseRawBypass", mouseRawBypass),
    FB("nameHider", nameHiderEnabled),
    FI("nameHiderKey", nameHiderKey),
    FB("nameHiderSelf", nameHiderSelf),
    FB("nameHiderChat", nameHiderChat),
    FB("nameHiderTags", nameHiderTags),
    FB("inventorySync", inventorySyncEnabled),
    FI("inventorySyncKey", inventorySyncKey),
    FB("autoArmor", autoArmorEnabled),
    FI("autoArmorKey", autoArmorKey),
    FB("autoEat", autoEatEnabled),
    FI("autoEatKey", autoEatKey),
    FF("autoEatThreshold", autoEatThreshold),
    FB("players", playersEnabled),
    FI("playersKey", playersKey),
    FF("playersOpacity", playersOpacity),
    FF("playersRange", playersRange),
    FB("playersEspBox", playersEspBox),
    FB("playersEspHealth", playersEspHealth),
    FF("playersEspHealthWidth", playersEspHealthWidth),
    FB("playersEspCorners", playersEspCorners),
    FB("playersEspCorners3D", playersEspCorners3D),
    FF("playersEspCornersWidth", playersEspCornersWidth),
    FB("playersEspRing", playersEspRing),
    FB("playersEspHitbox", playersEspHitbox),
    FB("playersEspHitbox3D", playersEspHitbox3D),
    FB("playersEspInvis", playersEspInvis),
    FB("playersChamsEnabled", playersChamsEnabled),
    FI("playersChamsMode", playersChamsMode),
    FB("playersSoulEnabled", playersSoulEnabled),
    FB("fullbright", fullbrightEnabled),
    FI("fullbrightKey", fullbrightKey),
    FB("tracers", tracersEnabled),
    FI("tracersKey", tracersKey),
    // Tracers (spec JAR visual.Tracers)
    FI("tracersPoint", tracersPoint),
    FF("tracersRange", tracersRange),
    FB("tracersThroughWalls", tracersThroughWalls),
    FB("tracersOnlyVisible", tracersOnlyVisible),
    FF("tracersWidth", tracersWidth),
    FI("tracersColor", tracersColor),
    // TargetESP (spec JAR visual.TargetESP)
    FB("visualTargetEsp", targetEspEnabled),
    FI("visualTargetEspKey", targetEspKey),
    FI("targetEspPoint", targetEspPoint),
    FF("targetEspRange", targetEspRange),
    FB("targetEspThroughWalls", targetEspThroughWalls),
    FB("targetEspOnlyVisible", targetEspOnlyVisible),
    FF("targetEspWidth", targetEspWidth),
    FI("targetEspColor", targetEspColor),
    // MobESP (spec JAR visual.MobESP)
    FB("mobEsp", mobEspEnabled),
    FI("mobEspKey", mobEspKey),
    FB("mobEspHostile", mobEspHostile),
    FB("mobEspPassive", mobEspPassive),
    FB("mobEspPlayers", mobEspPlayers),
    FB("mobEspRainbow", mobEspRainbow),
    FF("mobEspR", mobEspR),
    FF("mobEspG", mobEspG),
    FF("mobEspB", mobEspB),
    FF("mobEspRange", mobEspRange),
    // ItemESP (spec JAR visual.ItemESP)
    FB("itemEsp", itemEspEnabled),
    FI("itemEspKey", itemEspKey),
    FB("itemEspFilled", itemEspFilled),
    FB("itemEspRainbow", itemEspRainbow),
    FF("itemEspR", itemEspR),
    FF("itemEspG", itemEspG),
    FF("itemEspB", itemEspB),
    FF("itemEspRange", itemEspRange),
    // ChestESP (spec JAR visual.ChestESP)
    FB("chestEsp", chestEspEnabled),
    FI("chestEspKey", chestEspKey),
    FI("chestEspMode", chestEspMode),
    FB("chestEspRainbow", chestEspRainbow),
    FB("chestEspMaxPower", chestEspMaxPower),
    FF("chestEspR", chestEspR),
    FF("chestEspG", chestEspG),
    FF("chestEspB", chestEspB),
    // BedESP (spec JAR visual.BedESP)
    FB("bedEsp", bedEspEnabled),
    FI("bedEspKey", bedEspKey),
    FF("bedEspRange", bedEspRange),
    FF("bedEspRate", bedEspRate),
    FB("bedEspFirstOnly", bedEspFirstOnly),
    FB("bedEspRainbow", bedEspRainbow),
    FF("bedEspR", bedEspR),
    FF("bedEspG", bedEspG),
    FF("bedEspB", bedEspB),
    FF("bedEspAlpha", bedEspAlpha),
    // SignESP (spec JAR visual.SignESP)
    FB("signEsp", signEspEnabled),
    FI("signEspKey", signEspKey),
    FB("signEspRainbow", signEspRainbow),
    FF("signEspR", signEspR),
    FF("signEspG", signEspG),
    FF("signEspB", signEspB),
    FF("signEspRange", signEspRange),
    // TNTTimer (spec JAR visual.TNTTimer)
    FB("tntTimer", tntTimerEnabled),
    FI("tntTimerKey", tntTimerKey),
    FF("tntTimerRange", tntTimerRange),
    FB("tntTimerBackground", tntTimerBackground),
    FB("tntTimerColorByTime", tntTimerColorByTime),
    FF("tntTimerHeight", tntTimerHeight),
    FF("tntTimerR", tntTimerR),
    FF("tntTimerG", tntTimerG),
    FF("tntTimerB", tntTimerB),
    // KillEffect (spec JAR visual.KillEffect)
    FB("killEffect", killEffectEnabled),
    FI("killEffectKey", killEffectKey),
    FB("killEffectLightning", killEffectLightning),
    FB("killEffectBlood", killEffectBlood),
    FB("killEffectExplosion", killEffectExplosion),
    FB("killEffectSoul", killEffectSoul),
    FI("killEffectSoulMode", killEffectSoulMode),
    FB("killEffectSoulSound", killEffectSoulSound),
    // Inspect Item
    FB("inspectItem", inspectItemEnabled),
    FI("inspectItemKey", inspectItemKey),
    FF("inspectItemSpeed", inspectItemSpeed),
    FB("inspectItemOnlySword", inspectItemOnlySword),
    // BreadCrumbs (spec JAR visual.BreadCrumbs)
    FB("breadCrumbs", breadCrumbsEnabled),
    FI("breadCrumbsKey", breadCrumbsKey),
    FF("breadCrumbsDuration", breadCrumbsDuration),
    FF("breadCrumbsLineWidth", breadCrumbsLineWidth),
    FB("breadCrumbsSmooth", breadCrumbsSmooth),
    FB("breadCrumbsRainbow", breadCrumbsRainbow),
    FF("breadCrumbsR", breadCrumbsR),
    FF("breadCrumbsG", breadCrumbsG),
    FF("breadCrumbsB", breadCrumbsB),
    // PlayerTrail (spec JAR visual.PlayerTrail)
    FB("playerTrail", playerTrailEnabled),
    FI("playerTrailKey", playerTrailKey),
    FB("playerTrailFade", playerTrailFade),
    FB("playerTrailRainbow", playerTrailRainbow),
    FF("playerTrailR", playerTrailR),
    FF("playerTrailG", playerTrailG),
    FF("playerTrailB", playerTrailB),
    FF("playerTrailLineWidth", playerTrailLineWidth),
    FF("playerTrailMaxPoints", playerTrailMaxPoints),
    // JumpCircles (spec JAR visual.JumpCircles)
    FB("jumpCircles", jumpCirclesEnabled),
    FI("jumpCirclesKey", jumpCirclesKey),
    FF("jumpCirclesMaxRadius", jumpCirclesMaxRadius),
    FF("jumpCirclesRingWidth", jumpCirclesRingWidth),
    FF("jumpCirclesFadeSpeed", jumpCirclesFadeSpeed),
    FB("jumpCirclesRainbow", jumpCirclesRainbow),
    FF("jumpCirclesR", jumpCirclesR),
    FF("jumpCirclesG", jumpCirclesG),
    FF("jumpCirclesB", jumpCirclesB),
    // Trajectories (spec JAR visual.Trajectories)
    FB("trajectories", trajectoriesEnabled),
    FI("trajectoriesKey", trajectoriesKey),
    FB("trajLine", trajLine),
    FB("trajPoints", trajPoints),
    FF("trajStepSize", trajStepSize),
    FF("trajR", trajR),
    FF("trajG", trajG),
    FF("trajB", trajB),
    FF("trajA", trajA),
    // Explosions (spec JAR visual.Explosions)
    FB("explosions", explosionsEnabled),
    FI("explosionsKey", explosionsKey),
    FB("explosionsBlastRing", explosionsBlastRing),
    FB("explosionsDamageRing", explosionsDamageRing),
    FB("explosions2D", explosions2D),
    FF("explosionsR", explosionsR),
    FF("explosionsG", explosionsG),
    FF("explosionsB", explosionsB),
    FF("explosionsA", explosionsA),
    FB("explosionsRainbow", explosionsRainbow),
    // ItemPhysics (spec JAR visual.ItemPhysics)
    FB("itemPhysics", itemPhysicsEnabled),
    FI("itemPhysicsKey", itemPhysicsKey),
    FF("itemPhysicsSpinSpeed", itemPhysicsSpinSpeed),
    // NoHurtCam (spec JAR visual.NoHurtCam)
    FB("visualNoHurtCam", visualNoHurtCamEnabled),
    FI("visualNoHurtCamKey", visualNoHurtCamKey),
    FB("visualNoHurtCamRemoveFlash", visualNoHurtCamRemoveFlash),
    // BedPlates (spec JAR visual.BedPlates)
    FB("bedPlates", bedPlatesEnabled),
    FI("bedPlatesKey", bedPlatesKey),
    FF("bedPlatesDistance", bedPlatesDistance),
    FF("bedPlatesScale", bedPlatesScale),
    FB("bedPlatesShowPlates", bedPlatesShowPlates),
    FB("bedPlatesShowDefense", bedPlatesShowDefense),
    FB("bedPlatesShowTool", bedPlatesShowTool),
    FB("bedPlatesShowDistance", bedPlatesShowDistance),
    FB("bedPlatesShowBox", bedPlatesShowBox),
    FI("bedPlatesBoxColor", bedPlatesBoxColor),
    // Nametags (visual.NameTags)
    FB("nametags", nametagEnabled),
    FI("nametagsKey", nametagKey),
    FF("nametagScale", nametagScale),
    FF("nametagRange", nametagRange),
    FI("nametagColorMode", nametagColorMode),
    FF("nametagR", nametagR),
    FF("nametagG", nametagG),
    FF("nametagB", nametagB),
    FB("nametagShowHealthBar", nametagShowHealthBar),
    FB("nametagShowHealthNumber", nametagShowHealthNumber),
    FB("nametagShowArmor", nametagShowArmor),
    FB("nametagShowHeld", nametagShowHeld),
    FB("nametagBackground", nametagBackground),
    FB("nametagHideVanilla", nametagHideVanilla),
    FB("nametagOnlyVisible", nametagOnlyVisible),
    FB("nametagShowDistance", nametagShowDistance),
    FB("nametagGlow", nametagGlow),
    // Indicators (radar de proyectiles entrantes)
    FB("indicators", indicatorsEnabled),
    FI("indicatorsKey", indicatorsKey),
    FB("indicatorsThreatOnly", indicatorsThreatOnly),
    FF("indicatorsRange", indicatorsRange),
    FB("freecam", freecamEnabled),
    FI("freecamKey", freecamKey),
    // VISUAL (spec JAR module.visual)
    FB("visualfov", visualFovEnabled),
    FI("visualfovKey", visualFovKey),
    FF("visualFovValue", visualFov),
    FB("visualFovDynamic", visualFovDynamic),
    FF("visualFovSprintBoost", visualFovSprintBoost),
    FB("visualzoom", visualZoomEnabled),
    FI("visualzoomKey", visualZoomKey),
    FF("visualZoomStartFov", visualZoomStartFov),
    FF("visualZoomMinFov", visualZoomMinFov),
    FF("visualZoomStep", visualZoomStep),
    FB("visualnobob", visualNoBobEnabled),
    FI("visualnobobKey", visualNoBobKey),
    // VISUAL lote 2 (FullBright rewrite + HurtCam + Ambience)
    FI("visualBrightMode", visualBrightMode),
    FF("visualBrightLevel", visualBrightLevel),
    FB("visualBrightPotionVisible", visualBrightPotionVisible),
    FB("visualHurtCam", visualHurtCamEnabled),
    FI("visualHurtCamKey", visualHurtCamKey),
    FB("visualHurtCamNoDeathCam", visualHurtCamNoDeathCam),
    FB("visualAmbience", visualAmbienceEnabled),
    FI("visualAmbienceKey", visualAmbienceKey),
    FF("visualAmbienceTime", visualAmbienceTime),
    FI("visualAmbienceWeather", visualAmbienceWeather),
    // VISUAL lote 3 (CoordsHUD + Watermark)
    FB("visualCoords", visualCoordsEnabled),
    FI("visualCoordsKey", visualCoordsKey),
    FB("visualCoordsShowCoords", visualCoordsShowCoords),
    FB("visualCoordsShowDirection", visualCoordsShowDirection),
    FB("visualCoordsShowBiome", visualCoordsShowBiome),
    FB("visualCoordsShowFps", visualCoordsShowFps),
    FB("visualCoordsShowCps", visualCoordsShowCps),
    FB("visualCoordsShowSpeed", visualCoordsShowSpeed),
    FF("visualCoordsX", visualCoordsX),
    FF("visualCoordsY", visualCoordsY),
    FB("visualCoordsBackground", visualCoordsBackground),
    FB("visualWatermark", visualWmEnabled),
    FI("visualWatermarkKey", visualWmKey),
    FI("visualWmStyle", visualWmStyle),
    FI("visualWmColor", visualWmColor),
    FB("visualWmShowFps", visualWmShowFps),
    FB("visualWmShowBps", visualWmShowBps),
    FF("visualWmX", visualWmX),
    FF("visualWmY", visualWmY),
    FF("visualWmScale", visualWmScale),
    FB("autoDrain", autoDrainEnabled),
    FI("autoDrainKey", autoDrainKey),
    FB("autoMlg", autoMlgEnabled),
    FI("autoMlgKey", autoMlgKey),
    FB("anchorMacro", anchorMacroEnabled),
    FI("anchorMacroKey", anchorMacroKey),
    FB("autoText", autoTextEnabled),
    FI("autoTextKey", autoTextKey),
    FB("antiVoid", antiVoidEnabled),
    FI("antiVoidKey", antiVoidKey),
    FI("antiVoidMode", antiVoidMode),
    FF("antiVoidFallDistance", antiVoidFallDistance),
    FF("antiVoidTriggerY", antiVoidTriggerY),
    FB("antiVoidMessage", antiVoidMessage),
    FB("slinkyAutoClicker", slinkyAutoClickerEnabled),
    FI("slinkyAutoClickerKey", slinkyAutoClickerKey),
    FB("slinkyTimerRange", slinkyTimerRangeEnabled),
    FI("slinkyTimerRangeKey", slinkyTimerRangeKey),
    FB("slinkyWeapons", slinkyWeaponsEnabled),
    FI("slinkyWeaponsKey", slinkyWeaponsKey),
    FB("noItemRelease", noItemReleaseEnabled),
    FI("noItemReleaseKey", noItemReleaseKey),
    FS("slinkyCombatCfg", slinkyCombatCfg),
    FB("slinkyFastAccel", slinkyFastAccelEnabled),
    FI("slinkyFastAccelKey", slinkyFastAccelKey),
    FB("slinkyNullMove", slinkyNullMoveEnabled),
    FI("slinkyNullMoveKey", slinkyNullMoveKey),
    FB("slinkyStrafe", slinkyStrafeEnabled),
    FI("slinkyStrafeKey", slinkyStrafeKey),
    FS("slinkyMovementCfg", slinkyMovementCfg),
    FB("autoSoup", autoSoupEnabled),
    FI("autoSoupKey", autoSoupKey),
    FB("refill", refillEnabled),
    FI("refillKey", refillKey),
    FB("fakeLag", fakeLagEnabled),
    FI("fakeLagKey", fakeLagKey),
    FB("friends", friendsEnabled),
    FI("friendsKey", friendsKey),
    FB("teams", teamsEnabled),
    FI("teamsKey", teamsKey),
    FB("debug", debugEnabled),
    FI("debugKey", debugKey),
    FB("pingFix", pingFixEnabled),
    FI("pingFixKey", pingFixKey),
    FB("blockIn", blockInEnabled),
    FI("blockInKey", blockInKey),
    FB("noUseDelay", noUseDelayEnabled),
    FI("noUseDelayKey", noUseDelayKey),
    FS("slinkyPlayerCfg", slinkyPlayerCfg),
    FB("chams", chamsEnabled),
    FI("chamsKey", chamsKey),
    FB("blockEsp", blockEspEnabled),
    FI("blockEspKey", blockEspKey),
    FB("antiDebuff", antiDebuffEnabled),
    FI("antiDebuffKey", antiDebuffKey),
    FB("pointers", pointersEnabled),
    FI("pointersKey", pointersKey),
    FS("slinkyVisualCfg", slinkyVisualCfg),
    FB("itemUseFix", itemUseFixEnabled),
    FI("itemUseFixKey", itemUseFixKey),
    FS("slinkyWorldCfg", slinkyWorldCfg),
    FB("slinkyNameTagsV2", slinkyNameTagsV2Enabled),
    FI("slinkyNameTagsV2Key", slinkyNameTagsV2Key),
    FS("activeProfile", activeProfile),
    FS("username", username),
    FL("clickGuiX", clickGuiLayout.x), FL("clickGuiY", clickGuiLayout.y),
    FL("clickGuiW", clickGuiLayout.width), FL("clickGuiH", clickGuiLayout.height),
    FL("moveX", movementLayout.x), FL("moveY", movementLayout.y),
    FL("moveW", movementLayout.width), FL("moveH", movementLayout.height),
    FL("playerX", playerLayout.x), FL("playerY", playerLayout.y),
    FL("playerW", playerLayout.width), FL("playerH", playerLayout.height),
    FL("renderX", renderLayout.x), FL("renderY", renderLayout.y),
    FL("renderW", renderLayout.width), FL("renderH", renderLayout.height),
    FL("worldX", worldLayout.x), FL("worldY", worldLayout.y),
    FL("worldW", worldLayout.width), FL("worldH", worldLayout.height),
    FL("miscX", miscLayout.x), FL("miscY", miscLayout.y),
    FL("miscW", miscLayout.width), FL("miscH", miscLayout.height),
    FL("keybindX", keybindLayout.x), FL("keybindY", keybindLayout.y),
    FL("keybindW", keybindLayout.width), FL("keybindH", keybindLayout.height),
    FL("profileX", profileLayout.x), FL("profileY", profileLayout.y),
    FL("profileW", profileLayout.width), FL("profileH", profileLayout.height),
    FL("themeX", themeLayout.x), FL("themeY", themeLayout.y),
    FL("themeW", themeLayout.width), FL("themeH", themeLayout.height),
    FIC("visualLayoutRevision", visualLayoutRevision, 0, 10),
};

// Migracion: si el cliente arranca en una instalacion vieja y todavia no existe
// cloudclient.cfg, se copia la config de la marca anterior (hitsclient.cfg o
// pure_client.cfg) o, en su defecto, la historica cursed_injection.cfg. Asi
// nadie pierde ajustes al actualizar.
void MigrateLegacyConfig(const std::string& path) {
  if (path != "cloudclient.cfg") return;
  std::error_code ec;
  if (std::filesystem::exists(path, ec)) return;
  for (const char* legacy : { "hitsclient.cfg", "pure_client.cfg", "cursed_injection.cfg" }) {
    if (std::filesystem::exists(legacy, ec)) {
      std::filesystem::copy_file(legacy, path,
                                 std::filesystem::copy_options::overwrite_existing, ec);
      return;
    }
    ec.clear();
  }
}

} // namespace

size_t Fingerprint(const Settings& s) {
  size_t h = 1469598103934665603ull;
  for (const Field& d : kFields) d.hash(h, s);
  return h;
}

// Sincronizaciones/migraciones que se aplican SIEMPRE despues de leer un
// estado, venga del archivo principal, de un perfil JSON o de una cadena.
static void ApplyPostLoad(Settings& s) {
  s.menuOpen = false;
  s.selfDestruct = false;
  // Una clave de apertura invalida dejaria el menu inaccesible: se vuelve a
  // RSHIFT (VK_RSHIFT).
  if (s.menuKey <= 0) s.menuKey = 0xA1;

  // Sincronizacion de compatibilidad para modo de apariencia (0 = Claro, 1 = Oscuro, 2 = Negro)
  if (!s.themeDarkMode) {
    s.themeMode = 0;
  } else if (s.themeMode == 0) {
    s.themeMode = 1;
  }
  s.themeDarkMode = (s.themeMode != 0);
  // --- Migracion de MARCA (rebrand a Cloud Client) -----------------------------
  // El color de ACCION por defecto era el rojo del navbar (#f30910, preset 0);
  // desde el rebrand es el CELESTE de marca (#87dbfb, preset 0). A quien no
  // haya tocado nunca ese color (el cfg guarda EXACTAMENTE el rojo historico
  // con el preset 0) se le pone el nuevo de una vez, que es lo que pide un
  // cambio de identidad. El rojo sigue a un clic: ahora es el preset 1, asi
  // que elegirlo guarda navPreset=1 y esta regla ya no le afecta. La regla es
  // idempotente (tras migrar el color ya no es el rojo).
  {
    const float dr = s.navColor[0] - 0.953f, dg = s.navColor[1] - 0.035f, db = s.navColor[2] - 0.063f;
    if (s.navPreset == 0 && !s.navFollowsAccent &&
        dr < 0.004f && dr > -0.004f && dg < 0.004f && dg > -0.004f && db < 0.004f && db > -0.004f) {
      s.navColor[0] = 0.529f;
      s.navColor[1] = 0.859f;
      s.navColor[2] = 0.984f;
    }
  }

  SlinkyCombat::Load(s.slinkyCombatCfg);
  SlinkyMovement::Load(s.slinkyMovementCfg);
  SlinkyPlayer::Load(s.slinkyPlayerCfg);
  SlinkyVisual::Load(s.slinkyVisualCfg);
  SlinkyWorld::Load(s.slinkyWorldCfg);
}

std::string SerializeState(const Settings& s) {
  std::ostringstream out;
  out << "# Cloud Client - preferencias. Se reescribe entera al guardar.\n";
  for (const Field& d : kFields) d.write(out, s);
  return out.str();
}

void LoadStateFromString(Settings& s, const std::string& text) {
  // Estado de sesion: nunca viene de un archivo.
  s.menuOpen = false;
  s.selfDestruct = false;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line[line.size() - 1] == '\r') line.pop_back();
    const size_t eq = line.find('=');
    if (eq == std::string::npos || eq == 0) continue;
    const std::string key = line.substr(0, eq);
    const std::string val = line.substr(eq + 1);
    for (const Field& d : kFields) {
      if (key == d.key) { d.read(s, val); break; }
    }
  }
  ApplyPostLoad(s);
}

void Save(const Settings& s, const std::string& path) {
  // Escritura atomica: se vuelca a `path.tmp` y se renombra sobre `path`. Asi
  // un cierre del juego (o un corte de luz) a mitad de la escritura nunca deja
  // la config truncada: queda la version nueva entera o la vieja entera.
  const std::lock_guard<std::mutex> lock(SaveMutex());
  const std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::trunc);
    if (!f) return;
    f << SerializeState(s);
  }
  std::error_code ec;
  std::filesystem::rename(tmp, path, ec);
  if (!ec) return;
  // Si el renombrado falla (archivo bloqueado por el antivirus, otra unidad...)
  // se copia igualmente para no perder el guardado.
  ec.clear();
  std::filesystem::copy_file(tmp, path, std::filesystem::copy_options::overwrite_existing, ec);
  std::filesystem::remove(tmp, ec);
}

void Load(Settings& s, const std::string& path) {
  // Mismo mutex que Save: no se lee el archivo mientras otro hilo lo reescribe.
  const std::lock_guard<std::mutex> lock(SaveMutex());
  MigrateLegacyConfig(path);
  std::ifstream f(path);
  if (!f) {
    // Sin archivo se conserva el estado de fabrica de la instancia, pero se
    // aplican las mismas normalizaciones que a cualquier carga.
    LoadStateFromString(s, std::string());
    return;
  }
  std::ostringstream text;
  text << f.rdbuf();
  LoadStateFromString(s, text.str());
}

// ===========================================================================
//  PERFILES JSON COMPATIBLES CON OPENSLINKY
// ---------------------------------------------------------------------------
// Slinky guarda `{ "Nombre Visible": { "__on": bool, "__bind": n, <ajustes> } }`
// (ConfigStore.loadProfile) y, en versiones nuevas, tambien acepta
// `{ "modules": { "id": { "enabled": bool, "settings": { ... } } } }`.
// Escribimos LAS DOS formas y ademas `hits_client` con el estado plano, de
// modo que:
//   - Slinky puede importar el archivo y aplica sus modulos;
//   - el cliente recupera hasta el ultimo ajuste propio (HUD, tema, keybinds);
//   - cualquier lector puede inspeccionar el JSON sin entender los blobs.
// ===========================================================================
namespace {

std::string JsonNum(double v) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%.6g", v);
  return buf;
}

bool IsRangePart(const char* key, std::string* base, bool* isMin) {
  if (!key) return false;
  const std::string k(key);
  const size_t dot = k.rfind('.');
  if (dot == std::string::npos) return false;
  const std::string suffix = k.substr(dot + 1);
  if (suffix != "min" && suffix != "max") return false;
  if (base) *base = k.substr(0, dot);
  if (isMin) *isMin = suffix == "min";
  return true;
}

// Adaptadores: los cinco namespaces de Slinky exponen la misma API pero son
// namespaces (no tipos), asi que no pueden usarse directamente como argumento
// de plantilla. Estas estructuras les dan un tipo estable sin duplicar codigo.
struct CombatNS {
  using OptionDef = SlinkyCombat::OptionDef;
  using OptType = SlinkyCombat::OptType;
  static const OptionDef* OptionsFor(const char* m, int& c) { return SlinkyCombat::OptionsFor(m, c); }
  static const char* ModuleLabel(const char* m) { return SlinkyCombat::ModuleLabel(m); }
  static float Get(const OptionDef& o) { return SlinkyCombat::Get(o); }
  static int GetChoice(const OptionDef& o) { return SlinkyCombat::GetChoice(o); }
  static void GetColor(const OptionDef& o, float c[3]) { SlinkyCombat::GetColor(o, c); }
  static void SetValue(const char* m, const char* k, float v) { SlinkyCombat::SetValue(m, k, v); }
  static void SetColor(const char* m, const char* k, const float c[3]) { SlinkyCombat::SetColor(m, k, c); }
  static const char* const* Choices(const OptionDef& o, int& c) { return SlinkyCombat::Choices(o, c); }
};
struct MovementNS {
  using OptionDef = SlinkyMovement::OptionDef;
  using OptType = SlinkyMovement::OptType;
  static const OptionDef* OptionsFor(const char* m, int& c) { return SlinkyMovement::OptionsFor(m, c); }
  static const char* ModuleLabel(const char* m) { return SlinkyMovement::ModuleLabel(m); }
  static float Get(const OptionDef& o) { return SlinkyMovement::Get(o); }
  static int GetChoice(const OptionDef& o) { return SlinkyMovement::GetChoice(o); }
  static void GetColor(const OptionDef&, float c[3]) { c[0] = c[1] = c[2] = 1.0f; }
  static void SetValue(const char* m, const char* k, float v) { SlinkyMovement::SetValue(m, k, v); }
  static void SetColor(const char*, const char*, const float[3]) {}
  static const char* const* Choices(const OptionDef& o, int& c) { return SlinkyMovement::Choices(o, c); }
};
struct PlayerNS {
  using OptionDef = SlinkyPlayer::OptionDef;
  using OptType = SlinkyPlayer::OptType;
  static const OptionDef* OptionsFor(const char* m, int& c) { return SlinkyPlayer::OptionsFor(m, c); }
  static const char* ModuleLabel(const char* m) { return SlinkyPlayer::ModuleLabel(m); }
  static float Get(const OptionDef& o) { return SlinkyPlayer::Get(o); }
  static int GetChoice(const OptionDef& o) { return SlinkyPlayer::GetChoice(o); }
  static void GetColor(const OptionDef&, float c[3]) { c[0] = c[1] = c[2] = 1.0f; }
  static void SetValue(const char* m, const char* k, float v) { SlinkyPlayer::SetValue(m, k, v); }
  static void SetColor(const char*, const char*, const float[3]) {}
  static const char* const* Choices(const OptionDef& o, int& c) { return SlinkyPlayer::Choices(o, c); }
};
struct VisualNS {
  using OptionDef = SlinkyVisual::OptionDef;
  using OptType = SlinkyVisual::OptType;
  static const OptionDef* OptionsFor(const char* m, int& c) { return SlinkyVisual::OptionsFor(m, c); }
  static const char* ModuleLabel(const char* m) { return SlinkyVisual::ModuleLabel(m); }
  static float Get(const OptionDef& o) { return SlinkyVisual::Get(o); }
  static int GetChoice(const OptionDef& o) { return SlinkyVisual::GetChoice(o); }
  static void GetColor(const OptionDef& o, float c[3]) { SlinkyVisual::GetColor(o, c); }
  static void SetValue(const char* m, const char* k, float v) { SlinkyVisual::SetValue(m, k, v); }
  static void SetColor(const char* m, const char* k, const float c[3]) { SlinkyVisual::SetColor(m, k, c); }
  static const char* const* Choices(const OptionDef& o, int& c) { return SlinkyVisual::Choices(o, c); }
};
struct WorldNS {
  using OptionDef = SlinkyWorld::OptionDef;
  using OptType = SlinkyWorld::OptType;
  static const OptionDef* OptionsFor(const char* m, int& c) { return SlinkyWorld::OptionsFor(m, c); }
  static const char* ModuleLabel(const char* m) { return SlinkyWorld::ModuleLabel(m); }
  static float Get(const OptionDef& o) { return SlinkyWorld::Get(o); }
  static int GetChoice(const OptionDef& o) { return SlinkyWorld::GetChoice(o); }
  static void GetColor(const OptionDef&, float c[3]) { c[0] = c[1] = c[2] = 1.0f; }
  static void SetValue(const char* m, const char* k, float v) { SlinkyWorld::SetValue(m, k, v); }
  static void SetColor(const char*, const char*, const float[3]) {}
  static const char* const* Choices(const OptionDef& o, int& c) { return SlinkyWorld::Choices(o, c); }
};

// Serializa los ajustes de un modulo Slinky con el codec de SettingCodec:
// Bool -> bool, Number -> numero, Range -> {min,max}, Choice -> etiqueta,
// Color -> {r,g,b}. Devuelve pares `"clave": valor` sin las llaves externas.
template <typename NS>
std::string SlinkySettingsJson(const char* id) {
  int count = 0;
  const typename NS::OptionDef* opts = NS::OptionsFor(id, count);
  if (!opts || count <= 0) return {};
  std::ostringstream out;
  bool first = true;
  auto comma = [&]() {
    if (!first) out << ',';
    first = false;
  };
  for (int i = 0; i < count; ++i) {
    const typename NS::OptionDef& o = opts[i];
    const std::string key = o.key ? o.key : "";
    std::string base;
    bool isMin = false;
    if (IsRangePart(o.key, &base, &isMin)) {
      if (!isMin) continue;  // se emite junto con el .min
      const typename NS::OptionDef* maxOpt = nullptr;
      for (int j = 0; j < count; ++j) {
        if (!opts[j].key) continue;
        const std::string other(opts[j].key);
        if (other == base + ".max") { maxOpt = &opts[j]; break; }
      }
      float lo = NS::Get(o);
      float hi = maxOpt ? NS::Get(*maxOpt) : lo;
      if (hi < lo) std::swap(lo, hi);
      comma();
      out << '"' << Json::Escape(base) << "\":{\"min\":" << JsonNum(lo)
          << ",\"max\":" << JsonNum(hi) << '}';
      continue;
    }
    comma();
    out << '"' << Json::Escape(key) << "\":";
    switch (o.type) {
      case NS::OptType::Bool:
        out << (NS::Get(o) >= 0.5f ? "true" : "false");
        break;
      case NS::OptType::Choice: {
        int labels = 0;
        const char* const* names = NS::Choices(o, labels);
        const int index = NS::GetChoice(o);
        if (names && index >= 0 && index < labels) {
          out << '"' << Json::Escape(names[index]) << '"';
        } else {
          out << index;
        }
        break;
      }
      case NS::OptType::Color: {
        float c[3] = { 1.0f, 1.0f, 1.0f };
        NS::GetColor(o, c);
        out << "{\"r\":" << JsonNum(c[0]) << ",\"g\":" << JsonNum(c[1])
            << ",\"b\":" << JsonNum(c[2]) << '}';
        break;
      }
      case NS::OptType::Float:
      default:
        out << JsonNum(NS::Get(o));
        break;
    }
  }
  return out.str();
}

template <typename NS>
void ApplySlinkySettings(const char* id, std::string_view settings) {
  int count = 0;
  const typename NS::OptionDef* opts = NS::OptionsFor(id, count);
  if (!opts || count <= 0 || settings.empty()) return;
  for (int i = 0; i < count; ++i) {
    const typename NS::OptionDef& o = opts[i];
    const std::string key = o.key ? o.key : "";
    if (key.empty()) continue;

    std::string base;
    bool isMin = false;
    if (IsRangePart(o.key, &base, &isMin)) {
      if (!isMin) {
        // Si no habia objeto de rango, aceptar la forma plana `base.max`.
        if (Json::Object(settings, base).empty()) {
          double v = 0.0;
          if (Json::Num(settings, key, &v)) NS::SetValue(id, key.c_str(), (float)v);
        }
        continue;
      }
      const std::string_view range = Json::Object(settings, base);
      if (!range.empty()) {
        double lo = 0.0, hi = 0.0;
        const bool hasLo = Json::Num(range, "min", &lo);
        const bool hasHi = Json::Num(range, "max", &hi);
        if (hasLo) NS::SetValue(id, (base + ".min").c_str(), (float)lo);
        if (hasHi) NS::SetValue(id, (base + ".max").c_str(), (float)hi);
      } else {
        double v = 0.0;
        if (Json::Num(settings, key, &v)) NS::SetValue(id, key.c_str(), (float)v);
      }
      continue;
    }

    switch (o.type) {
      case NS::OptType::Bool: {
        bool b = false;
        double n = 0.0;
        if (Json::Bool(settings, key, &b)) {
          NS::SetValue(id, key.c_str(), b ? 1.0f : 0.0f);
        } else if (Json::Num(settings, key, &n)) {
          NS::SetValue(id, key.c_str(), n != 0.0 ? 1.0f : 0.0f);
        }
        break;
      }
      case NS::OptType::Choice: {
        std::string label;
        bool resolved = false;
        if (Json::Str(settings, key, &label)) {
          int labels = 0;
          const char* const* names = NS::Choices(o, labels);
          for (int k = 0; names && k < labels; ++k) {
            if (label == names[k]) {
              NS::SetValue(id, key.c_str(), (float)k);
              resolved = true;
              break;
            }
          }
        }
        if (!resolved) {
          // Configs antiguas o editadas a mano pueden guardar el indice.
          double n = 0.0;
          if (Json::Num(settings, key, &n)) {
            NS::SetValue(id, key.c_str(), (float)n);
          }
        }
        break;
      }
      case NS::OptType::Color: {
        const std::string_view rgb = Json::Object(settings, key);
        if (rgb.empty()) break;
        double r = 0.0, g = 0.0, b = 0.0;
        if (!Json::Num(rgb, "r", &r) || !Json::Num(rgb, "g", &g) ||
            !Json::Num(rgb, "b", &b)) break;
        const float c[3] = { (float)r, (float)g, (float)b };
        NS::SetColor(id, key.c_str(), c);
        break;
      }
      case NS::OptType::Float:
      default: {
        double n = 0.0;
        if (Json::Num(settings, key, &n)) NS::SetValue(id, key.c_str(), (float)n);
        break;
      }
    }
  }
}

const char* SlinkyLabel(const char* id) {
  if (SlinkyCombat::FindModule(id)) return SlinkyCombat::ModuleLabel(id);
  if (SlinkyMovement::FindModule(id)) return SlinkyMovement::ModuleLabel(id);
  if (SlinkyPlayer::FindModule(id)) return SlinkyPlayer::ModuleLabel(id);
  if (SlinkyVisual::FindModule(id)) return SlinkyVisual::ModuleLabel(id);
  if (SlinkyWorld::FindModule(id)) return SlinkyWorld::ModuleLabel(id);
  return nullptr;
}

std::string SlinkySettingsFor(const char* id) {
  if (SlinkyCombat::FindModule(id)) return SlinkySettingsJson<CombatNS>(id);
  if (SlinkyMovement::FindModule(id)) return SlinkySettingsJson<MovementNS>(id);
  if (SlinkyPlayer::FindModule(id)) return SlinkySettingsJson<PlayerNS>(id);
  if (SlinkyVisual::FindModule(id)) return SlinkySettingsJson<VisualNS>(id);
  if (SlinkyWorld::FindModule(id)) return SlinkySettingsJson<WorldNS>(id);
  return {};
}

void ApplySlinkySettingsFor(const char* id, std::string_view settings) {
  if (SlinkyCombat::FindModule(id)) ApplySlinkySettings<CombatNS>(id, settings);
  else if (SlinkyMovement::FindModule(id)) ApplySlinkySettings<MovementNS>(id, settings);
  else if (SlinkyPlayer::FindModule(id)) ApplySlinkySettings<PlayerNS>(id, settings);
  else if (SlinkyVisual::FindModule(id)) ApplySlinkySettings<VisualNS>(id, settings);
  else if (SlinkyWorld::FindModule(id)) ApplySlinkySettings<WorldNS>(id, settings);
}

bool ReadWholeFile(const std::string& path, std::string* out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  *out = ss.str();
  return true;
}

bool WriteWholeFileAtomic(const std::string& path, const std::string& text) {
  std::error_code ec;
  const std::filesystem::path p(path);
  if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
  const std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::trunc | std::ios::binary);
    if (!f) return false;
    f.write(text.data(), (std::streamsize)text.size());
    if (!f) return false;
  }
  ec.clear();
  std::filesystem::rename(tmp, path, ec);
  if (!ec) return true;
  ec.clear();
  const bool copied = std::filesystem::copy_file(
      tmp, path, std::filesystem::copy_options::overwrite_existing, ec);
  ec.clear();
  std::filesystem::remove(tmp, ec);
  return copied;
}

}  // namespace

bool SaveSlinkyProfile(const Settings& s, const std::string& path) {
  std::ostringstream top;
  std::ostringstream nested;
  bool firstTop = true;
  bool firstNested = true;

  for (const ModList::Mod& m : ModList::kItems) {
    if (std::strcmp(m.id, "nametags") == 0) continue;  // modulo propio, no Slinky
    const char* label = SlinkyLabel(m.id);
    if (!label) continue;
    const bool enabled = s.*(m.pEnabled);
    const int bind = s.*(m.pKey);
    const std::string settings = SlinkySettingsFor(m.id);

    if (!firstTop) top << ',';
    firstTop = false;
    top << '"' << Json::Escape(label) << "\":{\"__on\":"
        << (enabled ? "true" : "false") << ",\"__bind\":" << bind;
    if (!settings.empty()) top << ',' << settings;
    top << '}';

    if (!firstNested) nested << ',';
    firstNested = false;
    nested << '"' << Json::Escape(m.id) << "\":{\"enabled\":"
           << (enabled ? "true" : "false") << ",\"__bind\":" << bind
           << ",\"settings\":{" << settings << "}}";
  }

  std::ostringstream doc;
  doc << "{\n  " << top.str() << ",\n  \"profile_binds\":[],\n  \"modules\":{"
      << nested.str() << "},\n  \"hits_client\":\""
      << Json::Escape(SerializeState(s)) << "\"\n}\n";
  return WriteWholeFileAtomic(path, doc.str());
}

bool LoadSlinkyProfile(Settings& s, const std::string& path) {
  std::string text;
  if (!ReadWholeFile(path, &text) || text.empty()) return false;

  // Perfil escrito por el cliente: el estado plano es la fuente de verdad. Se
  // lee `hits_client` y, como respaldo, la clave `cloud_client` de la marca
  // anterior (perfiles ya guardados en disco).
  std::string flat;
  if (Json::Str(text, "hits_client", &flat) && !flat.empty()) {
    LoadStateFromString(s, flat);
    return true;
  }
  if (Json::Str(text, "cloud_client", &flat) && !flat.empty()) {
    LoadStateFromString(s, flat);
    return true;
  }

  // Perfil nativo de Slinky. Se parte de defaults de cada namespace y se
  // aplican solo los registros presentes, igual que ModuleConfiguration.apply.
  // Antes de tocar nada se comprueba que el documento contenga al menos un
  // modulo conocido: un JSON ajeno (o corrupto) ya no borra la config actual.
  const std::string_view modules = Json::Object(text, "modules");
  const bool nested = !modules.empty();
  bool anyRecord = false;
  for (const ModList::Mod& m : ModList::kItems) {
    if (std::strcmp(m.id, "nametags") == 0) continue;
    if (nested) {
      if (!Json::Object(modules, m.id).empty()) { anyRecord = true; break; }
    } else {
      const char* label = SlinkyLabel(m.id);
      if (label && !Json::Object(text, label).empty()) { anyRecord = true; break; }
    }
  }
  if (!anyRecord) return false;

  SlinkyCombat::Reset();
  SlinkyMovement::Reset();
  SlinkyPlayer::Reset();
  SlinkyVisual::Reset();
  SlinkyWorld::Reset();
  for (const ModList::Mod& m : ModList::kItems) {
    if (std::strcmp(m.id, "nametags") == 0) continue;
    s.*(m.pEnabled) = false;
    s.*(m.pKey) = 0;
  }

  for (const ModList::Mod& m : ModList::kItems) {
    if (std::strcmp(m.id, "nametags") == 0) continue;
    std::string_view record;
    if (nested) {
      record = Json::Object(modules, m.id);
    } else {
      const char* label = SlinkyLabel(m.id);
      if (label) record = Json::Object(text, label);
    }
    if (record.empty()) continue;

    bool on = false;
    double number = 0.0;
    if (Json::Bool(record, "enabled", &on) || Json::Bool(record, "__on", &on)) {
      s.*(m.pEnabled) = on;
    } else if (Json::Num(record, "enabled", &number) ||
               Json::Num(record, "__on", &number)) {
      s.*(m.pEnabled) = number != 0.0;
    }
    if (Json::Num(record, "__bind", &number)) {
      s.*(m.pKey) = (int)number;
    }

    std::string_view settings = Json::Object(record, "settings");
    if (settings.empty()) settings = record;  // formato plano de Slinky
    ApplySlinkySettingsFor(m.id, settings);
  }

  s.slinkyCombatCfg = SlinkyCombat::Serialize();
  s.slinkyMovementCfg = SlinkyMovement::Serialize();
  s.slinkyPlayerCfg = SlinkyPlayer::Serialize();
  s.slinkyVisualCfg = SlinkyVisual::Serialize();
  s.slinkyWorldCfg = SlinkyWorld::Serialize();
  ApplyPostLoad(s);
  return true;
}

} // namespace Config
