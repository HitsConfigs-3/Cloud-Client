#include "Modules/SlinkyVisual.h"
#include "Modules/PlayerModules.h"
#include "Modules/VisualModules.h"
#include "Util/Config.h"
#include "JNI_Bridge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <windows.h>

namespace SlinkyVisual {
namespace {

#include "Modules/SlinkyVisualOptions.inc"

const ModuleDef kModules[] = {
    {"player_esp", "Player ESP"},
    {"chest_esp", "Chest ESP"},
    {"item_esp", "Item ESP"},
    {"block_esp", "Block ESP"},
    {"chams", "Chams"},
    {"name_tags", "NametagsV2"},
    {"trajectories", "Trajectories"},
    {"indicators", "Indicators"},
    {"freelook", "Free Look"},
    {"nohurtcam", "No Hurt Cam"},
    {"antidebuff", "Anti Debuff"},
    {"pointers", "Pointers"},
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

// --- Anti Debuff ------------------------------------------------------------
void UpdateAntiDebuff(const Settings& s) {
  if (!s.antiDebuffEnabled || s.menuOpen) return;
  std::vector<int> ids;
  if (!JNI::GetActivePotionIds(ids)) return;
  const bool blindness = GetBool("antidebuff", "blindness");
  const bool nausea = GetBool("antidebuff", "nausea");
  for (int id : ids) {
    if (blindness && id == 15) JNI::ClearPotionEffect(id);
    else if (nausea && id == 9) JNI::ClearPotionEffect(id);
  }
}

// --- Free Look (Slinky) -----------------------------------------------------
// Port de FreeLookModule. La camara se desacopla del cuerpo usando una entidad
// dummy como renderViewEntity: el cuerpo (rotationYaw/Pitch) queda congelado y
// los paquetes al servidor conservan esa rotacion, mientras la camara sigue al
// raton (deltas capturados por JNI::SetMouseCapture). Al desactivar se restaura
// la perspectiva y el cuerpo gira hacia la ultima camara, como en Slinky.
void UpdateFreeLook(const Settings& s) {
  static bool s_active = false;
  static int s_savedPerspective = 0;
  static float s_camYaw = 0.0f;
  static float s_camPitch = 0.0f;
  static float s_bodyYaw = 0.0f;
  static float s_bodyPitch = 0.0f;
  static ULONGLONG s_nextTry = 0;
  static int s_failures = 0;

  const bool want = s.freeLookEnabled && !s.menuOpen && !JNI::IsInGui();
  if (!want) {
    if (s_active) {
      JNI::EndFreeLookCamera();
      JNI::SetMouseCapture(false);
      JNI::SetThirdPersonView(s_savedPerspective);
      JNI::SetPlayerAngles(s_bodyYaw, s_bodyPitch);
      s_active = false;
    }
    s_failures = 0;
    s_nextTry = 0;
    return;
  }

  if (!s_active) {
    const ULONGLONG now = GetTickCount64();
    if (now < s_nextTry) return;
    JNI::ViewCamera cam;
    s_savedPerspective = JNI::GetViewCamera(cam) ? cam.thirdPersonView : 0;
    double px = 0.0, py = 0.0, pz = 0.0;
    float yaw = 0.0f, pitch = 0.0f;
    if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
    s_camYaw = yaw;
    s_camPitch = pitch;
    s_bodyYaw = yaw;
    s_bodyPitch = pitch;
    // Capturar antes de crear el dummy: el primer frame ya sale congelado.
    if (!JNI::SetMouseCapture(true)) {
      s_nextTry = now + 1000;
      return;
    }
    if (!JNI::BeginFreeLookCamera()) {
      JNI::SetMouseCapture(false);
      s_nextTry = now + 1000;
      return;
    }
    JNI::SetThirdPersonView(GetChoice("freelook", "target_perspective"));
    s_active = true;
    s_failures = 0;
  }

  // El cuerpo no debe rotar mientras la camara libre esta activa.
  JNI::SetPlayerAngles(s_bodyYaw, s_bodyPitch);

  int dx = 0, dy = 0;
  if (JNI::ConsumeMouseDelta(dx, dy)) {
    float sens = 0.5f;
    if (!JNI::GetSensitivity(sens)) sens = 0.5f;
    const float q = sens * 0.6f + 0.2f;
    const float quantum = q * q * q * 8.0f * 0.15f;
    s_camYaw += dx * quantum;
    s_camPitch -= dy * quantum;
    if (s_camPitch > 90.0f) s_camPitch = 90.0f;
    if (s_camPitch < -90.0f) s_camPitch = -90.0f;
    while (s_camYaw > 180.0f) s_camYaw -= 360.0f;
    while (s_camYaw < -180.0f) s_camYaw += 360.0f;
  }

  if (!JNI::UpdateFreeLookCamera(s_camYaw, s_camPitch)) {
    // Si el jugador/mundo desaparece, no dejar el cuerpo congelado: restaurar.
    if (++s_failures > 10) {
      JNI::EndFreeLookCamera();
      JNI::SetMouseCapture(false);
      JNI::SetThirdPersonView(s_savedPerspective);
      JNI::SetPlayerAngles(s_bodyYaw, s_bodyPitch);
      s_active = false;
      s_failures = 0;
    }
    return;
  }
  s_failures = 0;
}

void UpdateNoHurtCam(const Settings& s) {
  if (!s.visualNoHurtCamEnabled) return;
  Settings local = s;
  local.visualNoHurtCamEnabled = true;
  Modules::Visual::NoHurtCamMod::Update(local);
}

bool ModuleEnabled(const Settings& s, const char* id) {
  if (std::strcmp(id, "player_esp") == 0) return s.playersEnabled;
  if (std::strcmp(id, "chest_esp") == 0) return s.chestEspEnabled;
  if (std::strcmp(id, "item_esp") == 0) return s.itemEspEnabled;
  if (std::strcmp(id, "block_esp") == 0) return s.blockEspEnabled;
  if (std::strcmp(id, "chams") == 0) return s.chamsEnabled;
  if (std::strcmp(id, "name_tags") == 0) return s.slinkyNameTagsV2Enabled;
  if (std::strcmp(id, "trajectories") == 0) return s.trajectoriesEnabled;
  if (std::strcmp(id, "indicators") == 0) return s.indicatorsEnabled;
  if (std::strcmp(id, "freelook") == 0) return s.freeLookEnabled;
  if (std::strcmp(id, "nohurtcam") == 0) return s.visualNoHurtCamEnabled;
  if (std::strcmp(id, "antidebuff") == 0) return s.antiDebuffEnabled;
  if (std::strcmp(id, "pointers") == 0) return s.pointersEnabled;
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
    size_t semi = cfg.find(';', pos);
    if (semi == std::string::npos) semi = cfg.size();
    const std::string entry = cfg.substr(pos, semi - pos);
    // Avanzar SIEMPRE aqui, antes de procesar: la rama de color de abajo hace
    // `continue` y saltaba el avance del final, dejando `pos` clavado => bucle
    // INFINITO al cargar cualquier color `*.r/*.g/*.b` (quemaba CPU dentro de
    // Config::Load; dentro de DllMain, ademas, congelaba el juego entero porque
    // el loader lock no se soltaba nunca).
    pos = semi + 1;
    const size_t eq = entry.find('=');
    if (eq != std::string::npos) {
      const std::string key = entry.substr(0, eq);
      const float v = (float)std::atof(entry.c_str() + eq + 1);
      std::lock_guard<std::mutex> lock(g_mutex);
      const size_t dot = key.rfind('.');
      if (dot != std::string::npos && dot + 1 < key.size() &&
          (key[dot + 1] == 'r' || key[dot + 1] == 'g' || key[dot + 1] == 'b') &&
          g_colors.find(key.substr(0, dot)) != g_colors.end()) {
        auto& c = g_colors[key.substr(0, dot)];
        c[key[dot + 1] == 'r' ? 0 : (key[dot + 1] == 'g' ? 1 : 2)] = v;
        continue;
      }
      auto it = g_index.find(key);
      if (it != g_index.end()) {
        g_values[key] = ClampValue(kOptions[it->second], v);
      } else {
        g_values[key] = v;
      }
    }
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

bool IsEnabled(const Settings& s, const char* module) {
  return module && ModuleEnabled(s, module);
}

void Update(const Settings& s) {
  UpdateAntiDebuff(s);
  UpdateFreeLook(s);
  UpdateNoHurtCam(s);
}

Settings BuildMapped(const char* id, const Settings& s) {
  Settings local = s;
  if (!id) return local;
  if (std::strcmp(id, "player_esp") == 0 || std::strcmp(id, "chams") == 0) {
    const bool chams = std::strcmp(id, "chams") == 0 || s.chamsEnabled;
    const bool esp = std::strcmp(id, "player_esp") == 0 || s.playersEnabled;
    // playersEnabled/playersChamsEnabled son las dos puertas REALES del
    // renderer: si solo esta Chams no se dibuja nada de ESP y viceversa.
    local.playersEnabled = esp;
    local.playersRange = (std::max)(8.0f, (std::min)(300.0f, GetFloat("player_esp", "range")));
    local.playersOpacity = 80.0f;
    local.playersEspInvis = true;
    local.playersChamsEnabled = chams;
    local.playersChamsMode = 0;   // Slinky Chams no tiene modos visuales
    local.playersSoulEnabled = false;
    local.playersEspBox = false;
    local.playersEspHealth = false;
    local.playersEspCorners = false;
    local.playersEspCorners3D = false;
    local.playersEspRing = false;
    local.playersEspHitbox = false;
    local.playersEspHitbox3D = false;
    if (esp) {
      // mode 0 = 2D (caja plana), mode 1 = 3D (caja de mundo).
      const int mode = GetChoice("player_esp", "mode");
      local.playersEspBox = (mode == 0) && GetBool("player_esp", "show_2d_box");
      local.playersEspHitbox3D = (mode == 1);
      local.playersEspHealth = GetBool("player_esp", "show_health_bar");
    }
  } else if (std::strcmp(id, "chest_esp") == 0) {
    float col[3];
    GetColor("chest_esp", "color_chest", col);
    local.chestEspEnabled = true;
    local.chestEspMode = 1;  // Legit: distancia amplia
    local.chestEspMaxPower = false;
    local.chestEspRainbow = false;
    local.chestEspR = col[0] * 255.0f;
    local.chestEspG = col[1] * 255.0f;
    local.chestEspB = col[2] * 255.0f;
  } else if (std::strcmp(id, "item_esp") == 0) {
    float col[3];
    GetColor("item_esp", "default_color", col);
    local.itemEspEnabled = true;
    local.itemEspRange = GetFloat("item_esp", "range");
    local.itemEspFilled = true;   // Slinky dibuja la caja rellena
    local.itemEspRainbow = false;
    local.itemEspR = col[0] * 255.0f;
    local.itemEspG = col[1] * 255.0f;
    local.itemEspB = col[2] * 255.0f;
  } else if (std::strcmp(id, "name_tags") == 0) {
    local.nametagEnabled = true;
    local.nametagRange = GetFloat("name_tags", "range");
    // La escala de Slinky es relativa a su proyeccion (su 2.0 equivale al 1.0
    // de la placa del cliente), asi que se mapea a la mitad.
    local.nametagScale = (std::max)(0.5f, (std::min)(2.0f, GetFloat("name_tags", "scale") * 0.5f));
    local.nametagBackground = GetBool("name_tags", "background");
    local.nametagShowDistance = GetBool("name_tags", "show_distance");
    local.nametagShowHealthNumber = GetBool("name_tags", "show_health");
    local.nametagShowArmor = GetBool("name_tags", "show_equipment");
    local.nametagShowHeld = GetBool("name_tags", "show_equipment");
  } else if (std::strcmp(id, "trajectories") == 0) {
    float col[3];
    GetColor("trajectories", "color_hit", col);
    local.trajectoriesEnabled = true;
    local.trajLine = GetFloat("trajectories", "line_width");
    local.trajR = col[0] * 255.0f;
    local.trajG = col[1] * 255.0f;
    local.trajB = col[2] * 255.0f;
  } else if (std::strcmp(id, "indicators") == 0) {
    local.indicatorsEnabled = true;
    // Slinky no limita por distancia: recorre los proyectiles cargados. 128
    // cubre con holgura cualquier arena sin llenar el radar de basura lejana.
    local.indicatorsRange = 128.0f;
    local.indicatorsThreatOnly = GetBool("indicators", "require_coming_closer");
    local.indicatorsShowArrow = GetBool("indicators", "show_arrow");
    local.indicatorsShowFireball = GetBool("indicators", "show_fireball");
    local.indicatorsShowPearl = GetBool("indicators", "show_pearl");
    local.indicatorsScale = (std::max)(0.2f, GetFloat("indicators", "scale") * 0.5f);
    local.indicatorsRadius = (std::max)(0.2f, GetFloat("indicators", "radius") / 50.0f);
  }
  return local;
}

}  // namespace SlinkyVisual