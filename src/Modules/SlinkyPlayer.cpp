#include "Modules/SlinkyPlayer.h"
#include "Modules/SlinkyCombat.h"
#include "Modules/CombatModules.h"
#include "Modules/PlayerModules.h"
#include "Modules/PacketEngine.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "Util/Random.h"
#include "JNI_Bridge.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace SlinkyPlayer {
namespace {

#include "Modules/SlinkyPlayerOptions.inc"

const ModuleDef kModules[] = {
    {"antibot", "Anti Bot"},
    {"autopot", "Auto Pot"},
    {"autorod", "Auto Rod"},
    {"autosoup", "Auto Soup"},
    {"blink", "Blink"},
    {"blockin", "Block In"},
    {"bridgeassist", "Bridge Assist"},
    {"cheststealer", "Chest Stealer"},
    {"clutch", "Clutch"},
    {"debug", "Debug"},
    {"fakelag", "Fake Lag"},
    {"fastplace", "Fast Place"},
    {"friends", "Friends"},
    {"invmanager", "Inv Manager"},
    {"nohitdelay", "No Hit Delay"},
    {"nousedelay", "No Use Delay"},
    {"pingfix", "Ping Fix"},
    {"refill", "Refill"},
    {"teams", "Teams"},
    {"timer", "Timer"},
};

constexpr int kOptionCount = (int)(sizeof(kOptions) / sizeof(kOptions[0]));

std::mutex g_mutex;
std::unordered_map<std::string, float> g_values;
std::unordered_map<std::string, int> g_index;
std::vector<std::vector<std::string>> g_choiceLabels;
std::vector<std::vector<const char*>> g_choices;
bool g_initialized = false;

std::string MakeKey(const char* module, const char* key) {
  std::string k(module ? module : "");
  k.push_back('.');
  k += key ? key : "";
  return k;
}

void EnsureInit() {
  if (g_initialized) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_initialized) return;
  g_choiceLabels.resize(kOptionCount);
  g_choices.resize(kOptionCount);
  g_values.reserve(kOptionCount);
  g_index.reserve(kOptionCount);
  for (int i = 0; i < kOptionCount; ++i) {
    const OptionDef& o = kOptions[i];
    const std::string key = MakeKey(o.module, o.key);
    g_values[key] = o.def;
    g_index[key] = i;
    if (o.type == OptType::Choice && o.choices) {
      auto& labels = g_choiceLabels[i];
      int count = 1;
      for (const char* p = o.choices; *p; ++p) if (*p == '|') ++count;
      labels.reserve((size_t)count);
      std::string current;
      for (const char* p = o.choices;; ++p) {
        if (*p == '|' || *p == 0) {
          labels.push_back(current);
          current.clear();
          if (*p == 0) break;
        } else {
          current.push_back(*p);
        }
      }
      g_choices[i].reserve(labels.size());
      for (const std::string& label : labels) g_choices[i].push_back(label.c_str());
    }
  }
  g_initialized = true;
}

float ClampValue(const OptionDef& o, float v) {
  if (o.type == OptType::Bool) return v >= 0.5f ? 1.0f : 0.0f;
  if (o.type == OptType::Choice) {
    int c = (int)std::lround(v);
    if (c < 0) c = 0;
    if (c > (int)o.maxV) c = (int)o.maxV;
    return (float)c;
  }
  return (std::max)(o.minV, (std::min)(o.maxV, v));
}

bool IsMinecraftFocused() {
  HWND fg = GetForegroundWindow();
  if (!fg) return false;
  char cls[256] = {}, title[256] = {};
  GetClassNameA(fg, cls, sizeof(cls));
  GetWindowTextA(fg, title, sizeof(title));
  if (std::string(cls).find("LWJGL") != std::string::npos) return true;
  if (std::string(cls).find("GLFW") != std::string::npos) return true;
  return std::string(title).find("Minecraft") != std::string::npos;
}

bool CanRun(const Settings& s) {
  return !s.menuOpen && !JNI::IsInGui() && JNI::IsMinecraftFound() &&
         IsMinecraftFocused();
}

// --- Fast Place -------------------------------------------------------------
void UpdateFastPlace(const Settings& s) {
  static ULONGLONG pressStart = 0;
  static ULONGLONG nextPlace = 0;
  if (!s.fastPlaceEnabled || !CanRun(s)) {
    pressStart = 0;
    nextPlace = 0;
    return;
  }
  const int phys = JNI::BoundKeyPhysicalState("keyBindUseItem", "field_74356_AQ");
  if (phys != 1) {
    pressStart = 0;
    nextPlace = 0;
    return;
  }
  // El JAR solo acelera mientras se mantiene USE y con un bloque en la mano.
  JNI::ItemInfo held{};
  if (!JNI::GetHeldItem(held) || !held.isBlock) return;

  const ULONGLONG now = GetTickCount64();
  if (pressStart == 0) pressStart = now;
  const float activate = Get("fastplace", "activate_delay");
  if (activate > 0.0f && (now - pressStart) < (ULONGLONG)(activate * 50.0f)) return;
  if (now < nextPlace) return;
  const float cps = (std::max)(1.0f, Get("fastplace", "max_cps"));
  nextPlace = now + (ULONGLONG)(1000.0f / cps);
  JNI::ClearBlockDelay();
}

