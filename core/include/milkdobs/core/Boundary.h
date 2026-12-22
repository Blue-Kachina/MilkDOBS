// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Boundary maths and cue planning (docs/08 "Boundaries", docs/04 lookahead).
// Pure functions over a ClockView and a nanosecond clock, so every case is
// testable with a fake clock and no threads, OBS or GL.

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace milkdobs::core {

/// When a take lands. Persisted by name (`quantize` setting); never renumber.
enum class Quantize : std::uint8_t { Now, Beat, Bar, Bars2, Bars4, Bars8, Drop };

[[nodiscard]] std::string_view quantizeName(Quantize q) noexcept;
[[nodiscard]] std::optional<Quantize> parseQuantize(std::string_view name) noexcept;

/// A beat clock as seen from video time (nanoseconds on the OBS clock). The
/// Director builds one from its BeatClock plus the audio-to-video mapping.
struct ClockView {
  bool valid = false;                 ///< False: no beat (silence or no tap).
  double bpm = 0.0;
  std::int64_t nextBeatNs = 0;        ///< Time of the next beat.
  std::uint32_t nextBeatInBar = 0;    ///< 0 when that beat is a downbeat.
  std::uint64_t nextBarIndex = 0;     ///< Bar that beat belongs to.
  std::uint32_t beatsPerBar = 4;
  std::optional<std::int64_t> nextDropNs; ///< Energy mode's next predicted drop, if any.

  [[nodiscard]] std::int64_t beatPeriodNs() const noexcept;
};

/// The first boundary of kind `q` at or after `notBeforeNs`. Nothing when the
/// clock has no beat (except `Now`) or `Drop` has no predicted drop.
[[nodiscard]] std::optional<std::int64_t> boundaryAtOrAfter(Quantize q, const ClockView& clock,
                                                           std::int64_t notBeforeNs) noexcept;

struct PlannerConfig {
  std::int64_t frameNs = 16'666'667; ///< One video frame.
  std::uint32_t safetyFrames = 2;    ///< The "+ 2 frames" of T05.
  float unknownEstimateMs = 500.0f;  ///< Used when the cache has never timed this preset (docs/04).
};

struct CuePlan {
  bool valid = false;
  std::int64_t boundaryNs = 0;  ///< The boundary the take will aim for.
  std::int64_t requestByNs = 0; ///< The latest moment the cue may start preparing.
  std::uint32_t skipped = 0;    ///< Boundaries passed over because preparation would not finish in time.
};

/// Picks the earliest boundary the cue can reach, given how long preparing the
/// preset is expected to take (`estimateMs`, from PresetCompileTimeCache).
/// `requestByNs = boundaryNs - estimate - safetyFrames * frameNs`, and is never
/// earlier than `nowNs` for a valid plan (a boundary too close is skipped).
[[nodiscard]] CuePlan planCue(Quantize q, const ClockView& clock, std::int64_t nowNs,
                              std::optional<float> estimateMs, const PlannerConfig& config = {}) noexcept;

/// The boundary exactly one step after `failedBoundaryNs`: where a take goes when
/// its cue was not READY in time. Never skips more than one.
[[nodiscard]] std::optional<std::int64_t> slipOnce(Quantize q, const ClockView& clock,
                                                  std::int64_t failedBoundaryNs) noexcept;

enum class TakeAction : std::uint8_t {
  Wait,    ///< The boundary is still ahead.
  Fire,    ///< The boundary is the next frame and the cue is READY.
  Slip,    ///< The boundary is the next frame and the cue is not READY.
  Expired, ///< No boundary could be computed (the clock was lost).
};

/// Decides what to do on this video frame for an armed take. `nextFrameNs` is
/// the time of the frame about to be rendered. A boundary fires on the frame
/// whose interval contains it, so `fired_at_V - Vb` is 0 frames.
[[nodiscard]] TakeAction decideTake(std::int64_t boundaryNs, std::int64_t nextFrameNs, const PlannerConfig& config,
                                    bool cueReady) noexcept;

} // namespace milkdobs::core
