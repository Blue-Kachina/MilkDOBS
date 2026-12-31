// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Macro drift (docs/08 "Macro drift", D60): small moves of a preset's named macros on the beat grid, added to the
// values that are set on their way to the preset. No OBS, GL or projectM, and nothing here allocates, locks or
// logs: a deck calls it once a frame.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "milkdobs/core/Boundary.h"
#include "milkdobs/core/ParameterModel.h"

namespace milkdobs::core {

/// How often a step happens (`macro_drift_every`).
enum class DriftEvery : std::uint8_t { Beat, Bar, FourBars };

/// "beat", "bar" or "4bars".
[[nodiscard]] std::optional<DriftEvery> parseDriftEvery(std::string_view name) noexcept;

inline constexpr float kDriftReach = 0.25F;         ///< The largest offset, at amount 1.
inline constexpr float kDriftSlewPerSecond = 2.5F;  ///< Rule 6: the fastest an offset changes.
inline constexpr float kDriftLongestStep = 1.0F / 30.0F; ///< Seconds one frame counts for at most.
inline constexpr int kDriftRestBars = 2;            ///< Rule 4: bar boundaries a changed macro waits for.

/// Where each macro's offset is heading at `beatPosition` (beats since the clock's first downbeat), in -1..1.
/// `named` has bit N set when the preset has a control on macro N. Each step, two of the named macros in turn
/// get a new target and glide to it over one beat. The same inputs give the same result.
[[nodiscard]] std::array<float, kMacroCount> driftShape(double beatPosition,
                                                        std::uint32_t beatsPerBar,
                                                        DriftEvery every,
                                                        std::uint8_t named,
                                                        std::uint64_t seed) noexcept;

struct DriftFrame {
  std::array<float, kMacroCount> values{}; ///< The set values, 0..1.
  std::uint8_t named = 0;                  ///< Bit N: macro N may move.
  std::uint64_t preset = 0;                ///< Changes when the deck gets another preset.
  std::uint64_t seed = 0;                  ///< From the source and the preset.
  float amount = 0.0F;                     ///< `macro_drift`, 0..1.
  DriftEvery every = DriftEvery::Bar;
  ClockView clock;
  std::int64_t frameNs = 0; ///< Video time.
};

/// The state rules 4 and 6 need. One per deck, on that deck's thread only.
class MacroDrift {
public:
  /// The values the preset gets for this frame. With amount 0, and once an earlier offset has glided out, exactly
  /// `frame.values`.
  [[nodiscard]] std::array<float, kMacroCount> apply(const DriftFrame& frame) noexcept;

private:
  std::array<float, kMacroCount> values_{};
  std::array<float, kMacroCount> offset_{};
  std::array<double, kMacroCount> restUntil_{}; ///< Beat position.
  std::array<bool, kMacroCount> changed_{};     ///< A change whose rest is not counted yet (no beat).
  std::uint64_t preset_ = 0;
  std::int64_t frameNs_ = 0;
  bool started_ = false;
};

} // namespace milkdobs::core
