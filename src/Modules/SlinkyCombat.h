#pragma once
#include <string>

struct Settings;

// ---------------------------------------------------------------------------
// SlinkyCombat: los 19 modulos de combate portados del JAR (OpenSlinky).
// Las opciones viven en una tabla generada desde MetadataCatalog.json y se
// persisten como un unico blob (Settings::slinkyCombatCfg). Asi no hay que
// anadir ~140 campos a Settings ni tocar Config.cpp por cada opcion nueva.
// ---------------------------------------------------------------------------
namespace SlinkyCombat {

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
  bool hasKey;  // false = usa el toggle de otro modulo (Weapons)
};

const ModuleDef* Modules(int& count);
const ModuleDef* FindModule(const char* id);
const char* ModuleLabel(const char* id);

// Opciones (la tabla esta agrupada por modulo, asi que son contiguas).
const OptionDef* Options(int& count);
const OptionDef* OptionsFor(const char* module, int& count);

// Valores. Se indexan por (module,key) o por la propia definicion.
float Get(const OptionDef& o);
float Get(const char* module, const char* key);
bool GetBool(const OptionDef& o);
int GetChoice(const OptionDef& o);
void Set(const OptionDef& o, float v);
void SetValue(const char* module, const char* key, float v);

float GetFloat(const char* module, const char* key);
bool GetBool(const char* module, const char* key);
int GetChoice(const char* module, const char* key);

void GetColor(const OptionDef& o, float out[3]);
void GetColor(const char* module, const char* key, float out[3]);
void SetColor(const OptionDef& o, const float in[3]);
void SetColor(const char* module, const char* key, const float in[3]);

// Etiquetas de un Choice (punteros estables, calculados en Init).
const char* const* Choices(const OptionDef& o, int& count);

// Serializacion del blob (module.key=value;module.key=value;...).
std::string Serialize();
void Load(const std::string& cfg);
void Reset();

bool IsEnabled(const Settings& s, const char* module);
bool HoldingAllowedWeapon(const Settings& s);
void Update(const Settings& s);

}  // namespace SlinkyCombat
