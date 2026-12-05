#include "Util/ProfileStore.h"

#include "Util/Config.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace Profiles {
namespace {

// Carpeta de perfiles del usuario: CloudClient/configs. Los perfiles nuevos se
// guardan en JSON compatible con OpenSlinky (ver Config::SaveSlinkyProfile).
// Si existen carpetas de versiones anteriores se copian una sola vez para que
// nadie pierda sus configs al actualizar; los .cfg antiguos siguen cargandose.
std::filesystem::path Root() {
  static bool migrated = false;
  const std::filesystem::path root = std::filesystem::path("CloudClient") / "configs";
  if (!migrated) {
    migrated = true;
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    for (const char* legacyName : { "HitsClient/configs", "pure_configs", "cursed_profiles" }) {
      const std::filesystem::path legacy(legacyName);
      if (!std::filesystem::exists(legacy, ec)) continue;
      std::filesystem::directory_iterator it(legacy, ec);
      if (ec) { ec.clear(); continue; }
      for (const auto& entry : it) {
        std::error_code ec2;
        if (!entry.is_regular_file(ec2) || ec2) continue;
        const auto ext = entry.path().extension();
        if (ext != ".cfg" && ext != ".json") continue;
        const auto dest = root / entry.path().filename();
        if (std::filesystem::exists(dest, ec2)) continue;
        std::filesystem::copy_file(entry.path(), dest, ec2);
      }
    }
  }
  return root;
}

bool IsValidName(const std::string& name) {
  if (name.empty() || name.size() > 32) return false;
  return std::all_of(name.begin(), name.end(), [](unsigned char c) {
    return std::isalnum(c) || c == ' ' || c == '-' || c == '_';
  });
}

std::filesystem::path JsonPathFor(const std::string& name) {
  return Root() / (name + ".json");
}

std::filesystem::path LegacyPathFor(const std::string& name) {
  return Root() / (name + ".cfg");
}

} // namespace

std::vector<std::string> List() {
  std::vector<std::string> names;
  std::error_code ec;
  std::filesystem::create_directories(Root(), ec);
  for (const auto& entry : std::filesystem::directory_iterator(Root(), ec)) {
    if (ec || !entry.is_regular_file()) continue;
    const auto ext = entry.path().extension();
    if (ext != ".json" && ext != ".cfg") continue;
    std::string name = entry.path().stem().string();
    if (!IsValidName(name)) continue;
    if (std::find(names.begin(), names.end(), name) == names.end()) {
      names.push_back(std::move(name));
    }
  }
  std::sort(names.begin(), names.end());
  return names;
}

bool Save(const std::string& name, const Settings& settings) {
  if (!IsValidName(name)) return false;
  std::error_code ec;
  std::filesystem::create_directories(Root(), ec);
  if (ec) return false;
  Settings snapshot = settings;
  snapshot.activeProfile = name;
  const auto path = JsonPathFor(name);
  if (!Config::SaveSlinkyProfile(snapshot, path.string())) return false;
  // Si habia un .cfg antiguo con el mismo nombre, el JSON ya es la version
  // buena: se retira para que List()/Load() no tengan dos fuentes.
  std::filesystem::remove(LegacyPathFor(name), ec);
  return std::filesystem::exists(path, ec) && !ec;
}

bool Load(const std::string& name, Settings& settings) {
  if (!IsValidName(name)) return false;
  std::error_code ec;
  const auto json = JsonPathFor(name);
  if (std::filesystem::is_regular_file(json, ec) && !ec) {
    if (!Config::LoadSlinkyProfile(settings, json.string())) return false;
    settings.activeProfile = name;
    return true;
  }
  const auto cfg = LegacyPathFor(name);
  if (!std::filesystem::is_regular_file(cfg, ec) || ec) return false;
  Config::Load(settings, cfg.string());
  settings.activeProfile = name;
  return true;
}

bool Remove(const std::string& name) {
  if (!IsValidName(name)) return false;
  std::error_code ec;
  bool removed = false;
  removed = std::filesystem::remove(JsonPathFor(name), ec) || removed;
  ec.clear();
  removed = std::filesystem::remove(LegacyPathFor(name), ec) || removed;
  return removed;
}

} // namespace Profiles
