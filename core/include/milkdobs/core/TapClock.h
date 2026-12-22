// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Tap tempo (docs/08 "The clock leader"): taps set the BPM and the phase, then the clock keeps time on its own.
// Portable and clock-free: the caller supplies times. Not thread-safe.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "milkdobs/core/Boundary.h"

namespace milkdobs::core {

class TapClock {
public:
  static constexpr std::int64_t kMaxGapNs = 2'000'000'000; ///< 30 BPM. A longer pause starts a new series.
  static constexpr std::int64_t kMinGapNs = 200'000'000;   ///< 300 BPM. Anything faster is a bounce, and is ignored.

  /// The first tap of a series is beat 1 of a bar. From the second tap on there is a tempo, averaged over the last
  /// 8 taps. A single tap after a pause keeps the tempo and moves beat 1 to that tap.
  void tap(std::int64_t atNs) noexcept;
  /// Halves or doubles the tempo (`tempo_scale`); beat 1 stays where it is.
  void scale(double factor) noexcept;
  void reset() noexcept { *this = TapClock{}; }

  [[nodiscard]] bool valid() const noexcept { return periodNs_ > 0.0; }
  /// The grid as seen at `nowNs`: nextBeatNs is at or after it. Not valid before two taps.
  [[nodiscard]] ClockView clockAt(std::int64_t nowNs) const noexcept;

private:
  std::array<std::int64_t, 8> taps_{}; // a ring; tap i of the series is at taps_[i % 8]
  std::size_t count_ = 0;              // taps in this series
  std::int64_t lastTapNs_ = 0;
  // A beat inside the averaging window, by its whole number since beat 1 of bar 0: projecting back to beat 0 instead
  // would multiply the tempo's small error by the number of taps.
  std::uint64_t originBeat_ = 0;
  std::int64_t originNs_ = 0;
  double periodNs_ = 0.0;
};

} // namespace milkdobs::core
