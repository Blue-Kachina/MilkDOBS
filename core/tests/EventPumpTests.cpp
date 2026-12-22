// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// EventPump: bus events on a thread of their own. New in MilkDOBS.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/EventPump.h"

using namespace milkdobs::core;

namespace {

ControlBus makeBus() {
  return ControlBus([](Quantize, const StripId&) { return std::optional<std::int64_t>(1); },
                    [](const StripId&, const AppliedCommand&) {});
}

struct Collector {
  std::mutex mutex;
  std::condition_variable changed;
  std::vector<std::uint64_t> seqs;
  void add(const Event& e) {
    {
      const std::lock_guard lock(mutex);
      seqs.push_back(e.seq);
    }
    changed.notify_all();
  }
  bool waitFor(std::size_t n) {
    std::unique_lock lock(mutex);
    return changed.wait_for(lock, std::chrono::seconds(20), [&] { return seqs.size() >= n; });
  }
};

} // namespace

TEST_CASE("the pump hands accepted events on in order, and the handler may call the bus",
          "[core][pump]") {
  ControlBus bus = makeBus();
  Collector got;
  std::atomic<std::size_t> strips{0};
  EventPump pump;
  pump.start(
      bus,
      [](const Event& e) { return !std::holds_alternative<BeatEvent>(e.payload); },
      [&](const Event& e) {
        strips = bus.strips().size(); // would deadlock if this ran under the bus lock
        got.add(e);
      });
  StripInfo info;
  info.id = "a";
  REQUIRE(bus.addStrip(info));
  bus.report(BeatEvent{"a", 1, 0, 100.0F});
  bus.report(DropEvent{"a"});
  REQUIRE(got.waitFor(2));
  pump.stop();
  CHECK(got.seqs == std::vector<std::uint64_t>{1, 3});
  CHECK(strips == 1);
  CHECK(pump.dropped() == 0);
  bus.report(DropEvent{"a"}); // unsubscribed: nothing happens
  CHECK(got.seqs.size() == 2);
}

TEST_CASE("a stuck handler loses the oldest events and never holds up the bus", "[core][pump]") {
  ControlBus bus = makeBus();
  Collector got;
  std::mutex gate;
  std::atomic<bool> entered{false};
  EventPump pump(4);
  std::unique_lock closed(gate);
  pump.start(bus, {}, [&](const Event& e) {
    entered = true;
    const std::lock_guard open(gate);
    got.add(e);
  });
  bus.report(DropEvent{"a"});
  while (!entered) {
    std::this_thread::yield();
  }
  for (int i = 0; i < 100; ++i) {
    bus.report(DropEvent{"a"}); // returns although the handler is stuck
  }
  CHECK(pump.dropped() == 96);
  closed.unlock();
  REQUIRE(got.waitFor(5));
  pump.stop();
  CHECK(got.seqs == std::vector<std::uint64_t>{1, 98, 99, 100, 101});
}

TEST_CASE("stopping while events pour in is clean", "[core][pump][contention]") {
  ControlBus bus = makeBus();
  std::atomic<bool> done{false};
  std::thread producer([&] {
    while (!done) {
      bus.report(DropEvent{"a"});
    }
  });
  std::atomic<std::uint64_t> handled{0};
  EventPump pump(16);
  for (int round = 0; round < 200; ++round) {
    pump.start(bus, {}, [&](const Event&) { ++handled; });
    std::this_thread::yield();
    pump.stop();
  }
  pump.start(bus, {}, [&](const Event&) { ++handled; });
  while (handled == 0) {
    std::this_thread::yield();
  }
  // The destructor stops it, with the producer still going.
  {
    EventPump second;
    second.start(bus, {}, {});
  }
  pump.stop();
  done = true;
  producer.join();
  CHECK(handled > 0);
}
