// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T05 (Director lookahead with a fake clock) and the boundary maths T13 builds on.
// New in MilkDOBS. No threads, no wall clock: time is a number the test owns.

#include <cmath>
#include <cstdint>
#include <optional>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/Boundary.h"

using namespace milkdobs::core;

namespace {

constexpr std::int64_t kFrame = 16'666'667; // 60 fps
constexpr std::int64_t kMs = 1'000'000;

/// A steady beat grid whose bar 0 starts at `anchorNs`. The ClockView a
/// Director would publish at any instant is derived from it.
struct FakeGrid {
  double bpm = 120.0;
  std::int64_t anchorNs = 0;
  std::uint32_t beatsPerBar = 4;
  std::optional<std::int64_t> drop;

  [[nodiscard]] std::int64_t period() const { return static_cast<std::int64_t>(std::llround(60.0e9 / bpm)); }

  [[nodiscard]] ClockView viewAt(std::int64_t nowNs) const {
    ClockView view;
    view.valid = true;
    view.bpm = bpm;
    view.beatsPerBar = beatsPerBar;
    const std::int64_t n = (nowNs - anchorNs) / period() + ((nowNs - anchorNs) % period() >= 0 ? 1 : 0);
    view.nextBeatNs = anchorNs + n * period();
    view.nextBeatInBar = static_cast<std::uint32_t>(n % beatsPerBar);
    view.nextBarIndex = static_cast<std::uint64_t>(n / beatsPerBar);
    view.nextDropNs = drop;
    return view;
  }
};

bool isDownbeat(const FakeGrid& g, std::int64_t t) { return (t - g.anchorNs) % (g.period() * g.beatsPerBar) == 0; }

std::int64_t leadFor(float estimateMs) {
  return static_cast<std::int64_t>(std::llround(static_cast<double>(estimateMs) * 1.0e6)) + 2 * kFrame;
}

} // namespace

TEST_CASE("quantize names round-trip and unknown names are rejected", "[core][boundary]") {
  for (const auto q : {Quantize::Now, Quantize::Beat, Quantize::Bar, Quantize::Bars2, Quantize::Bars4, Quantize::Bars8,
                       Quantize::Drop}) {
    const auto parsed = parseQuantize(quantizeName(q));
    REQUIRE(parsed.has_value());
    CHECK(*parsed == q);
  }
  CHECK_FALSE(parseQuantize("").has_value());
  CHECK_FALSE(parseQuantize("Bar").has_value()); // names are exact
  CHECK_FALSE(parseQuantize("16bars").has_value());
}

