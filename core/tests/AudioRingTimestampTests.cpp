// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T02 (docs/11-verification.md): the AudioRing timestamp index. New in MilkDOBS.

#include <atomic>
#include <cstdint>
#include <random>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/AudioRing.h"

using milkdobs::core::AudioRing;
using Status = AudioRing::MapStatus;

namespace {

constexpr std::uint32_t kRate = 48000;

std::int64_t durationNs(std::uint64_t frames) {
  return static_cast<std::int64_t>(frames * 1'000'000'000ULL / kRate);
}

struct Sent {
  std::uint64_t start;
  std::int64_t ts;
  std::uint32_t frames;
};

/// Writes stereo packets and remembers what it sent, so the tests have ground truth.
struct Feeder {
  AudioRing ring;
  std::vector<Sent> sent;
  std::int64_t nextTs = 1'000'000'000;
  std::uint64_t frameCursor = 0;
  std::vector<float> scratch = std::vector<float>(4096 * 2, 0.25f);

  explicit Feeder(std::size_t capacity, std::size_t indexPackets = 4096) : ring(capacity, 2, kRate, indexPackets) {}

  void packet(std::uint32_t frames) {
    ring.writeStamped(scratch.data(), frames, nextTs);
    sent.push_back({frameCursor, nextTs, frames});
    frameCursor += frames;
    nextTs += durationNs(frames);
  }
  void skipTime(std::int64_t ns) { nextTs += ns; }
};

std::uint64_t expectedFrame(const Sent& s, std::int64_t ts) {
  return s.start + static_cast<std::uint64_t>(ts - s.ts) * kRate / 1'000'000'000ULL;
}

} // namespace

TEST_CASE("timestamp index: an empty ring has no mapping", "[core][audioring][t02]") {
  AudioRing ring(1024, 2, kRate);
  CHECK(ring.frameAtTime(0).status == Status::NoData);
  std::int64_t ts = 0;
  CHECK_FALSE(ring.timeAtFrame(0, ts));
}

TEST_CASE("timestamp index: random packet sizes map exactly, across 1,000 ring cycles", "[core][audioring][t02]") {
  constexpr std::size_t kCapacity = 65536;
  Feeder feeder(kCapacity);
  std::mt19937 rng(0x5EED);
  std::uniform_int_distribution<std::uint32_t> size(1, 4096);

  std::uint64_t checks = 0;
  while (feeder.frameCursor < 1000ULL * kCapacity) {
    feeder.packet(size(rng));
    // Check a few recent packets after every write.
    const std::size_t recent = std::min<std::size_t>(feeder.sent.size(), 6);
    for (std::size_t i = 0; i < recent; ++i) {
      const Sent& s = feeder.sent[feeder.sent.size() - 1 - i];
      // Sample the first, a middle and the last frame of the packet.
      for (const std::uint32_t frame : {0u, s.frames / 2, s.frames - 1}) {
        const std::int64_t when = s.ts + durationNs(frame);
        const auto m = feeder.ring.frameAtTime(when);
        const bool newest = (i == 0);
        REQUIRE((m.status == Status::Exact || (newest && m.status == Status::Late)));
        REQUIRE(m.packetStart == s.start);
        REQUIRE(m.packetFrames == s.frames);
        REQUIRE(m.frame >= s.start);
        REQUIRE(m.frame <= s.start + s.frames);
        if (m.status == Status::Exact) {
          REQUIRE(m.frame == expectedFrame(s, when));
        }
        ++checks;
      }
    }
  }
  CHECK(checks > 100000);
  CHECK(feeder.ring.gapCount() == 0);
  CHECK(feeder.ring.resetCount() == 0);
}

TEST_CASE("timestamp index: a time after the newest packet is Late and points at the newest frame",
          "[core][audioring][t02]") {
  Feeder feeder(8192);
  feeder.packet(480);
  feeder.packet(480);
  const auto m = feeder.ring.frameAtTime(feeder.nextTs + 5'000'000);
  CHECK(m.status == Status::Late);
  CHECK(m.frame == feeder.frameCursor);
}

TEST_CASE("timestamp index: a time before the oldest remembered packet is Early", "[core][audioring][t02]") {
  Feeder feeder(1 << 20, 4); // remembers only 4 packets
  for (int i = 0; i < 10; ++i) {
    feeder.packet(480);
  }
  const auto m = feeder.ring.frameAtTime(feeder.sent[1].ts + 100);
  CHECK(m.status == Status::Early);
  CHECK(m.frame == feeder.sent[6].start);
}

TEST_CASE("timestamp index: a gap is reported and never interpolated across", "[core][audioring][t02]") {
  Feeder feeder(65536);
  feeder.packet(480);
  feeder.packet(480);
  const Sent before = feeder.sent.back();
  feeder.skipTime(50'000'000); // 50 ms of missing audio
  feeder.packet(480);
  feeder.packet(480);
  REQUIRE(feeder.ring.gapCount() == 1);
  REQUIRE(feeder.ring.resetCount() == 0);

  const std::int64_t gapEnd = before.ts + durationNs(before.frames);
  for (const std::int64_t when : {gapEnd + 1, gapEnd + 25'000'000, gapEnd + 49'000'000}) {
    const auto m = feeder.ring.frameAtTime(when);
    CHECK(m.status == Status::InGap);
    CHECK(m.frame == before.start + before.frames); // where audio resumes, not a value between the two sides
  }
  // Both sides of the gap still map exactly.
  CHECK(feeder.ring.frameAtTime(before.ts + 1'000'000).status == Status::Exact);
  const Sent& after = feeder.sent[2];
  CHECK(feeder.ring.frameAtTime(after.ts + 1'000'000).status == Status::Exact);
}

TEST_CASE("timestamp index: time running backwards is a reset, and times beyond it are Discontinuous",
          "[core][audioring][t02]") {
  Feeder feeder(65536);
  feeder.packet(480);
  feeder.packet(480);
  const std::int64_t oldTs = feeder.sent.back().ts;
  feeder.nextTs -= 400'000'000; // the clock jumps back 400 ms
  feeder.packet(480);
  feeder.packet(480);
  CHECK(feeder.ring.resetCount() == 1);

  // A time just before the first packet on the new clock cannot be placed safely:
  // the older packets were stamped on a clock that no longer applies.
  CHECK(feeder.ring.frameAtTime(feeder.sent[2].ts - 1'000'000).status == Status::Discontinuous);
  // A time from the old clock is simply later than anything the new clock has stamped.
  CHECK(feeder.ring.frameAtTime(oldTs).status == Status::Late);
  // After the reset, times map normally.
  const Sent& fresh = feeder.sent.back();
  const auto m = feeder.ring.frameAtTime(fresh.ts + 1'000'000);
  CHECK((m.status == Status::Exact || m.status == Status::Late));
}

TEST_CASE("timestamp index: a small timestamp jitter is not a gap", "[core][audioring][t02]") {
  Feeder feeder(65536);
  feeder.packet(480);
  feeder.skipTime(1'500'000); // inside the default 2 ms tolerance
  feeder.packet(480);
  feeder.skipTime(-1'500'000);
  feeder.packet(480);
  CHECK(feeder.ring.gapCount() == 0);
  CHECK(feeder.ring.resetCount() == 0);
}

TEST_CASE("timestamp index: unstamped writes break continuity", "[core][audioring][t02]") {
  Feeder feeder(65536);
  feeder.packet(480);
  std::vector<float> silence(480 * 2, 0.0f);
  feeder.ring.write(silence.data(), 480); // frames with no timestamp
  feeder.frameCursor += 480;
  feeder.nextTs += durationNs(480);
  feeder.packet(480);
  CHECK(feeder.ring.gapCount() == 1);

  // The unstamped frames have no time; the stamped ones do.
  std::int64_t ts = 0;
  CHECK_FALSE(feeder.ring.timeAtFrame(480 + 10, ts));
  CHECK(feeder.ring.timeAtFrame(10, ts));
  CHECK(ts == feeder.sent[0].ts + durationNs(10));
}

TEST_CASE("timestamp index: a frame the ring has overwritten reports Evicted", "[core][audioring][t02]") {
  Feeder feeder(1024, 4096); // ring holds 1024 frames, the index remembers far more
  for (int i = 0; i < 200; ++i) {
    feeder.packet(64);
  }
  const auto old = feeder.ring.frameAtTime(feeder.sent[10].ts + 1000);
  CHECK(old.status == Status::Evicted);
  const auto recent = feeder.ring.frameAtTime(feeder.sent[199].ts + 1000);
  CHECK(recent.status == Status::Exact);
}

TEST_CASE("timestamp index: timeAtFrame round-trips frameAtTime", "[core][audioring][t02]") {
  Feeder feeder(65536);
  std::mt19937 rng(7);
  std::uniform_int_distribution<std::uint32_t> size(1, 2000);
  for (int i = 0; i < 20; ++i) {
    feeder.packet(size(rng));
  }
  for (const Sent& s : feeder.sent) {
    std::int64_t ts = 0;
    REQUIRE(feeder.ring.timeAtFrame(s.start, ts));
    CHECK(ts == s.ts);
    const auto m = feeder.ring.frameAtTime(ts);
    CHECK(m.frame == s.start);
  }
}

TEST_CASE("timestamp index: contention. A reader never sees a torn packet while the writer laps the index",
          "[core][audioring][t02][threads]") {
  constexpr std::size_t kIndex = 8; // tiny, so the writer laps it constantly
  AudioRing ring(4096, 2, kRate, kIndex);
  std::atomic<bool> stop{false};
  std::atomic<std::uint64_t> badMappings{0};
  std::atomic<std::uint64_t> queries{0};

  std::thread reader([&] {
    std::mt19937 rng(99);
    while (!stop.load(std::memory_order_relaxed)) {
      // Packet n is stamped n * 10 ms and holds 480 frames starting at n * 480.
      const std::int64_t when = std::int64_t{1'000'000'000} + static_cast<std::int64_t>(rng() % 20000) * 1'000'000;
      const auto m = ring.frameAtTime(when);
      queries.fetch_add(1, std::memory_order_relaxed);
      if (m.status == Status::Exact) {
        const std::uint64_t n = m.packetStart / 480;
        const bool consistent = m.packetStart == n * 480 && m.packetFrames == 480 && m.frame >= m.packetStart &&
                                m.frame < m.packetStart + 480 &&
                                m.packetStart == (static_cast<std::uint64_t>(when - 1'000'000'000) / 10'000'000) * 480;
        if (!consistent) {
          badMappings.fetch_add(1, std::memory_order_relaxed);
        }
      }
    }
  });

  // All the packets take 10 ms: on a busy machine the writer would be done before the reader's first look.
  while (queries.load(std::memory_order_relaxed) == 0) {
    std::this_thread::yield();
  }
  std::vector<float> samples(480 * 2, 0.5f);
  for (std::uint64_t n = 0; n < 20000; ++n) {
    ring.writeStamped(samples.data(), 480, 1'000'000'000 + static_cast<std::int64_t>(n) * 10'000'000);
  }
  stop.store(true);
  reader.join();

  CHECK(queries.load() > 0);
  CHECK(badMappings.load() == 0);
  CHECK(ring.gapCount() == 0);
}
