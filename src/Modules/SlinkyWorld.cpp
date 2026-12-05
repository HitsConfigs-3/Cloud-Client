#include "Modules/SlinkyWorld.h"
#include "Modules/PlayerModules.h"
#include "Util/Config.h"
#include "Util/MouseInput.h"
#include "JNI_Bridge.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace SlinkyWorld {
namespace {

#include "Modules/SlinkyWorldOptions.inc"

const ModuleDef kModules[] = {
    {"safewalk", "Safe Walk"},
    {"itemusefix", "Item Use Fix"},
    {"autotool", "Auto Tool"},
    {"fastmine", "Fast Mine"},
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

bool CanRun(const Settings& s) {
  return !s.menuOpen && !JNI::IsInGui() && JNI::IsMinecraftFound();
}

// Safe Walk multiplica motion una vez por TICK (evento 0 del JAR); hacerlo por
// iteracion del hilo (500 Hz) eleva el factor a la decima y congela el movimiento.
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

// --- Safe Walk --------------------------------------------------------------
// Factor de movimiento en suelo cuando se cumplen las condiciones. Es el
// comportamiento del JAR (multiplicar motionX/Z), no el auto-sneak historico.
void UpdateSafewalk(const Settings& s, bool tick) {
  if (!s.safewalkEnabled || !CanRun(s) || !tick) return;
  if (!JNI::IsOnGround()) return;
  float forward = 0.0f, sideways = 0.0f;
  if (!JNI::GetMoveInput(forward, sideways)) return;
  if (forward == 0.0f && sideways == 0.0f) return;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  if (GetBool("safewalk", "require_looking_down") && pitch < 65.0f) return;
  if (GetBool("safewalk", "require_not_forward") && forward > 0.0f) return;
  if (GetBool("safewalk", "require_holding_blocks") && !JNI::IsHoldingBlock()) return;
  const float factor = Get("safewalk", "motion_multiplier");
  if (factor == 1.0f) return;
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return;
  JNI::SetMotion(mx * factor, my, mz * factor);
}

// --- Auto Tool --------------------------------------------------------------
// Port 1:1 de auto_tool_on_inventory_tick: al minar un bloque cambia al mejor
// slot del hotbar por getStrVsBlock (>1.0, empates conservan el slot actual),
// con retardo de activacion y restauracion opcional del slot original.
void UpdateAutoTool(const Settings& s, bool tick) {
  static int s_activation = 0;    // auto_tool_activation_countdown
  static int s_switchBack = -1;   // auto_tool_slot_switch_back
  static int s_switched = -1;     // auto_tool_slot_we_switched

  auto restore = [&]() {
    if (s_switchBack != -1) {
      JNI::SetCurrentItemIndex(s_switchBack);
      s_switchBack = -1;
    }
  };

  if (!s.autoToolEnabled) {
    restore();
    s_activation = 0;
    s_switched = -1;
    return;
  }
  if (!CanRun(s) || !tick) return;

  const int slot = JNI::GetCurrentItemIndex();
  if (slot < 0) return;

  // El usuario cambio de slot a mano: se descarta la restauracion pendiente.
  if (s_switchBack != -1 && s_switched != slot) {
    s_switchBack = -1;
    restore();
    return;
  }

  bool ok = true;
  if (s_switchBack == -1) {
    // Clase del item en mano -> allow_using_<clase> por ID crudo, como el JAR.
    JNI::ItemInfo item{};
    const bool haveItem = JNI::GetHeldItem(item) && !item.empty;
    bool allow;
    if (!haveItem) {
      allow = GetBool("autotool", "allow_using_fists");
    } else {
      switch (item.itemId - 0x100) {
        case 0x0: case 0x1: case 0x2: case 0xd: case 0xe: case 0xf: case 0x11:
        case 0x12: case 0x13: case 0x15: case 0x16: case 0x17: case 0x1c:
        case 0x1d: case 0x1e: case 0x67:
          allow = GetBool("autotool", "allow_using_tools"); break;
        case 0xb: case 0xc: case 0x10: case 0x14: case 0x1b:
          allow = GetBool("autotool", "allow_using_sword"); break;
        default:
          allow = GetBool("autotool", "allow_using_other"); break;
      }
    }
    if (!allow) ok = false;
  }

  int bx = 0, by = 0, bz = 0;
  std::string bname;
  bool isBlock = false;
  if (ok && JNI::IsUsingItem()) ok = false;
  if (ok && !MouseInput::LeftDown()) ok = false;
  if (ok && GetBool("autotool", "require_sneak") && !JNI::IsSneaking()) ok = false;
  if (ok && (!JNI::GetTargetBlock(bx, by, bz, bname, isBlock) || !isBlock)) ok = false;
  // restrict_allowed_blocks no se aplica: el catalogo del port no expone el set
  // de bloques permitidos del JAR; se deja fail-open en vez de bloquear todo.

  if (!ok) {
    s_activation = (int)Get("autotool", "activation_time");
    restore();
    return;
  }
  if (s_activation > 0) {
    s_activation -= 1;
    restore();
    return;
  }

  int best = slot;
  float bestv = 1.0f;
  for (int i = 0; i < 9; ++i) {
    const int cand = (slot + i) % 9;
    JNI::ItemInfo info{};
    if (!JNI::GetHotbarItem(cand, info) || info.empty) continue;
    const float score = JNI::GetToolScoreVs(cand);
    if (score > bestv) best = cand;
    if (score > bestv) bestv = score;
  }
  if (best == slot) return;
  JNI::SetCurrentItemIndex(best);
  s_switched = best;
  if (s_switchBack == -1 && GetBool("autotool", "switch_back")) s_switchBack = slot;
}

// --- Fast Mine --------------------------------------------------------------
// Ajusta blockHitDelay (limite + decremento) y acelera curBlockDamageMP con la
// formula acceleratedProgress del JAR.
void UpdateFastMine(const Settings& s, bool tick) {
  static int lastDelay = 0;
  static float savedProgress = 0.0f;
  if (!s.fastBreakEnabled || !CanRun(s)) {
    lastDelay = 0;
    savedProgress = 0.0f;
    return;
  }
  if (!tick) return;
  if (!JNI::IsHittingBlock()) {
    lastDelay = 0;
    savedProgress = 0.0f;
    return;
  }
  int before = 0;
  if (!JNI::GetBlockDelay(before)) return;
  const float limit = Get("fastmine", "break_delay");
  const bool decr = GetBool("fastmine", "decr_block_hit_delay");
  int after = before;
  if ((float)before > limit) after = (int)limit;
  else if (before > 0 && decr && before == lastDelay) after = before - 1;
  if (after != before) JNI::SetBlockDelay(after);
  lastDelay = before;

  // El JAR acelera UNA vez al empezar cada bloque (savedProgress == 0), no en
  // bucle: repetirlo por iteracion llevaba curBlockDamageMP a 1 al instante.
  float progress = 0.0f;
  if (!JNI::GetBlockDamage(progress)) return;
  const float speed = Get("fastmine", "speed");
  if (progress != 0.0f && savedProgress == 0.0f && speed > 1.0f) {
    const float first = std::ceil(1.0f / progress);
    const float second = std::ceil(1.0f / speed / progress);
    const float steps = first - second + 1.0f;
    JNI::SetBlockDamage((std::min)(1.0f, steps * progress));
  }
  savedProgress = progress;
}

// --- Item Use Fix -----------------------------------------------------------
void UpdateItemUseFix(const Settings&) {
  // El JAR guarda playerController.isHittingBlock al soltar la interaccion y lo
  // restaura tras el golpe. Sin setter de isHittingBlock en el bridge queda como
  // toggle sin efecto (sin opciones en el catalogo Slinky).
}

bool ModuleEnabled(const Settings& s, const char* id) {
  if (std::strcmp(id, "safewalk") == 0) return s.safewalkEnabled;
  if (std::strcmp(id, "itemusefix") == 0) return s.itemUseFixEnabled;
  if (std::strcmp(id, "autotool") == 0) return s.autoToolEnabled;
  if (std::strcmp(id, "fastmine") == 0) return s.fastBreakEnabled;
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
  UpdateSafewalk(s, tick);
  UpdateItemUseFix(s);
  UpdateAutoTool(s, tick);
  UpdateFastMine(s, tick);
}

}  // namespace SlinkyWorld