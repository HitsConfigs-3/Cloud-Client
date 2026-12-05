#pragma once
#include <string>

struct Settings;

// ---------------------------------------------------------------------------
// SlinkyPlayer: modulos de "Player" portados del JAR (OpenSlinky). Slinky no
// tiene categoria PLAYER: se mapea a su categoria UTILITY (20 modulos). Mismo
// esquema que SlinkyCombat/SlinkyMovement: tabla de opciones generada desde
// MetadataCatalog.json y un unico blob (Settings::slinkyPlayerCfg).
// ---------------------------------------------------------------------------
namespace SlinkyPlayer {

enum class OptType : unsigned char { Float = 0, Bool = 1, Choice = 2, Color = 3 };

struct OptionDef {
  const char* module;
  const char* key;
  const char* label;
  OptType type;
  float def;
  float minV;
  float maxV;
  float step;
  const char* choices;  // separadas por '|' (solo Choice)
};

struct ModuleDef {
  const char* id;
  const char* label;
};

const ModuleDef* Modules(int& count);
const ModuleDef* FindModule(const char* id);
const char* ModuleLabel(const char* id);

const OptionDef* Options(int& count);
const OptionDef* OptionsFor(const char* module, int& count);

float Get(const OptionDef& o);
float Get(const char* module, const char* key);
bool GetBool(const OptionDef& o);
int GetChoice(const OptionDef& o);
void Set(const OptionDef& o, float v);
void SetValue(const char* module, const char* key, float v);

float GetFloat(const char* module, const char* key);
bool GetBool(const char* module, const char* key);
int GetChoice(const char* module, const char* key);

const char* const* Choices(const OptionDef& o, int& count);

std::string Serialize();
void Load(const std::string& cfg);
void Reset();

bool IsEnabled(const Settings& s, const char* module);
void Update(const Settings& s);

}  // namespace SlinkyPlayer
