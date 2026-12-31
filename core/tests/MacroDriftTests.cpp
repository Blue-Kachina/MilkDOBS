// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/MacroDrift.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>

using namespace milkdobs::core;

namespace {

constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kFrame = 16'666'667;
constexpr std::int64_t kBeat = 500 * kMs; // 120 BPM

/// A 4/4 clock at 120 BPM whose first downbeat is at time 0, as the Director would publish it at `ns`.
ClockView clockAt(std::int64_t ns) {
  ClockView c;
  c.valid = true;
  c.bpm = 120.0;
  const std::int64_t next = ns / kBeat + 1;
  c.nextBeatNs = next * kBeat;
  c.nextBeatInBar = static_cast<std::uint32_t>(next % 4);
  c.nextBarIndex = static_cast<std::uint64_t>(next / 4);
  return c;
}

DriftFrame frameAt(std::int64_t ns, float amount = 1.0F, DriftEvery every = DriftEvery::Beat) {
  DriftFrame f;
  f.values.fill(0.5F);
  f.named = 0b0000'1111;
  f.preset = 1;
  f.seed = 1234;
  f.amount = amount;
  f.every = every;
  f.clock = clockAt(ns);
  f.frameNs = ns;
  return f;
}

float farthest(const std::array<float, kMacroCount>& a, const std::array<float, kMacroCount>& b) {
  float out = 0.0F;
  for (std::size_t i = 0; i < a.size(); ++i) {
    out = std::max(out, std::abs(a[i] - b[i]));
  }
  return out;
}

} // namespace

TEST_CASE("drift every: the three spellings and nothing else", "[core][drift]") {
  CHECK(parseDriftEvery("beat") == DriftEvery::Beat);
  CHECK(parseDriftEvery("bar") == DriftEvery::Bar);
  CHECK(parseDriftEvery("4bars") == DriftEvery::FourBars);
  CHECK_FALSE(parseDriftEvery("2bars").has_value());
}

TEST_CASE("drift at amount 0 gives the set values exactly", "[core][drift]") {
  MacroDrift drift;
  for (int n = 0; n < 600; ++n) {
    const DriftFrame f = frameAt(n * kFrame, 0.0F);
    REQUIRE(drift.apply(f) == f.values);
  }
}

TEST_CASE("drift moves only named macros, within its reach, without jumps", "[core][drift]") {
  MacroDrift drift;
  auto before = frameAt(0).values;
  float largest = 0.0F;
  for (int n = 0; n < 3600; ++n) {
    const DriftFrame f = frameAt(n * kFrame);
    const auto out = drift.apply(f);
    for (std::size_t i = 4; i < out.size(); ++i) {
      REQUIRE(out[i] == 0.5F);
    }
    REQUIRE(farthest(out, f.values) <= kDriftReach + 1.0e-6F);
    REQUIRE(farthest(out, before) <= kDriftSlewPerSecond * static_cast<float>(kFrame) * 1.0e-9F + 1.0e-6F);
    largest = std::max(largest, farthest(out, f.values));
    before = out;
  }
  CHECK(largest > 0.1F); // it does move
}

TEST_CASE("drift is the same for the same inputs, and differs with the seed", "[core][drift]") {
  CHECK(driftShape(13.5, 4, DriftEvery::Beat, 0xFF, 7) == driftShape(13.5, 4, DriftEvery::Beat, 0xFF, 7));
  CHECK(driftShape(13.5, 4, DriftEvery::Beat, 0xFF, 7) != driftShape(13.5, 4, DriftEvery::Beat, 0xFF, 8));
}

TEST_CASE("each step, at most two macros get a new target, starting on the boundary", "[core][drift]") {
  for (const auto every : {DriftEvery::Beat, DriftEvery::Bar, DriftEvery::FourBars}) {
    const int beats = every == DriftEvery::Beat ? 1 : every == DriftEvery::Bar ? 4 : 16;
    for (int step = 1; step < 40; ++step) {
      const double start = step * beats;
      const auto before = driftShape(start - 0.001, 4, every, 0xFF, 7);
      const auto at = driftShape(start, 4, every, 0xFF, 7);
      const auto glided = driftShape(start + 0.999999, 4, every, 0xFF, 7);
      CHECK(farthest(before, at) < 0.01F); // no jump on the boundary
      int moved = 0;
      for (std::size_t i = 0; i < at.size(); ++i) {
        moved += std::abs(glided[i] - at[i]) > 0.001F ? 1 : 0;
      }
      CHECK(moved <= 2);
    }
  }
}

