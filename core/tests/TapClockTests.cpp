// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Tap tempo (docs/08 "The clock leader"). New in MilkDOBS.

#include <array>
#include <cmath>
#include <cstdlib>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/AudioRing.h"
#include "milkdobs/core/StripAnalysis.h"
#include "milkdobs/core/TapClock.h"

using namespace milkdobs::core;

namespace {
constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kStart = 5'000'000'000;
} // namespace

TEST_CASE("taps set tempo and phase, and the clock then runs by itself", "[core][tap]") {
  TapClock clock;
  CHECK_FALSE(clock.clockAt(kStart).valid);
  clock.tap(kStart);
  CHECK_FALSE(clock.clockAt(kStart).valid); // one tap is no tempo
  for (int i = 1; i < 4; ++i) {
    clock.tap(kStart + i * 500 * kMs);
  }
  const ClockView soon = clock.clockAt(kStart + 1510 * kMs);
  REQUIRE(soon.valid);
  CHECK(std::abs(soon.bpm - 120.0) < 1e-6);
  CHECK(soon.nextBeatNs == kStart + 2000 * kMs);
  CHECK(soon.nextBeatInBar == 0); // the first tap was beat 1, so the fifth beat is, too
  CHECK(soon.nextBarIndex == 1);
  const ClockView later = clock.clockAt(kStart + 60'250 * kMs); // a minute later, with no further tap
  CHECK(later.nextBeatNs == kStart + 60'500 * kMs);
  CHECK(later.nextBeatInBar == 121 % 4);
}

TEST_CASE("uneven taps average out, over any number of taps", "[core][tap]") {
  const std::array<std::int64_t, 5> jitter{0, 18, -15, 9, -20}; // ms, a human hand
  TapClock clock;
  for (int i = 0; i < 40; ++i) {
    clock.tap(kStart + (i * 469 + jitter[static_cast<std::size_t>(i) % jitter.size()]) * kMs); // 127.9 BPM
    if (i >= 7) {
      const ClockView v = clock.clockAt(kStart + (i * 469 + 100) * kMs);
      INFO("tap " << i);
      REQUIRE(std::abs(v.bpm - 127.9) < 2.0);
      REQUIRE(std::llabs(v.nextBeatNs - (kStart + (i + 1) * 469 * kMs)) < 25 * kMs);
      REQUIRE(v.nextBeatInBar == static_cast<std::uint32_t>((i + 1) % 4)); // beat 1 does not wander
    }
  }
}

TEST_CASE("a lone tap after a pause moves beat 1 and keeps the tempo; bounces are ignored", "[core][tap]") {
  TapClock clock;
  for (int i = 0; i < 4; ++i) {
    clock.tap(kStart + i * 500 * kMs);
    clock.tap(kStart + i * 500 * kMs + 40 * kMs); // a bouncing key
  }
  CHECK(std::abs(clock.clockAt(kStart + 1600 * kMs).bpm - 120.0) < 1e-6);
  const std::int64_t again = kStart + 10'130 * kMs;
  clock.tap(again);
  const ClockView v = clock.clockAt(again);
  CHECK(std::abs(v.bpm - 120.0) < 1e-6);
  CHECK(v.nextBeatNs == again);
  CHECK(v.nextBeatInBar == 0);

  // Tapping a clearly different tempo starts over instead of averaging the two.
  for (int i = 1; i <= 4; ++i) {
    clock.tap(again + i * 800 * kMs);
  }
  CHECK(std::abs(clock.clockAt(again + 3300 * kMs).bpm - 75.0) < 1e-6);
  clock.scale(2.0);
  CHECK(std::abs(clock.clockAt(again + 3300 * kMs).bpm - 150.0) < 1e-6);
}

TEST_CASE("a strip's tapped tempo replaces the detected one until the music stops", "[core][tap][analysis]") {
  constexpr std::size_t kHop = 512;
  AudioRing ring(65536, 2, 48000);
  StripAnalysis analysis(48000.0);
  std::int64_t now = kStart;
  const auto run = [&](float amplitude, int hops) {
    std::vector<float> block(kHop * 2, 0.0f);
    for (int h = 0; h < hops; ++h) {
      for (std::size_t i = 0; i < block.size(); ++i) {
        block[i] = (i / 2) % 2 == 0 ? amplitude : -amplitude;
      }
      ring.writeStamped(block.data(), kHop, now);
      now += static_cast<std::int64_t>(kHop) * 1'000'000'000 / 48000;
      (void)analysis.pump(ring, 0, now);
    }
  };
  // Tapping works before there is any sound.
  analysis.tap(now);
  analysis.tap(now + 400 * kMs);
  now += 500 * kMs;
  (void)analysis.pump(ring, 0, now);
  REQUIRE(analysis.view().clock.valid);
  CHECK(std::abs(analysis.view().clock.bpm - 150.0) < 1e-6);
  run(0.2f, 200); // about 2 s of sound: the tap still leads
  CHECK(std::abs(analysis.view().clock.bpm - 150.0) < 1e-6);
  CHECK(analysis.view().clock.nextBeatNs >= now - 11 * kMs);
  CHECK(analysis.scaleTempo(0.5)); // on the tapped clock
  run(0.2f, 1);
  CHECK(std::abs(analysis.view().clock.bpm - 75.0) < 1e-6);
  run(0.0f, 300); // more than 2 s of silence: detection takes over again
  CHECK_FALSE(analysis.view().clock.valid);
}
