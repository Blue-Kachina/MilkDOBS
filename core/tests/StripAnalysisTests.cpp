// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/StripAnalysis.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdint>
#include <type_traits>
#include <vector>

using namespace milkdobs::core;

namespace {

constexpr std::uint32_t kRate = 48000;
constexpr std::size_t kPacket = 480;
constexpr std::int64_t kStartNs = 5'000'000'000'000; // OBS time is not zero-based

/// A decaying 60 Hz hit on every beat, in 10 ms packets stamped like OBS stamps them.
class ClickSource {
public:
  explicit ClickSource(double bpm) : period_(60.0 / bpm * kRate) {}
  void packet(AudioRing& ring, bool silent = false) {
    std::vector<float> out(kPacket * 2);
    for (std::size_t i = 0; i < kPacket; ++i) {
      const double t = std::fmod(static_cast<double>(frame_ + i), period_) / kRate;
      const auto x = silent ? 0.0F : static_cast<float>(0.8 * std::exp(-t * 30.0) * std::sin(2.0 * 3.141592653589793 * 60.0 * t));
      out[2 * i] = x;
      out[2 * i + 1] = x;
    }
    ring.writeStamped(out.data(), kPacket, now());
    frame_ += kPacket;
  }
  [[nodiscard]] std::int64_t now() const {
    return kStartNs + static_cast<std::int64_t>(frame_) * 1'000'000'000 / kRate;
  }
  /// Distance from `ns` to the nearest beat, in ms.
  [[nodiscard]] double beatErrorMs(std::int64_t ns) const {
    const double frames = static_cast<double>(ns - kStartNs) * 1e-9 * kRate;
    return std::abs(std::remainder(frames, period_)) / kRate * 1000.0;
  }

private:
  double period_;
  std::uint64_t frame_ = 0;
};

} // namespace

TEST_CASE("StripAnalysis puts the beat of a click track on the video clock", "[analysis][strip]") {
  static_assert(std::is_trivially_copyable_v<MusicView>);
  AudioRing ring(65536, 2, kRate);
  StripAnalysis analysis(kRate);
  ClickSource clicks(128.0);
  constexpr std::int64_t offset = 100'000'000;
  for (int i = 0; i < 2000; ++i) { // 20 s
    clicks.packet(ring);
    analysis.pump(ring, offset, clicks.now());
  }
  const MusicView& view = analysis.view();
  REQUIRE(view.clock.valid);
  CHECK_THAT(view.clock.bpm, Catch::Matchers::WithinAbs(128.0, 2.0));
  CHECK(view.clock.nextBeatNs > clicks.now() + offset - 50'000'000);
  CHECK(view.clock.nextBeatNs < clicks.now() + offset + 600'000'000);
  CHECK(clicks.beatErrorMs(view.clock.nextBeatNs - offset) < 70.0); // MilkDAWp2's beat tolerance (thresholds.json)
  CHECK(view.onset.has);
  CHECK(view.level > 0.0F);
}

TEST_CASE("StripAnalysis never loses the beat of a steady click, whatever the packet size", "[analysis][strip]") {
  for (const int packetsPerPump : {1, 2, 9}) { // 10, 20 and 90 ms: capture devices, wav files, PCM in an mkv
    AudioRing ring(65536, 2, kRate);
    StripAnalysis analysis(kRate);
    ClickSource clicks(128.0);
    for (int i = 0; i < 6000; i += packetsPerPump) { // 60 s
      for (int k = 0; k < packetsPerPump; ++k) {
        clicks.packet(ring);
      }
      analysis.pump(ring, 0, clicks.now());
      if (i > 300) {
        INFO("packets per pump " << packetsPerPump << ", at " << i / 100.0 << " s");
        REQUIRE(analysis.view().clock.valid);
        REQUIRE_THAT(analysis.view().clock.bpm, Catch::Matchers::WithinAbs(128.0, 2.0));
      }
    }
  }
}

TEST_CASE("StripAnalysis has no beat before sound, in silence, or when audio stops", "[analysis][strip]") {
  AudioRing ring(65536, 2, kRate);
  StripAnalysis analysis(kRate);
  ClickSource clicks(120.0);
  for (int i = 0; i < 300; ++i) {
    clicks.packet(ring, true);
    analysis.pump(ring, 0, clicks.now());
  }
  CHECK_FALSE(analysis.view().clock.valid);
  for (int i = 0; i < 1500; ++i) {
    clicks.packet(ring);
    analysis.pump(ring, 0, clicks.now());
  }
  REQUIRE(analysis.view().clock.valid);

  SECTION("silence") {
    for (int i = 0; i < 250; ++i) {
      clicks.packet(ring, true);
      analysis.pump(ring, 0, clicks.now());
    }
    CHECK_FALSE(analysis.view().clock.valid);
  }
  SECTION("nothing arrives") {
    CHECK(analysis.pump(ring, 0, clicks.now() + StripAnalysis::kStaleNs + 1'000'000'000).hops == 0);
    CHECK_FALSE(analysis.view().clock.valid);
    CHECK(analysis.view().level == 0.0F);
  }
}

TEST_CASE("StripAnalysis bounds the work of one call", "[analysis][strip]") {
  AudioRing ring(65536, 2, kRate);
  StripAnalysis analysis(kRate);
  ClickSource clicks(120.0);
  for (int i = 0; i < 100; ++i) {
    clicks.packet(ring);
  }
  CHECK(analysis.pump(ring, 0, clicks.now(), 4).hops == 4);
  CHECK(analysis.pump(ring, 0, clicks.now(), 1000).hops > 4);
}

TEST_CASE("tempo_scale keeps the beats on the grid at half and double tempo", "[core][analysis][clock]") {
  ClockView clock; // 120 BPM: a beat every 0.5 s. Beat n (from 0) is at n * 0.5 s.
  clock.valid = true;
  clock.bpm = 120.0;
  clock.beatsPerBar = 4;
  const auto at = [&](std::int64_t nowNs) {
    ClockView c = clock;
    const std::int64_t beat = (nowNs + 499'999'999) / 500'000'000;
    c.nextBeatNs = beat * 500'000'000;
    c.nextBeatInBar = static_cast<std::uint32_t>(beat % 4);
    c.nextBarIndex = static_cast<std::uint64_t>(beat / 4);
    return c;
  };
  for (std::int64_t now = 100'000'000; now < 20'000'000'000; now += 70'000'000) {
    for (const double factor : {0.5, 2.0}) {
      const ClockView s = scaleClock(at(now), factor, now);
      const auto period = static_cast<std::int64_t>(500'000'000 / factor);
      INFO("now " << now << " factor " << factor);
      REQUIRE(s.bpm == 120.0 * factor);
      REQUIRE(s.nextBeatNs >= now);
      REQUIRE(s.nextBeatNs - now < period);
      REQUIRE(s.nextBeatNs % period == 0);
      const std::int64_t n = s.nextBeatNs / period;
      REQUIRE(s.nextBeatInBar == static_cast<std::uint32_t>(n % 4));
      REQUIRE(s.nextBarIndex == static_cast<std::uint64_t>(n / 4));
    }
  }
  CHECK_FALSE(scaleClock(ClockView{}, 2.0, 0).valid);

  StripAnalysis analysis(48000.0);
  CHECK(analysis.scaleTempo(2.0));
  CHECK(analysis.scaleTempo(2.0));
  CHECK_FALSE(analysis.scaleTempo(2.0)); // 8x: refused
  CHECK(analysis.scaleTempo(0.5));
}