TEST_CASE("boundaryAtOrAfter: beat, bar and N-bar boundaries are exact", "[core][boundary][t13]") {
  const FakeGrid grid; // 120 BPM: beat 500 ms, bar 2 s, anchored at 0
  const std::int64_t now = 1'234 * kMs;
  const ClockView view = grid.viewAt(now);

  const auto beat = boundaryAtOrAfter(Quantize::Beat, view, now);
  REQUIRE(beat);
  CHECK(*beat == 1'500 * kMs);

  const auto bar = boundaryAtOrAfter(Quantize::Bar, view, now);
  REQUIRE(bar);
  CHECK(*bar == 2'000 * kMs);
  CHECK(isDownbeat(grid, *bar));

  const auto bars2 = boundaryAtOrAfter(Quantize::Bars2, view, now);
  REQUIRE(bars2);
  CHECK(*bars2 == 4'000 * kMs); // bar index 2 is the next even one
  const auto bars4 = boundaryAtOrAfter(Quantize::Bars4, view, now);
  REQUIRE(bars4);
  CHECK(*bars4 == 8'000 * kMs); // bar index 4
  const auto bars8 = boundaryAtOrAfter(Quantize::Bars8, view, now);
  REQUIRE(bars8);
  CHECK(*bars8 == 16'000 * kMs); // bar index 8

  // A boundary exactly at notBefore counts ("at or after").
  CHECK(*boundaryAtOrAfter(Quantize::Bar, view, 2'000 * kMs) == 2'000 * kMs);
  CHECK(*boundaryAtOrAfter(Quantize::Bar, view, 2'000 * kMs + 1) == 4'000 * kMs);
}

TEST_CASE("boundaryAtOrAfter: every N-bar boundary is a downbeat on a bar index divisible by N",
          "[core][boundary][t13]") {
  for (const double bpm : {70.0, 90.0, 120.0, 127.5, 174.0}) {
    FakeGrid grid;
    grid.bpm = bpm;
    grid.anchorNs = 37 * kMs;
    for (std::int64_t now = 0; now < 90'000 * kMs; now += 777 * kMs) {
      const ClockView view = grid.viewAt(now);
      for (const auto& [q, every] : {std::pair{Quantize::Bar, 1}, {Quantize::Bars2, 2}, {Quantize::Bars4, 4},
                                    {Quantize::Bars8, 8}}) {
        const auto t = boundaryAtOrAfter(q, view, now);
        REQUIRE(t);
        REQUIRE(*t >= now);
        REQUIRE(isDownbeat(grid, *t));
        const std::int64_t bar = (*t - grid.anchorNs) / (grid.period() * 4);
        REQUIRE(bar % every == 0);
        // It is the first such: one bar-multiple earlier would be before `now`.
        REQUIRE(*t - grid.period() * 4 * every < now);
      }
    }
  }
}

TEST_CASE("boundaryAtOrAfter: no clock means no beat boundary, but 'now' always works", "[core][boundary]") {
  const ClockView none; // valid = false
  CHECK_FALSE(boundaryAtOrAfter(Quantize::Beat, none, 5).has_value());
  CHECK_FALSE(boundaryAtOrAfter(Quantize::Bar, none, 5).has_value());
  CHECK_FALSE(boundaryAtOrAfter(Quantize::Drop, none, 5).has_value());
  CHECK(boundaryAtOrAfter(Quantize::Now, none, 5) == std::optional<std::int64_t>(5));

  ClockView zero;
  zero.valid = true;
  zero.bpm = 0.0; // a zero tempo must not divide by zero
  CHECK_FALSE(boundaryAtOrAfter(Quantize::Beat, zero, 5).has_value());
}

TEST_CASE("boundaryAtOrAfter: drop uses the predicted drop and is never 'now'", "[core][boundary]") {
  FakeGrid grid;
  grid.drop = 9'000 * kMs;
  const ClockView view = grid.viewAt(1'000 * kMs);
  CHECK(boundaryAtOrAfter(Quantize::Drop, view, 1'000 * kMs) == std::optional<std::int64_t>(9'000 * kMs));
  CHECK_FALSE(boundaryAtOrAfter(Quantize::Drop, view, 9'000 * kMs + 1).has_value()); // already past: wait for the next
}

TEST_CASE("T05: a cue is requested at least estimate + 2 frames before its boundary", "[core][boundary][t05]") {
  const FakeGrid grid;
  for (const Quantize q : {Quantize::Beat, Quantize::Bar, Quantize::Bars2, Quantize::Bars4}) {
    for (const float estimateMs : {0.0f, 5.0f, 80.0f, 250.0f, 900.0f, 1'900.0f}) {
      for (std::int64_t now = 100 * kMs; now < 20'000 * kMs; now += 313 * kMs) {
        const ClockView view = grid.viewAt(now);
        const CuePlan plan = planCue(q, view, now, estimateMs);
        REQUIRE(plan.valid);
        const std::int64_t lead = leadFor(estimateMs);
        // Enough time: the cue can start now or later, and still finish 2 frames early.
        REQUIRE(plan.boundaryNs - plan.requestByNs == lead);
        REQUIRE(plan.requestByNs >= now);
        // It is the earliest boundary that gives that much time.
        const auto earlier = boundaryAtOrAfter(q, view, now + lead);
        REQUIRE(earlier);
        REQUIRE(*earlier == plan.boundaryNs);
      }
    }
  }
}

TEST_CASE("T05: a preset never timed before uses the configured default estimate", "[core][boundary][t05]") {
  const FakeGrid grid;
  const ClockView view = grid.viewAt(1'000 * kMs);
  PlannerConfig config;
  CHECK(config.unknownEstimateMs == 500.0f); // docs/04
  config.unknownEstimateMs = 700.0f;
  const CuePlan unknown = planCue(Quantize::Beat, view, 1'000 * kMs, std::nullopt, config);
  const CuePlan known = planCue(Quantize::Beat, view, 1'000 * kMs, 700.0f, config);
  REQUIRE(unknown.valid);
  CHECK(unknown.boundaryNs == known.boundaryNs);
  CHECK(unknown.requestByNs == known.requestByNs);
  // A nonsense estimate is treated as unknown, never as "free".
  const CuePlan negative = planCue(Quantize::Beat, view, 1'000 * kMs, -5.0f, config);
  CHECK(negative.boundaryNs == known.boundaryNs);
}

TEST_CASE("T05: a preset that takes too long skips boundaries rather than being rushed", "[core][boundary][t05]") {
  const FakeGrid grid;
  const std::int64_t now = 100 * kMs;
  const ClockView view = grid.viewAt(now);

  const CuePlan quick = planCue(Quantize::Bar, view, now, 100.0f);
  REQUIRE(quick.valid);
  CHECK(quick.skipped == 0);
  CHECK(quick.boundaryNs == 2'000 * kMs);

  const CuePlan slow = planCue(Quantize::Bar, view, now, 4'500.0f); // 4.5 s of compiling
  REQUIRE(slow.valid);
  CHECK(slow.skipped == 2);                    // the bars at 2 s and 4 s are passed over
  CHECK(slow.boundaryNs == 6'000 * kMs);       // 100 ms + 4.5 s + 2 frames lands before 6 s
  CHECK(slow.requestByNs >= now);
  CHECK(slow.boundaryNs - slow.requestByNs == leadFor(4'500.0f));

  const CuePlan absurd = planCue(Quantize::Bar, view, now, 3'600'000.0f); // an hour
  REQUIRE(absurd.valid);
  CHECK(absurd.skipped == 64); // bounded: the count stops, the plan stays valid
  CHECK(absurd.boundaryNs - absurd.requestByNs == leadFor(3'600'000.0f));
}

TEST_CASE("T05: with no clock a beat-quantized cue cannot be planned, a 'now' cue can", "[core][boundary][t05]") {
  const ClockView none;
  CHECK_FALSE(planCue(Quantize::Bar, none, 0, 100.0f).valid);
  const CuePlan now = planCue(Quantize::Now, none, 1'000, 100.0f);
  REQUIRE(now.valid);
  CHECK(now.skipped == 0);
  CHECK(now.boundaryNs - now.requestByNs == leadFor(100.0f));
}

TEST_CASE("T05: a slip is exactly one boundary", "[core][boundary][t05]") {
  const FakeGrid grid;
  const ClockView view = grid.viewAt(100 * kMs);
  struct Case {
    Quantize q;
    std::int64_t spacing;
  };
  for (const Case c : {Case{Quantize::Beat, 500 * kMs}, Case{Quantize::Bar, 2'000 * kMs},
                       Case{Quantize::Bars2, 4'000 * kMs}, Case{Quantize::Bars4, 8'000 * kMs},
                       Case{Quantize::Bars8, 16'000 * kMs}}) {
    auto boundary = boundaryAtOrAfter(c.q, view, 100 * kMs);
    REQUIRE(boundary);
    for (int i = 0; i < 6; ++i) {
      const auto next = slipOnce(c.q, view, *boundary);
      REQUIRE(next);
      REQUIRE(*next - *boundary == c.spacing); // not zero (stuck), not two (skipping one)
      // And nothing lies strictly between them.
      REQUIRE(*boundaryAtOrAfter(c.q, view, *boundary + 1) == *next);
      boundary = next;
    }
  }
  CHECK_FALSE(slipOnce(Quantize::Drop, view, 5'000 * kMs).has_value()); // no later drop is known
}

TEST_CASE("T05: a tempo change while waiting re-plans, and a cue still not READY slips exactly one new boundary",
          "[core][boundary][t05]") {
  FakeGrid grid;
  grid.bpm = 120.0;
  std::int64_t now = 100 * kMs;

  CuePlan plan = planCue(Quantize::Bar, grid.viewAt(now), now, 700.0f);
  REQUIRE(plan.valid);
  CHECK(plan.boundaryNs == 2'000 * kMs);

  // 600 ms later the tempo jumps to 150 BPM, re-anchored on the beat just played.
  now = 700 * kMs;
  FakeGrid faster;
  faster.bpm = 150.0; // beat 400 ms, bar 1.6 s
  faster.anchorNs = 500 * kMs; // beat 1 was at 500 ms; the grid restarts there as bar 0
  const ClockView after = faster.viewAt(now);
  const CuePlan replanned = planCue(Quantize::Bar, after, now, 700.0f - 600.0f); // 100 ms of work left
  REQUIRE(replanned.valid);
  CHECK(replanned.boundaryNs == 500 * kMs + 1'600 * kMs); // the first downbeat of the new grid
  CHECK(replanned.boundaryNs - replanned.requestByNs == leadFor(100.0f));
  CHECK(replanned.requestByNs >= now);

  // The cue is slower than hoped and is not READY when that boundary arrives.
  // A frame covers [start, start + frame): the boundary belongs to the frame after one that ends on it.
  PlannerConfig config;
  CHECK(decideTake(replanned.boundaryNs, replanned.boundaryNs - kFrame, config, false) == TakeAction::Wait);
  CHECK(decideTake(replanned.boundaryNs, replanned.boundaryNs - kFrame + 1, config, false) == TakeAction::Slip);
  const auto slipped = slipOnce(Quantize::Bar, after, replanned.boundaryNs);
  REQUIRE(slipped);
  CHECK(*slipped - replanned.boundaryNs == 1'600 * kMs); // exactly one bar of the NEW tempo
}

TEST_CASE("decideTake fires on the frame whose interval contains the boundary", "[core][boundary][t14]") {
  const PlannerConfig config;
  const std::int64_t boundary = 10'000 * kMs;
  // Frame starting 2 frames earlier: still waiting.
  CHECK(decideTake(boundary, boundary - 2 * kFrame, config, true) == TakeAction::Wait);
  // The frame that ends just after the boundary: fire (0 frames of error).
  CHECK(decideTake(boundary, boundary - kFrame + 1, config, true) == TakeAction::Fire);
  CHECK(decideTake(boundary, boundary, config, true) == TakeAction::Fire);
  // Boundary already behind us (a late frame): still fires once, never waits again.
  CHECK(decideTake(boundary, boundary + 3 * kFrame, config, true) == TakeAction::Fire);
  // Not ready: slip instead of firing a half-prepared preset.
  CHECK(decideTake(boundary, boundary, config, false) == TakeAction::Slip);
}