TEST_CASE("a target past an end is reflected back", "[core][drift]") {
  MacroDrift drift;
  for (int n = 0; n < 1800; ++n) {
    DriftFrame f = frameAt(n * kFrame);
    f.values = {0.0F, 1.0F, 0.02F, 0.98F, 0.0F, 0.0F, 0.0F, 0.0F};
    const auto out = drift.apply(f);
    for (const float v : out) {
      REQUIRE(v >= 0.0F);
      REQUIRE(v <= 1.0F);
    }
  }
}

TEST_CASE("a moved macro stops drifting until the second bar boundary", "[core][drift]") {
  MacroDrift drift;
  std::int64_t ns = 0;
  for (; ns < 9'000 * kMs; ns += kFrame) {
    (void)drift.apply(frameAt(ns));
  }
  bool others = false;
  bool again = false;
  for (; ns < 20'000 * kMs; ns += kFrame) {
    DriftFrame f = frameAt(ns);
    f.values[0] = 0.7F; // changed in bar 4 (8 s to 10 s): the second boundary after it is at 12 s
    const auto out = drift.apply(f);
    if (ns < 12'000 * kMs) {
      REQUIRE(out[0] == 0.7F);
      others = others || out[1] != 0.5F;
    } else {
      again = again || std::abs(out[0] - 0.7F) > 0.02F;
    }
  }
  CHECK(others);
  CHECK(again);
}

TEST_CASE("another preset on the deck starts without drift", "[core][drift]") {
  MacroDrift drift;
  for (std::int64_t ns = 0; ns < 5'000 * kMs; ns += kFrame) {
    (void)drift.apply(frameAt(ns));
  }
  DriftFrame f = frameAt(5'000 * kMs);
  f.preset = 2;
  CHECK(drift.apply(f) == f.values);
}

TEST_CASE("with no beat, or amount 0, the offsets glide out", "[core][drift]") {
  const bool stopByClock = GENERATE_COPY(true, false);
  MacroDrift drift;
  std::int64_t ns = 0;
  std::array<float, kMacroCount> before{};
  for (; ns < 5'250 * kMs; ns += kFrame) {
    before = drift.apply(frameAt(ns));
  }
  REQUIRE(farthest(before, frameAt(0).values) > 0.01F);
  std::array<float, kMacroCount> out{};
  for (int n = 0; n < 60; ++n, ns += kFrame) {
    DriftFrame f = frameAt(ns, stopByClock ? 1.0F : 0.0F);
    f.clock.valid = !stopByClock;
    out = drift.apply(f);
    REQUIRE(farthest(out, before) <= kDriftSlewPerSecond * static_cast<float>(kFrame) * 1.0e-9F + 1.0e-6F);
    before = out;
  }
  CHECK(out == frameAt(0).values);
}

TEST_CASE("a clock that locks again, or a parked deck that resumes, makes no jump", "[core][drift]") {
  MacroDrift drift;
  std::array<float, kMacroCount> before{};
  std::int64_t ns = 0;
  for (; ns < 7'000 * kMs; ns += kFrame) {
    before = drift.apply(frameAt(ns));
  }
  const float limit = kDriftSlewPerSecond * kDriftLongestStep + 1.0e-6F;
  DriftFrame relocked = frameAt(ns);
  relocked.clock = clockAt(ns + 137'000 * kMs);
  relocked.clock.nextBeatNs = ns + 100 * kMs;
  auto out = drift.apply(relocked);
  CHECK(farthest(out, before) <= limit);
  before = out;
  out = drift.apply(frameAt(ns + 60'000 * kMs));
  CHECK(farthest(out, before) <= limit);
}
