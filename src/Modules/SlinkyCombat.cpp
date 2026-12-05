#include "Modules/SlinkyCombat.h"
#include "Modules/PacketEngine.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "Util/Random.h"
#include "JNI_Bridge.h"

#include <windows.h>
#include <algorithm>
#include <array>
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

namespace SlinkyCombat {
namespace {

#include "Modules/SlinkyCombatOptions.inc"

const ModuleDef kModules[] = {
    {"aimassist", "Aim Assist", true},
    {"autoblock", "Auto Block", true},
    {"autoclicker", "Auto Clicker", true},
    {"autoweapon", "Auto Weapon", true},
    {"backtrack", "Backtrack", true},
    {"criticals", "Criticals", true},
    {"hitselect", "Hit Select", true},
    {"hitboxes", "Hitboxes", true},
    {"knockbackdelay", "Knockback Delay", true},
    {"knockbackdisplace", "Knockback Displace", true},
    {"lagrange", "Lag Range", true},
    {"piercing", "Piercing", true},
    {"reach", "Reach", true},
    {"sprintreset", "Sprint Reset", true},
    {"timerrange", "Timer Range", true},
    {"velocity", "Velocity", true},
    {"weapons", "Weapons", false},
{"ghosthand", "Ghost Hand", true},
{"noitemrelease", "No Item Release", true},
};

constexpr int kOptionCount = (int)(sizeof(kOptions) / sizeof(kOptions[0]));
constexpr int kColorCount = (int)(sizeof(kColorDefaults) / sizeof(kColorDefaults[0]));

std::mutex g_mutex;
std::unordered_map<std::string, float> g_values;
std::unordered_map<std::string, int> g_index;
std::unordered_map<std::string, std::array<float, 3>> g_colors;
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
    if (o.type == OptType::Color) continue;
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
  for (int i = 0; i < kColorCount; ++i) {
    const ColorDefault& c = kColorDefaults[i];
    g_colors[MakeKey(c.module, c.key)] = {c.r, c.g, c.b};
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

bool LeftDown() { return MouseInput::LeftDown(); }
bool RightDown() { return MouseInput::RightDown(); }

// ClientContext.inputReady() de Slinky: menu cerrado, sin GUI, juego enfocado.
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

void InjectLeft(bool down) {
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
  input.mi.dwExtraInfo = MouseInput::Tag();
  SendInput(1, &input, sizeof(input));
  MouseInput::NoteInjectedLeftEvent(down);
  if (down) MouseInput::NoteLeftClick();
}

void InjectRight(bool down) {
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
  input.mi.dwExtraInfo = MouseInput::Tag();
  SendInput(1, &input, sizeof(input));
}

float AngleDelta(float from, float to) {
  float d = to - from;
  while (d > 180.0f) d -= 360.0f;
  while (d < -180.0f) d += 360.0f;
  return d;
}

float Noise1D(float x) {
  int i = (int)std::floor(x);
  float f = x - (float)i;
  auto hash = [](int n) {
    n = (n << 13) ^ n;
    int m = (n * (n * n * 15731 + 789221) + 1376312589) & 0x7fffffff;
    return 1.0f - (float)m / 1073741824.0f;
  };
  float a = hash(i), b = hash(i + 1);
  float t = f * f * (3.0f - 2.0f * f);
  return a + (b - a) * t;
}

double Dist3(double ax, double ay, double az, double bx, double by, double bz) {
  const double dx = ax - bx, dy = ay - by, dz = az - bz;
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool SlotAllowed(int slot) {
  char key[4];
  std::snprintf(key, sizeof(key), "%d", slot + 1);
  return GetBool("weapons", key);
}

bool ItemAllowed(const JNI::ItemInfo& item, int slot) {
  if (item.empty) return GetBool("weapons", "fist");
  if (SlotAllowed(slot)) return true;
  const int groups = (item.enchSharp > 0 ? 1 : 0) |
                     (item.enchKnockback > 0 ? 2 : 0) |
                     (item.enchFireAspect > 0 ? 4 : 0);
  if ((groups & 1) && GetBool("weapons", "enchant_sharpness")) return true;
  if ((groups & 2) && GetBool("weapons", "enchant_knockback")) return true;
  if ((groups & 4) && GetBool("weapons", "enchant_fire_aspect")) return true;
  if (item.isSword) return GetBool("weapons", "swords");
  if (item.isAxe) return GetBool("weapons", "axes");
  return false;
}

bool WeaponAllowed(const Settings&) {
  // En el JAR `Weapons` es un modulo de configuracion sin handler: su estado
  // ON/OFF no altera `isWeapon()`. Siempre se evaluan sus opciones.
  JNI::ItemInfo item{};
  if (!JNI::GetHeldItem(item)) item.empty = true;
  return ItemAllowed(item, JNI::GetCurrentItemIndex());
}

int FirstAllowedSlot() {
  for (int slot = 0; slot < 9; ++slot) {
    if (SlotAllowed(slot)) return slot;
    JNI::ItemInfo item{};
    if (JNI::GetHotbarItem(slot, item) && !item.empty && ItemAllowed(item, slot)) return slot;
  }
  return -1;
}

bool TargetInRange(float maxRange, double* outDist = nullptr) {
  double tx = 0, ty = 0, tz = 0;
  if (!JNI::GetBestTarget(tx, ty, tz, maxRange, 180.0f)) return false;
  double px = 0, py = 0, pz = 0;
  float yaw = 0, pitch = 0;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  const double d = Dist3(px, py + 1.62, pz, tx, ty + 1.62, tz);
  if (d > (double)maxRange) return false;
  if (outDist) *outDist = d;
  return true;
}

bool NewHurt(int& lastHurt) {
  const int hurt = JNI::GetHurtTime();
  const bool fresh = hurt > lastHurt;
  lastHurt = hurt;
  return fresh;
}

bool PressedEdge(bool& previous, bool current) {
  const bool edge = current && !previous;
  previous = current;
  return edge;
}

// El hilo de modulos corre a ~500 Hz, pero el JAR cuenta TICKS de juego en los
// delays/duraciones. Avanzar esos contadores una sola vez por tick evita que un
// "delay" de 4 ticks se consuma en 8 ms (10x mas rapido que en Slinky).
int RoundChance(float value) {
  const int whole = (int)value;
  const float fraction = value - (float)whole;
  return whole + (Random::Float(0.0f, 1.0f) < fraction ? 1 : 0);
}

bool NewGameTick() {
  static int s_lastTick = -1;
  const int tick = JNI::GetLocalTicks();
  if (tick < 0) {
    s_lastTick = -1;
    return false;
  }
  if (tick == s_lastTick) return false;
  s_lastTick = tick;
  return true;
}

// ---------------------------------------------------------------------------
//  Weapons / Auto Weapon
// ---------------------------------------------------------------------------
void UpdateWeapons(const Settings&) {}

void UpdateAutoWeapon(const Settings& s, bool tick) {
  static int s_wait = 0;
  static bool s_active = false;
  if (!s.autoWeaponEnabled || s.menuOpen) {
    s_wait = 0;
    s_active = false;
    return;
  }
  if (JNI::IsUsingItem()) {
    s_wait = 0;
    s_active = false;
    return;
  }
  if (GetBool("autoweapon", "require_mouse_pressed") && !LeftDown()) {
    s_wait = 0;
    s_active = false;
    return;
  }
  if (!tick) return;
  // Slinky exige un EntityPlayer en la mira que no sea amigo/bot/equipo
  // (`is_instance_of_entity_player` + `!entity_flags_has(y, 7)`): solo cambia de
  // arma contra enemigos, no contra mobs ni jugadores marcados.
  bool isPlayer = false, isBot = false, isFriendly = false;
  if (!JNI::GetLookedEntityFlags(isPlayer, isBot, isFriendly) ||
      !isPlayer || isBot || isFriendly) {
    s_wait = 0;
    s_active = false;
    return;
  }
  if (WeaponAllowed(s)) {
    s_wait = 0;
    s_active = false;
    return;
  }
  const int current = JNI::GetCurrentItemIndex();
  const int selected = FirstAllowedSlot();
  if (selected < 0 || selected == current) {
    s_wait = 0;
    s_active = false;
    return;
  }
  if (!s_active) {
    s_active = true;
    s_wait = 0;
  }
  const int activation = (int)std::lround(Get("autoweapon", "activation_time"));
  if (s_wait < activation) {
    ++s_wait;
    return;
  }
  JNI::SetCurrentItemIndex(selected);
  JNI::SendHeldChange(selected);
}

// ---------------------------------------------------------------------------
//  Aim Assist
// ---------------------------------------------------------------------------
void UpdateAimAssist(const Settings& s) {
  static int s_lockedId = 0;
  static double s_prevX = 0, s_prevY = 0, s_prevZ = 0;
  static bool s_havePrev = false;
  static ULONGLONG s_last = 0;
  static float s_noiseT = 0;
  if (!s.aimAssistEnabled || s.menuOpen) {
    s_lockedId = 0;
    s_havePrev = false;
    return;
  }
  const bool locked = GetChoice("aimassist", "mode_target") == 0 && s_lockedId != 0;
  const int mode = GetChoice("aimassist", "mode");
  if (mode != 3 && GetBool("aimassist", "require_sprint") && !JNI::IsSprinting()) return;
  if (GetBool("aimassist", "require_weapon") && !WeaponAllowed(s)) return;
  if (GetBool("aimassist", "require_mouse_pressed") && !LeftDown()) {
    s_lockedId = 0;
    return;
  }
  if (GetBool("aimassist", "disable_on_block_break") && LeftDown() && JNI::IsHittingBlock()) return;
  if (GetBool("aimassist", "require_mouse_moved")) {
    int dx = 0, dy = 0;
    if (JNI::GetMouseDelta(dx, dy) && dx == 0 && dy == 0) return;
  }

  double px = 0, py = 0, pz = 0;
  float curYaw = 0, curPitch = 0;
  if (!JNI::GetLocalPlayer(px, py, pz, curYaw, curPitch)) return;

  float minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;
  double ex = 0, ey = 0, ez = 0;
  float eyeHeight = 1.62f, fov = 0;
  bool mouseOver = false;
  int targetId = 0;
  const float rangeMax = Get("aimassist", "range.max");
  float fovMax = Get("aimassist", "fov.max");
  if (locked && GetBool("aimassist", "allow_exceed_fov")) fovMax = 180.0f;
  const bool got = JNI::GetAimTargetBox(
      rangeMax, fovMax, !GetBool("aimassist", "require_line_of_sight"), true,
      minX, minY, minZ, maxX, maxY, maxZ, ex, ey, ez, eyeHeight,
      mouseOver, fov, 1, locked ? s_lockedId : 0, &targetId,
      GetBool("aimassist", "ignore_invis"), true);
  if (!got || targetId == 0) {
    s_lockedId = 0;
    return;
  }
  s_lockedId = targetId;

  const double eyeX = px, eyeY = py + 1.62, eyeZ = pz;
  double hx = (std::max)((double)minX, (std::min)((double)maxX, eyeX));
  double hy = (std::max)((double)minY, (std::min)((double)maxY, eyeY));
  double hz = (std::max)((double)minZ, (std::min)((double)maxZ, eyeZ));
  const double nearestDist = Dist3(eyeX, eyeY, eyeZ, hx, hy, hz);
  if (nearestDist < (double)Get("aimassist", "range.min")) return;

  const ULONGLONG now = GetTickCount64();
  float dt = 0.016f;
  if (s_last && now > s_last) dt = (float)(now - s_last) / 1000.0f;
  s_last = now;
  dt = (std::max)(0.001f, (std::min)(0.05f, dt));

  double predX = ex, predY = ey, predZ = ez;
  const float predict = Get("aimassist", "predict");
  if (s_havePrev && predict > 0.0f) {
    predX = ex + (ex - s_prevX) * predict * 3.0;
    predY = ey + (ey - s_prevY) * predict * 3.0;
    predZ = ez + (ez - s_prevZ) * predict * 3.0;
  }
  s_prevX = ex;
  s_prevY = ey;
  s_prevZ = ez;
  s_havePrev = true;

  const double targetEyeY = predY + eyeHeight;
  const float hCorr = Get("aimassist", "hor_hitbox_correct");
  const float vCorr = Get("aimassist", "ver_hitbox_correct");
  double aimX = predX, aimZ = predZ;
  if (hCorr > 0.0f) {
    const float fraction = nearestDist < 3.5
        ? hCorr * (float)(nearestDist / 3.5) : hCorr;
    aimX += (hx - predX) * fraction;
    aimZ += (hz - predZ) * fraction;
  }
  double aimY = targetEyeY + (hy - targetEyeY) * (double)vCorr;

  s_noiseT += dt;
  const float randomScale = Get("aimassist", "aim_randomization") *
      (nearestDist < 3.5 ? (float)(nearestDist / 3.5 * 0.9 + 0.1) : 1.0f);
  if (randomScale > 0.0f) {
    const float seed = (float)((eyeX + eyeY + eyeZ + aimX + aimY + aimZ) * 0.1);
    aimX += (double)Noise1D(seed + s_noiseT) * 0.5 * randomScale;
    aimY += (double)Noise1D(seed + 10000.0f + s_noiseT) * 0.5 * randomScale;
    aimZ += (double)Noise1D(seed + 20000.0f + s_noiseT) * 0.5 * randomScale;
  }

  const double dx = aimX - eyeX, dy = aimY - eyeY, dz = aimZ - eyeZ;
  const double horiz = std::sqrt(dx * dx + dz * dz);
  if (horiz < 0.01) return;
  const float targetYaw = (float)(std::atan2(dz, dx) * 180.0 / 3.141592653589793 - 90.0);
  const float targetPitch = (float)(-std::atan2(dy, horiz) * 180.0 / 3.141592653589793);

  float yawErr = AngleDelta(curYaw, targetYaw);
  float pitchErr = targetPitch - curPitch;
  const float deadZone = Get("aimassist", "fov.min");
  yawErr = yawErr > 0.0f ? (std::max)(yawErr - deadZone, 0.0f)
                         : (std::min)(yawErr + deadZone, 0.0f);
  pitchErr = pitchErr > 0.0f ? (std::max)(pitchErr - deadZone, 0.0f)
                             : (std::min)(pitchErr + deadZone, 0.0f);
  if (mode != 2) {
    const float draw = Random::Float(40.0f, 120.0f);
    const float scale = (std::max)(1.0f - (1.0f / draw) * std::fabs(yawErr), 0.0f);
    pitchErr *= scale;
  }
  if (mode == 2) {
    if (!GetBool("aimassist", "lock_on_vertical")) pitchErr = 0.0f;
  } else {
    float hSpeed = Get("aimassist", "hor_speed");
    float vSpeed = Get("aimassist", "ver_speed");
    if (mode == 3) {
      hSpeed = (std::max)(5.0f, hSpeed);
      vSpeed = (std::max)(5.0f, vSpeed);
    }
    const float hHalf = hSpeed * 0.5f;
    const float vHalf = vSpeed * 0.5f;
    float yawFactor = Random::Float(0.9f, 1.1f) * hHalf * hHalf;
    float pitchFactor = Random::Float(0.9f, 1.1f) * vHalf * vHalf;
    const float global = Random::Float(0.95f, 1.05f);
    if (mode == 1) {
      const float yawStep = yawFactor * 5.0f * global * dt;
      yawErr = (std::max)(-yawStep, (std::min)(yawStep, yawErr));
      const float pitchStep = pitchFactor * 5.0f * global * dt;
      pitchErr = (std::max)(-pitchStep, (std::min)(pitchStep, pitchErr));
    } else {
      float rawYaw = yawFactor * yawErr * global * dt;
      float rawPitch = pitchFactor * pitchErr * global * dt;
      if (std::fabs(rawYaw) <= std::fabs(yawErr)) yawErr = rawYaw;
      if (std::fabs(rawPitch) <= std::fabs(pitchErr)) pitchErr = rawPitch;
    }
    const float bound = std::fabs(yawErr) * 0.1f;
    pitchErr += Random::Float(-bound, bound);
  }

  JNI::SetPlayerAngles(curYaw + yawErr, curPitch + pitchErr);
}

// ---------------------------------------------------------------------------
//  Auto Block
// ---------------------------------------------------------------------------
void StopBlock() {
  JNI::StopUsingItem();
  JNI::ClearItemInUse();
}

void UpdateAutoBlock(const Settings& s) {
  static bool s_blocking = false;
  static bool s_lagging = false;
  static ULONGLONG s_blockStart = 0;
  static ULONGLONG s_lagStart = 0;
  static int s_lastHurt = 0;
  static bool s_prevLeft = false;
  static bool s_animOwned = false;
  if (!s.autoBlockEnabled || s.menuOpen) {
    if (s_blocking) StopBlock();
    if (s_lagging) JNI::SetIncomingHeld(false);
    if (s_animOwned) JNI::ClearItemInUse();
    s_blocking = s_lagging = s_animOwned = s_prevLeft = false;
    s_lastHurt = 0;
    return;
  }
  JNI::ItemInfo held{};
  const bool sword = JNI::GetHeldItem(held) && !held.empty &&
                     (held.isSword || held.useAction == "block");
  if (!sword) {
    if (s_blocking) StopBlock();
    if (s_lagging) JNI::SetIncomingHeld(false);
    if (s_animOwned) JNI::ClearItemInUse();
    s_blocking = s_lagging = s_animOwned = false;
    s_lastHurt = 0;
    return;
  }

  const ULONGLONG now = GetTickCount64();
  const int hurt = JNI::GetHurtTime();
  const bool hurtAgain = hurt > s_lastHurt;
  s_lastHurt = hurt;
  const bool left = LeftDown();
  const bool right = RightDown();
  const bool hasTarget = TargetInRange(Get("autoblock", "range"));

  // Slinky: con "require_left_mouse_pressed" el bloqueo se suelta si el boton
  // izquierdo no esta pulsado (input_down_or_recent).
  const bool leftRequired = GetBool("autoblock", "require_left_mouse_pressed");
  const bool leftOk = !leftRequired || left;

  const bool conditions = hasTarget && leftOk &&
      (!GetBool("autoblock", "require_right_mouse_pressed") || right);

  // Fake block animation (onRenderTickStart del JAR): itemInUse sin paquete.
  const bool animWanted = GetBool("autoblock", "fake_block_animation") &&
      (s_blocking || s_lagging) &&
      (!GetBool("autoblock", "fake_block_animation_require_target") || hasTarget);
  if (animWanted && !s_animOwned) {
    JNI::SetItemInUse(72000);
    s_animOwned = true;
  } else if (!animWanted && s_animOwned) {
    JNI::ClearItemInUse();
    s_animOwned = false;
  }

  // lag_flush_attack: al atacar se libera el lag (y opcionalmente se rebloquea).
  const bool attackEdge = PressedEdge(s_prevLeft, left);
  if (s_lagging && attackEdge && GetBool("autoblock", "lag_flush_attack")) {
    JNI::SetIncomingHeld(false);
    s_lagging = false;
    if (GetBool("autoblock", "lag_reblock") && conditions) {
      JNI::SetItemInUse(72000);
      JNI::SendUseItemBlock();
      s_blocking = true;
      s_blockStart = now;
    }
  }

  if (s_lagging) {
    const ULONGLONG lagMs = (ULONGLONG)(Get("autoblock", "lag_duration") * 50.0f);
    if (now - s_lagStart >= lagMs || !conditions) {
      JNI::SetIncomingHeld(false);
      s_lagging = false;
      if (GetBool("autoblock", "lag_reblock") && conditions) {
        JNI::SetItemInUse(72000);
        JNI::SendUseItemBlock();
        s_blocking = true;
        s_blockStart = now;
      }
    }
  }

  if (!left) {
    if (leftRequired) {
      // Opcion activa sin boton izquierdo: mismo "release" que el JAR.
      if (s_blocking) StopBlock();
      if (s_lagging) {
        JNI::SetIncomingHeld(false);
        s_lagging = false;
      }
      s_blocking = false;
      return;
    }
    if (!right) {
      if (s_blocking) StopBlock();
      if (s_lagging) {
        JNI::SetIncomingHeld(false);
        s_lagging = false;
      }
      s_blocking = false;
      return;
    }
    if (s_lagging) {
      JNI::SetIncomingHeld(false);
      s_lagging = false;
    }
    if (!s_blocking) {
      JNI::SetItemInUse(72000);
      JNI::SendUseItemBlock();
      s_blocking = true;
      s_blockStart = now;
    }
    return;
  }

  if (!GetBool("autoblock", "require_right_mouse_pressed") || right) {
    if (!conditions) {
      if (s_blocking) StopBlock();
      s_blocking = false;
      return;
    }
    const bool needDamage = GetBool("autoblock", "require_damage");
    const int trigger = (int)std::lround(Get("autoblock", "max_hurt_time"));
    const bool predictive = hurt == trigger;
    if (!s_blocking && !s_lagging && (!needDamage || predictive)) {
      JNI::SetItemInUse(72000);
      JNI::SendUseItemBlock();
      s_blocking = true;
      s_blockStart = now;
    }
    if (s_blocking) {
      const ULONGLONG holdMs = (ULONGLONG)(Get("autoblock", "max_hold_time") * 50.0f);
      bool stop = now - s_blockStart >= holdMs;
      if (needDamage && hurtAgain) stop = true;
      if (stop) {
        const float lagChance = Get("autoblock", "lag_chance");
        if (lagChance > 0.0f && (lagChance >= 1.0f || Random::Float(0.0f, 1.0f) <= lagChance)) {
          if (!s_lagging) {
            JNI::SetIncomingHeld(true);
            s_lagging = true;
            s_lagStart = now;
          }
        }
        StopBlock();
        s_blocking = false;
      }
    }
  }
}

// ---------------------------------------------------------------------------
//  Auto Clicker
// ---------------------------------------------------------------------------
void UpdateAutoClicker(const Settings& s, bool tick) {
  static ULONGLONG s_next = 0;
  static ULONGLONG s_releaseAt = 0;
  static bool s_down = false;
  static int s_burstLeft = 0;    // "exhaust" burst: extra rapid clicks still owed
  static bool s_butterfly = false;
  if (!s.slinkyAutoClickerEnabled || s.menuOpen) {
    if (s_down) {
      InjectLeft(false);
      s_down = false;
    }
    s_next = 0;
    s_burstLeft = 0;
    s_butterfly = false;
    return;
  }
  // El JAR limpia leftClickCounter cada tick (salvo con No Hit Delay activo)
  // para que el CPS configurado no lo recorte el limite vanilla de 10 CPS.
  if (tick && !s.noHitDelayEnabled) JNI::ClearClickDelay();
  const ULONGLONG now = GetTickCount64();
  if (s_down && now >= s_releaseAt) {
    InjectLeft(false);
    s_down = false;
  }
  if (!LeftDown()) {
    s_burstLeft = 0;
    s_butterfly = false;
    return;
  }
  if (GetBool("autoclicker", "require_not_using_item") && JNI::IsUsingItem()) return;
  if (!GetBool("autoclicker", "allow_block_break") && JNI::IsHittingBlock()) return;
  if (GetBool("autoclicker", "require_weapon") && !WeaponAllowed(s)) return;

  if (s_next == 0) s_next = now + 50;
  if (now < s_next || s_down) return;

  const bool exhaust = GetBool("autoclicker", "exhaust");
  const bool butterfly = GetChoice("autoclicker", "pattern") == 1;
  float interval;
  if (exhaust && s_burstLeft > 0) {
    // "exhaust": Slinky tacks extra rapid clicks onto the edge schedule
    // (auto_clicker_extra_burst_clicks). It never slows clicks down.
    --s_burstLeft;
    interval = Random::Float(20.0f, 40.0f);
  } else {
    const float cps = (std::max)(1.0f, Get("autoclicker", "target_cps"));
    interval = 1000.0f / cps;
    if (GetBool("autoclicker", "randomize_cps")) interval *= Random::Float(0.85f, 1.15f);
    if (butterfly) {
      // Butterfly pairs a normal interval with a short double-click follow-up.
      if (s_butterfly) { interval = 14.0f; s_butterfly = false; }
      else s_butterfly = true;
    }
    // Chance to open a burst mirrors Slinky's 300 ms walk_should_change gate.
    if (exhaust && Random::Float(0.0f, 1.0f) < 0.5f)
      s_burstLeft = Random::Float(0.0f, 1.0f) < 0.5f ? 1 : 2;
  }

  InjectLeft(true);
  s_down = true;
  s_releaseAt = now + 6;
  s_next = now + (ULONGLONG)(std::max)(10.0f, interval);
}

// ---------------------------------------------------------------------------
//  Backtrack
// ---------------------------------------------------------------------------
void UpdateBacktrack(const Settings& s, bool tick) {
  const bool enabled = s.backtrackEnabled && !s.menuOpen;
  if (!enabled) {
    Packets::SetBacktrack(false, -1, -1, 0, false);
    return;
  }
  static int s_cooldown = 0;
  static bool s_active = false;
  if (!tick) return;

  // Decision del JAR (type 18): `cooldown <= 0 || --cooldown == 0`.
  if (s_cooldown > 0 && --s_cooldown != 0) return;

  int ticks = 0, selfId = 0, hurt = 0, lat = 0;
  bool hasAttacker = false, attackerPlayer = false, attackerSwinging = false;
  bool attackerHurt = false, attackerWeapon = false, attackerSprint = false, attackerBlock = false;
  double d3 = 0;
  if (!JNI::GetAttackInfo(ticks, selfId, hurt, lat, hasAttacker, attackerPlayer,
                          d3, attackerSwinging, attackerHurt, attackerWeapon,
                          attackerSprint, attackerBlock)) {
    if (s_active) s_cooldown = (int)Get("backtrack", "cooldown");
    s_active = false;
    Packets::SetBacktrack(false, -1, -1, 0, false);
    return;
  }

  const float low = Get("backtrack", "target_dist.min");
  const float high = Get("backtrack", "target_dist.max");
  const int targetId = JNI::GetCrosshairLivingId();
  bool allowed = CanRun(s) &&
                 (!GetBool("backtrack", "require_mouse_pressed") || LeftDown()) &&
                 (!GetBool("backtrack", "require_weapon") || WeaponAllowed(s)) &&
                 (ticks - lat <= 20);
  double td = 0.0;
  if (allowed) {
    // GameHooks.target() de Slinky es la entidad bajo la mira: usar su id y su
    // posicion, no el "mejor objetivo" por FOV (podria ser otro jugador).
    double ex = 0, ey = 0, ez = 0, px = 0, py = 0, pz = 0;
    float hp = 0, yaw = 0, pitch = 0;
    bool dead = false;
    if (targetId == 0 ||
        !JNI::GetLivingById(targetId, hp, dead, ex, ey, ez) ||
        !JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      allowed = false;
    } else {
      td = Dist3(px, py + 1.62, pz, ex, ey + 1.62, ez);
      if ((float)td < low || (float)td > high) allowed = false;
    }
  }
  int targetHurt = 0;
  if (allowed && !JNI::GetTargetHurtTime(high, targetHurt)) allowed = false;
  if (allowed && (float)targetHurt > Get("backtrack", "max_hurt_time")) allowed = false;

  if (!allowed) {
    if (s_active) s_cooldown = (int)Get("backtrack", "cooldown");
    s_active = false;
    Packets::SetBacktrack(false, -1, -1, 0, false);
    return;
  }

  s_active = true;
  Packets::SetBacktrack(true, targetId, selfId,
                        (long long)Get("backtrack", "delay"),
                        GetBool("backtrack", "disable_on_hit"));
}

// ---------------------------------------------------------------------------
//  Criticals
// ---------------------------------------------------------------------------
void UpdateCriticals(const Settings& s, bool tick) {
  static bool s_prevClick = false;
  static ULONGLONG s_restoreAt = 0;
  static bool s_timerOwned = false;
  static int s_chanceCounter = 0;
  static bool s_cachedChance = false;
  static bool s_eligible = false;

  const bool enabled = s.criticalsModEnabled && !s.menuOpen;
  if (!enabled) {
    if (s_timerOwned) JNI::SetTimerSpeed(1.0f);
    s_timerOwned = false;
    s_prevClick = false;
    s_chanceCounter = 0;
    s_eligible = false;
    Packets::SetCriticals(false, false, 0);
    return;
  }

  const int mode = GetChoice("criticals", "mode");
  if (mode == 0) {
    // Packet mode: el tick decide `eligible` (con tirada cacheada cada 10 ticks)
    // y el motor retiene los C03 salientes alrededor de una caida.
    if (tick) {
      bool eligible = false;
      if (CanRun(s)) {
        if (s_chanceCounter == 0) {
          s_chanceCounter = 10;
          const float chance = Get("criticals", "chance");
          s_cachedChance = chance >= 1.0f ||
                           (Random::Float(0.0f, 1.0f) <= chance);
        }
        s_chanceCounter--;
        int ticks = 0, selfId = 0, hurt = 0, lat = 0;
        bool a = false, b = false, c = false, d = false, e = false, f = false, g = false;
        double dist = 0;
        const bool have = JNI::GetAttackInfo(ticks, selfId, hurt, lat, a, b,
                                             dist, c, d, e, f, g);
        eligible = s_cachedChance &&
                   (!GetBool("criticals", "require_mouse_pressed") || LeftDown()) &&
                   (!GetBool("criticals", "require_weapon") || WeaponAllowed(s)) &&
                   have && (ticks - lat < 11);
      }
      s_eligible = eligible;
    }
    const long long limit = (long long)((int)Get("criticals", "max_delay")) & 0xffff;
    Packets::SetCriticals(true, s_eligible, limit);
    return;
  }

  // Timer mode: sin retencion de paquetes.
  Packets::SetCriticals(false, false, 0);
  if (s_timerOwned && GetTickCount64() >= s_restoreAt) {
    JNI::SetTimerSpeed(1.0f);
    s_timerOwned = false;
  }
  const bool click = LeftDown();
  const bool edge = PressedEdge(s_prevClick, click);
  if (!edge) return;
  if (!JNI::IsLookingAtEntity()) return;
  if (GetBool("criticals", "require_mouse_pressed") && !click) return;
  if (GetBool("criticals", "require_weapon") && !WeaponAllowed(s)) return;
  const float chance = Get("criticals", "chance");
  if (chance < 1.0f && Random::Float(0.0f, 1.0f) > chance) return;

  // Timer: igual que el JAR, solo en el aire, descendiendo y con objetivo.
  if (JNI::IsOnGround() || JNI::GetFallDistance() <= 0.0) return;
  double mx = 0, my = 0, mz = 0;
  if (!JNI::GetMotion(mx, my, mz) || my >= 0.0) return;
  if (!TargetInRange(4.5f)) return;
  if (JNI::GetHurtTime() == 10) return;
  JNI::SetTimerSpeed(Get("criticals", "timer_speed"));
  s_timerOwned = true;
  s_restoreAt = GetTickCount64() + 150;
}

// ---------------------------------------------------------------------------
//  Hit Select
// ---------------------------------------------------------------------------
void UpdateHitSelect(const Settings& s, bool tick) {
  static int s_unhurt = 0;
  static int s_targetHistory = 0;
  static int s_consecutive = 0;
  static int s_previousTarget = 0;
  static bool s_ready = false;
  static bool s_cancel = false;
  static bool s_newHurtWindow = false;
  static bool s_pendingClick = false;

  if (!s.hitSelectEnabled || s.menuOpen) {
    s_unhurt = s_targetHistory = s_consecutive = s_previousTarget = 0;
    s_ready = s_cancel = s_newHurtWindow = s_pendingClick = false;
    return;
  }
  // Entre ticks se mantiene la decision del tick actual (el JAR la cachea en
  // State.ready y SuppressEntityHit sigue surtiendo efecto hasta el proximo).
  if (!tick) {
    if (LeftDown()) s_pendingClick = true;
    if (s_cancel) JNI::SuppressEntityHit();
    return;
  }

  const int hurt = JNI::GetHurtTime();
  const bool sprint = JNI::IsSprinting();
  const bool weapon = WeaponAllowed(s);
  const bool entity = JNI::IsLookingAtEntity();
  const bool block = JNI::IsHittingBlock();
  const int hitKind = entity ? 2 : (block ? 1 : 0);
  const bool ground = JNI::IsOnGround();
  const bool usingItem = JNI::IsUsingItem();
  const float fall = (float)JNI::GetFallDistance();
  double mx = 0, my = 0, mz = 0;
  JNI::GetMotion(mx, my, mz);

  int ticks = 0, selfId = 0, selfHurt = 0, attackerTime = 0;
  bool hasAttacker = false, attackerPlayer = false, attackerSwinging = false;
  bool attackerHurt = false, attackerWeapon = false, attackerSprint = false, attackerBlock = false;
  double d3 = 0;
  const bool haveAttack = JNI::GetAttackInfo(
      ticks, selfId, selfHurt, attackerTime, hasAttacker, attackerPlayer, d3,
      attackerSwinging, attackerHurt, attackerWeapon, attackerSprint, attackerBlock);
  const bool countersEqual = haveAttack && ticks == attackerTime;

  int targetHurt = 0, targetRes = 0;
  const bool hasTarget = JNI::GetTargetCombat(4.5f, targetHurt, targetRes);
  const bool useServer = GetBool("hitselect", "use_server_time");

  // --- State.tick / State.history (una vez por tick) ---
  s_ready = false;
  s_unhurt = hurt == 0 ? s_unhurt + 1 : 0;
  if (!useServer) {
    const int id = JNI::GetCrosshairLivingId();
    if (id == s_previousTarget) {
      if (++s_targetHistory >= 10 && countersEqual) s_targetHistory = 0;
    } else {
      s_previousTarget = id;
      s_targetHistory = 1001;
      if (countersEqual) s_targetHistory = 0;
    }
  } else if (hasTarget && targetHurt == 10) {
    s_targetHistory = 0;
    s_newHurtWindow = true;
  } else {
    ++s_targetHistory;
  }

  const bool clicked = LeftDown() || s_pendingClick;
  s_pendingClick = false;
  if (!clicked) {
    s_cancel = false;
    return;
  }
  if (s_ready) return;

  const bool requireSprint = GetBool("hitselect", "require_sprint");
  const bool requireWeapon = GetBool("hitselect", "require_weapon");
  const bool mode = GetChoice("hitselect", "mode") == 1;
  bool decision = false;

  if ((!requireSprint || sprint) && (!requireWeapon || weapon) && hitKind != 1) {
    const float airRate = Get("hitselect", "cancel_rate_air");
    if (!entity && !block && airRate > 0.0f && Random::Float(0.0f, 1.0f) < airRate) {
      decision = true;
    } else {
      int threshold = RoundChance(Get("hitselect", "pause_dur"));
      // Slinky: rising = (airborne || motion.y > 0) & ctx->target.valid. The
      // port's analogue of that combat target is the nearest player in reach.
      const bool rising = (!ground || my > 0.0) && hasTarget;
      const bool missing = hitKind != 2;
      bool early = false;
      if (!mode) {
        if (rising) {
          early = true;
        } else {
          if (s_targetHistory < 15) {
            s_consecutive = 0;
          } else if (!missing &&
                     ++s_consecutive <= RoundChance(Get("hitselect", "wait_for_damage_dur"))) {
            decision = true;
            early = true;
          }
          if (!early) {
            if (s_unhurt <= 9) threshold += RoundChance(Get("hitselect", "trades_delay"));
            if (s_newHurtWindow) {
              s_newHurtWindow = false;
              early = true;
            }
          }
        }
      } else {
        // mode 1 ("Criticals"): mirror Slinky's decision tree.
        // `window` is Slinky's `early` flag: unsigned(t - 9) < unsigned(-7),
        // i.e. false only when t is in [2, 8].
        const bool window = useServer || s_targetHistory < 2 || s_targetHistory > 8;
        const bool falling = !ground && fall > 0.0f;
        const bool allowReduce = GetBool("hitselect", "crits_allow_reduce");
        bool allow = false;
        if (falling && window) {
          allow = true;                                   // falling && early
        } else if (rising && (!window || allowReduce)) {
          allow = true;                                   // rising && (!early || allow_reduce)
        }
        if (allow) {
          early = true;
        } else if (ground || falling) {
          // Slinky `if (ground | falling) goto check` -> rate-based decision.
        } else if (!GetBool("hitselect", "require_damage") || hurt != 0) {
          decision = true;                                // do_cancel
          early = true;
        }
        // else: airborne, not falling and no forced cancel -> rate-based decision.
      }
      if (!early) {
        decision = (unsigned)threshold > (unsigned)(s_targetHistory + 1) &&
                   Random::Float(0.0f, 1.0f) < Get("hitselect", "cancel_rate");
      }
    }
  }

  s_cancel = decision;
  s_ready = true;
  if (decision) {
    JNI::SuppressEntityHit();
    if (GetBool("hitselect", "fake_swing") && !usingItem) JNI::SwingItemVisual();
  }
}

// ---------------------------------------------------------------------------
//  Hitboxes
// ---------------------------------------------------------------------------
void UpdateHitboxes(const Settings& s) {
  static ULONGLONG s_lastApply = 0;
  static bool s_applied = false;
  if (!s.hitboxesEnabled || s.menuOpen) {
    if (s_applied) JNI::RestoreHitboxes();
    s_applied = false;
    return;
  }
  const ULONGLONG now = GetTickCount64();
  if (now - s_lastApply < 250) return;
  s_lastApply = now;
  const float expand = Get("hitboxes", "expand");
  JNI::ApplyHitboxExpand(expand, expand, 0, false);
  s_applied = true;
}

// ---------------------------------------------------------------------------
//  Knockback Delay / Lag Range
// ---------------------------------------------------------------------------
void UpdateKnockbackDelay(const Settings& s, bool tick) {
  const bool enabled = s.kbDelayEnabled && !s.menuOpen;
  if (!enabled) {
    Packets::SetKnockbackDelay(false, -1, 0, false, false, false);
    return;
  }
  int ticks = 0, selfId = 0, hurt = 0, lat = 0;
  bool a = false, b = false, c = false, d = false, e = false, f = false, g = false;
  double dist = 0;
  if (!JNI::GetAttackInfo(ticks, selfId, hurt, lat, a, b, dist, c, d, e, f, g)) {
    Packets::SetKnockbackDelay(false, -1, 0, false, false, false);
    return;
  }
  static bool s_allowed = false;
  if (tick) {
    bool allowed = TargetInRange(Get("knockbackdelay", "range"));
    if (allowed && GetBool("knockbackdelay", "require_weapon") && !WeaponAllowed(s))
      allowed = false;
    if (allowed && GetBool("knockbackdelay", "require_mouse") && !LeftDown())
      allowed = false;
    if (allowed && GetBool("knockbackdelay", "require_target") && !JNI::IsLookingAtEntity())
      allowed = false;
    if (allowed) {
      const float chance = Get("knockbackdelay", "chance");
      if (chance <= 0.999f && Random::Float(0.0f, 1.0f) > chance) allowed = false;
    }
    s_allowed = allowed;
  }
  // `ground` es require_air && onGround: activa el quirk de "solo age 0".
  const bool ground = GetBool("knockbackdelay", "require_air") && JNI::IsOnGround();
  const long long delay = ((long long)(int)Get("knockbackdelay", "max_delay")) & 0xffff;
  Packets::SetKnockbackDelay(true, selfId, delay, s_allowed, ground, false);
}

void UpdateLagRange(const Settings& s, bool tick) {
  const bool enabled = s.lagRangeEnabled && !s.menuOpen;
  if (!enabled) {
    Packets::SetLagRange(false, 0, false, false);
    return;
  }
  static bool s_wasSprinting = false;
  static int s_potionCooldown = 0;
  if (!tick) return;

  const bool sprint = JNI::IsSprinting();
  const bool stopped = s_wasSprinting && GetBool("lagrange", "flush_sprint_reset") && !sprint;
  s_wasSprinting = sprint;

  if (!CanRun(s) || (GetBool("lagrange", "require_weapon") && !WeaponAllowed(s))) {
    Packets::SetLagRange(false, 0, false, false);
    return;
  }
  if (GetBool("lagrange", "flush_splash_potion")) {
    JNI::ItemInfo item{};
    if (JNI::GetHeldItem(item) && item.itemId == 373) {
      s_potionCooldown = 15;
      Packets::SetLagRange(false, 0, false, false);
      return;
    }
    if (s_potionCooldown > 0) {
      s_potionCooldown--;
      Packets::SetLagRange(false, 0, false, false);
      return;
    }
  }

  double td = 0.0;
  if (!TargetInRange(15.0f, &td)) {
    Packets::SetLagRange(false, 0, false, false);
    return;
  }
  const float radius = Random::Float(10.0f, 15.0f);
  if (td > (double)radius) {
    Packets::SetLagRange(false, 0, false, false);
    return;
  }

  int targetHurt = 0;
  (void)JNI::GetTargetHurtTime(15.0f, targetHurt);
  const bool flushAttack = LeftDown() && targetHurt < 5;
  const long long delay = (long long)Get("lagrange", "delay");

  double tx = 0, ty = 0, tz = 0;
  if (JNI::GetBestTarget(tx, ty, tz, 15.0f, 180.0f)) {
    Packets::SetLagRangeTarget(tx, ty, tz);
  }
  Packets::SetLagRange(true, delay, flushAttack, stopped);
}

// ---------------------------------------------------------------------------
//  Knockback Displace
// ---------------------------------------------------------------------------
void UpdateKnockbackDisplace(const Settings& s) {
  static ULONGLONG s_cooldownUntil = 0;
  static int s_lastStrafe = 0;
  if (!s.displaceEnabled || s.menuOpen) {
    s_cooldownUntil = 0;
    Packets::SetDisplaceHold(false);
    return;
  }
  const ULONGLONG now = GetTickCount64();
  if (now < s_cooldownUntil) return;
  if (!LeftDown()) return;
  if (GetBool("knockbackdisplace", "require_weapon") && !WeaponAllowed(s)) return;
  if (GetBool("knockbackdisplace", "require_no_kb") && JNI::GetHurtTime() > 0) return;
  // Slinky exige un EntityOtherPlayerMP en la mira sin flags amigo/bot/equipo.
  bool isPlayer = false, isBot = false, isFriendly = false;
  if (!JNI::GetLookedEntityFlags(isPlayer, isBot, isFriendly) ||
      !isPlayer || isBot || isFriendly) return;
  int targetHurt = 0, targetRes = 0;
  if (!JNI::GetTargetCombat(4.0f, targetHurt, targetRes)) return;
  if (targetHurt > 0) return;

  if (GetBool("knockbackdisplace", "require_kb_enchant")) {
    JNI::ItemInfo item{};
    if (!JNI::GetHeldItem(item) || item.enchKnockback <= 0) return;
  }
  if (!JNI::IsSprinting()) return;

  float forward = 0, strafe = 0;
  JNI::GetMoveInput(forward, strafe);
  const int movement = strafe > 0.0f ? 1 : (strafe < 0.0f ? -1 : 0);
  if (!GetBool("knockbackdisplace", "use_last_strafe") || movement != 0) s_lastStrafe = movement;

  const int mode = GetChoice("knockbackdisplace", "direction");
  int sign = 0;
  if (mode == 0) sign = -1;
  else if (mode == 1) sign = 1;
  else if (mode == 2) sign = Random::Float(0.0f, 1.0f) < 0.5f ? -1 : 1;
  else if (mode == 3) sign = s_lastStrafe;
  else if (mode == 4) sign = -s_lastStrafe;
  if (sign == 0) return;

  double px = 0, py = 0, pz = 0;
  float yaw = 0, pitch = 0;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  // require_facing_away: yaw_diff_check del JAR = |wrap(objetivo.yaw - jugador.yaw)| < 100.
  if (GetBool("knockbackdisplace", "require_facing_away")) {
    float tyaw = 0;
    if (!JNI::GetLookedEntityYaw(tyaw)) return;
    double d = (double)tyaw - (double)yaw;
    while (d > 180.0) d -= 360.0;
    while (d < -180.0) d += 360.0;
    if (std::fabs(d) >= 100.0) return;
  }
  double tx = 0, ty = 0, tz = 0;
  if (!JNI::GetBestTarget(tx, ty, tz, 4.0f, 15.0f)) return;
  const float angle = Get("knockbackdisplace", "angle");
  const float yawOffset = (angle - Random::Float(0.0f, 10.0f)) * (float)sign;
  const float pitchOffset = Random::Float(10.0f, 20.0f) *
                            (Random::Float(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f);
  JNI::SetPlayerAngles(yaw + yawOffset, pitch + pitchOffset);
  JNI::SwingItem();
  JNI::AttackEntityAt(tx, ty + 1.0, tz, 1.5f);
  JNI::SetPlayerAngles(yaw, pitch);
  s_cooldownUntil = now + (ULONGLONG)(Get("knockbackdisplace", "cooldown") * 50.0f);
}

// ---------------------------------------------------------------------------
//  Piercing
// ---------------------------------------------------------------------------
void UpdatePiercing(const Settings& s) {
  static ULONGLONG s_lastAttack = 0;
  if (!s.piercingEnabled || s.menuOpen) return;
  if (!LeftDown()) return;
  if (GetBool("piercing", "require_weapon") && !WeaponAllowed(s)) return;
  const bool blocks = GetBool("piercing", "blocks");
  if (!blocks && !JNI::IsLookingAtEntity()) return;
  if (GetBool("piercing", "require_inside_bb") && !JNI::IsLookingAtEntity()) return;
  const ULONGLONG now = GetTickCount64();
  if (now - s_lastAttack < 100) return;
  s_lastAttack = now;
  // Slinky only applies the "sort_by" priority when "enemies" is on
  // (piercing_decide_which_entity bails out with "no preference" otherwise).
  const bool enemies = GetBool("piercing", "enemies");
  const int mode = (enemies && GetChoice("piercing", "sort_by") == 1) ? 1 : 0;
  JNI::AttackNearby(4.5f, mode, !GetBool("piercing", "bots"),
                     !GetBool("piercing", "friendlies"),
                     GetBool("piercing", "non_players"));
}

// ---------------------------------------------------------------------------
//  Reach
// ---------------------------------------------------------------------------
void UpdateReach(const Settings& s, bool tick) {
  static int s_countdown = 0;
  static int s_prevAttacker = 0;
  static ULONGLONG s_lastAttack = 0;
  if (!s.reachEnabled || s.menuOpen) {
    s_countdown = 0;
    s_prevAttacker = 0;
    return;
  }
  if (!tick) return;
  const bool sprint = JNI::IsSprinting();
  if (GetBool("reach", "require_sprint") && !sprint) return;

  int ticks = 0, selfId = 0, hurt = 0, attackerTime = 0;
  bool hasAttacker = false, attackerPlayer = false, attackerSwinging = false;
  bool attackerHurt = false, attackerWeapon = false, attackerSprint = false, attackerBlock = false;
  double d3 = 0;
  if (!JNI::GetAttackInfo(ticks, selfId, hurt, attackerTime, hasAttacker,
                          attackerPlayer, d3, attackerSwinging, attackerHurt,
                          attackerWeapon, attackerSprint, attackerBlock)) return;
  if (s_countdown > 0) --s_countdown;
  if (s_countdown == 0 && attackerTime != s_prevAttacker) {
    s_prevAttacker = attackerTime;
    s_countdown = 9;
  }
  if (!(Get("reach", "activate_time") > (float)s_countdown)) return;
  if (!LeftDown()) return;
  const ULONGLONG now = GetTickCount64();
  if (now - s_lastAttack < 100) return;
  // No exigir IsLookingAtEntity(): con el alcance vanilla (3 bloques) la mira
  // nunca marcaria como ENTITY a un objetivo a 4-6 bloques, que es justo el
  // caso que Reach debe cubrir. El FOV estrecho hace de "mira sobre el".
  double tx = 0, ty = 0, tz = 0;
  if (!JNI::GetBestTarget(tx, ty, tz, Get("reach", "distance"), 10.0f)) return;
  double px = 0, py = 0, pz = 0;
  float yaw = 0, pitch = 0;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const double dist = Dist3(px, py + 1.62, pz, tx, ty + 1.0, tz);
  if (dist <= 3.0 || dist > Get("reach", "distance")) return;
  s_lastAttack = now;
  JNI::SwingItem();
  JNI::AttackEntityAt(tx, ty + 1.0, tz, 1.5f);
}

// ---------------------------------------------------------------------------
//  Sprint Reset
// ---------------------------------------------------------------------------
void UpdateSprintReset(const Settings& s, bool tick) {
  static int s_phase = 0;
  static float s_timer = 0.0f;
  static int s_sampleCount = 0;
  static int s_lastHurt = -1;
  static int s_heldMode = -1;
  static bool s_haveState = false;
  static ULONGLONG s_lastReset = 0;

  // Reproduce KeyState.set/restore: al desactivar se restaura la tecla tocada.
  auto restoreHeld = [&]() {
    if (s_heldMode == 0) JNI::SetForwardKey(true);
    else if (s_heldMode == 1) JNI::SetSneakKey(false);
    else if (s_heldMode == 2) JNI::SetSprinting(true);
    s_heldMode = -1;
  };
  auto apply = [&](int mode, bool active) {
    if (s_heldMode >= 0 && s_heldMode != mode) restoreHeld();
    if (mode == 2) JNI::SetSprinting(!active);
    if (active) {
      if (mode == 0) JNI::SetForwardKey(false);
      else if (mode == 1) JNI::SetSneakKey(true);
      s_heldMode = mode;
    } else {
      if (mode == 0) JNI::SetForwardKey(true);
      else if (mode == 1) JNI::SetSneakKey(false);
      s_heldMode = -1;
    }
  };

  if (!s.sprintResetEnabled || s.menuOpen) {
    if (s_phase == 2) restoreHeld();
    s_phase = 0;
    s_timer = 0.0f;
    s_sampleCount = 0;
    s_lastHurt = -1;
    s_haveState = false;
    s_lastReset = 0;
    return;
  }
  if (!tick) return;

  const int mode = GetChoice("sprintreset", "mode");
  const bool weaponAllowed =
      !GetBool("sprintreset", "require_weapon") || WeaponAllowed(s);

  int ticks = 0, selfId = 0, hurt = 0, attackerTime = 0;
  bool hasAttacker = false, attackerPlayer = false, attackerSwinging = false;
  bool attackerHurt = false, attackerWeapon = false, attackerSprint = false, attackerBlock = false;
  double d3 = 0;
  if (!JNI::GetAttackInfo(ticks, selfId, hurt, attackerTime, hasAttacker,
                          attackerPlayer, d3, attackerSwinging, attackerHurt,
                          attackerWeapon, attackerSprint, attackerBlock)) return;

  const bool countersEqual = attackerTime > 0 && ticks == attackerTime;
  const ULONGLONG now = GetTickCount64();
  // Slinky records the own-hit edge unconditionally and spaces the *resets* by
  // 0.5 s; sampling the edge only outside the window dropped every other hit.
  if (countersEqual) s_haveState = true;
  ++s_sampleCount;
  // hurt_time is 10 while No Hit Delay holds it; vanilla raises it on the hit,
  // so a rise is also a fresh hit (Slinky's own fix for the same reason).
  if (hurt == 10 || hurt > s_lastHurt) s_sampleCount = 0;
  s_lastHurt = hurt;

  if (s_timer > 0.0f) {
    s_timer -= 1.0f;
    if (s_timer > 0.0f) {
      // El JAR vuelve a aplicar la tecla en cada tick: vanilla la libera al
      // procesar el input si no esta fisicamente pulsada.
      if (s_phase == 2) apply(mode, true);
      return;
    }
  }

  if (s_phase == 2) {
    apply(mode, false);
    s_phase = 0;
  } else if (s_phase == 1) {
    apply(mode, true);
    s_phase = 2;
    float duration = Get("sprintreset", "duration");
    if (GetBool("sprintreset", "randomize")) {
      duration = (std::max)(0.0f, duration - Random::Float(0.0f, 1.0f));
      if (Random::Float(0.0f, 1.0f) < 0.1f) duration += Random::Float(1.0f, 2.0f);
    }
    s_timer = duration;
  } else {
    // Slinky consumes the pending hit here and spaces the *resets* by 0.5 s; a
    // hit that lands during a reset stays pending for the next one.
    if (s_haveState && now - s_lastReset >= 500 &&
        (!GetBool("sprintreset", "wait_for_damage") || s_sampleCount == 0) &&
        weaponAllowed) {
      float delay = Get("sprintreset", "delay");
      if (GetBool("sprintreset", "randomize")) delay += Random::Float(0.0f, 2.0f);
      s_haveState = false;
      s_lastReset = now;
      s_timer = delay;
      s_phase = 1;
    }
  }
}

// ---------------------------------------------------------------------------
//  Timer Range
// ---------------------------------------------------------------------------
void UpdateTimerRange(const Settings& s, bool tick) {
  static bool s_frozen = false;
  static bool s_packetHold = false;
  static bool s_useOwned = false;
  static ULONGLONG s_freezeUntil = 0;
  static ULONGLONG s_cooldownUntil = 0;
  if (!s.slinkyTimerRangeEnabled || s.menuOpen) {
    if (s_frozen) {
      JNI::SetTimerSpeed(1.0f);
      Packets::SetTimerRangeHold(false);
      if (s_useOwned) StopBlock();
    }
    s_frozen = s_packetHold = s_useOwned = false;
    s_cooldownUntil = s_freezeUntil = 0;
    return;
  }
  const ULONGLONG now = GetTickCount64();
  if (s_frozen) {
    if (now < s_freezeUntil) {
      JNI::SetTimerSpeed(0.0f);
      return;
    }
    JNI::SetTimerSpeed(1.0f);
    if (s_packetHold) {
      Packets::SetTimerRangeHold(false);
      s_packetHold = false;
    }
    if (s_useOwned) {
      StopBlock();
      s_useOwned = false;
    }
    s_frozen = false;
  }
  if (!tick) return;
  if (now < s_cooldownUntil) return;
  if (GetBool("timerrange", "require_mouse_pressed") && !LeftDown()) return;
  if (GetBool("timerrange", "require_weapon") && !WeaponAllowed(s)) return;
  if (GetBool("timerrange", "require_not_using_item") && JNI::IsUsingItem()) return;
  if (!JNI::IsOnGround()) return;
  double mx = 0, my = 0, mz = 0;
  if (JNI::GetMotion(mx, my, mz) && my > 0.0) return;
  int targetHurt = 0;
  if (!JNI::GetTargetHurtTime(6.0f, targetHurt) || targetHurt > 1) return;
  float forward = 0, strafe = 0;
  JNI::GetMoveInput(forward, strafe);
  if (forward <= 0.0f) return;
  double dist = 0;
  if (!TargetInRange(6.0f, &dist) || dist < (double)Get("timerrange", "min_dist")) return;

  const int mode = GetChoice("timerrange", "mode");
  const float steps = Get("timerrange", mode == 0 ? "duration" : "duration_legit");
  s_cooldownUntil = now + (ULONGLONG)(Get("timerrange", "cooldown") * 1000.0f);
  // No hay acceso a Timer.elapsedPartialTicks, asi que ambas variantes congelan
  // el reloj durante la ventana; "Legit" ademas retiene paquetes entrantes.
  JNI::SetTimerSpeed(0.0f);
  s_frozen = true;
  s_freezeUntil = now + (ULONGLONG)(steps * 50.0f);
  if (mode == 0) {
    Packets::SetTimerRangeHold(false);
    if (GetBool("timerrange", "block_while_frozen")) {
      JNI::ItemInfo item{};
      if (JNI::GetHeldItem(item) && item.isSword) {
        JNI::SetItemInUse(72000);
        JNI::SendUseItemBlock();
        s_useOwned = true;
      }
    }
  } else {
    Packets::SetTimerRangeHold(true);
    s_packetHold = true;
  }
}

// ---------------------------------------------------------------------------
//  Velocity
// ---------------------------------------------------------------------------
void UpdateVelocity(const Settings& s, bool tick) {
  static int s_lastHurt = 0;
  static int s_countdown = 0;
  static bool s_jumpOwned = false;
  static bool s_hasStore = false;
  static double s_stx = 0, s_sty = 0, s_stz = 0;
  if (!s.velocityEnabled || s.menuOpen) {
    if (s_jumpOwned) JNI::SetJumpKey(false);
    s_jumpOwned = false;
    s_lastHurt = 0;
    s_countdown = 0;
    s_hasStore = false;
    Packets::SetVelocityWatch(false, -1);
    return;
  }
  if (!tick) return;
  double mx = 0, my = 0, mz = 0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  const int hurt = JNI::GetHurtTime();

  // El JAR reacciona al S12PacketEntityVelocity; sin interceptor usamos el
  // contador getLastAttackerTime, que cambia en CADA golpe recibido (hurtTime
  // puede quedarse en 10 entre golpes consecutivos y perder el segundo).
  int ticks = 0, selfId = 0, selfHurt = 0, attackerTime = 0;
  bool hasAttacker = false, attackerPlayer = false, attackerSwinging = false;
  bool attackerHurt = false, attackerWeapon = false, attackerSprint = false, attackerBlock = false;
  double d3 = 0;
  const bool haveAttack = JNI::GetAttackInfo(
      ticks, selfId, selfHurt, attackerTime, hasAttacker, attackerPlayer, d3,
      attackerSwinging, attackerHurt, attackerWeapon, attackerSprint, attackerBlock);
  // El motor de paquetes observa S12/S27 propios y S08 (posicion/rotacion
  // forzada) mientras el modulo esta activo; sin observacion cae al contador
  // getLastAttackerTime, que es la unica senal disponible sin interceptor.
  Packets::SetVelocityWatch(true, haveAttack ? selfId : -1);
  bool fresh = hurt > s_lastHurt || (haveAttack && ticks == attackerTime);
  s_lastHurt = hurt;

  const bool forwardOk = !GetBool("velocity", "require_forward") || [&] {
    float f = 0, st = 0;
    return JNI::GetMoveInput(f, st) && f > 0.0f;
  }();
  const bool mouseOk = !GetBool("velocity", "require_mouse") || LeftDown();
  const bool weaponOk = !GetBool("velocity", "require_weapon") || WeaponAllowed(s);
  const bool targetOk = !GetBool("velocity", "require_target") || JNI::IsLookingAtEntity();
  const bool eligible = forwardOk && mouseOk && weaponOk && targetOk;
  const int mode = GetChoice("velocity", "mode");
  // S12 dirigido a nosotros o S27 con empuje horizontal fuerte. El motor solo
  // observa los paquetes que el pipeline deja pasar (nunca los modifica).
  fresh = Packets::ConsumeStrongKnockback() || fresh;

  if (mode == 3) {
    // "Ignore / delayed": el JAR guarda el motion en el evento PRE_TICK
    // (storedPending) y en el tick restaura el horizontal si `eligible` y el
    // sorteo de `ignore_chance` pasan. No se exige golpe nuevo: ignora el
    // knockback en TODOS los ticks. Un S08 (teleport/posicion forzada) cancela
    // la restauracion de ese tick (resetPending), pero el store sigue vivo.
    const bool haveStore = s_hasStore;
    const bool resetSeen = Packets::ConsumeOwnVelocitySeen();
    if (haveStore && !resetSeen && eligible) {
      const float chance = Get("velocity", "ignore_chance");
      // Slinky: `ch > 99` es siempre; si no, se sortea con probabilidad ch%.
      if (chance > 99.0f || Random::Float(0.0f, 100.0f) <= chance) {
        const int vert = GetChoice("velocity", "ignore_vertical");
        const double restoreY =
            (vert == 2 || (vert == 1 && !JNI::IsOnGround())) ? s_sty : my;
        JNI::SetMotion(s_stx, restoreY, s_stz);
        JNI::GetMotion(mx, my, mz);  // leer el motion restaurado
      }
    }
    // Equivale a PRE_TICK: el motion de entrada de este tick sera el que se
    // restaure en el siguiente.
    s_stx = mx;
    s_sty = my;
    s_stz = mz;
    s_hasStore = true;
    return;
  }

  if (mode == 1) {
    if (s_jumpOwned) {
      JNI::SetJumpKey(false);
      s_jumpOwned = false;
      return;
    }
    if (!fresh || !eligible) return;
    const float chance = Get("velocity", "jump_chance");
    if (chance <= 99.0f && Random::Float(0.0f, 100.0f) > chance) return;
    if (GetBool("velocity", "require_sprinting_jump") && !JNI::IsSprinting()) return;
    if (!JNI::IsOnGround() || my <= 0.0) return;
    JNI::SetJumpKey(true);
    s_jumpOwned = true;
    return;
  }

  if (mode == 2) {
    if (!fresh) return;
    if (GetBool("velocity", "require_forward")) {
      float f = 0, st = 0;
      if (!JNI::GetMoveInput(f, st) || f <= 0.0f) return;
    }
    if (GetBool("velocity", "require_weapon") && !WeaponAllowed(s)) return;
    if (!GetBool("velocity", "reduce_multiple_per_tick")) {
      static int s_lastReducedHurt = -1;
      if (s_lastReducedHurt == hurt) return;
      s_lastReducedHurt = hurt;
    }
    JNI::SetMotion(mx * 0.6, my, mz * 0.6);
    return;
  }

  if (s_countdown > 0) {
    if (--s_countdown == 0) JNI::SetMotion(mx * Get("velocity", "reduce_amount"), my,
                                           mz * Get("velocity", "reduce_amount"));
    return;
  }
  if (!fresh || !eligible) return;
  const float chance = Get("velocity", "reduce_chance");
  if (chance <= 99.0f && Random::Float(0.0f, 100.0f) > chance) return;
  const double len = std::sqrt(mx * mx + mz * mz);
  if (len <= 0.0) return;
  double px = 0, py = 0, pz = 0;
  float yaw = 0, pitch = 0;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const double angle = (double)yaw * -3.141592653589793 / 180.0 + -3.141592653589793;
  const double projection = (std::sin(angle) * mx + std::cos(angle) * mz) / len;
  const double limit = Get("velocity", "fov");
  const double acosArg = (std::max)(-1.0, (std::min)(1.0, projection));
  if (limit < std::acos(acosArg)) return;
  const int delay = (int)std::lround(Get("velocity", "reduce_delay"));
  if (delay <= 0) {
    JNI::SetMotion(mx * Get("velocity", "reduce_amount"), my,
                   mz * Get("velocity", "reduce_amount"));
  } else {
    s_countdown = delay;
  }
}

// ---------------------------------------------------------------------------
//  Ghost Hand: cede el bloque al bloque de detras (anula entityHit del tick)
//  segun los filtros de item/raton del JAR.
// ---------------------------------------------------------------------------
const char* GhostHandItemGate(const JNI::ItemInfo& item) {
  if (item.empty) return "allow_using_fists";
  switch (item.itemId) {
    case 30:
      return "allow_using_cobweb";
    case 256: case 257: case 258: case 269: case 270: case 271:
    case 273: case 274: case 275: case 277: case 278: case 279:
    case 284: case 285: case 286: case 359:
      return "allow_using_tools";
    case 259:
      return "allow_using_fns";
    case 267: case 268: case 272: case 276: case 283:
      return "allow_using_sword";
    case 325: case 326: case 327:
      return "allow_using_buckets";
    default:
      return "allow_using_other";
  }
}

void UpdateGhostHand(const Settings& s) {
  if (!s.ghostHandEnabled || s.menuOpen) return;
  if (GetBool("ghosthand", "require_mouse_pressed") && !LeftDown()) return;
  JNI::ItemInfo held{};
  if (!JNI::GetHeldItem(held)) held.empty = true;
  if (!GetBool("ghosthand", GhostHandItemGate(held))) return;
  // Slinky consulta los flags de la entidad bajo la mira: los no-jugadores usan
  // "non_players"; para jugadores Bots gana sobre Friendlies, y si no, Enemies.
  bool isPlayer = false, isBot = false, isFriendly = false;
  if (!JNI::GetLookedEntityFlags(isPlayer, isBot, isFriendly)) return;
  const char* gate = !isPlayer ? "non_players"
                     : isBot ? "bots"
                     : isFriendly ? "friendlies" : "enemies";
  if (!GetBool("ghosthand", gate)) return;
  // El JAR hace que el ray-trace atraviese la entidad y alcance el bloque:
  // aqui se anula entityHit del tick (mismo efecto sobre la colocacion).
  JNI::SuppressEntityHit();
}

// ---------------------------------------------------------------------------
//  No Item Release: descarta el C07 de soltar el item (estado use/release del
//  JAR replicado en PacketEngine; el motor ve C08 y C07 reales del pipeline).
// ---------------------------------------------------------------------------
void UpdateNoItemRelease(const Settings& s) {
  const bool enabled = s.noItemReleaseEnabled && !s.menuOpen;
  Packets::SetNoItemRelease(enabled,
                            enabled ? GetChoice("noitemrelease", "mode") : 0);
}

bool ModuleEnabled(const Settings& s, const char* id) {
  if (std::strcmp(id, "aimassist") == 0) return s.aimAssistEnabled;
  if (std::strcmp(id, "autoblock") == 0) return s.autoBlockEnabled;
  if (std::strcmp(id, "autoclicker") == 0) return s.slinkyAutoClickerEnabled;
  if (std::strcmp(id, "autoweapon") == 0) return s.autoWeaponEnabled;
  if (std::strcmp(id, "backtrack") == 0) return s.backtrackEnabled;
  if (std::strcmp(id, "criticals") == 0) return s.criticalsModEnabled;
  if (std::strcmp(id, "hitselect") == 0) return s.hitSelectEnabled;
  if (std::strcmp(id, "hitboxes") == 0) return s.hitboxesEnabled;
  if (std::strcmp(id, "knockbackdelay") == 0) return s.kbDelayEnabled;
  if (std::strcmp(id, "knockbackdisplace") == 0) return s.displaceEnabled;
  if (std::strcmp(id, "lagrange") == 0) return s.lagRangeEnabled;
  if (std::strcmp(id, "piercing") == 0) return s.piercingEnabled;
  if (std::strcmp(id, "reach") == 0) return s.reachEnabled;
  if (std::strcmp(id, "sprintreset") == 0) return s.sprintResetEnabled;
  if (std::strcmp(id, "timerrange") == 0) return s.slinkyTimerRangeEnabled;
  if (std::strcmp(id, "velocity") == 0) return s.velocityEnabled;
  if (std::strcmp(id, "weapons") == 0) return s.slinkyWeaponsEnabled;
  if (std::strcmp(id, "ghosthand") == 0) return s.ghostHandEnabled;
  if (std::strcmp(id, "noitemrelease") == 0) return s.noItemReleaseEnabled;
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
  const ModuleDef* mod = FindModule(id);
  return mod ? mod->label : "";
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
    if (std::strcmp(kOptions[i].module, module) == 0) {
      if (!first) first = &kOptions[i];
      ++count;
    } else if (first) {
      break;
    }
  }
  return first;
}

float Get(const OptionDef& o) {
  EnsureInit();
  const std::string key = MakeKey(o.module, o.key);
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_values.find(key);
  return it == g_values.end() ? o.def : it->second;
}

float Get(const char* module, const char* key) { return GetFloat(module, key); }

bool GetBool(const OptionDef& o) { return Get(o) >= 0.5f; }
int GetChoice(const OptionDef& o) { return (int)std::lround(Get(o)); }

void Set(const OptionDef& o, float v) {
  EnsureInit();
  const std::string key = MakeKey(o.module, o.key);
  std::lock_guard<std::mutex> lock(g_mutex);
  g_values[key] = ClampValue(o, v);
}

void SetValue(const char* module, const char* key, float v) {
  EnsureInit();
  const std::string full = MakeKey(module, key);
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_index.find(full);
  if (it != g_index.end()) g_values[full] = ClampValue(kOptions[it->second], v);
}

float GetFloat(const char* module, const char* key) {
  EnsureInit();
  const std::string full = MakeKey(module, key);
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_index.find(full);
  if (it == g_index.end()) return 0.0f;
  auto v = g_values.find(full);
  return v == g_values.end() ? kOptions[it->second].def : v->second;
}

bool GetBool(const char* module, const char* key) {
  return GetFloat(module, key) >= 0.5f;
}

int GetChoice(const char* module, const char* key) {
  return (int)std::lround(GetFloat(module, key));
}

void GetColor(const OptionDef& o, float out[3]) {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_colors.find(MakeKey(o.module, o.key));
  if (it == g_colors.end()) {
    out[0] = out[1] = out[2] = 1.0f;
    return;
  }
  out[0] = it->second[0];
  out[1] = it->second[1];
  out[2] = it->second[2];
}

void GetColor(const char* module, const char* key, float out[3]) {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_colors.find(MakeKey(module, key));
  if (it == g_colors.end()) {
    out[0] = out[1] = out[2] = 1.0f;
    return;
  }
  out[0] = it->second[0];
  out[1] = it->second[1];
  out[2] = it->second[2];
}

void SetColor(const OptionDef& o, const float in[3]) {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  auto& c = g_colors[MakeKey(o.module, o.key)];
  c = {std::clamp(in[0], 0.0f, 1.0f), std::clamp(in[1], 0.0f, 1.0f),
       std::clamp(in[2], 0.0f, 1.0f)};
}

void SetColor(const char* module, const char* key, const float in[3]) {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  auto& c = g_colors[MakeKey(module, key)];
  c = {std::clamp(in[0], 0.0f, 1.0f), std::clamp(in[1], 0.0f, 1.0f),
       std::clamp(in[2], 0.0f, 1.0f)};
}

const char* const* Choices(const OptionDef& o, int& count) {
  EnsureInit();
  const int index = (int)(&o - kOptions);
  if (index < 0 || index >= kOptionCount || g_choices[index].empty()) {
    count = 0;
    return nullptr;
  }
  count = (int)g_choices[index].size();
  return g_choices[index].data();
}

std::string Serialize() {
  EnsureInit();
  std::ostringstream out;
  out.setf(std::ios::fixed);
  out.precision(4);
  std::lock_guard<std::mutex> lock(g_mutex);
  for (int i = 0; i < kOptionCount; ++i) {
    const OptionDef& o = kOptions[i];
    const std::string key = MakeKey(o.module, o.key);
    if (o.type == OptType::Color) {
      auto it = g_colors.find(key);
      const float r = it == g_colors.end() ? 1.0f : it->second[0];
      const float g = it == g_colors.end() ? 1.0f : it->second[1];
      const float b = it == g_colors.end() ? 1.0f : it->second[2];
      out << key << ".r=" << r << ';';
      out << key << ".g=" << g << ';';
      out << key << ".b=" << b << ';';
      continue;
    }
    auto it = g_values.find(key);
    out << key << '=' << (it == g_values.end() ? o.def : it->second) << ';';
  }
  return out.str();
}

void Load(const std::string& cfg) {
  EnsureInit();
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (int i = 0; i < kOptionCount; ++i) {
      if (kOptions[i].type != OptType::Color) {
        g_values[MakeKey(kOptions[i].module, kOptions[i].key)] = kOptions[i].def;
      }
    }
    for (int i = 0; i < kColorCount; ++i) {
      const ColorDefault& c = kColorDefaults[i];
      g_colors[MakeKey(c.module, c.key)] = {c.r, c.g, c.b};
    }
  }
  size_t pos = 0;
  while (pos < cfg.size()) {
    size_t end = cfg.find(';', pos);
    if (end == std::string::npos) end = cfg.size();
    const std::string token = cfg.substr(pos, end - pos);
    pos = end + 1;
    const size_t eq = token.find('=');
    if (eq == std::string::npos || eq == 0) continue;
    const std::string key = token.substr(0, eq);
    const std::string value = token.substr(eq + 1);
    std::lock_guard<std::mutex> lock(g_mutex);
    const size_t dot = key.rfind('.');
    if (dot != std::string::npos && dot + 1 < key.size() &&
        (key[dot + 1] == 'r' || key[dot + 1] == 'g' || key[dot + 1] == 'b') &&
        g_colors.find(key.substr(0, dot)) != g_colors.end()) {
      char* stop = nullptr;
      const float v = std::strtof(value.c_str(), &stop);
      if (stop == value.c_str()) continue;
      auto& c = g_colors[key.substr(0, dot)];
      c[key[dot + 1] == 'r' ? 0 : (key[dot + 1] == 'g' ? 1 : 2)] =
          std::clamp(v, 0.0f, 1.0f);
      continue;
    }
    auto it = g_index.find(key);
    if (it == g_index.end()) continue;
    char* stop = nullptr;
    const float v = std::strtof(value.c_str(), &stop);
    if (stop == value.c_str()) continue;
    g_values[key] = ClampValue(kOptions[it->second], v);
  }
}

void Reset() {
  EnsureInit();
  std::lock_guard<std::mutex> lock(g_mutex);
  for (int i = 0; i < kOptionCount; ++i) {
    if (kOptions[i].type != OptType::Color) {
      g_values[MakeKey(kOptions[i].module, kOptions[i].key)] = kOptions[i].def;
    }
  }
  for (int i = 0; i < kColorCount; ++i) {
    const ColorDefault& c = kColorDefaults[i];
    g_colors[MakeKey(c.module, c.key)] = {c.r, c.g, c.b};
  }
}

bool HoldingAllowedWeapon(const Settings& s) { return WeaponAllowed(s); }

bool IsEnabled(const Settings& s, const char* module) {
  return ModuleEnabled(s, module);
}

void Update(const Settings& s) {
  EnsureInit();
  const bool tick = NewGameTick();
  UpdateWeapons(s);
  UpdateAutoWeapon(s, tick);
  UpdateAimAssist(s);
  UpdateAutoBlock(s);
  UpdateAutoClicker(s, tick);
  UpdateBacktrack(s, tick);
  UpdateCriticals(s, tick);
  UpdateHitSelect(s, tick);
  UpdateHitboxes(s);
  UpdateKnockbackDelay(s, tick);
  UpdateLagRange(s, tick);
  UpdateKnockbackDisplace(s);
  UpdatePiercing(s);
  UpdateReach(s, tick);
  UpdateSprintReset(s, tick);
  UpdateTimerRange(s, tick);
  UpdateVelocity(s, tick);
  UpdateGhostHand(s);
  UpdateNoItemRelease(s);

  static bool s_prevAuto = false;
  static bool s_prevTimer = false;
  if (s_prevTimer && !s.slinkyTimerRangeEnabled) JNI::SetTimerSpeed(1.0f);
  if (s_prevAuto && !s.slinkyAutoClickerEnabled) InjectLeft(false);
  s_prevAuto = s.slinkyAutoClickerEnabled;
  s_prevTimer = s.slinkyTimerRangeEnabled;
}

}  // namespace SlinkyCombat