// --- Timer ------------------------------------------------------------------
void UpdateTimer(const Settings& s) {
  static bool active = false;
  static ULONGLONG nextStep = 0;
  // Timer no coordina con TimerRange en Slinky: cada modulo escribe el speed por
  // su cuenta.
  if (!s.timerEnabled) {
    if (active) {
      JNI::SetTimerSpeed(1.0f);
      active = false;
    }
    return;
  }
  if (s.menuOpen) {
    if (active) {
      JNI::SetTimerSpeed(1.0f);
      active = false;
    }
    return;
  }
  const ULONGLONG now = GetTickCount64();
  if (now < nextStep) return;  // un paso por tick (~20 Hz)
  nextStep = now + 50;
  active = true;

  double mx = 0.0, my = 0.0, mz = 0.0;
  JNI::GetMotion(mx, my, mz);
  const bool onGround = JNI::IsOnGround();
  const int hurt = JNI::GetHurtTime();
  const bool requireMouse = GetBool("timer", "require_mouse");
  const bool requireFalling = GetBool("timer", "require_falling");
  const bool requireDamage = GetBool("timer", "require_damage");
  const bool mouse = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 ||
                     (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;

  float selected = Get("timer", "speed");
  if (requireMouse && !mouse) {
    selected = 1.0f;
  } else {
    const bool fallPass = !requireFalling || (!onGround && my < 0.0);
    if (!fallPass) selected = 1.0f;
    if (requireDamage && hurt == 0) selected = 1.0f;
  }
  JNI::SetTimerSpeed(selected);
}

// --- Anti Bot ---------------------------------------------------------------
// Port de logic/utility/anti_bot.cpp: la heuristica se evalua una vez por tick
// de juego (no cada 250 ms) y alimenta el flag que consultan los modulos de
// combate. Slinky ponia el tag 2 en las entidades; aqui el resultado vive en el
// bridge y se combina con la tab-list en IsBotEntity.
void UpdateAntiBot(const Settings& s) {
  static int lastTick = -1;
  if (!s.antiBotsEnabled || s.menuOpen) {
    JNI::ClearAntiBot();
    lastTick = -1;
    return;
  }
  const int tick = JNI::GetLocalTicks();
  if (tick < 0) { lastTick = -1; return; }
  if (tick == lastTick) return;
  lastTick = tick;
  JNI::UpdateAntiBot(GetBool("antibot", "always_stationary"),
                     (int)Get("antibot", "invalid_uuid"),
                     GetBool("antibot", "sleeping"),
                     GetBool("antibot", "always_invis"),
                     Get("antibot", "min_age"),
                     GetBool("antibot", "invalid_username"));
}

// --- Auto Pot ---------------------------------------------------------------
void UpdateAutoPot(const Settings& s) {
  static int usesLeft = 0;
  static int previous = -1;
  static int selected = -1;
  static ULONGLONG nextAt = 0;

  if (!s.autoPotionEnabled || s.menuOpen || JNI::IsInGui()) {
    usesLeft = 0;
    previous = selected = -1;
    nextAt = 0;
    return;
  }
  if (JNI::IsUsingItem()) return;

  const ULONGLONG now = GetTickCount64();
  if (nextAt != 0 && now < nextAt) return;

  const bool prevent = GetBool("autopot", "prevent_waste");
  const bool multiple = GetBool("autopot", "double_splash");
  const bool nonHealth = GetBool("autopot", "use_non_health");
  // `delay` esta en TICKS (0..2), como el ConsumableDelay del JAR.
  const float delayMs = (std::max)(1.0f, Get("autopot", "delay")) * 50.0f;

  if (usesLeft <= 0) {
    float hp = 0.0f, maxHp = 0.0f;
    if (!JNI::GetLocalHealth(hp, maxHp) || maxHp <= 0.0f) return;
    if (hp >= maxHp) return;
    int count = (int)(((maxHp - hp) + 0.5f) * 0.125f);
    if (count <= 0) {
      if (prevent) return;
      count = 1;
    }
    if (!multiple) count = 1;

    int slot = -1;
    for (int i = 0; i < 9; ++i) {
      JNI::ItemInfo it;
      if (!JNI::GetHotbarItem(i, it) || it.empty) continue;
      if (!it.isPotion || !it.splash) continue;
      const int meta = it.damage & 15;
      if (meta == 5 || nonHealth) {
        slot = i;
        break;
      }
    }
    if (slot < 0) return;

    previous = JNI::GetCurrentItemIndex();
    selected = slot;
    if (selected != previous) JNI::SetCurrentItemIndex(selected);
    usesLeft = count;
    nextAt = now + (ULONGLONG)delayMs;
    return;
  }

  // Si el usuario cambia de slot a mitad, se aborta como el JAR.
  if (JNI::GetCurrentItemIndex() != selected) {
    usesLeft = 0;
    nextAt = 0;
    return;
  }

  JNI::SendUseItem();
  JNI::SwingItemVisual();
  --usesLeft;
  if (usesLeft > 0) {
    nextAt = now + (ULONGLONG)delayMs;
  } else {
    if (previous >= 0 && previous != selected) JNI::SetCurrentItemIndex(previous);
    previous = selected = -1;
    // 1 s para que el servidor sincronice la vida antes de decidir otro splash
    // (el JAR se auto-desactiva; aqui se evita vaciar la hotbar en rafaga).
    nextAt = now + 1000;
  }
}

// --- Auto Soup --------------------------------------------------------------
// Aproximacion de auto_soup_asm_pins_keep: base (ticks) + un paseo aleatorio
// amortiguado escalado por "randomization" (auto_soup_delay_scale). Slinky suma
// 0..1 mas un salto ocasional [0.5, 2.5]; se conserva la forma.
double SoupWalk(int idx, double lo, double hi) {
  static double state[4] = {0, 0, 0, 0};
  if (hi < lo) { double t = lo; lo = hi; hi = t; }
  const double target = (double)Random::Float((float)lo, (float)hi);
  double& v = state[idx & 3];
  v += (target - v) * 0.5;
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  return v;
}

float SoupDelayMs(float baseTicks, float randomization) {
  baseTicks = (std::max)(0.0f, baseTicks);
  if (randomization <= 0.0f) return baseTicks * 50.0f;
  double s = SoupWalk(0, 0.0, 0.5) + SoupWalk(1, 0.0, 0.5);
  if (Random::Float(0.0f, 1.0f) < 0.06f) s += Random::Float(0.5f, 2.5f);
  return (baseTicks + (float)s * randomization) * 50.0f;
}

// Fases: 0 inactivo/elegir slot, 1 slot elegido esperando delay, 2 comiendo.
// Es importante NO cambiar de slot mientras IsUsingItem(): el cliente podia
// cancelar la consumicion y la sopa no se aplicaba.
void UpdateAutoSoup(const Settings& s) {
  static int phase = 0;
  static int usesLeft = 0;
  static int restoreSlot = -1;
  static int activeSlot = -1;
  static ULONGLONG nextUse = 0;

  const float randomization = Get("autosoup", "randomization");

  if (!s.autoSoupEnabled || s.menuOpen || JNI::IsInGui()) {
    phase = 0;
    usesLeft = 0;
    restoreSlot = -1;
    activeSlot = -1;
    return;
  }

  const ULONGLONG now = GetTickCount64();

  if (phase == 2) {
    if (JNI::IsUsingItem()) return;
    // Solo hay consumicion real si el slot quedo con un cuenco (281). Evita
    // soltar la sopa si el uso se cancelo (dano, cambio de slot, etc.).
    JNI::ItemInfo cur{};
    const bool bowl = activeSlot >= 0 &&
        JNI::GetHotbarItem(activeSlot, cur) && cur.itemId == 281;
    if (!bowl) {
      if (restoreSlot >= 0 && restoreSlot != JNI::GetCurrentItemIndex()) {
        JNI::SetCurrentItemIndex(restoreSlot);
      }
      phase = 0;
      usesLeft = 0;
      restoreSlot = -1;
      activeSlot = -1;
      nextUse = now + 500;
      return;
    }
    // Termino la consumicion: soltar el cuenco y decidir si queda otra sopa.
    if (GetBool("autosoup", "drop_bowls")) {
      JNI::WindowClick(36 + activeSlot, 1, 4);
    }
    --usesLeft;
    if (usesLeft > 0) {
      phase = 0;
      const float between = Get("autosoup", "delay_between");
      nextUse = now + (ULONGLONG)SoupDelayMs(between, randomization);
    } else {
      if (restoreSlot >= 0 && restoreSlot != JNI::GetCurrentItemIndex()) {
        JNI::SetCurrentItemIndex(restoreSlot);
      }
      restoreSlot = -1;
      activeSlot = -1;
      phase = 0;
      const float after = Get("autosoup", "delay_after");
      nextUse = now + (ULONGLONG)SoupDelayMs(after, randomization);
    }
    return;
  }

  if (phase == 1) {
    if (now < nextUse) return;
    if (activeSlot < 0 || JNI::GetCurrentItemIndex() != activeSlot) {
      // El usuario cambio de slot: abortar sin comer otra cosa.
      phase = 0;
      usesLeft = 0;
      restoreSlot = -1;
      activeSlot = -1;
      return;
    }
    JNI::SendUseItem();
    JNI::SwingItemVisual();
    phase = 2;
    return;
  }

  float hp = 0.0f, maxHp = 0.0f;
  if (!JNI::GetLocalHealth(hp, maxHp)) return;
  const float single = Get("autosoup", "single_soup_max_hp");
  const float twice = Get("autosoup", "double_soup_max_hp");

  if (usesLeft <= 0) {
    if (hp > single) return;
    if (now < nextUse) return;
    usesLeft = (hp <= twice) ? 2 : 1;
    restoreSlot = JNI::GetCurrentItemIndex();
    // `delay_before` son ticks de espera antes de cambiar de slot.
    nextUse = now + (ULONGLONG)SoupDelayMs(Get("autosoup", "delay_before"), randomization);
    return;
  }
  if (now < nextUse) return;

  int slot = -1;
  for (int i = 0; i < 9; ++i) {
    JNI::ItemInfo it;
    if (!JNI::GetHotbarItem(i, it) || it.empty) continue;
    if (it.itemId == 282 || it.itemId == 413 || it.itemId == 436) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    usesLeft = 0;
    if (restoreSlot >= 0 && restoreSlot != JNI::GetCurrentItemIndex()) {
      JNI::SetCurrentItemIndex(restoreSlot);
    }
    restoreSlot = -1;
    return;
  }

  activeSlot = slot;
  if (JNI::GetCurrentItemIndex() != slot) JNI::SetCurrentItemIndex(slot);
  phase = 1;
  nextUse = now + 50;  // dejar asentar el cambio de slot
}

// --- Auto Rod ---------------------------------------------------------------
void UpdateAutoRod(const Settings& s) {
  static ULONGLONG nextUse = 0;
  if (!s.autoRodEnabled || s.menuOpen || JNI::IsInGui()) return;
  const ULONGLONG now = GetTickCount64();
  if (now < nextUse) return;
  if (GetBool("autorod", "require_not_mouse_over") && JNI::IsLookingAtEntity()) return;

  double tx = 0.0, ty = 0.0, tz = 0.0;
  if (!JNI::SelectTarget(0, 8.0f, 180.0f, true, false, tx, ty, tz)) return;

  int slot = JNI::FindRodSlot();
  JNI::ItemInfo chosen{};
  bool haveChosen = false;
  if (slot >= 0) haveChosen = JNI::GetHotbarItem(slot, chosen);
  if (slot < 0 && GetBool("autorod", "allow_throwables")) {
    slot = JNI::FindThrowableSlot();
    if (slot >= 0) haveChosen = JNI::GetHotbarItem(slot, chosen);
  }
  if (slot < 0) return;

  // Retract/throw timing del JAR: caña -> ceil(distancia/retract_speed) ticks;
  // arrojadizos -> 20/throw_speed ticks. `delay` son ticks (no ms).
  const bool isRod = haveChosen && chosen.itemId == 346;
  int waitTicks = (std::max)(0, (int)std::lround(Get("autorod", "delay")));
  if (isRod) {
    double px = 0, py = 0, pz = 0;
    float yaw = 0.0f, pitch = 0.0f;
    if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      const double cx = std::clamp(px, tx - 0.3, tx + 0.3);
      const double cy = std::clamp(py + 1.62, ty, ty + 1.8);
      const double cz = std::clamp(pz, tz - 0.3, tz + 0.3);
      const double dist = std::sqrt((px - cx) * (px - cx) + (py + 1.62 - cy) * (py + 1.62 - cy) +
                                    (pz - cz) * (pz - cz));
      const float speed = (std::max)(0.5f, Get("autorod", "retract_speed"));
      waitTicks = (std::max)(waitTicks, (int)std::ceil(dist / speed));
    }
  } else {
    const float speed = (std::max)(4.0f, Get("autorod", "throw_speed"));
    waitTicks = (std::max)(waitTicks, (int)std::ceil(20.0f / speed));
  }
  if (GetBool("autorod", "randomize_delays")) {
    waitTicks += (Random::Float(0.0f, 1.0f) < 0.15f) ? 1 : 0;
  }

  const int cur = JNI::GetCurrentItemIndex();
  if (slot != cur) JNI::SetCurrentItemIndex(slot);
  JNI::SendUseItem();
  JNI::SwingItemVisual();
  if (GetBool("autorod", "always_switch_to_weapon")) {
    const int weapon = JNI::FindBestWeaponSlot();
    if (weapon >= 0) JNI::SetCurrentItemIndex(weapon);
    else if (cur != slot) JNI::SetCurrentItemIndex(cur);
  } else if (cur != slot) {
    JNI::SetCurrentItemIndex(cur);
  }
  nextUse = now + (ULONGLONG)(waitTicks * 50);
}

