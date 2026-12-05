#pragma once

#include <string>
#include <vector>

struct Settings;

namespace Profiles {

std::vector<std::string> List();
bool Save(const std::string& name, const Settings& settings);
bool Load(const std::string& name, Settings& settings);
bool Remove(const std::string& name);

} // namespace Profiles
