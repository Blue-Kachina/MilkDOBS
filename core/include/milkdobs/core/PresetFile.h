// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "milkdobs/core/MacroLock.h"
#include "milkdobs/core/ParameterModel.h"

namespace milkdobs::core {

/// The preset files MilkDOBS plays, worst first: of files with one name side by side, the best kind plays and the
/// others are left out. `.milkdobs` and `.milkdawp` hold the same format (`mdw_format` 1); only the extension differs.
enum class PresetFileKind : std::uint8_t { None, Milk, Milkdawp, Milkdobs };

/// From the extension, in any case.
[[nodiscard]] PresetFileKind presetFileKind(std::string_view path) noexcept;
/// `path` without its preset extension; unchanged when it has none.
[[nodiscard]] std::string_view withoutPresetExtension(std::string_view path) noexcept;

/// What a loaded preset says about Macro 1-8.
struct PresetMacros {
  MacroDefaults defaults;                     ///< nullopt: the preset does nothing with this Macro.
  std::array<std::string, kMacroCount> names; ///< Empty where unused.
};

/// What projectM is given for a preset file.
struct LoadablePreset {
  std::string text;
  PresetMacros macros;
};

/// Makes the file's `text` ready for projectM. A plain `.milk` gets the Macros the converter proposes, in memory: no
/// file is written. The picture is the original's while every Macro is at its default.
[[nodiscard]] LoadablePreset loadablePreset(std::string text);
/// The original preset, without any control: for one that does not compile with them.
[[nodiscard]] LoadablePreset plainPreset(const std::string& text);

} // namespace milkdobs::core
