#include "Modules/SlinkyMovement.h"
#include "Modules/SlinkyCombat.h"
#include "Util/Config.h"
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

namespace SlinkyMovement {
namespace {

#include "Modules/SlinkyMovementOptions.inc"

const ModuleDef kModules[] = {
    {"fastaccel", "Fast Accel"},
    {"instantstop", "Instant Stop"},
    {"invwalk", "Inv Walk"},
    {"keepsprint", "Keep Sprint"},
    {"nojumpdelay", "No Jump Delay"},
    {"noslow", "No Slow"},
    {"nullmove", "Null Move"},
    {"speed", "Speed"},
    {"sprint", "Sprint"},
    {"strafe", "Strafe"},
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

// Los modulos que ESCALAN motion/input deben aplicarse una sola vez por tick:
// el hilo corre a ~500 Hz y multiplicar por iteracion dispara la velocidad.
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

// --- Fast Accel -------------------------------------------------------------
double FastAccelLimit(float sideways, float forward, float factor, bool sprintJump) {
  const double length = std::sqrt((double)sideways * sideways +
                                  (double)forward * forward);
  const double denominator = (!(length >= 1.0) ? 1.0 : length);
  const double scale = (double)factor / denominator;
  const double x = (double)sideways * scale;
  const double z = (double)forward * scale;
  const double step = std::sqrt(x * x + z * z);
  double limit = step;
  for (int i = 0; i < 19; ++i) limit = limit * 0.546 + step;
  if (sprintJump) limit += 0.2;
  return limit;
}

void UpdateFastAccel(const Settings& s, bool tick) {
  if (!s.slinkyFastAccelEnabled || !CanRun(s)) return;
  if (!tick) return;
  float forward = 0.0f, sideways = 0.0f;
  if (!JNI::GetMoveInput(forward, sideways)) return;
  if (forward == 0.0f && sideways == 0.0f) return;
  if (GetBool("fastaccel", "require_weapon") &&
      !SlinkyCombat::HoldingAllowedWeapon(s)) return;
  if (GetBool("fastaccel", "require_not_damaged") && JNI::GetHurtTime() > 0) return;

  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  const double speed = std::sqrt(mx * mx + mz * mz);
  if (speed <= 0.0 || !JNI::IsOnGround()) return;

  const int jumpPhys = JNI::BoundKeyPhysicalState("keyBindJump", "field_74314_A");
  const bool jump = jumpPhys == 1;
  // Slinky usa `hook->speed`, el factor de movimiento a pie (~0.1) que el juego
  // pasa a moveFlying, no un 0.98 fijo (que dejaba el limite ~10x alto y el
  // modulo sin efecto).
  float moveSpeed = JNI::GetLandMovementFactor();
  if (moveSpeed <= 0.0f) moveSpeed = 0.1f;
  const double limit = FastAccelLimit(sideways, forward, moveSpeed,
                                      jump && JNI::IsSprinting());
  if (speed > limit) return;
  const double accelerated =
      speed + (limit - speed) * (double)Get("fastaccel", "acceleration");
  JNI::SetMotion(mx / speed * accelerated, my, mz / speed * accelerated);
}

// --- Instant Stop -----------------------------------------------------------
int StopChoose(double origin, double right, double straight, double left) {
  double minimum = (std::min)(right, origin);
  int index = origin > right ? -1 : 999;
  const double previous = minimum;
  minimum = (std::min)(straight, previous);
  if (previous > straight) index = 0;
  if (minimum > left) index = 1;
  return index;
}

void RestorePhysicalKey(const char* mcpField, const char* srgField,
                        bool (*setter)(bool)) {
  const int state = JNI::BoundKeyPhysicalState(mcpField, srgField);
  if (state >= 0) setter(state == 1);
}

void RestoreStopKeys() {
  RestorePhysicalKey("keyBindBack", "field_74368_y", &JNI::SetBackKey);
  RestorePhysicalKey("keyBindLeft", "field_74370_x", &JNI::SetLeftKey);
  RestorePhysicalKey("keyBindRight", "field_74366_z", &JNI::SetRightKey);
}

void RestoreMoveKeys() {
  RestorePhysicalKey("keyBindForward", "field_74351_w", &JNI::SetForwardKey);
  RestorePhysicalKey("keyBindBack", "field_74368_y", &JNI::SetBackKey);
  RestorePhysicalKey("keyBindLeft", "field_74370_x", &JNI::SetLeftKey);
  RestorePhysicalKey("keyBindRight", "field_74366_z", &JNI::SetRightKey);
}

void StopMovement(double yaw, float forward, float sideways, float speed,
                  double& outX, double& outZ) {
  const float f = forward * 0.98f;
  const float s = sideways * 0.98f;
  const float squared = s * s + f * f;
  if (1.0e-4f > squared) {
    outX = outZ = 0.0;
    return;
  }
  // Slinky: horizontal_motion escala por `speed * 1.0` (no 0.6); el impulso
  // contrario era un 40% mas debil y apenas frenaba.
  float scale = speed;
  const float length = (std::max)(1.0f, std::sqrt(squared));
  scale /= length;
  const float ss = s * scale;
  const float ff = f * scale;
  const float angle = (float)((double)yaw * 3.141592653589793 / 180.0);
  const float sine = std::sin(angle);
  const float cosine = std::cos(angle);
  outX = (double)(ss * cosine - ff * sine);
  outZ = (double)(ff * cosine + ss * sine);
}

void UpdateInstantStop(const Settings& s) {
  static int phase = 0;
  static ULONGLONG restoreAt = 0;

  const ULONGLONG now = GetTickCount64();
  if (phase == 2 && now >= restoreAt) {
    RestoreStopKeys();
    phase = 0;
  }
  if (!s.fastStopEnabled || !CanRun(s)) {
    if (phase == 2) RestoreStopKeys();
    phase = 0;
    return;
  }

  float forward = 0.0f, sideways = 0.0f;
  if (!JNI::GetMoveInput(forward, sideways)) return;
  const bool pressing = forward > 0.0f;
  if (phase != 1 && phase != 2) {
    if (pressing) phase = 1;
    return;
  }
  if (phase != 1 || pressing || !JNI::IsOnGround()) return;

  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  float speed = 0.1f;
  if (JNI::IsSprinting()) speed /= 1.3f;
  double move[3] = {0.0, 0.0, 0.0};
  double scores[3] = {0.0, 0.0, 0.0};
  for (int i = 0; i < 3; ++i) {
    StopMovement(yaw, -1.0f, (float)(i - 1), speed, move[0], move[1]);
    const double sumX = mx + move[0];
    const double sumZ = move[1] + mz;
    scores[i] = sumX * sumX + sumZ * sumZ;
  }
  const int direction = StopChoose(mx * mx + mz * mz, scores[0], scores[1], scores[2]);
  phase = 0;
  if (direction == 999) return;
  JNI::SetBackKey(true);
  JNI::SetLeftKey(direction == 1);
  JNI::SetRightKey(direction == -1);
  phase = 2;
  restoreAt = now + 45;
}

// --- Inv Walk ---------------------------------------------------------------
bool InvScreenAllowed() {
  const char* cls = JNI::ScreenClass();
  if (!cls) return false;
  const std::string c = cls;
  return c.find("GuiInventory") != std::string::npos ||
         c.find("GuiContainer") != std::string::npos ||
         c.find("GuiChest") != std::string::npos ||
         c.find("GuiFurnace") != std::string::npos ||
         c.find("GuiDispenser") != std::string::npos ||
         c.find("GuiHopper") != std::string::npos ||
         c.find("GuiBrewing") != std::string::npos;
}

void SyncInvWalkKeys() {
  const int w = JNI::BoundKeyPhysicalState("keyBindForward", "field_74351_w");
  const int b = JNI::BoundKeyPhysicalState("keyBindBack", "field_74368_y");
  const int l = JNI::BoundKeyPhysicalState("keyBindLeft", "field_74370_x");
  const int r = JNI::BoundKeyPhysicalState("keyBindRight", "field_74366_z");
  const int j = JNI::BoundKeyPhysicalState("keyBindJump", "field_74314_A");
  if (w >= 0) JNI::SetForwardKey(w == 1);
  if (b >= 0) JNI::SetBackKey(b == 1);
  if (l >= 0) JNI::SetLeftKey(l == 1);
  if (r >= 0) JNI::SetRightKey(r == 1);
  if (j >= 0) JNI::SetJumpKey(j == 1);
}

void UpdateInvWalk(const Settings& s) {
  static bool synced = false;
  if (!s.invWalkEnabled || s.menuOpen || !JNI::IsInGui() || !InvScreenAllowed()) {
    if (synced) {
      SyncInvWalkKeys();
      synced = false;
    }
    return;
  }
  SyncInvWalkKeys();
  synced = true;
  // Slinky cancels packets/inventory interactions for Vanilla/Spoof mode and
  // pauses movement after clicks. Sin pipeline de paquetes se conserva el
  // movimiento con GUI, que es el efecto principal del modulo.
}

// --- Keep Sprint ------------------------------------------------------------
void UpdateKeepSprint(const Settings& s) {
  static int prevHurt = 0;
  static bool pending = false;
  static double sx = 0.0, sy = 0.0, sz = 0.0;

  if (!s.keepSprintEnabled || s.menuOpen || JNI::IsInGui()) {
    prevHurt = 0;
    pending = false;
    return;
  }
  if (pending) {
    if (!GetBool("keepsprint", "require_on_ground") || JNI::IsOnGround()) {
      JNI::SetMotion(sx, sy, sz);
      JNI::SetSprinting(true);
    }
    pending = false;
  }
  if (!GetBool("keepsprint", "require_on_ground") || JNI::IsOnGround()) {
    double tx = 0.0, ty = 0.0, tz = 0.0;
    int hurt = 0;
    const bool hasTarget = JNI::GetBestTarget(tx, ty, tz, 4.5f, 180.0f);
    if (hasTarget && JNI::GetTargetHurtTime(4.5f, hurt)) {
      const bool hit = hurt > 0 && prevHurt == 0;
      prevHurt = hurt;
      if (!hit) return;
      if (!JNI::IsSprinting()) return;
      if (GetFloat("keepsprint", "chance") <
          Random::Float(0.0f, 1.0f)) return;
      if (GetBool("keepsprint", "allow_reduce") && JNI::GetHurtTime() > 0) return;
      double mx = 0.0, my = 0.0, mz = 0.0;
      if (!JNI::GetMotion(mx, my, mz)) return;
      const float mult = Get("keepsprint", "motion_mult");
      sx = mx * mult;
      sy = my;
      sz = mz * mult;
      pending = true;
    } else {
      prevHurt = 0;
    }
  }
}

// --- No Jump Delay / No Slow ------------------------------------------------
void UpdateNoJumpDelay(const Settings& s) {
  if (!s.noJumpDelayEnabled || s.menuOpen || !JNI::IsMinecraftFound()) return;
  JNI::ClearJumpTicks();
}

void UpdateNoSlow(const Settings& s, bool tick) {
  if (!s.noSlowEnabled || s.menuOpen || !JNI::IsUsingItem()) return;
  if (!tick) return;
  JNI::ItemInfo held{};
  if (!JNI::GetHeldItem(held) || held.empty) return;
  const char* group = "mult_consumables";
  if (held.isSword) group = "mult_sword";
  else if (held.isBow) group = "mult_bow";
  const float retained = Get("noslow", group);
  const float mult = retained / 0.2f;
  if (mult <= 1.01f) return;
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  JNI::SetMotion(mx * mult, my, mz * mult);
}

// --- Null Move --------------------------------------------------------------
void UpdateNullMove(const Settings& s) {
  static bool enabledLast = false;
  static bool lastW = false, lastS = false, lastA = false, lastD = false;
  static ULONGLONG tW = 0, tS = 0, tA = 0, tD = 0;

  if (!s.slinkyNullMoveEnabled || !CanRun(s)) {
    if (enabledLast) RestoreMoveKeys();
    enabledLast = false;
    return;
  }
  enabledLast = true;

  const int w = JNI::BoundKeyPhysicalState("keyBindForward", "field_74351_w");
  const int b = JNI::BoundKeyPhysicalState("keyBindBack", "field_74368_y");
  const int l = JNI::BoundKeyPhysicalState("keyBindLeft", "field_74370_x");
  const int r = JNI::BoundKeyPhysicalState("keyBindRight", "field_74366_z");
  if (w < 0 || b < 0 || l < 0 || r < 0) return;
  const bool kW = w == 1, kS = b == 1, kA = l == 1, kD = r == 1;
  const ULONGLONG now = GetTickCount64();
  if (kW && !lastW) tW = now;
  if (kS && !lastS) tS = now;
  if (kA && !lastA) tA = now;
  if (kD && !lastD) tD = now;
  lastW = kW; lastS = kS; lastA = kA; lastD = kD;

  const bool forward = kW && (!kS || tW >= tS);
  const bool back = kS && (!kW || tS > tW);
  const bool left = kA && (!kD || tA >= tD);
  const bool right = kD && (!kA || tD > tA);
  JNI::SetForwardKey(forward);
  JNI::SetBackKey(back);
  JNI::SetLeftKey(left);
  JNI::SetRightKey(right);
}

// --- Sprint -----------------------------------------------------------------
void UpdateSprint(const Settings& s) {
  static bool pressed = false;
  static bool lastState = false;

  if (!s.sprintEnabled) {
    if (pressed) {
      const int phys = JNI::BoundKeyPhysicalState("keyBindSprint", "field_151444_V");
      JNI::SetSprintKey(phys == 1);
      pressed = false;
      lastState = false;
    }
    return;
  }
  if (s.menuOpen) return;

  const bool active = !JNI::IsInGui() || GetBool("sprint", "while_in_gui");
  JNI::SetSprintKey(active);
  pressed = active;
  if (!active) {
    if (lastState) JNI::SetSprinting(false);
    lastState = false;
    return;
  }
  if (JNI::IsSprinting()) JNI::SetSprinting(true);

  float forward = 0.0f, sideways = 0.0f;
  if (!JNI::GetMoveInput(forward, sideways)) return;
  if (forward == 0.0f && sideways == 0.0f) return;
  const bool usingItem = JNI::IsUsingItem();
  if (usingItem && !GetBool("sprint", "while_using_item")) return;
  if (forward < 0.0f && !GetBool("sprint", "while_backwards")) return;
  if (forward == 0.0f && sideways != 0.0f &&
      !GetBool("sprint", "while_sideways")) return;
  JNI::SetSprinting(true);
  lastState = true;
}

// --- Strafe -----------------------------------------------------------------
void UpdateStrafe(const Settings& s, bool tick) {
  if (!s.slinkyStrafeEnabled || !CanRun(s)) return;
  if (!tick) return;
  float forward = 0.0f, sideways = 0.0f;
  if (!JNI::GetMoveInput(forward, sideways)) return;
  if (forward == 0.0f && sideways == 0.0f) return;
  if (GetBool("strafe", "require_weapon") &&
      !SlinkyCombat::HoldingAllowedWeapon(s)) return;
  if ((float)JNI::GetHurtTime() > Get("strafe", "max_hurt_time")) return;

  const bool ground = JNI::IsOnGround();
  const int jumpPhys = JNI::BoundKeyPhysicalState("keyBindJump", "field_74314_A");
  const bool jump = jumpPhys == 1;
  const float amount = Get("strafe", ground
      ? (jump ? "strength_jump" : "strength_ground")
      : "strength_air");
  if (amount == 0.0f) return;

  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;

  double speed = std::sqrt(mx * mx + mz * mz);
  if (ground && jump && !JNI::IsSprinting()) speed += 0.2;
  double turn = sideways < 0.0f ? -1.0 : 0.0;
  if (sideways > 0.0f) turn = 1.0;
  double heading = (double)yaw;
  if (forward > 0.0f) {
    turn *= -45.0;
  } else if (forward < 0.0f) {
    heading += 180.0;
    turn *= 45.0;
  } else {
    turn *= -90.0;
  }
  const double radians = (turn + heading) * 3.141592653589793 / 180.0;
  const double nextX = mx + (-std::sin(radians) * speed - mx) * (double)amount;
  const double nextZ = mz + (std::cos(radians) * speed - mz) * (double)amount;
  JNI::SetMotion(nextX, my, nextZ);
}

// --- Speed ------------------------------------------------------------------
void UpdateSpeed(const Settings&) {
  // El modulo Speed del JAR solo declara/ordena sus opciones; no tiene handler
  // de evento propio. Se conserva la UI para que el port sea 1:1.
}

bool ModuleEnabled(const Settings& s, const char* id) {
  if (std::strcmp(id, "fastaccel") == 0) return s.slinkyFastAccelEnabled;
  if (std::strcmp(id, "instantstop") == 0) return s.fastStopEnabled;
  if (std::strcmp(id, "invwalk") == 0) return s.invWalkEnabled;
  if (std::strcmp(id, "keepsprint") == 0) return s.keepSprintEnabled;
  if (std::strcmp(id, "nojumpdelay") == 0) return s.noJumpDelayEnabled;
  if (std::strcmp(id, "noslow") == 0) return s.noSlowEnabled;
  if (std::strcmp(id, "nullmove") == 0) return s.slinkyNullMoveEnabled;
  if (std::strcmp(id, "speed") == 0) return s.speedEnabled;
  if (std::strcmp(id, "sprint") == 0) return s.sprintEnabled;
  if (std::strcmp(id, "strafe") == 0) return s.slinkyStrafeEnabled;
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
  const bool tick = NewGameTick();
  UpdateFastAccel(s, tick);
  UpdateInstantStop(s);
  UpdateInvWalk(s);
  UpdateKeepSprint(s);
  UpdateNoJumpDelay(s);
  UpdateNoSlow(s, tick);
  UpdateNullMove(s);
  UpdateSpeed(s);
  UpdateSprint(s);
  UpdateStrafe(s, tick);
}

}  // namespace SlinkyMovement
