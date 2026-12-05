#pragma once

#include <cstddef>
#include "Util/Config.h"

namespace Modules {

enum class Category { Combat, Movement, Player, Utility, Visual, World };
enum class SettingKind { Boolean, Float, Integer };

struct SettingDefinition {
  const char* label;
  SettingKind kind;
  bool Settings::* boolValue;
  float Settings::* floatValue;
  int Settings::* intValue;
  float minimum;
  float maximum;
  float step;
  const char* suffix;
};

struct Definition {
  const char* id;
  const char* name;
  const char* description;
  Category category;
  bool Settings::* enabled;
  int Settings::* key;
  const SettingDefinition* settings;
  std::size_t settingsCount;
};

const Definition* All();
std::size_t Count();
const char* CategoryName(Category category);

} // namespace Modules
