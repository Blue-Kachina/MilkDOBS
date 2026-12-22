// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine Director::run()'s analysis pipeline@9941b15 (docs/03): the same stages in the
// same order, with the results mapped from audio frames to OBS video time.

// One source's listening half (docs/08 "Analysis and the Director"): AudioRing hops in, a beat clock, onsets
// and drops on the video clock out. No OBS, GL or clock of its own.
//
// Threading: one instance belongs to its source's Director thread, which is also the ring's only consumeHop()
// reader. The constructor allocates; pump() does a bounded amount of work for each call.

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "milkdobs/core/AudioRing.h"
#include "milkdobs/core/Boundary.h"
#include "milkdobs/core/MusicVariables.h"
#include "milkdobs/core/TapClock.h"

namespace milkdobs::core {

/// What the decks and the Director read. Trivially copyable, so it crosses threads in a SeqlockSnapshot.
struct MusicView {
  ClockView clock;
  OnsetView onset;
  float level = 0.0f; ///< Short-time RMS of the newest hop (the strip's meter).
};

/// `clock` with its tempo multiplied by `factor`, keeping beats where they were: at half tempo every second beat
/// stays, at double tempo one is added between each pair. `nowNs` is the time the clock was read at.
[[nodiscard]] ClockView scaleClock(const ClockView& clock, double factor, std::int64_t nowNs) noexcept;

class StripAnalysis {
public:
  explicit StripAnalysis(double sampleRate);
  ~StripAnalysis();
  StripAnalysis(const StripAnalysis&) = delete;
  StripAnalysis& operator=(const StripAnalysis&) = delete;

  struct Update {
    std::size_t hops = 0;               ///< Hops consumed by this call.
    std::optional<std::int64_t> dropNs; ///< A drop was detected, at this video time.
  };

  /// Consumes at most `maxHops` waiting hops. `offsetNs` is the strip's visual offset: audio stamped T is seen
  /// at video time T + offsetNs. `nowNs` is the current video time; a stream that has delivered nothing for
  /// kStaleNs, or only silence, has no beat (docs/08 "Silence and missing audio").
  Update pump(AudioRing& ring, std::int64_t offsetNs, std::int64_t nowNs, std::size_t maxHops = 32);

  /// `tempo_scale`: halves or doubles the tempo from here on, to fix a tracker that is an octave out. Presses
  /// add up within 1/4..4; beyond that the call changes nothing and returns false.
  bool scaleTempo(double factor) noexcept;

  /// A tap for this strip, at video time `atNs`. From the second tap on the tapped grid replaces the detected one,
  /// until the music stops for kStaleNs or clearTap() is called (another audio input).
  void tap(std::int64_t atNs) noexcept;
  void clearTap() noexcept { tap_.reset(); }

  [[nodiscard]] const MusicView& view() const noexcept { return view_; }

  static constexpr std::int64_t kStaleNs = 2'000'000'000;

private:
  struct Pipeline;
  std::unique_ptr<Pipeline> pipeline_;
  double sampleRate_;
  double tempoScale_ = 1.0;
  TapClock tap_;
  bool soundSinceTap_ = false;
  std::vector<float> interleaved_;
  std::vector<float> mono_;
  MusicView view_;
  bool heard_ = false;            ///< A non-silent hop has arrived.
  std::int64_t lastSoundNs_ = 0;  ///< nowNs when the last non-silent hop was consumed.
};

} // namespace milkdobs::core
