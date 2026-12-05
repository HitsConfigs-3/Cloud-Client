#pragma once
#include <string>

struct Settings;

// ---------------------------------------------------------------------------
// SlinkyVisual: modulos de RENDER portados del JAR (OpenSlinky). Mismo esquema
// que SlinkyCombat/Movement/Player, ampliado con OptType::Color (RGB 0..1) para
// las opciones de color del catalogo. Los tipos "list" se omiten.
// ---------------------------------------------------------------------------
namespace SlinkyVisual {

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

void GetColor(const OptionDef& o, float out[3]);
void GetColor(const char* module, const char* key, float out[3]);
void SetColor(const OptionDef& o, const float in[3]);
void SetColor(const char* module, const char* key, const float in[3]);

const char* const* Choices(const OptionDef& o, int& count);

std::string Serialize();
void Load(const std::string& cfg);
void Reset();

bool IsEnabled(const Settings& s, const char* module);
void Update(const Settings& s);

// Traduce las opciones Slinky de un modulo a los campos historicos de Settings
// que consumen los renderers existentes de HUD.cpp. Devuelve una copia.
Settings BuildMapped(const char* id, const Settings& s);

}  // namespace SlinkyVisual