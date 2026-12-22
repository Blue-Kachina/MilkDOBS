// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/TapClock.h"

#include <algorithm>
#include <cmath>

namespace milkdobs::core {

void TapClock::tap(std::int64_t atNs) noexcept {
  const std::int64_t gap = atNs - lastTapNs_;
  if (count_ > 0 && gap < kMinGapNs) {
    return;
  }
  // A new series: after a pause, or when the player has clearly moved to another tempo.
  const bool offBeat = count_ >= 2 && std::abs(static_cast<double>(gap) - periodNs_) > 0.4 * periodNs_;
  if (count_ == 0 || gap > kMaxGapNs || offBeat) {
    count_ = 0;
  }
  taps_[count_ % taps_.size()] = atNs;
  ++count_;
  lastTapNs_ = atNs;
  if (count_ == 1) {
    originBeat_ = 0;
    originNs_ = atNs; // the tempo so far, if any, goes on from here
    return;
  }
  const std::size_t n = std::min(count_, taps_.size());
  const std::size_t first = count_ - n;
  const std::int64_t firstNs = taps_[first % taps_.size()];
  periodNs_ = static_cast<double>(atNs - firstNs) / static_cast<double>(n - 1);
  // Phase: the average over the window, so one late tap does not move the grid by its whole error.
  double error = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    error += static_cast<double>(taps_[(first + i) % taps_.size()] - firstNs) - static_cast<double>(i) * periodNs_;
  }
  originBeat_ = first;
  originNs_ = firstNs + static_cast<std::int64_t>(std::llround(error / static_cast<double>(n)));
}

void TapClock::scale(double factor) noexcept {
  const double next = periodNs_ / factor;
  if (valid() && next >= static_cast<double>(kMinGapNs) / 2.0 && next <= static_cast<double>(kMaxGapNs) * 2.0) {
    originNs_ -= static_cast<std::int64_t>(std::llround(static_cast<double>(originBeat_ % 4) * periodNs_)); // a bar's beat 1
    originBeat_ = 0;
    periodNs_ = next;
    count_ = 0; // the next tap starts a new series
  }
}

ClockView TapClock::clockAt(std::int64_t nowNs) const noexcept {
  ClockView out;
  if (!valid()) {
    return out;
  }
  const double position = static_cast<double>(originBeat_) + static_cast<double>(nowNs - originNs_) / periodNs_;
  const double beat = std::max(std::ceil(position - 1.0e-6), 0.0);
  const auto index = static_cast<std::uint64_t>(beat);
  out.valid = true;
  out.bpm = 60.0e9 / periodNs_;
  out.nextBeatNs = originNs_ + static_cast<std::int64_t>(std::llround((beat - static_cast<double>(originBeat_)) * periodNs_));
  out.nextBeatInBar = static_cast<std::uint32_t>(index % out.beatsPerBar);
  out.nextBarIndex = index / out.beatsPerBar;
  return out;
}

} // namespace milkdobs::core