// --- Blink ------------------------------------------------------------------
void UpdateBlink(const Settings& s) {
  static bool prevEnabled = false;
  static int ticksLeft = 0;
  static int lastHurt = 0x7fffffff;
  static int lastTick = -1;

  const bool enabled = s.blinkEnabled && !s.menuOpen;
  if (!enabled) {
    if (prevEnabled) Packets::SetBlink(false, 0);
    prevEnabled = false;
    ticksLeft = 0;
    lastHurt = 0x7fffffff;
    lastTick = -1;
    return;
  }

  // Flanco de subida = onEnable del JAR (carga duracion/counters/direction).
  if (!prevEnabled) {
    ticksLeft = (int)Get("blink", "max_duration");
    lastHurt = 0x7fffffff;
    prevEnabled = true;
    lastTick = -1;
  }

  Packets::SetBlink(true, GetChoice("blink", "direction"));

  // on_tick: una vez por tick de juego y solo con jugador.
  const int t = JNI::GetLocalTicks();
  if (t < 0 || t == lastTick) return;
  lastTick = t;

  int ticksExisted = 0, selfId = 0, hurt = 0, lat = 0;
  bool hasAttacker = false, attackerPlayer = false, attackerSwing = false;
  bool attackerHurt = false, attackerWeapon = false, attackerSprint = false;
  bool attackerBlock = false;
  double dist3 = 0.0;
  if (!JNI::GetAttackInfo(ticksExisted, selfId, hurt, lat, hasAttacker,
                          attackerPlayer, dist3, attackerSwing, attackerHurt,
                          attackerWeapon, attackerSprint, attackerBlock)) {
    return;
  }
  const bool rose = lat > lastHurt;
  const bool attack = GetBool("blink", "disable_on_attack");
  lastHurt = lat;
  if (--ticksLeft <= 0 || (rose && attack)) {
    // El JAR apaga el modulo (queue_module_toggle 0). Settings es no-const en
    // Client::settings: se refleja ahi para que la UI tambien lo apague.
    const_cast<Settings&>(s).blinkEnabled = false;
    Packets::SetBlink(false, 0);
    prevEnabled = false;
    lastTick = -1;
  }
}

// --- No Hit Delay ------------------------------------------------------------
void UpdateNoHitDelay(const Settings& s) {
  if (!s.noHitDelayEnabled || s.menuOpen) return;
  if (JNI::IsInGui()) return;
  // El JAR engancha el evento de ataque y solo actua si el contador vanilla
  // sigue pendiente (leftClickCounter > 0); sin esa guarda cada frame repetiria
  // la accion.
  if (JNI::GetLeftClickCounter() <= 0) return;
  if (GetChoice("nohitdelay", "mode") == 1) {
    // MISS = no hay bloque NI entidad en la mira: en vez de resetear el delay
    // se manda el swing visual, y solo si no estas usando un item.
    if (!JNI::IsLookingAtBlock() && !JNI::IsLookingAtEntity()) {
      if (JNI::IsUsingItem()) return;
      JNI::SwingItemVisual();
      return;
    }
  }
  JNI::ClearClickDelay();
}

// --- No Use Delay ------------------------------------------------------------
void UpdateNoUseDelay(const Settings& s) {
  static int countdown = 0;
  static int lastSlot = -1;
  static bool suppressed = false;
  static int lastGameTick = -1;

  auto restore = [&]() {
    if (!suppressed) return;
    const int phys = JNI::BoundKeyPhysicalState("keyBindUseItem", "field_74356_AQ");
    if (phys >= 0) JNI::SetUseKey(phys == 1);
    suppressed = false;
  };

  if (!s.noUseDelayEnabled || s.menuOpen) {
    restore();
    countdown = 0;
    lastSlot = -1;
    return;
  }
  if (JNI::IsInGui()) {
    restore();
    countdown = 0;
    return;
  }

  const int slot = JNI::GetCurrentItemIndex();
  if (slot != lastSlot) {
    restore();
    lastSlot = slot;
    countdown = 0;
  }

  const int phys = JNI::BoundKeyPhysicalState("keyBindUseItem", "field_74356_AQ");
  if (phys != 1) return;

  // State.suppress() es por TICK (evento 18), no por iteracion del hilo.
  const int gameTick = JNI::GetLocalTicks();
  const bool tick = gameTick >= 0 && gameTick != lastGameTick;
  if (tick) lastGameTick = gameTick;
  if (!tick) return;

  const int useCount = JNI::GetItemInUseCount();
  const bool desync = GetBool("nousedelay", "allow_desync");
  if (countdown <= 0) {
    countdown = useCount;
    return;
  }
  --countdown;
  if (countdown == 0 || (useCount == 0 && desync)) {
    JNI::SetUseKey(false);
    suppressed = true;
  }
}

// --- Bridge Assist ----------------------------------------------------------
// Port de SlinkyFX `logic/block/bridge_assist.cpp`. El setting real se mapea a
// la variable de logica por adyacencia en data.s:
//   select_blocks->activation_mode, require_holding_blocks->only_few_ticks,
//   sneak_on_jump->also_air_while_falling, edge_offset->edge_margin,
//   randomize->randomise, avoid_double_sneak->edge_only_placing,
//   unsneak_delay->release_delay, y require_* -> only_while_*.
// `avoid_double_sneak` (edge-only placing) restringe la COLOCACION del usuario
// mediante un hook de click que Cloud Client no intercepta: se documenta como
// hook-limited. El resto (auto-sneak, gates, select_blocks, randomize,
// sneak_on_jump, edge/unsneak timing) se porta entero.
namespace {
constexpr double kBridgePi = 3.14159265358979323846;

bool BridgeBlockSolid(int x, int y, int z) {
  JNI::BlockInfo bi{};
  return JNI::GetBlockInfoAt(x, y, z, bi) && bi.valid && !bi.air;
}

bool BridgeHoldingBlock() {
  JNI::ItemInfo held{};
  return JNI::GetHeldItem(held) && !held.empty && held.isBlock;
}

int BridgeBlockSlot() {
  for (int i = 0; i < 9; ++i) {
    JNI::ItemInfo it{};
    if (JNI::GetHotbarItem(i, it) && !it.empty && it.isBlock) return i;
  }
  return -1;
}

// bridge_assist_edge_check: mira los 4 vertices del cuadrado [p-m, p+m] a la
// altura de los pies (proyectados por la velocidad y el input); es "borde" si
// todos son aire.
bool BridgeEdgeCheck(double px, double py, double pz, double mx, double mz,
                     float yaw, float edgeMargin, bool randomize) {
  double m = edgeMargin;
  if (randomize) {
    m -= Random::Float(0.0f, 0.15f);
    if (m < 0.0) m = 0.0;
  }
  float fwd = 0.0f, str = 0.0f;
  JNI::GetMoveInput(fwd, str);
  const double rad = yaw * kBridgePi / 180.0;
  const double s = std::sin(rad), c = std::cos(rad);
  // horizontal_motion: velocidad de input proyectada sobre el yaw.
  const double dirX = ((double)str * c - (double)fwd * s) * 0.1;
  const double dirZ = ((double)fwd * c + (double)str * s) * 0.1;

  const double fx = px + mx + dirX;
  const double fz = pz + mz + dirZ;
  const int y = (int)std::floor(py - 0.01);
  const int x0 = (int)std::floor(fx - m);
  const int z0 = (int)std::floor(fz - m);
  const int x1 = (int)std::floor(fx + m);
  const int z1 = (int)std::floor(fz + m);

  if (BridgeBlockSolid(x0, y, z0)) return false;
  if (z0 != z1 && BridgeBlockSolid(x0, y, z1)) return false;
  if (x0 == x1) return true;
  if (BridgeBlockSolid(x1, y, z0)) return false;
  if (z0 == z1) return true;
  return !BridgeBlockSolid(x1, y, z1);
}
}  // namespace

