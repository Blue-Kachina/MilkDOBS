// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/MacroDrift.h"

#include <algorithm>
#include <cmath>

namespace milkdobs::core {

namespace {

/// splitmix64: the same everywhere, unlike std::hash.
std::uint64_t mix(std::uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}

/// The target a macro takes in turn `turn`. Before the first turn it is 0.
float targetOf(std::uint64_t seed, std::int64_t turn, int macro) noexcept {
  if (turn < 0) {
    return 0.0F;
  }
  const std::uint64_t h = mix(mix(seed ^ static_cast<std::uint64_t>(turn)) + static_cast<std::uint64_t>(macro));
  return static_cast<float>(static_cast<double>(h >> 40) / static_cast<double>(1ULL << 23) - 1.0);
}

/// The last turn at or before `turn` that went to the macro of rank `rank` among `count`; negative if none yet.
std::int64_t lastTurn(std::int64_t turn, std::int64_t rank, std::int64_t count) noexcept {
  if (turn < 0) {
    return -1;
  }
  return turn - ((turn - rank) % count + count) % count;
}

} // namespace

std::optional<DriftEvery> parseDriftEvery(std::string_view name) noexcept {
  if (name == "beat") {
    return DriftEvery::Beat;
  }
  if (name == "bar") {
    return DriftEvery::Bar;
  }
  if (name == "4bars") {
    return DriftEvery::FourBars;
  }
  return std::nullopt;
}

std::array<float, kMacroCount> driftShape(double beatPosition,
                                          std::uint32_t beatsPerBar,
                                          DriftEvery every,
                                          std::uint8_t named,
                                          std::uint64_t seed) noexcept {
  std::array<float, kMacroCount> out{};
  std::int64_t count = 0;
  for (int i = 0; i < kMacroCount; ++i) {
    count += (named >> i) & 1;
  }
  if (count == 0 || !std::isfinite(beatPosition) || beatPosition < 0.0) {
    return out;
  }
  const std::uint32_t bar = std::max(beatsPerBar, 1U);
  const std::uint32_t beats = every == DriftEvery::Beat ? 1U : every == DriftEvery::Bar ? bar : 4U * bar;
  const auto step = static_cast<std::int64_t>(beatPosition / beats);
  const double into = std::clamp(beatPosition - static_cast<double>(step) * beats, 0.0, 1.0);
  const auto glide = static_cast<float>(into * into * (3.0 - 2.0 * into));
  // Two turns a step, dealt round the named macros in order.
  const std::int64_t newest = 2 * step + 1;
  std::int64_t rank = 0;
  for (int i = 0; i < kMacroCount; ++i) {
    if (((named >> i) & 1) == 0) {
      continue;
    }
    const std::int64_t turn = lastTurn(newest, rank++, count);
    float value = targetOf(seed, turn, i);
    if (turn >= 2 * step) { // picked in this step: still on the way from what it had
      const float from = targetOf(seed, lastTurn(2 * step - 1, rank - 1, count), i);
      value = from + (value - from) * glide;
    }
    out[static_cast<std::size_t>(i)] = value;
  }
  return out;
}

std::array<float, kMacroCount> MacroDrift::apply(const DriftFrame& frame) noexcept {
  if (!started_ || frame.preset != preset_) { // another picture: it starts without drift
    offset_ = {};
    restUntil_ = {};
    changed_ = {};
    values_ = frame.values;
    preset_ = frame.preset;
    frameNs_ = frame.frameNs;
    started_ = true;
  }
  const auto elapsed = static_cast<float>(static_cast<double>(frame.frameNs - frameNs_) * 1.0e-9);
  const float maxStep = kDriftSlewPerSecond * std::clamp(elapsed, 0.0F, kDriftLongestStep);
  frameNs_ = frame.frameNs;

  const std::int64_t period = frame.clock.valid ? frame.clock.beatPeriodNs() : 0;
  const bool beat = period > 0;
  const std::uint32_t bar = std::max(frame.clock.beatsPerBar, 1U);
  double position = 0.0;
  if (beat) {
    position = static_cast<double>(frame.clock.nextBarIndex) * bar + frame.clock.nextBeatInBar -
               static_cast<double>(frame.clock.nextBeatNs - frame.frameNs) / static_cast<double>(period);
  }
  const float amount = std::clamp(frame.amount, 0.0F, 1.0F);
  std::array<float, kMacroCount> shape{};
  if (beat && amount > 0.0F) {
    shape = driftShape(position, bar, frame.every, frame.named, frame.seed);
  }

  std::array<float, kMacroCount> out = frame.values;
  for (std::size_t i = 0; i < out.size(); ++i) {
    if (frame.values[i] != values_[i]) { // rule 4: a hand or a command moved it
      values_[i] = frame.values[i];
      offset_[i] = 0.0F;
      changed_[i] = true;
    }
    if (beat) {
      // A clock that locked again may count from elsewhere: a rest is never longer than kDriftRestBars.
      const double rested = (std::floor(position / bar) + kDriftRestBars) * bar;
      if (changed_[i]) {
        restUntil_[i] = rested;
        changed_[i] = false;
      } else {
        restUntil_[i] = std::min(restUntil_[i], rested);
      }
    }
    const float wanted =
        !changed_[i] && position >= restUntil_[i] ? shape[i] * amount * kDriftReach : 0.0F;
    offset_[i] += std::clamp(wanted - offset_[i], -maxStep, maxStep);
    if (offset_[i] != 0.0F) {
      const float moved = frame.values[i] + offset_[i];
      out[i] = std::clamp(moved > 1.0F ? 2.0F - moved : std::abs(moved), 0.0F, 1.0F); // rule 3: reflected
    }
  }
  return out;
}

} // namespace milkdobs::core
