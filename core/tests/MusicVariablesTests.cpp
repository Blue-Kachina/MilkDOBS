// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// M4 task 5: the music variables on the video clock, the same for both decks. New in MilkDOBS.

#include <cmath>
#include <cstdint>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/MusicVariables.h"

using namespace milkdobs::core;
using Catch::Approx;

namespace {
constexpr std::int64_t kMs = 1'000'000;

ClockView clock120(std::int64_t nextBeatNs, std::uint32_t nextBeatInBar = 1) {
  ClockView c;
  c.valid = true;
  c.bpm = 120.0; // 500 ms a beat
  c.nextBeatNs = nextBeatNs;
  c.nextBeatInBar = nextBeatInBar;
  c.nextBarIndex = 10;
  c.beatsPerBar = 4;
  return c;
}
} // namespace

TEST_CASE("beat phase rises from 0 to just below 1 across a beat", "[core][music]") {
  const ClockView c = clock120(1'000 * kMs);
  CHECK(musicVariablesAt(c, {}, 500 * kMs).beatPhase == Approx(0.0).margin(1e-9));
  CHECK(musicVariablesAt(c, {}, 750 * kMs).beatPhase == Approx(0.5));
  CHECK(musicVariablesAt(c, {}, 999 * kMs).beatPhase == Approx(0.998));
  CHECK(musicVariablesAt(c, {}, 750 * kMs).bpm == 120.0);
}

TEST_CASE("the phases run on past the predicted beat and across the bar", "[core][music]") {
  const ClockView c = clock120(1'000 * kMs, 3); // the next beat is beat 3 of the bar (0-based); the one before is 2
  // Just before the beat: in beat 2 of the bar.
  CHECK(musicVariablesAt(c, {}, 900 * kMs).barPhase == Approx((2.0 + 0.8) / 4.0));
  // 250 ms after it: the director's next beat is later, but the phase continues into beat 3.
  CHECK(musicVariablesAt(c, {}, 1'250 * kMs).beatPhase == Approx(0.5));
  CHECK(musicVariablesAt(c, {}, 1'250 * kMs).barPhase == Approx((3.0 + 0.5) / 4.0));
  // Two more beats and the bar wraps.
  CHECK(musicVariablesAt(c, {}, 1'750 * kMs).barPhase == Approx((0.0 + 0.5) / 4.0));
}

TEST_CASE("bar phase stays in 0 to 1 over a long run in both directions", "[core][music]") {
  const ClockView c = clock120(1'000 * kMs, 0);
  for (std::int64_t t = -5'000; t <= 20'000; t += 7) {
    const auto v = musicVariablesAt(c, {}, t * kMs);
    CHECK(v.beatPhase >= 0.0);
    CHECK(v.beatPhase < 1.0);
    CHECK(v.barPhase >= 0.0);
    CHECK(v.barPhase < 1.0);
  }
}

TEST_CASE("no beat means no phases and no bpm, but the onset still decays", "[core][music]") {
  ClockView none;
  OnsetView onset{true, 1'000 * kMs};
  const auto v = musicVariablesAt(none, onset, 1'000 * kMs + 100 * kMs);
  CHECK(v.bpm == 0.0);
  CHECK(v.beatPhase == 0.0);
  CHECK(v.barPhase == 0.0);
  CHECK(v.onset == Approx(std::exp(-1.0)).epsilon(1e-9)); // one time constant
}

TEST_CASE("onset is 1 at the hit, decays, and is 0 when there was none", "[core][music]") {
  const OnsetView onset{true, 5'000 * kMs};
  CHECK(musicVariablesAt({}, onset, 5'000 * kMs).onset == Approx(1.0));
  CHECK(musicVariablesAt({}, onset, 5'500 * kMs).onset < musicVariablesAt({}, onset, 5'100 * kMs).onset);
  CHECK(musicVariablesAt({}, OnsetView{}, 5'000 * kMs).onset == 0.0);
  CHECK(musicVariablesAt({}, onset, 4'000 * kMs).onset == Approx(1.0)); // an onset "in the future" does not blow up
}

TEST_CASE("both decks get identical variables for the same frame time", "[core][music]") {
  const ClockView c = clock120(1'000 * kMs, 2);
  const OnsetView onset{true, 400 * kMs};
  const auto live = musicVariablesAt(c, onset, 777 * kMs);
  const auto cue = musicVariablesAt(c, onset, 777 * kMs);
  CHECK(live.beatPhase == cue.beatPhase);
  CHECK(live.barPhase == cue.barPhase);
  CHECK(live.bpm == cue.bpm);
  CHECK(live.onset == cue.onset);
}

TEST_CASE("the video-time maths agrees with the sample-time port", "[core][music]") {
  // Same beat grid expressed in samples at 48 kHz and in nanoseconds.
  const double rate = 48000.0;
  for (std::uint32_t inBar = 0; inBar < 4; ++inBar) {
    ClockView c = clock120(2'000 * kMs, inBar);
    BeatSnapshot s;
    s.sampleRate = rate;
    s.bpm = 120.0f;
    s.confidence = 1.0f;
    s.nextBeatSample = static_cast<std::uint64_t>(2.0 * rate);
    s.beatsPerBar = 4;
    s.beatInBar = (inBar + 3) % 4; // the beat before the next one
    for (const double seconds : {1.6, 1.9, 2.0, 2.2, 2.8, 3.3}) {
      const auto samples = static_cast<std::uint64_t>(seconds * rate);
      const auto ns = static_cast<std::int64_t>(seconds * 1.0e9);
      const auto a = presetAudioInputs(s, samples);
      const auto b = musicVariablesAt(c, {}, ns);
      CHECK(b.beatPhase == Approx(a.beatPhase).margin(1e-6));
      CHECK(b.barPhase == Approx(a.barPhase).margin(1e-6));
      CHECK(b.bpm == Approx(a.bpm));
    }
  }
}
