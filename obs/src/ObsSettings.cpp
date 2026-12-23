// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ObsSettings.h"

#include <obs-module.h>
#include <string>
#include <type_traits>
#include <util/platform.h>
#include <variant>

#include "logic/AdapterLogic.h"

namespace milkdobs::obs {

core::SettingsMap readSettings(obs_data_t* data) {
  core::SettingsMap map;
  if (data == nullptr) {
    return map;
  }
  for (const auto& key : core::knownKeys()) {
    const std::string name(key.name);
    obs_data_item_t* item = obs_data_item_byname(data, name.c_str());
    if (item == nullptr) {
      continue;
    }
    switch (obs_data_item_gettype(item)) {
    case OBS_DATA_STRING: {
      const char* text = obs_data_item_get_string(item);
      map[name] = std::string(text != nullptr ? text : "");
      break;
    }
    case OBS_DATA_NUMBER:
      if (obs_data_item_numtype(item) == OBS_DATA_NUM_INT) {
        map[name] = static_cast<std::int64_t>(obs_data_item_get_int(item));
      } else {
        map[name] = obs_data_item_get_double(item);
      }
      break;
    case OBS_DATA_BOOLEAN:
      map[name] = obs_data_item_get_bool(item);
      break;
    default:
      map[name] = std::monostate{}; // objects and arrays are not settings; the schema reports and defaults it
      break;
    }
    obs_data_item_release(&item);
  }
  return map;
}

namespace {

/// Where the installer put the presets, "" when it put none.
std::string readInstalledPresets() {
  std::string folder;
  if (char* path = obs_module_file("presets-folder.txt")) {
    if (char* text = os_quick_read_utf8_file(path)) {
      folder = presetsFolderFrom(text);
      bfree(text);
    }
    bfree(path);
  }
  return folder;
}

const std::string& installedPresets() {
  static const std::string folder = readInstalledPresets(); // read once: OBS asks for the defaults often
  return folder;
}

} // namespace

std::string defaultPresetFolder() {
  if (!installedPresets().empty()) {
    return installedPresets();
  }
#ifdef _WIN32
  // The installer's own choice, also when it has not run: the field shows where presets are expected.
  if (char* path = os_get_program_data_path_ptr("MilkDOBS/Presets")) {
    std::string folder = presetsFolderFrom(path);
    bfree(path);
    return folder;
  }
#endif
  return {};
}

void keepPresetFolder(obs_data_t* data) {
  if (!installedPresets().empty() && !obs_data_has_user_value(data, "preset_folder")) {
    obs_data_set_string(data, "preset_folder", installedPresets().c_str());
  }
}

void writeDefaults(obs_data_t* data) {
  const core::Settings defaults = core::defaultSettings();
  for (const auto& [key, value] : defaults.values) {
    std::visit(
        [&](const auto& v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, bool>) {
            obs_data_set_default_bool(data, key.c_str(), v);
          } else if constexpr (std::is_same_v<T, std::int64_t>) {
            obs_data_set_default_int(data, key.c_str(), static_cast<long long>(v));
          } else if constexpr (std::is_same_v<T, double>) {
            obs_data_set_default_double(data, key.c_str(), v);
          } else if constexpr (std::is_same_v<T, std::string>) {
            obs_data_set_default_string(data, key.c_str(), v.c_str());
          }
        },
        value);
  }
  obs_data_set_default_string(data, "preset_folder", defaultPresetFolder().c_str());
}

} // namespace milkdobs::obs