void UpdateBridgeAssist(const Settings& s) {
  static int s_lastTick = -1;
  static bool s_sneakHeldByUs = false;
  static int s_cooldown = 0;
  static int s_ticksLeftHold = 0;
  static float s_releaseTimer = 0.0f;
  static int s_origSlot = -1;

  auto restoreSlot = [&]() {
    if (s_origSlot >= 0 && GetChoice("bridgeassist", "select_blocks") == 2)
      JNI::SetCurrentItemIndex(s_origSlot);
    s_origSlot = -1;
  };

  auto releaseSneak = [&]() {
    if (!s_sneakHeldByUs) return;
    const int phys = JNI::SneakPhysicalState();
    const bool userSneak = (phys == 1) ||
                           (phys == -1 && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    JNI::SetSneakKey(userSneak);
    s_sneakHeldByUs = false;
  };

  if (!s.bridgeAssistEnabled || s.menuOpen || !JNI::IsMinecraftFound() || JNI::IsInGui()) {
    releaseSneak();
    restoreSlot();
    s_lastTick = -1;
    s_cooldown = 0;
    s_ticksLeftHold = 0;
    s_releaseTimer = 0.0f;
    return;
  }

  const int tick = JNI::GetLocalTicks();
  if (tick < 0) { s_lastTick = -1; return; }
  if (tick == s_lastTick) return;
  s_lastTick = tick;

  const bool requireSneak = GetBool("bridgeassist", "require_sneak");
  const bool requireHoldingBlocks = GetBool("bridgeassist", "require_holding_blocks");
  const bool requireLookingDown = GetBool("bridgeassist", "require_looking_down");
  const bool requireNotForward = GetBool("bridgeassist", "require_not_forward");
  const bool sneakOnJump = GetBool("bridgeassist", "sneak_on_jump");
  const bool avoidDoubleSneak = GetBool("bridgeassist", "avoid_double_sneak");
  const bool randomize = GetBool("bridgeassist", "randomize");
  const int selectBlocks = GetChoice("bridgeassist", "select_blocks");
  const float edgeOffset = Get("bridgeassist", "edge_offset");
  const float unsneakDelay = Get("bridgeassist", "unsneak_delay");

  if (s_cooldown > 0) s_cooldown -= 1;

  const int phys = JNI::SneakPhysicalState();
  const bool held = (phys == 1) ||
                    (phys == -1 && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);

  // El modulo solo actua cuando el estado del sneak coincide con la expectativa
  // de "require_sneak" (XOR de Slinky).
  if ((requireSneak ? 1 : 0) != (held ? 1 : 0)) { releaseSneak(); return; }

  double px, py, pz;
  float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  if (requireLookingDown && pitch < 65.0f) { releaseSneak(); return; }
  if (requireNotForward) {
    float fwd = 0.0f, str = 0.0f;
    JNI::GetMoveInput(fwd, str);
    if (fwd > 0.0f) { releaseSneak(); return; }
  }

  // select_blocks: cambiar a un bloque del hotbar mientras colocamos.
  if (selectBlocks != 0 && !BridgeHoldingBlock()) {
    const int slot = BridgeBlockSlot();
    if (slot >= 0) {
      if (s_origSlot < 0) s_origSlot = JNI::GetCurrentItemIndex();
      JNI::SetCurrentItemIndex(slot);
    }
  }

  // require_holding_blocks: solo funciona mientras sostienes bloque, con 2
  // ticks de gracia (contador) tras dejar de sostenerlo.
  if (requireHoldingBlocks) {
    if (BridgeHoldingBlock()) {
      s_ticksLeftHold = 2;
    } else {
      if (s_ticksLeftHold <= 0) { releaseSneak(); return; }
      s_ticksLeftHold -= 1;
    }
  }

  const bool onGround = JNI::IsOnGround();
  double mx = 0.0, my = 0.0, mz = 0.0;
  JNI::GetMotion(mx, my, mz);

  s_sneakHeldByUs = true;

  // Etiquetas keep/check/timer como en el JAR.
  bool keep = false;
  if (held) {
    if (requireSneak) {
      // "require_sneak" ya garantiza held==1: mantener el sneak mientras no se
      // acabe el cooldown de colocacion.
      float fwd = 0.0f, str = 0.0f;
      JNI::GetMoveInput(fwd, str);
      if (fwd >= 0.0f || s_cooldown <= 0) keep = true;
    }
    if (!keep) {
      if (onGround) {
        if (BridgeEdgeCheck(px, py, pz, mx, mz, yaw, edgeOffset, randomize)) keep = true;
      } else if (sneakOnJump && !(my < 0.0)) {
        if (BridgeEdgeCheck(px, py, pz, mx, mz, yaw, edgeOffset, randomize)) keep = true;
      }
    }
  } else {
    if (!onGround) {
      if (!(sneakOnJump == 1 && !(my < 0.0))) {
        // en el aire y no aplica sneak_on_jump: nada que hacer (como el JAR, se
        // conserva el flag para poder soltar despues).
        return;
      }
    }
    if (BridgeEdgeCheck(px, py, pz, mx, mz, yaw, edgeOffset, randomize)) {
      JNI::SetSneakKey(true);
      keep = true;
    }
  }

  if (keep) {
    // avoid_double_sneak restringe la colocacion al borde (hook no disponible).
    (void)avoidDoubleSneak;
    return;
  }

  // timer: soltar el sneak y armar el release timer con jitter.
  s_releaseTimer -= 1.0f;
  if (s_releaseTimer > 0.0f) return;

  JNI::SetSneakKey(false);
  {
    float d = unsneakDelay;
    if (randomize) {
      d += Random::Float(-0.5f, 0.5f);
      if (Random::Float(0.0f, 1.0f) < 0.5f) d += Random::Float(0.0f, 3.0f);
    }
    if (d < 0.0f) d = 0.0f;
    s_releaseTimer = d + s_releaseTimer;
  }
}

// --- Chest Stealer (reutiliza el motor existente) ---------------------------
void UpdateChestStealer(const Settings& s) {
  if (!s.chestStealerEnabled || s.menuOpen) return;
  Settings local = s;
  const float openTicks = Get("cheststealer", "delay_after_open");
  float speed = Get("cheststealer", "speed");
  if (speed <= 0.0f) speed = 1.0f;
  const float stealMs = (std::max)(30.0f, 1000.0f / speed);
  const float closeTicks = Get("cheststealer", "delay_before_close");
  local.chestStealerMinStart = local.chestStealerMaxStart = openTicks * 50.0f;
  local.chestStealerMinSteal = local.chestStealerMaxSteal = stealMs;
  local.chestStealerMinClose = local.chestStealerMaxClose = closeTicks * 50.0f;
  local.chestStealerAutoClose = true;
  local.chestStealerAutoCloseFull = true;
  local.chestStealerGaussian = GetBool("cheststealer", "smart_speed");
  local.chestStealerShuffle = false;
  Modules::Player::ChestStealer::Update(local);
}

// --- Clutch -----------------------------------------------------------------
// Port fiel de SlinkyFX `logic/block/clutch.cpp`. Slinky lo resuelve con
// "silent rotation" (apunta con un offset que el servidor ve pero el render no);
// Cloud Client no expone primitivas de silent rotation, asi que el port gira la
// vista REAL (SetPlayerAngles) y hace el snap-back sobre ella. Resto del modelo
// (condiciones, busqueda de bloque, aim, aceleracion, click y snap-back) replica
// el JAR.
namespace {
constexpr double kClutchPi = 3.14159265358979323846;

struct ClutchVec { double x, y, z; };
struct ClutchRot { float yaw, pitch; };

struct ClutchState {
  bool planned = false;
  bool faceUp = false;
  bool rotating = false;
  bool disableAfter = false;
  bool haveReal = false;
  int  pbX = 0, pbY = 0, pbZ = 0;
  float clickCooldown = 0.0f;
  int  ticksSinceHurt = 0;
  int  jumpSnapTicks = 0;
  int  snapDelay = 0;
  int  snapTicksLeft = 0;
  double aimX = 0.0, aimY = 0.0, aimZ = 0.0;
  float realYaw = 0.0f, realPitch = 0.0f;
  int  origSlot = -1;
};

ClutchState g_clutch;
bool g_clutchDisableLatch = false;

float ClutchWrap(float d) {
  while (d <= -180.0f) d += 360.0f;
  while (d > 180.0f) d -= 360.0f;
  return d;
}
float ClutchClamp(float lo, float hi, float v) {
  return v < lo ? lo : (v > hi ? hi : v);
}
float ClutchLerp(float a, float b, float t) { return a + (b - a) * t; }

ClutchRot ClutchLookAt(const ClutchVec& from, const ClutchVec& to) {
  const double dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
  const double flat = std::sqrt(dx * dx + dz * dz);
  ClutchRot r;
  r.yaw = (float)(std::atan2(-dx, dz) * 180.0 / kClutchPi);
  r.pitch = (float)(std::atan2(-dy, flat) * 180.0 / kClutchPi);
  return r;
}

// Aproximacion suave de walk_update()/walk_update_timed() del JAR: un valor
// aleatorio amortiguado dentro de [lo,hi], estable entre ticks.
double ClutchWalk(int idx, double lo, double hi) {
  static double state[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  if (idx < 0) idx = 0;
  if (idx > 7) idx = 7;
  if (hi < lo) { double t = lo; lo = hi; hi = t; }
  const double target = (double)Random::Float((float)lo, (float)hi);
  state[idx] += (target - state[idx]) * 0.5;
  if (state[idx] < lo) state[idx] = lo;
  if (state[idx] > hi) state[idx] = hi;
  return state[idx];
}

// clutch_pick_aim_target: punto de mira y coste angular de un candidato.
float ClutchPickAim(const ClutchVec& eye, const ClutchRot& cur, const ClutchVec& center,
                    int bx, int by, int bz, int rx, int ry, int rz,
                    ClutchVec& out, float rnd, bool multipoint) {
  float j0 = (float)ClutchWalk(0, 0.0, 0.05);
  float j1 = (float)ClutchWalk(1, -0.01, 0.01);
  float j2 = (float)ClutchWalk(2, -0.01, 0.01);
  double laneX = j1 * rnd, laneZ = j2 * rnd;
  if (!multipoint) {
    double fx = std::fabs(std::fmod(center.x, 1.0));
    double fz = std::fabs(std::fmod(center.z, 1.0));
    if (fx > 0.5) fx = std::fabs(fx - 1.0);
    if (fz > 0.5) fz = std::fabs(fz - 1.0);
    laneZ += fx * (g_clutch.aimZ < center.z ? -1.0 : 1.0);
    laneX += fz * (g_clutch.aimX < center.x ? -1.0 : 1.0);
  }
  double k = (double)(rnd * j0) + 0.1;
  double farEdge = 1.0 - k;
  double xlo, xhi, zlo, zhi;
  if ((unsigned)std::abs(rx) > (unsigned)std::abs(rz)) {
    xlo = xhi = (rx < 0) ? 1.0 : 0.0;  // cara que nos mira
    zlo = k;
    zhi = farEdge;
  } else {
    xlo = k;
    xhi = farEdge;
    zlo = zhi = (rz < 0) ? 1.0 : 0.0;
  }
  int nx = rx + bx, ny = ry + by, nz = rz + bz;
  double dist = (double)(std::abs(rx) + std::abs(rz));
  double ax = ClutchClamp((float)(xlo + nx), (float)(xhi + nx), (float)(laneX + center.x));
  double ay = ClutchClamp(0.0f, 0.65f, (float)(dist * 0.25)) + ((double)ny + 0.25);
  double az = ClutchClamp((float)(zlo + nz), (float)(zhi + nz), (float)(laneZ + center.z));
  out.x = ax; out.y = ay; out.z = az;
  ClutchRot want = ClutchLookAt(eye, out);
  return std::fabs(ClutchWrap(want.yaw - cur.yaw)) + std::fabs(want.pitch - cur.pitch);
}

int ClutchBlockSlot() {
  for (int i = 0; i < 9; ++i) {
    JNI::ItemInfo it{};
    if (JNI::GetHotbarItem(i, it) && !it.empty && it.isBlock) return i;
  }
  return -1;
}

bool ClutchHoldingBlock() {
  JNI::ItemInfo held{};
  return JNI::GetHeldItem(held) && !held.empty && held.isBlock;
}

void ClutchEnsureBlockSlot() {
  if (ClutchHoldingBlock()) return;
  const int slot = ClutchBlockSlot();
  if (slot < 0) return;
  if (g_clutch.origSlot < 0) g_clutch.origSlot = JNI::GetCurrentItemIndex();
  JNI::SetCurrentItemIndex(slot);
}

void ClutchRestoreSlot() {
  if (g_clutch.origSlot >= 0 && GetChoice("clutch", "select_blocks") == 2)
    JNI::SetCurrentItemIndex(g_clutch.origSlot);
  g_clutch.origSlot = -1;
}

void ClutchClickRight() {
  INPUT down = {};
  down.type = INPUT_MOUSE;
  down.mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
  down.mi.dwExtraInfo = MouseInput::Tag();
  INPUT up = {};
  up.type = INPUT_MOUSE;
  up.mi.dwFlags = MOUSEEVENTF_RIGHTUP;
  up.mi.dwExtraInfo = MouseInput::Tag();
  SendInput(1, &down, sizeof(INPUT));
  SendInput(1, &up, sizeof(INPUT));
}
}  // namespace

void UpdateClutch(const Settings& s) {
  static int s_lastTick = -1;

  if (!s.clutchEnabled) {
    g_clutchDisableLatch = false;
    g_clutch = ClutchState();
    s_lastTick = -1;
    return;
  }
  if (g_clutchDisableLatch) return;
  if (s.menuOpen || !JNI::IsMinecraftFound() || JNI::IsInGui()) return;

  const int tick = JNI::GetLocalTicks();
  if (tick < 0) { s_lastTick = -1; return; }
  if (tick == s_lastTick) return;
  s_lastTick = tick;

  const int range = (int)std::lround(ClutchClamp(1.0f, 7.0f, Get("clutch", "range")));
  const float maxAimDist = Get("clutch", "max_aim_dist");
  const float minHeight = Get("clutch", "min_height");
  const float clickSpeed = (std::max)(1.0f, Get("clutch", "click_speed"));
  const float randomization = Get("clutch", "randomization");
  const int selectBlocks = GetChoice("clutch", "select_blocks");
  const bool sidewaysOnly = GetBool("clutch", "sideways_only");
  const float aimSpeed = Get("clutch", "aim_speed");
  const float aimMult = Get("clutch", "aim_mult");
  const float aimMultStrength = Get("clutch", "aim_mult_strength");
  const bool multipoint = GetBool("clutch", "aim_multipoint");
  const int snapDelayOpt = (int)std::lround(Get("clutch", "snapback_delay"));
  const int snapDuration = (std::max)(1, (int)std::lround(Get("clutch", "snapback_duration")));
  const bool instantOnJump = GetBool("clutch", "snapback_instant_on_jump");
  const bool disableAfter = GetBool("clutch", "snapback_disable_after");
  const bool requireAir = GetBool("clutch", "require_air");
  const bool requireDamage = GetBool("clutch", "require_damage");
  const bool requireBackwards = GetBool("clutch", "require_backwards");

  // --- Clicker (clutch_tick) ------------------------------------------------
  bool clickFire = false;
  {
    float t = g_clutch.clickCooldown;
    if (t > 0.0f) { t -= 1.0f; g_clutch.clickCooldown = t; }
    if (t > 0.0f) {
      clickFire = false;
    } else {
      clickFire = true;
      g_clutch.clickCooldown = 20.0f / clickSpeed + t;
    }
  }

  // --- Estado del jugador ---------------------------------------------------
  double px, py, pz;
  float curYaw, curPitch;
  if (!JNI::GetLocalPlayer(px, py, pz, curYaw, curPitch)) return;
  double ex = px, ey = py + 1.62, ez = pz;
  JNI::GetEyePosition(ex, ey, ez);
  const ClutchVec eye = {ex, ey, ez};
  const ClutchRot cur = {curYaw, curPitch};
  const bool ground = JNI::IsOnGround();

  g_clutch.ticksSinceHurt = (JNI::GetHurtTime() == 0) ? g_clutch.ticksSinceHurt + 1 : 0;

  // --- Snap-back instantaneo al saltar --------------------------------------
  if (g_clutch.jumpSnapTicks > 0) {
    g_clutch.jumpSnapTicks -= 1;
    double mx, my, mz;
    if (instantOnJump && g_clutch.haveReal && g_clutch.rotating &&
        JNI::GetMotion(mx, my, mz) && my > 0.0) {
      JNI::SetPlayerAngles(g_clutch.realYaw, g_clutch.realPitch);
      g_clutch.haveReal = false;
      g_clutch.rotating = false;
      g_clutch.snapDelay = snapDuration;
      g_clutch.snapTicksLeft = 0;
    }
  }

  // --- Condiciones ----------------------------------------------------------
  bool idle = false;
  if (requireAir && ground) idle = true;
  if (requireDamage && g_clutch.ticksSinceHurt >= 11) idle = true;
  if (requireBackwards) {
    double mx, my, mz;
    if (JNI::GetMotion(mx, my, mz)) {
      const double speed = std::sqrt(mx * mx + mz * mz);
      if (speed == 0.0) {
        idle = true;
      } else {
        const float rot = (float)(curYaw * (-kClutchPi / 180.0) + (-kClutchPi));
        const float sn = (float)std::sin(rot), cs = (float)std::cos(rot);
        double ratio = ((double)sn * mx + (double)cs * mz) / speed;
        if (ratio > 1.0) ratio = 1.0;
        if (ratio < -1.0) ratio = -1.0;
        if (1.5708 > std::acos(ratio)) idle = true;  // moviendose hacia delante
      }
    }
  }

  const ClutchVec center = {px, py, pz};
  const int baseX = (int)std::floor(px);
  const int baseY = (int)std::floor(py);
  const int baseZ = (int)std::floor(pz);

  // min_height: si hay suelo dentro de min_height bloques bajo los pies, idle.
  if (!idle && minHeight > 0.0f) {
    int y = baseY;
    for (int k = 1;; ++k, --y) {
      JNI::BlockInfo bi{};
      if (JNI::GetBlockInfoAt(baseX, y, baseZ, bi) && bi.valid && !bi.air) { idle = true; break; }
      if (!((float)minHeight > (float)k)) break;
    }
  }

  // --- Planificacion (clutch_on_late_tick) ----------------------------------
  bool haveBest = false;
  bool fromBelow = false;
  int bestX = 0, bestY = 0, bestZ = 0;
  double bestAimX = 0, bestAimY = 0, bestAimZ = 0;
  float bestCost = 1e30f;

  if (!idle) {
    if (selectBlocks >= 1) ClutchEnsureBlockSlot();
    const bool holdingBlock = ClutchHoldingBlock();

    // Columna directamente bajo el jugador: si hay bloque, se usa la cara
    // superior (salvo sideways_only, que aborta como en el JAR).
    for (int oy = -1; oy >= -range; --oy) {
      JNI::BlockInfo bi{};
      if (!(JNI::GetBlockInfoAt(baseX, baseY + oy, baseZ, bi) && bi.valid && !bi.air)) continue;
      if (sidewaysOnly) { idle = true; break; }
      const double inset = ClutchWalk(0, 0.0, 0.05) * randomization + 0.1;
      const double jx = ClutchWalk(3, -0.1, 0.1) * randomization;
      const double jz = ClutchWalk(4, -0.1, 0.1) * randomization;
      bestAimX = ClutchClamp((float)(baseX + inset), (float)(baseX + 1 - inset), (float)(center.x + jx));
      bestAimY = (double)(baseY + oy) + 1.0;
      bestAimZ = ClutchClamp((float)(baseZ + inset), (float)(baseZ + 1 - inset), (float)(center.z + jz));
      bestX = baseX; bestY = baseY + oy; bestZ = baseZ;
      haveBest = true;
      fromBelow = true;
      break;
    }

    // Candidatos laterales: el de menor coste angular dentro de alcance.
    if (!idle && !haveBest) {
      for (int ox = -range; ox <= range; ++ox) {
        for (int oz = -range; oz <= range; ++oz) {
          for (int oy = -range; oy <= range; ++oy) {
            if (ox == 0 && oz == 0) continue;
            if (std::abs(ox) + std::abs(oy) + std::abs(oz) > range) continue;
            JNI::BlockInfo bi{};
            if (!(JNI::GetBlockInfoAt(baseX + ox, baseY + oy, baseZ + oz, bi) && bi.valid && !bi.air)) continue;
            ClutchVec aim;
            const float cost = ClutchPickAim(eye, cur, center, baseX, baseY, baseZ,
                                             ox, oy, oz, aim, randomization, multipoint);
            const double dx = aim.x - eye.x, dy = aim.y - eye.y, dz = aim.z - eye.z;
            if (!(20.1601 > dx * dx + dy * dy + dz * dz)) continue;
            if (cost > bestCost) continue;
            bestCost = cost;
            bestAimX = aim.x; bestAimY = aim.y; bestAimZ = aim.z;
            bestX = baseX + ox; bestY = baseY + oy; bestZ = baseZ + oz;
            haveBest = true;
          }
        }
      }
    }

    if (haveBest && !fromBelow && bestCost > maxAimDist) haveBest = false;
    if (haveBest && !holdingBlock) haveBest = false;
  }

  g_clutch.planned = haveBest;
  if (haveBest) {
    g_clutch.aimX = bestAimX; g_clutch.aimY = bestAimY; g_clutch.aimZ = bestAimZ;
    g_clutch.pbX = bestX; g_clutch.pbY = bestY; g_clutch.pbZ = bestZ;
    g_clutch.faceUp = fromBelow;
    const float r = Random::Float(1.0f, (float)(randomization * 0.5 + 1.0));
    g_clutch.snapDelay = (int)(r * (float)snapDelayOpt);
    g_clutch.jumpSnapTicks = 10;
    g_clutch.disableAfter = disableAfter;
    if (!g_clutch.haveReal) {
      g_clutch.realYaw = curYaw; g_clutch.realPitch = curPitch;
      g_clutch.haveReal = true;
    }
  }

  // --- Actuacion (act) ------------------------------------------------------
  if (g_clutch.planned) {
    g_clutch.rotating = true;
    const ClutchRot want = ClutchLookAt(eye, {g_clutch.aimX, g_clutch.aimY, g_clutch.aimZ});
    float dYaw = ClutchWrap(want.yaw - curYaw);
    const float dPitch = want.pitch - curPitch;
    const float ys = (float)ClutchWalk(5, randomization * -0.25 + 1.0, 1.0) * aimSpeed;
    const float ps = (float)ClutchWalk(6, randomization * -0.25 + 1.0, 1.0) * aimSpeed;
    const float cy = ClutchClamp(-ys, ys, dYaw);
    const float cp = ClutchClamp(-ps, ps, dPitch);
    const float m1 = aimMult + (float)ClutchWalk(5, -0.05, 0.05);
    const float m2 = aimMult + (float)ClutchWalk(6, -0.05, 0.05);
    const float ry = ClutchLerp(cy, m1 * dYaw, aimMultStrength);
    const float rp = ClutchLerp(cp, m2 * dPitch, aimMultStrength);
    JNI::SetPlayerAngles(curYaw + ry, ClutchClamp(-90.0f, 90.0f, curPitch + rp));
  } else {
    // countdown + snap-back
    if (g_clutch.snapDelay > 0) {
      g_clutch.snapDelay -= 1;
      g_clutch.snapTicksLeft = snapDuration;
    } else if (g_clutch.snapTicksLeft > 0) {
      g_clutch.snapTicksLeft -= 1;
      if (g_clutch.snapTicksLeft == 0) {
        if (g_clutch.haveReal) {
          JNI::SetPlayerAngles(g_clutch.realYaw, g_clutch.realPitch);
          g_clutch.haveReal = false;
        }
        g_clutch.rotating = false;
        if (g_clutch.disableAfter) { g_clutchDisableLatch = true; g_clutch.disableAfter = false; }
        ClutchRestoreSlot();
      }
    } else {
      if (g_clutch.disableAfter) { g_clutchDisableLatch = true; g_clutch.disableAfter = false; }
      g_clutch.rotating = false;
      ClutchRestoreSlot();
    }

    if (g_clutch.snapDelay == 0 && g_clutch.snapTicksLeft > 0 && g_clutch.rotating && g_clutch.haveReal) {
      const int left = g_clutch.snapTicksLeft;
      const float dYaw = ClutchWrap(g_clutch.realYaw - curYaw);
      const float dPitch = g_clutch.realPitch - curPitch;
      JNI::SetPlayerAngles(curYaw + dYaw / (float)left, curPitch + dPitch / (float)left);
    }
  }

  // --- Click (clutch_tick) --------------------------------------------------
  if (clickFire && g_clutch.planned) {
    int tx, ty, tz;
    std::string bname;
    bool isBlock = false;
    if (JNI::GetTargetBlock(tx, ty, tz, bname, isBlock) && isBlock &&
        tx == g_clutch.pbX && ty == g_clutch.pbY && tz == g_clutch.pbZ) {
      ClutchClickRight();
      JNI::SetRightClickDelay(0);
      g_clutch.planned = false;  // el proximo tick re-planifica sobre el bloque nuevo
    }
  }
}

// --- Inv Manager ------------------------------------------------------------
// Alcance: se porta solo la parte de armadura (equip_armor). El sorter completo
// del JAR (inv_manager_tick + plan_inventory_swap + inv_manager_plan_step) es
// una maquina de estados con window clicks temporizados, scoring por categoria
// (tablas item_id_offsets/material_ids/item_points_table + sums de encantamientos
// con NBT) y merge via areItemStackTagsEqual. Requiere primitivas JNI nuevas
// (getStackInSlot sobre InventoryPlayer, getMaxStackSize, areItemStackTagsEqual,
// lectura de encantamientos por id) que no pueden validarse en runtime aqui, y un
// fallo podria desordenar el inventario del usuario. Por eso no se porta 1:1.
void UpdateInvManager(const Settings& s) {
  static ULONGLONG nextAction = 0;
  if (!s.invManagerEnabled || s.menuOpen) {
    nextAction = 0;
    return;
  }
  const char* cls = JNI::ScreenClass();
  if (!cls || std::string(cls).find("GuiInventory") == std::string::npos) return;
  const ULONGLONG now = GetTickCount64();
  if (now < nextAction) return;
  float speed = Get("invmanager", "speed");
  if (speed <= 0.0f) speed = 1.0f;
  const int delayMs = (int)(std::max)(30.0f, 1000.0f / speed);
  nextAction = now + (ULONGLONG)delayMs;
  if (GetBool("invmanager", "equip_armor")) {
    JNI::AutoEquipArmor(delayMs, true);
  }
}

// --- Refill -----------------------------------------------------------------
// El JAR es one-shot: escanea la mochila y hace shift-click (mode 1) sobre cada
// pila de sopa/pocion para moverla al primer slot vacio de la hotbar; luego
// cierra el inventario y se apaga. Aqui se respeta el shift-click y los
// delays, pero el inventario debe estar abierto (no inyectamos la tecla de
// inventario para no pelear con el input del usuario).
void UpdateRefill(const Settings& s) {
  static bool wasEnabled = false;
  static bool done = false;
  static ULONGLONG openedAt = 0;
  static ULONGLONG nextAction = 0;
  static ULONGLONG closeAt = 0;
  static ULONGLONG lastClose = 0;
  static int alternate = 0;

  if (!s.refillEnabled || s.menuOpen) {
    wasEnabled = false;
    done = false;
    openedAt = 0;
    nextAction = 0;
    closeAt = 0;
    lastClose = 0;
    alternate = 0;
    return;
  }
  if (!wasEnabled) {
    wasEnabled = true;
    done = false;
    openedAt = 0;
    nextAction = 0;
    closeAt = 0;
    lastClose = 0;
    alternate = 0;
  }

  const ULONGLONG now = GetTickCount64();
  const char* cls = JNI::ScreenClass();
  const bool inInventory =
      cls && std::string(cls).find("GuiInventory") != std::string::npos;
  if (!inInventory) {
    openedAt = 0;
    nextAction = 0;
    closeAt = 0;
    // El JAR se auto-desactiva al terminar; aqui no podemos apagar el toggle,
    // asi que se rearma al volver a abrir el inventario (tras 500 ms fuera).
    if (done && now - lastClose > 500) done = false;
    return;
  }
  if (done) return;

  if (openedAt == 0) {
    openedAt = now;
    nextAction = now + (ULONGLONG)((std::max)(0.0f, Get("refill", "delay_after_open")) * 50.0f);
    closeAt = 0;
    return;
  }
  if (now < nextAction) return;

  auto finish = [&]() {
    JNI::CloseCurrentScreen();
    done = true;
    lastClose = now;
  };

  const bool wantPot = GetBool("refill", "refill_potion");
  const bool wantSoup = GetBool("refill", "refill_soup");
  const bool nonHealth = GetBool("refill", "refill_potion_non_health");
  if (!wantPot && !wantSoup) {
    finish();
    return;
  }

  // Sin slot vacio en la hotbar no hay a donde mover (requisito del JAR).
  int empty = -1;
  for (int h = 0; h < 9; ++h) {
    JNI::ItemInfo hot;
    if (!JNI::GetHotbarItem(h, hot) || hot.empty) {
      empty = h;
      break;
    }
  }

  int src = -1;
  if (empty >= 0) {
    for (int m = 9; m < 36; ++m) {
      JNI::ItemInfo inv;
      if (!JNI::GetMainInvItem(m, inv) || inv.empty) continue;
      const bool pot = wantPot && inv.itemId == 373 &&
          (inv.damage & 16384) != 0 &&
          (nonHealth || (inv.damage & 15) == 5);
      const bool soup = wantSoup &&
          (inv.itemId == 282 || inv.itemId == 413 || inv.itemId == 436);
      if (pot || soup) {
        src = m;
        break;
      }
    }
  }

  if (src < 0) {
    // Nada mas que mover: cerrar tras delay_before_close (ticks) y terminar.
    if (closeAt == 0) {
      closeAt = now + (ULONGLONG)((std::max)(0.0f, Get("refill", "delay_before_close")) * 50.0f);
      nextAction = now + 10;
      return;
    }
    if (now >= closeAt) {
      finish();
      openedAt = 0;
      closeAt = 0;
    }
    return;
  }

  closeAt = 0;
  // simulate_button: Left / Right / Left+right (alternando). El shift-click
  // (mode 1) mueve la pila completa sin importar el boton.
  const int sim = GetChoice("refill", "simulate_button");
  int clickButton = sim;
  if (sim >= 2) {
    clickButton = alternate;
    alternate = alternate == 0 ? 1 : 0;
  }
  JNI::WindowClick(src, clickButton, 1);

  float speed = Get("refill", "speed");
  if (speed <= 0.0f) speed = 1.0f;
  float ticks = (std::max)(1.0f, 3.0f / speed);
  if (GetBool("refill", "smart_speed")) ticks *= Random::Float(0.8f, 1.2f);
  nextAction = now + (ULONGLONG)((std::max)(1.0f, ticks) * 50.0f);
}

// --- Block In ---------------------------------------------------------------
// Port de SlinkyFX `logic/block/block_in.cpp`: rodea al jugador de bloques,
// primero un techo 3x3 sobre la cabeza y despues muros de 3 de alto en las
// cuatro direcciones. El JAR coloca con rotacion SILENCIOSA (PlacementFrame) y
// pulsando la tecla de uso; Cloud Client no tiene esa capa, asi que orienta de
// verdad (SetPlayerAngles) y coloca con PlayerControllerMP.onPlayerRightClick
// (JNI::PlaceBlockAt). Comportamiento fiel; la diferencia de rotacion queda
// documentada en docs/slinky-parity.md.
//
// Settings reales (modules/block/block_in.cpp):
//   speed          0.3..1.0  velocidad de apuntado (a mas speed, antes coloca)
//   require_ground bool      solo con el jugador en el suelo
void UpdateBlockIn(const Settings& s) {
  static int lastTick = -1;
  static uint64_t placedRoof = 0;
  static uint64_t placedSides = 0;
  static double lastY = 0.0;
  static int lastBx = 0, lastBy = 0, lastBz = 0;
  static bool latched = false;
  static bool prevEnabled = false;
  static int quadrant = 0;
  static float aimYaw = 0.0f, aimPitch = 0.0f;
  static bool aimInit = false;
  static int origSlot = -1;

  auto restoreSlot = [&]() {
    if (origSlot >= 0) {
      JNI::SetCurrentItemIndex(origSlot);
      origSlot = -1;
    }
  };
  auto resetBuild = [&]() {
    placedRoof = placedSides = 0;
    latched = false;
    aimInit = false;
    lastBx = lastBy = lastBz = 0;
    lastY = 0.0;
  };

  if (!s.blockInEnabled || s.menuOpen || !JNI::IsMinecraftFound() || JNI::IsInGui()) {
    if (prevEnabled) {
      restoreSlot();
      resetBuild();
      prevEnabled = false;
    }
    lastTick = -1;
    return;
  }

  const int gameTick = JNI::GetLocalTicks();
  if (gameTick < 0) { lastTick = -1; return; }

  double px, py, pz; float yaw, pitch;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  // Cuadrante de mirada capturado al ACTIVAR (block_in_enable_remember_facing).
  if (!prevEnabled) {
    prevEnabled = true;
    quadrant = ((int)std::lround(yaw / 90.0f)) & 3;
    resetBuild();
  }

  // El JAR trabaja por tick de juego (20 Hz), no por iteracion del hilo.
  if (gameTick == lastTick) return;
  lastTick = gameTick;

  const bool requireGround = GetBool("blockin", "require_ground");
  if (requireGround && !JNI::IsOnGround()) return;  // el JAR apaga; aqui pausa

  const int bx = (int)std::floor(px);
  const int bz = (int)std::floor(pz);
  const int by = (int)std::floor(py) - 1;  // bloque bajo los pies (referencia del JAR)

  // Cambio de altura: el JAR reinicia las colocadas (|y - last_y| > 0.01).
  if (std::fabs(py - lastY) > 0.01) {
    placedRoof = placedSides = 0;
    latched = false;
  }
  lastY = py;

  // Cambio de columna: la geometria deja de aplicar; se reinicia el conteo.
  if (bx != lastBx || bz != lastBz || by != lastBy) {
    placedRoof = placedSides = 0;
    latched = false;
    lastBx = bx; lastBy = by; lastBz = bz;
  }
  if (latched) return;

  auto openAt = [](int x, int y, int z) { return !BridgeBlockSolid(x, y, z); };

  // Techo: 3x3 sobre la cabeza (dy=3 respecto al bloque bajo los pies) y una
  // pieza extra en dy=4. Si el bloque justo encima (spot 0) ya existe, el
  // jugador esta bajo techo y se pasa a los lados (como el break i==0 del JAR).
  static const int kRoof[10][3] = {
    { 0, 3, 0 }, { 0, 3, -1 }, { 1, 3, 0 }, { 0, 3, 1 }, { -1, 3, 0 },
    { -1, 3, -1 }, { 1, 3, -1 }, { 1, 3, 1 }, { -1, 3, 1 }, { 0, 4, 0 },
  };
  int tx = 0, ty = 0, tz = 0;
  int targetBit = -1;
  bool targetIsRoof = false;
  bool haveTarget = false;

  if (openAt(bx, by + 3, bz)) {
    for (int i = 0; i < 10; ++i) {
      const uint64_t bit = 1ull << i;
      if (placedRoof & bit) continue;
      const int x = bx + kRoof[i][0];
      const int y = by + kRoof[i][1];
      const int z = bz + kRoof[i][2];
      if (!openAt(x, y, z)) { placedRoof |= bit; continue; }  // ya hay bloque
      tx = x; ty = y; tz = z;
      targetBit = i; targetIsRoof = true; haveTarget = true;
      break;
    }
  }

  // Lados: un bloque por direccion en pies, cabeza o encima. Se construye de
  // abajo arriba porque cada nivel exige que el de debajo sea solido.
  if (!haveTarget) {
    static const int kSide[4][2] = { { 0, 1 }, { -1, 0 }, { 0, -1 }, { 1, 0 } };
    for (int d = 0; d < 4 && !haveTarget; ++d) {
      const int dir = (quadrant + d) & 3;
      const int dx = kSide[dir][0];
      const int dz = kSide[dir][1];
      const int nx = bx + dx, nz = bz + dz;
      const int base = dir * 3;
      for (int k = 0; k < 3; ++k) {
        const uint64_t bit = 1ull << (base + k);
        if (placedSides & bit) continue;
        const int y = by + k;
        if (!openAt(nx, y, nz)) { placedSides |= bit; continue; }  // ya hay bloque
        if (openAt(nx, y - 1, nz)) continue;                       // sin apoyo debajo
        tx = nx; ty = y; tz = nz;
        targetBit = base + k; targetIsRoof = false; haveTarget = true;
        break;
      }
    }
  }

  if (!haveTarget) {
    // Nada mas que colocar: si estamos en el centro del bloque y en el suelo,
    // la construccion esta terminada. Se late hasta moverse de columna.
    if (JNI::IsOnGround()) {
      const double fx = std::fabs(std::fmod(px, 1.0));
      const double fz = std::fabs(std::fmod(pz, 1.0));
      if (fx >= 0.31 && fx <= 0.69 && fz >= 0.31 && fz <= 0.69) {
        latched = true;
        restoreSlot();
      }
    }
    return;
  }

  // Bloque en la mano: si no hay, se cambia al primer slot con bloque. El
  // original se restaura al terminar o al apagar el modulo.
  if (!BridgeHoldingBlock()) {
    const int slot = BridgeBlockSlot();
    if (slot < 0) return;                    // sin bloques: el JAR apaga; aqui pausa
    if (origSlot < 0) origSlot = JNI::GetCurrentItemIndex();
    JNI::SetCurrentItemIndex(slot);
  }

  // Apuntado al centro del bloque destino (ojos a ~1.62). El JAR suaviza la
  // rotacion con `speed`; se replica el paso y se coloca al quedar a <1 grado.
  const double ex = px, ey = py + 1.62, ez = pz;
  const double ddx = (double)tx + 0.5 - ex;
  const double ddy = (double)ty + 0.5 - ey;
  const double ddz = (double)tz + 0.5 - ez;
  const double horiz = std::sqrt(ddx * ddx + ddz * ddz);
  const float targetYaw =
      (float)(std::atan2(ddz, ddx) * 180.0 / 3.14159265358979323846) - 90.0f;
  const float targetPitch =
      (float)(-(std::atan2(ddy, horiz) * 180.0 / 3.14159265358979323846));

  auto wrap = [](float a) {
    while (a > 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
  };
  auto clampf = [](float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  };

  const float speed = Get("blockin", "speed");
  if (!aimInit) { aimYaw = yaw; aimPitch = pitch; aimInit = true; }

  const float dyaw = wrap(targetYaw - aimYaw);
  const float dpitch = targetPitch - aimPitch;
  const float k = 0.5f + 0.5f * speed;         // 0.65 .. 1.0
  const float lim = 180.0f * speed;
  const float stepYaw = clampf(dyaw * k, -lim, lim);
  const float stepPitch = clampf(dpitch * k, -lim, lim);
  aimYaw = wrap(aimYaw + stepYaw);
  aimPitch = clampf(aimPitch + stepPitch, -90.0f, 90.0f);

  // El error se mide sobre la rotacion SIN snap: si la sensibilidad del raton
  // es baja, la rejilla GCD dejaria un residuo grande y nunca se colocaria.
  const float errYaw = std::fabs(wrap(targetYaw - aimYaw));
  const float errPitch = std::fabs(targetPitch - aimPitch);
  float sendYaw = aimYaw, sendPitch = aimPitch;
  JNI::SnapToGcd(sendYaw, sendPitch);
  JNI::SetPlayerAngles(sendYaw, sendPitch);

  // Solo coloca cuando la rotacion ya apunta al objetivo (error < 1 grado).
  if (errYaw + errPitch > 1.0f) return;

  if (JNI::PlaceBlockAt(tx, ty, tz)) {
    const uint64_t bit = 1ull << targetBit;
    if (targetIsRoof) placedRoof |= bit;
    else placedSides |= bit;
  }
}
void UpdateDebug(const Settings&) {
  // Module de diagnostico del JAR (chat); no se emite chat desde el cliente.
}
void UpdateFakeLag(const Settings& s) {
  const bool enabled = s.fakeLagEnabled && !s.menuOpen;
  if (!enabled) {
    Packets::FakeLagTick(false, 0, 0.0f, 0.0f, false, false, false, 0, false,
                         false, false, false);
    return;
  }
  static int lastTick = -1;
  const int t = JNI::GetLocalTicks();
  if (t < 0) {
    lastTick = -1;
    Packets::FakeLagTick(false, 0, 0.0f, 0.0f, false, false, false, 0, false,
                         false, false, false);
    return;
  }
  if (t == lastTick) return;  // update() es por tick, como el type 0 del JAR
  lastTick = t;

  const int mode = GetChoice("fakelag", "mode");
  const float inbound = Get("fakelag", "inbound");
  const float outbound = Get("fakelag", "outbound");
  const bool realtime = GetBool("fakelag", "realtime_damage");
  const bool requireWeapon = GetBool("fakelag", "require_weapon");
  const bool requireAttack = GetBool("fakelag", "require_attack");
  const bool requireIngame = GetBool("fakelag", "require_ingame");
  const bool inputReady = CanRun(s);
  const bool holdingWeapon = SlinkyCombat::HoldingAllowedWeapon(s);

  int lat = 0;
  {
    int ticksExisted = 0, selfId = 0, hurt = 0;
    bool a = false, b = false, c = false, d = false, e = false, f = false, g = false;
    double dist = 0.0;
    if (JNI::GetAttackInfo(ticksExisted, selfId, hurt, lat, a, b, dist, c, d, e, f, g)) {
      // lat queda con getLastAttackerTime.
    }
  }

  Packets::FakeLagTick(true, mode, inbound, outbound, realtime, true, inputReady,
                       lat, holdingWeapon, requireIngame, requireWeapon,
                       requireAttack);
}
void UpdateFriends(const Settings& s) {
  // friends_on_middle_click_add: middle-click sobre un jugador alterna amigo.
  // Sin lista en UI, el set de UUIDs vive en el bridge (en memoria, como el JAR).
  static bool lastMiddle = false;
  const bool middle = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
  const bool edge = middle && !lastMiddle;
  lastMiddle = middle;

  JNI::SetFriendsActive(s.friendsEnabled && !s.menuOpen);
  if (!s.friendsEnabled || s.menuOpen || JNI::IsInGui()) return;
  if (!GetBool("friends", "middle_click_add") || !edge) return;
  JNI::ToggleFriendUnderCrosshair();
}
void UpdatePingFix(const Settings& s) {
  Packets::SetPingFix(s.pingFixEnabled && !s.menuOpen);
}
void UpdateTeams(const Settings&) {
  // Requiere lista de colores de equipo; el roster de teammates nativo ya
  // cubre la deteccion basica via IsTeammateNear.
}

bool ModuleEnabled(const Settings& s, const char* id) {
  if (std::strcmp(id, "antibot") == 0) return s.antiBotsEnabled;
  if (std::strcmp(id, "autopot") == 0) return s.autoPotionEnabled;
  if (std::strcmp(id, "autorod") == 0) return s.autoRodEnabled;
  if (std::strcmp(id, "autosoup") == 0) return s.autoSoupEnabled;
  if (std::strcmp(id, "blink") == 0) return s.blinkEnabled;
  if (std::strcmp(id, "blockin") == 0) return s.blockInEnabled;
  if (std::strcmp(id, "bridgeassist") == 0) return s.bridgeAssistEnabled;
  if (std::strcmp(id, "cheststealer") == 0) return s.chestStealerEnabled;
  if (std::strcmp(id, "clutch") == 0) return s.clutchEnabled;
  if (std::strcmp(id, "debug") == 0) return s.debugEnabled;
  if (std::strcmp(id, "fakelag") == 0) return s.fakeLagEnabled;
  if (std::strcmp(id, "fastplace") == 0) return s.fastPlaceEnabled;
  if (std::strcmp(id, "friends") == 0) return s.friendsEnabled;
  if (std::strcmp(id, "invmanager") == 0) return s.invManagerEnabled;
  if (std::strcmp(id, "nohitdelay") == 0) return s.noHitDelayEnabled;
  if (std::strcmp(id, "nousedelay") == 0) return s.noUseDelayEnabled;
  if (std::strcmp(id, "pingfix") == 0) return s.pingFixEnabled;
  if (std::strcmp(id, "refill") == 0) return s.refillEnabled;
  if (std::strcmp(id, "teams") == 0) return s.teamsEnabled;
  if (std::strcmp(id, "timer") == 0) return s.timerEnabled;
  return false;
}

}  // namespace

void Init() { EnsureInit(); }

const ModuleDef* Modules(int& count) {
  EnsureInit();
  count = (int)(sizeof(kModules) / sizeof(kModules[0]));
  return kModules;
}

const ModuleDef* FindModule(const char* id) {
  if (!id) return nullptr;
  int count = 0;
  const ModuleDef* mods = Modules(count);
  for (int i = 0; i < count; ++i) {
    if (std::strcmp(mods[i].id, id) == 0) return &mods[i];
  }
  return nullptr;
}

const char* ModuleLabel(const char* id) {
  const ModuleDef* m = FindModule(id);
  return m ? m->label : "";
}

const OptionDef* Options(int& count) {
  EnsureInit();
  count = kOptionCount;
  return kOptions;
}

const OptionDef* OptionsFor(const char* module, int& count) {
  EnsureInit();
  count = 0;
  if (!module) return nullptr;
  const OptionDef* first = nullptr;
  for (int i = 0; i < kOptionCount; ++i) {
    if (std::strcmp(kOptions[i].module, module) != 0) continue;
    if (!first) first = &kOptions[i];
    ++count;
  }
  return first;
}

float Get(const OptionDef& o) {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_values.find(MakeKey(o.module, o.key));
  return it == g_values.end() ? o.def : it->second;
}

float Get(const char* module, const char* key) { return GetFloat(module, key); }

bool GetBool(const OptionDef& o) { return Get(o) >= 0.5f; }

int GetChoice(const OptionDef& o) { return (int)std::lround(Get(o)); }

void Set(const OptionDef& o, float v) {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  g_values[MakeKey(o.module, o.key)] = ClampValue(o, v);
}

void SetValue(const char* module, const char* key, float v) {
  EnsureInit();
  const std::string k = MakeKey(module, key);
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_index.find(k);
  if (it != g_index.end()) {
    g_values[k] = ClampValue(kOptions[it->second], v);
  } else {
    g_values[k] = v;
  }
}

float GetFloat(const char* module, const char* key) {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_values.find(MakeKey(module, key));
  return it == g_values.end() ? 0.0f : it->second;
}

bool GetBool(const char* module, const char* key) {
  return GetFloat(module, key) >= 0.5f;
}

int GetChoice(const char* module, const char* key) {
  return (int)std::lround(GetFloat(module, key));
}

const char* const* Choices(const OptionDef& o, int& count) {
  EnsureInit();
  count = 0;
  if (o.type != OptType::Choice) return nullptr;
  auto it = g_index.find(MakeKey(o.module, o.key));
  if (it == g_index.end()) return nullptr;
  const int idx = it->second;
  count = (int)g_choices[idx].size();
  return count ? g_choices[idx].data() : nullptr;
}

std::string Serialize() {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  std::ostringstream out;
  out.setf(std::ios::fixed);
  out.precision(4);
  for (int i = 0; i < kOptionCount; ++i) {
    const OptionDef& o = kOptions[i];
    auto it = g_values.find(MakeKey(o.module, o.key));
    out << o.module << '.' << o.key << '='
        << (it == g_values.end() ? o.def : it->second) << ';';
  }
  return out.str();
}

void Load(const std::string& cfg) {
  EnsureInit();
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (int i = 0; i < kOptionCount; ++i) {
      g_values[MakeKey(kOptions[i].module, kOptions[i].key)] = kOptions[i].def;
    }
  }
  size_t pos = 0;
  while (pos < cfg.size()) {
    size_t semi = cfg.find(';', pos);
    if (semi == std::string::npos) semi = cfg.size();
    const std::string entry = cfg.substr(pos, semi - pos);
    const size_t eq = entry.find('=');
    if (eq != std::string::npos) {
      const std::string key = entry.substr(0, eq);
      const float v = (float)std::atof(entry.c_str() + eq + 1);
      std::lock_guard<std::mutex> lock(g_mutex);
      auto it = g_index.find(key);
      if (it != g_index.end()) {
        g_values[key] = ClampValue(kOptions[it->second], v);
      } else {
        g_values[key] = v;
      }
    }
    pos = semi + 1;
  }
}

void Reset() {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  for (int i = 0; i < kOptionCount; ++i) {
    g_values[MakeKey(kOptions[i].module, kOptions[i].key)] = kOptions[i].def;
  }
}

bool IsEnabled(const Settings& s, const char* module) {
  return module && ModuleEnabled(s, module);
}

void Update(const Settings& s) {
  UpdateAntiBot(s);
  UpdateAutoPot(s);
  UpdateAutoRod(s);
  UpdateAutoSoup(s);
  UpdateBlink(s);
  UpdateBlockIn(s);
  UpdateBridgeAssist(s);
  UpdateChestStealer(s);
  UpdateClutch(s);
  UpdateDebug(s);
  UpdateFakeLag(s);
  UpdateFastPlace(s);
  UpdateFriends(s);
  UpdateInvManager(s);
  UpdateNoHitDelay(s);
  UpdateNoUseDelay(s);
  UpdatePingFix(s);
  UpdateRefill(s);
  UpdateTeams(s);
  UpdateTimer(s);
}

}  // namespace SlinkyPlayer