// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/MilkConvert.h"
#include "milkdobs/core/MilkdawpPreset.h"
#include "milkdobs/core/PresetFile.h"

using namespace milkdobs::core;

namespace {
constexpr const char* kBorder = "[preset00]\nfWaveAlpha=0.0\nob_size=0.2\nob_r=1.0\nob_a=1.0\nper_frame_1=ob_r=0.9;\n";
}

TEST_CASE("The kind of preset file comes from its extension, in any case", "[core][PresetFile]") {
  CHECK(presetFileKind("a/b.milk") == PresetFileKind::Milk);
  CHECK(presetFileKind("a/b.MilkDAWp") == PresetFileKind::Milkdawp);
  CHECK(presetFileKind("a/b.MILKDOBS") == PresetFileKind::Milkdobs);
  CHECK(presetFileKind("a/b.milk2") == PresetFileKind::None);
  CHECK(presetFileKind("milkdobs") == PresetFileKind::None);
  CHECK(presetFileKind("") == PresetFileKind::None);
  CHECK(PresetFileKind::Milkdobs > PresetFileKind::Milkdawp);
  CHECK(PresetFileKind::Milkdawp > PresetFileKind::Milk);
  CHECK(withoutPresetExtension("a.b/c v1.5.milkdobs") == "a.b/c v1.5");
  CHECK(withoutPresetExtension("a.b/c") == "a.b/c");
}

TEST_CASE("A plain .milk is given macros when it is loaded, and all three kinds load the same", "[core][PresetFile]") {
  const LoadablePreset milk = loadablePreset(kBorder);
  const MilkdawpPreset converted = convertMilk(kBorder, "Pack/border.milk");
  const LoadablePreset pack = loadablePreset(serializeMilkdawp(converted));
  CHECK(milk.text == pack.text);
  CHECK(milk.text == compileForProjectM(converted));
  CHECK(milk.macros.names == pack.macros.names);
  CHECK(milk.macros.defaults == pack.macros.defaults);
  CHECK(milk.macros.names[0] == "Outer Border"); // its own code moves it, so it comes first
  CHECK(milk.macros.defaults[0] == 0.5F);
  CHECK(milk.text.find("mdw_m1") != std::string::npos);
  CHECK(milk.text.find("mdw_ctl") == std::string::npos);
}

TEST_CASE("A preset's own controls are kept: nothing is proposed for a file that has mdw_ lines", "[core][PresetFile]") {
  const LoadablePreset preset = loadablePreset("[preset00]\nmdw_format=1\nmdw_title=Mine\nzoom=1\n");
  for (std::size_t i = 0; i < preset.macros.names.size(); ++i) {
    CHECK(preset.macros.names[i].empty());
    CHECK_FALSE(preset.macros.defaults[i].has_value());
  }
}

TEST_CASE("Without its controls a preset is the original, byte for byte", "[core][PresetFile]") {
  CHECK(plainPreset(kBorder).text == kBorder);
  const LoadablePreset plain = plainPreset(serializeMilkdawp(convertMilk(kBorder, "border.milk")));
  CHECK(plain.text == kBorder);
  CHECK(plain.macros.names[0].empty());
}

TEST_CASE("Empty and binary files are left for projectM to refuse", "[core][PresetFile]") {
  CHECK_NOTHROW(loadablePreset({}));
  const std::string binary("PK\3\4\0\0zoom=1", 13);
  CHECK(loadablePreset(binary).text == binary);
}

// The time the Director's worker spends on one preset, over a whole pack: MILKDOBS_TEST_PACK=<folder>.
TEST_CASE("Preparing every preset of a pack takes milliseconds each", "[core][PresetFile][pack]") {
#ifdef _MSC_VER
  char* value = nullptr;
  std::size_t length = 0;
  (void)_dupenv_s(&value, &length, "MILKDOBS_TEST_PACK");
  const std::string root = value != nullptr ? value : "";
  std::free(value);
#else
  const char* value = std::getenv("MILKDOBS_TEST_PACK");
  const std::string root = value != nullptr ? value : "";
#endif
  if (root.empty()) {
    SKIP("MILKDOBS_TEST_PACK is not set");
  }
  double sum = 0.0;
  double worst = 0.0;
  std::size_t count = 0;
  std::size_t withMacros = 0;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
    const std::u8string name = entry.path().filename().u8string();
    if (presetFileKind({reinterpret_cast<const char*>(name.data()), name.size()}) == PresetFileKind::None) {
      continue;
    }
    std::ifstream in(entry.path(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::string original = plainPreset(text).text; // timed as a plain .milk, the slower way
    const auto start = std::chrono::steady_clock::now();
    const LoadablePreset loaded = loadablePreset(original);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    sum += ms;
    worst = std::max(worst, ms);
    ++count;
    withMacros += loaded.macros.names[0].empty() ? 0 : 1;
  }
  REQUIRE(count > 0);
  WARN(count << " presets, " << withMacros << " with macros: mean " << sum / static_cast<double>(count) << " ms, worst " << worst
             << " ms");
  CHECK(worst < 250.0);
}
