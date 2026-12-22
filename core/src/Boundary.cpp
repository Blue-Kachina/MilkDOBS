// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/Boundary.h"

#include <array>
#include <cmath>

namespace milkdobs::core {

namespace {

constexpr std::array<std::pair<Quantize, std::string_view>, 7> kNames{{
    {Quantize::Now, "now"},
    {Quantize::Beat, "beat"},
    {Quantize::Bar, "bar"},
    {Quantize::Bars2, "2bars"},
    {Quantize::Bars4, "4bars"},
    {Quantize::Bars8, "8bars"},
    {Quantize::Drop, "drop"},
}};

std::uint32_t barsOf(Quantize q) noexcept {
  switch (q) {
  case Quantize::Bars2:
    return 2;
  case Quantize::Bars4:
    return 4;
  case Quantize::Bars8:
    return 8;
  default:
    return 1;
  }
}

} // namespace

std::string_view quantizeName(Quantize q) noexcept {
  for (const auto& [value, name] : kNames) {
    if (value == q) {
      return name;
    }
  }
  return "bar";
}

std::optional<Quantize> parseQuantize(std::string_view name) noexcept {
  for (const auto& [value, text] : kNames) {
    if (text == name) {
      return value;
    }
  }
  return std::nullopt;
}

std::int64_t ClockView::beatPeriodNs() const noexcept {
  if (!(bpm > 0.0)) {
    return 0;
  }
  return static_cast<std::int64_t>(std::llround(60.0e9 / bpm));
}

std::optional<std::int64_t> boundaryAtOrAfter(Quantize q, const ClockView& clock, std::int64_t notBeforeNs) noexcept {
  if (q == Quantize::Now) {
    return notBeforeNs;
  }
  if (q == Quantize::Drop) {
    if (clock.nextDropNs && *clock.nextDropNs >= notBeforeNs) {
      return clock.nextDropNs;
    }
    return std::nullopt;
  }
  const std::int64_t period = clock.beatPeriodNs();
  if (!clock.valid || period <= 0 || clock.beatsPerBar == 0) {
    return std::nullopt;
  }

  // First beat at or after notBeforeNs, counted from the next known beat.
  std::int64_t k = 0;
  if (notBeforeNs > clock.nextBeatNs) {
    k = (notBeforeNs - clock.nextBeatNs + period - 1) / period;
  }
  if (q == Quantize::Beat) {
    return clock.nextBeatNs + k * period;
  }

  const auto bpb = static_cast<std::int64_t>(clock.beatsPerBar);
  const std::int64_t inBar = (static_cast<std::int64_t>(clock.nextBeatInBar) + k) % bpb;
  k += (bpb - inBar) % bpb; // forward to a downbeat

  const std::uint32_t every = barsOf(q);
  for (std::uint32_t step = 0; step < every; ++step) {
    const std::int64_t bar =
        static_cast<std::int64_t>(clock.nextBarIndex) + (static_cast<std::int64_t>(clock.nextBeatInBar) + k) / bpb;
    if (bar % every == 0) {
      break;
    }
    k += bpb;
  }
  return clock.nextBeatNs + k * period;
}

CuePlan planCue(Quantize q, const ClockView& clock, std::int64_t nowNs, std::optional<float> estimateMs,
                const PlannerConfig& config) noexcept {
  CuePlan plan;
  const float estimate = estimateMs && *estimateMs >= 0.0f ? *estimateMs : config.unknownEstimateMs;
  const std::int64_t leadNs =
      static_cast<std::int64_t>(std::llround(static_cast<double>(estimate) * 1.0e6)) +
      static_cast<std::int64_t>(config.safetyFrames) * config.frameNs;

  // The earliest boundary the viewer could see at all, ignoring preparation.
  const auto earliest = boundaryAtOrAfter(q, clock, nowNs + config.frameNs);
  // The earliest one preparation can reach: it must start no earlier than now.
  const auto reachable = boundaryAtOrAfter(q, clock, nowNs + leadNs);
  if (!earliest || !reachable) {
    return plan;
  }
  plan.valid = true;
  plan.boundaryNs = *reachable;
  plan.requestByNs = *reachable - leadNs;

  if (q == Quantize::Now) {
    return plan; // "now" has one boundary: as soon as the cue is READY
  }
  // Count the boundaries passed over (bounded: a runaway estimate must not loop).
  std::int64_t cursor = *earliest;
  while (cursor < *reachable && plan.skipped < 64) {
    const auto next = slipOnce(q, clock, cursor);
    if (!next) {
      break;
    }
    ++plan.skipped;
    cursor = *next;
  }
  return plan;
}

std::optional<std::int64_t> slipOnce(Quantize q, const ClockView& clock, std::int64_t failedBoundaryNs) noexcept {
  if (q == Quantize::Now) {
    return failedBoundaryNs + 1;
  }
  return boundaryAtOrAfter(q, clock, failedBoundaryNs + 1);
}

TakeAction decideTake(std::int64_t boundaryNs, std::int64_t nextFrameNs, const PlannerConfig& config,
                      bool cueReady) noexcept {
  if (boundaryNs >= nextFrameNs + config.frameNs) {
    return TakeAction::Wait; // lands in a later frame
  }
  return cueReady ? TakeAction::Fire : TakeAction::Slip;
}

} // namespace milkdobs::core
