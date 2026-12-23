// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/PresetFile.h"

#include <utility>

#include "milkdobs/core/MilkConvert.h"
#include "milkdobs/core/MilkdawpPreset.h"

namespace milkdobs::core {

namespace {

struct Extension {
  std::string_view text;
  PresetFileKind kind;
};
constexpr std::array<Extension, 3> kExtensions{{{".milkdobs", PresetFileKind::Milkdobs},
                                                {".milkdawp", PresetFileKind::Milkdawp},
                                                {".milk", PresetFileKind::Milk}}};

bool endsWith(std::string_view text, std::string_view end) noexcept {
  if (text.size() < end.size()) {
    return false;
  }
  const std::size_t from = text.size() - end.size();
  for (std::size_t i = 0; i < end.size(); ++i) {
    const char c = text[from + i];
    if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != end[i]) {
      return false;
    }
  }
  return true;
}

} // namespace

PresetFileKind presetFileKind(std::string_view path) noexcept {
  for (const auto& extension : kExtensions) {
    if (endsWith(path, extension.text)) {
      return extension.kind;
    }
  }
  return PresetFileKind::None;
}

std::string_view withoutPresetExtension(std::string_view path) noexcept {
  for (const auto& extension : kExtensions) {
    if (endsWith(path, extension.text)) {
      return path.substr(0, path.size() - extension.text.size());
    }
  }
  return path;
}

LoadablePreset loadablePreset(std::string text) {
  if (text.find('\0') != std::string::npos) {
    return {std::move(text), {}}; // not a text file: projectM says what is wrong with it
  }
  MilkdawpPreset preset = parseMilkdawp(text).preset;
  if (preset.milk == text) { // no mdw_ line at all, whatever the extension says
    preset = convertMilk(text, {});
  }
  return {compileForProjectM(preset), {macroDefaults(preset), macroNames(preset)}};
}

LoadablePreset plainPreset(const std::string& text) { return {parseMilkdawp(text).preset.milk, {}}; }

} // namespace milkdobs::core
