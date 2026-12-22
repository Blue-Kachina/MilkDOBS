// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Follow wired to a real bus (docs/06 "Follow"): when the copy is sent, and that the subscriber, which the bus calls
// under its lock, never waits for the thread that submits.

#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "logic/FollowDriver.h"

using namespace milkdobs;

namespace {

struct Rig {
  std::mutex mutex;
  std::vector<std::string> sent; // "<strip>:<verb>[:<text>]", guarded by mutex
  core::ControlBus bus{[](core::Quantize, const core::StripId&) -> std::optional<std::int64_t> { return 1; },
                       [this](const core::StripId& id, const core::AppliedCommand& c) {
                         if (c.verb == core::Verb::Cue || c.verb == core::Verb::Take) {
                           const std::lock_guard lock(mutex);
                           sent.push_back(id + ":" + std::string(core::verbName(c.verb)) +
                                          (c.args.text.empty() ? "" : ":" + c.args.text));
                         }
                       }};
  std::atomic<std::int64_t> nowNs{0};
  bool clock = true;
  static constexpr std::int64_t kBarNs = 2'000'000'000;
  obs::FollowDriver driver{bus, [this](std::int64_t ahead) -> std::optional<std::uint64_t> {
                             if (!clock) {
                               return std::nullopt;
                             }
                             return static_cast<std::uint64_t>((nowNs + ahead) / kBarNs);
                           }};

  Rig() {
    for (const char* id : {"source", "copy"}) {
      core::StripInfo info;
      info.id = id;
      info.position = bus.strips().size() == 0 ? 1U : 2U;
      REQUIRE(bus.addStrip(info));
    }
    bus.subscribe([this](const core::Event& event) { driver.onEvent(event); });
  }
  void follow(std::uint32_t bars) {
    core::Command c;
    c.verb = core::Verb::Follow;
    c.target = core::TargetStrip{"copy"};
    c.args.text = "source";
    c.args.number = bars;
    REQUIRE(bus.submit(c).outcome != core::Outcome::Rejected);
  }
  void change(const std::string& preset) { bus.report(core::PresetChanged{"source", preset}); }
  std::vector<std::string> take() {
    const std::lock_guard lock(mutex);
    std::vector<std::string> out;
    out.swap(sent);
    return out;
  }
};

using Sent = std::vector<std::string>;

} // namespace

TEST_CASE("A follower copies what its source changes to", "[obs][follow]") {
  Rig rig;
  rig.follow(0);
  CHECK_FALSE(rig.driver.step()); // nothing changed yet
  rig.change("a.milk");
  CHECK_FALSE(rig.driver.step());
  CHECK(rig.take() == Sent{"copy:cue:a.milk", "copy:take"});
}

TEST_CASE("A change just before the downbeat counts from the bar it starts", "[obs][follow]") {
  Rig rig;
  rig.follow(2);
  rig.nowNs = Rig::kBarNs - 40'000'000; // the take is reported a few frames early
  rig.change("a.milk");
  CHECK(rig.driver.step()); // held
  CHECK(rig.take().empty());
  rig.nowNs = Rig::kBarNs + 10'000'000; // bar 1: due on bar 3
  CHECK(rig.driver.step());
  CHECK(rig.take() == Sent{"copy:cue:a.milk"}); // cued at once, so that it can compile
  rig.nowNs = 2 * Rig::kBarNs - 40'000'000;
  CHECK(rig.driver.step());
  CHECK(rig.take().empty()); // still bar 1: a take now would land a bar early
  rig.nowNs = 2 * Rig::kBarNs + 10'000'000;
  CHECK_FALSE(rig.driver.step());
  CHECK(rig.take() == Sent{"copy:take"}); // on the next downbeat, bar 3
}

TEST_CASE("Without a clock the copy is taken at once; a follower on HOLD takes none", "[obs][follow]") {
  Rig rig;
  rig.clock = false;
  rig.follow(4);
  rig.change("a.milk");
  rig.driver.step();
  CHECK(rig.take() == Sent{"copy:cue:a.milk", "copy:take"});
  core::Command hold;
  hold.verb = core::Verb::Hold;
  hold.target = core::TargetStrip{"copy"};
  hold.args.toggle = core::Toggle::On;
  REQUIRE(rig.bus.submit(hold).outcome != core::Outcome::Rejected);
  rig.change("b.milk");
  CHECK_FALSE(rig.driver.step());
  CHECK(rig.take().empty());
}

TEST_CASE("Changes reported while the driver submits: no deadlock, and the last one wins",
          "[obs][follow][contention]") {
  Rig rig;
  rig.follow(0);
  std::atomic<bool> done{false};
  std::thread stepper([&] {
    while (!done) {
      rig.driver.step();
    }
  });
  std::vector<std::thread> reporters;
  for (int t = 0; t < 4; ++t) {
    reporters.emplace_back([&rig, t] {
      for (int i = 0; i < 500; ++i) {
        rig.change("p" + std::to_string(t) + "-" + std::to_string(i));
      }
    });
  }
  for (auto& r : reporters) {
    r.join();
  }
  rig.change("last.milk");
  done = true;
  stepper.join();
  rig.driver.step();
  const Sent sent = rig.take();
  REQUIRE(sent.size() >= 2);
  CHECK(sent[sent.size() - 2] == "copy:cue:last.milk");
  CHECK(sent.back() == "copy:take");
}
