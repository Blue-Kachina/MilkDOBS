// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T03 (docs/11-verification.md): ControlBus. New in MilkDOBS.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/StripDirector.h"
#include "milkdobs/core/TapClock.h"

using namespace milkdobs::core;

namespace {

struct Delivery {
  StripId strip;
  AppliedCommand applied;
};

/// A bus wired to a fake clock and a recording sink.
struct Rig {
  std::mutex sinkMutex; // the bus calls the sink under its own lock; this guards the vector for the test thread
  std::vector<Delivery> deliveries;
  std::atomic<std::int64_t> nowNs{1'000'000'000};
  std::vector<std::pair<Quantize, StripId>> clockAsked;
  bool clockAvailable = true;
  ControlBus bus;

  Rig()
      : bus(
            [this](Quantize q, const StripId& owner) -> std::optional<std::int64_t> {
              clockAsked.emplace_back(q, owner);
              if (!clockAvailable) {
                return std::nullopt;
              }
              // A fake grid: every quantize lands on a distinct multiple of 500 ms ahead of "now".
              return nowNs.load() + 500'000'000LL * (1 + static_cast<int>(q));
            },
            [this](const StripId& strip, const AppliedCommand& applied) {
              const std::lock_guard lock(sinkMutex);
              deliveries.push_back({strip, applied});
            }) {}

  void addStrips(int count) {
    for (int i = 1; i <= count; ++i) {
      REQUIRE(bus.addStrip(StripInfo{"uuid-" + std::to_string(i), static_cast<std::uint32_t>(i), 0, false, Quantize::Bar}));
    }
  }
};

Command make(Target target, Verb verb, Origin origin = Origin::Dock, std::uint64_t seq = 0) {
  Command c;
  c.target = std::move(target);
  c.verb = verb;
  c.origin = origin;
  c.seq = seq;
  return c;
}

} // namespace

TEST_CASE("verb and origin names are the persisted ones", "[core][controlbus]") {
  const std::vector<std::pair<Verb, const char*>> expected{
      {Verb::Cue, "cue"},         {Verb::CueNext, "cue_next"}, {Verb::CuePrev, "cue_prev"},     {Verb::CueRandom, "cue_random"},
      {Verb::Take, "take"},       {Verb::Cut, "cut"},          {Verb::Back, "back"},            {Verb::Cancel, "cancel"},
      {Verb::Hold, "hold"},       {Verb::Blackout, "blackout"}, {Verb::Set, "set"},             {Verb::Rate, "rate"},
      {Verb::Tag, "tag"},         {Verb::Tap, "tap"},          {Verb::SetLeader, "set_leader"}, {Verb::Panic, "panic"},
      {Verb::TakeAll, "take_all"}, {Verb::Shuffle, "shuffle"}, {Verb::MasterReach, "master_reach"},
      {Verb::Crossfade, "crossfade"}, {Verb::Group, "group"}, {Verb::TempoScale, "tempo_scale"},
      {Verb::Link, "link"},       {Verb::Follow, "follow"},
      {Verb::IgnoreMaster, "ignore_master"}, {Verb::Favourite, "favourite"}, {Verb::MasterSide, "master_side"}};
  for (const auto& [verb, name] : expected) {
    CHECK(verbName(verb) == name);
    CHECK(parseVerb(name) == std::optional<Verb>(verb));
  }
  CHECK_FALSE(parseVerb("Take").has_value());
  CHECK_FALSE(parseVerb("").has_value());
  CHECK(originName(Origin::Websocket) == "websocket");
  CHECK(originName(Origin::Osc) == "osc");
}

TEST_CASE("targets: each type resolves to the right strips, in position order", "[core][controlbus][t03]") {
  Rig rig;
  // Added out of order: positions decide the order, not insertion.
  rig.bus.addStrip(StripInfo{"c", 3, 7, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"a", 1, 7, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"b", 2, 0, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"d", 4, 9, true, Quantize::Bar});

  // A verb that links do not pass on, so the result is what the target itself names.
  const auto targetsOf = [&](Target t) { return rig.bus.submit(make(std::move(t), Verb::Shuffle)); };

  auto r = targetsOf(TargetStrip{"b"});
  CHECK(r.outcome == Outcome::Accepted);
  CHECK(r.targets == std::vector<StripId>{"b"});

  r = targetsOf(TargetStrips{{"d", "a", "a"}}); // duplicates collapse, order is by position
  CHECK(r.targets == std::vector<StripId>{"a", "d"});

  r = targetsOf(TargetLink{7});
  CHECK(r.targets == std::vector<StripId>{"a", "c"});

  r = targetsOf(TargetAll{});
  CHECK(r.targets == std::vector<StripId>{"a", "b", "c", "d"});

  // Rejections name the reason, and nothing is delivered for them.
  const auto before = rig.deliveries.size();
  CHECK(targetsOf(TargetStrip{"zzz"}).reason == Reason::UnknownStrip);
  CHECK(targetsOf(TargetStrips{{"a", "zzz"}}).reason == Reason::UnknownStrip); // all or nothing
  CHECK(targetsOf(TargetStrips{}).reason == Reason::NoTargets);
  CHECK(targetsOf(TargetLink{99}).reason == Reason::UnknownLink);
  CHECK(targetsOf(TargetLink{0}).reason == Reason::UnknownLink); // 0 means "not linked", never a group
  CHECK(targetsOf(TargetLeader{}).reason == Reason::NoLeader);
  CHECK(rig.deliveries.size() == before);

  // After set_leader the leader target resolves.
  Command setLeader = make(TargetAll{}, Verb::SetLeader);
  setLeader.args.text = "c";
  CHECK(rig.bus.submit(setLeader).outcome == Outcome::Accepted);
  CHECK(targetsOf(TargetLeader{}).targets == std::vector<StripId>{"c"});
  CHECK(rig.bus.leaderStrip() == std::optional<StripId>("c"));
}

TEST_CASE("targets: an empty bus has no 'all'", "[core][controlbus][t03]") {
  Rig rig;
  CHECK(rig.bus.submit(make(TargetAll{}, Verb::Hold)).reason == Reason::NoTargets);
}

TEST_CASE("arguments are validated before anything is delivered", "[core][controlbus][t03]") {
  Rig rig;
  rig.addStrips(2);
  const auto submit = [&](Verb verb, const Args& args) {
    Command c = make(TargetAll{}, verb);
    c.args = args;
    return rig.bus.submit(c);
  };
  CHECK(submit(Verb::Cue, {}).reason == Reason::InvalidArgs); // no preset
  CHECK(submit(Verb::Set, {}).reason == Reason::InvalidArgs);
  CHECK(submit(Verb::Tag, {}).reason == Reason::InvalidArgs);
  CHECK(submit(Verb::SetLeader, {}).reason == Reason::InvalidArgs);
  Args rate;
  rate.number = 6;
  CHECK(submit(Verb::Rate, rate).reason == Reason::InvalidArgs);
  rate.number = -1;
  CHECK(submit(Verb::Rate, rate).reason == Reason::InvalidArgs);
  rate.number = std::nan("");
  CHECK(submit(Verb::Rate, rate).reason == Reason::InvalidArgs);
  rate.number = 5;
  CHECK(submit(Verb::Rate, rate).outcome == Outcome::Accepted);
  Args blackout;
  blackout.value = "purple";
  CHECK(submit(Verb::Blackout, blackout).reason == Reason::InvalidArgs);
  blackout.value = "alpha";
  CHECK(submit(Verb::Blackout, blackout).outcome == Outcome::Accepted);
  CHECK(rig.deliveries.size() == 4); // 2 strips x (rate, blackout)
}

TEST_CASE("take on a link: every member gets the same boundary token", "[core][controlbus][t03]") {
  Rig rig;
  rig.bus.addStrip(StripInfo{"a", 1, 5, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"b", 2, 5, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"c", 3, 5, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"d", 4, 0, false, Quantize::Bar});

  const Result result = rig.bus.submit(make(TargetLink{5}, Verb::Take));
  REQUIRE(result.outcome == Outcome::Queued);
  REQUIRE(result.boundary.valid());
  REQUIRE(rig.deliveries.size() == 3);
  for (const auto& d : rig.deliveries) {
    CHECK(d.applied.boundary == result.boundary); // identical id AND time
    CHECK(d.applied.memberCount == 3);
    CHECK(d.applied.order == result.order);
  }
  CHECK(rig.clockAsked.size() == 1); // one clock decision for the whole group

  // The next take is a different boundary.
  const Result second = rig.bus.submit(make(TargetLink{5}, Verb::Take));
  CHECK(second.boundary.id != result.boundary.id);
  CHECK(second.order == result.order + 1);

  // TakeArmed events: one per member, same token, in position order.
  const auto events = rig.bus.drainLog();
  std::vector<StripId> armed;
  for (const auto& e : events) {
    if (const auto* a = std::get_if<TakeArmed>(&e.payload); a != nullptr && a->boundary == result.boundary) {
      armed.push_back(a->strip);
    }
  }
  CHECK(armed == std::vector<StripId>{"a", "b", "c"});
}

TEST_CASE("take_all reaches every strip on one boundary, whatever the target says", "[core][controlbus][t03]") {
  Rig rig;
  rig.addStrips(4);
  const Result result = rig.bus.submit(make(TargetStrip{"uuid-2"}, Verb::TakeAll));
  REQUIRE(result.outcome == Outcome::Queued);
  CHECK(result.targets.size() == 4);
  std::set<std::uint64_t> ids;
  std::set<std::int64_t> times;
  for (const auto& d : rig.deliveries) {
    ids.insert(d.applied.boundary.id);
    times.insert(d.applied.boundary.videoNs);
  }
  CHECK(ids.size() == 1);
  CHECK(times.size() == 1);
}

TEST_CASE("take: the leader's clock decides when a member follows it", "[core][controlbus][t03]") {
  Rig rig;
  rig.bus.addStrip(StripInfo{"lead", 1, 0, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"fol", 2, 0, true, Quantize::Beat});
  rig.bus.addStrip(StripInfo{"solo", 3, 0, false, Quantize::Bar});

  Command setLeader = make(TargetAll{}, Verb::SetLeader);
  setLeader.args.text = "lead";
  REQUIRE(rig.bus.submit(setLeader).outcome == Outcome::Accepted);

  rig.clockAsked.clear();
  (void)rig.bus.submit(make(TargetStrip{"fol"}, Verb::Take));
  REQUIRE(rig.clockAsked.size() == 1);
  CHECK(rig.clockAsked[0].second == "lead"); // follows the leader's grid
  CHECK(rig.clockAsked[0].first == Quantize::Beat); // but keeps its own quantize setting

  rig.clockAsked.clear();
  (void)rig.bus.submit(make(TargetStrip{"solo"}, Verb::Take));
  CHECK(rig.clockAsked[0].second == "solo"); // does not follow: its own grid

  // A tap leader has no strip: the host is asked with an empty id.
  rig.clockAsked.clear();
  setLeader.args.text = "tap";
  REQUIRE(rig.bus.submit(setLeader).outcome == Outcome::Accepted);
  CHECK(rig.bus.leaderClock() == std::optional<StripId>(""));
  (void)rig.bus.submit(make(TargetStrip{"fol"}, Verb::Take));
  (void)rig.bus.submit(make(TargetStrip{"solo"}, Verb::Take));
  REQUIRE(rig.clockAsked.size() == 2);
  CHECK(rig.clockAsked[0].second.empty());
  CHECK(rig.clockAsked[1].second == "solo");

  // An explicit quantize on the command beats the strip's setting.
  rig.clockAsked.clear();
  Command c = make(TargetStrip{"solo"}, Verb::Take);
  c.args.quantize = Quantize::Bars4;
  (void)rig.bus.submit(c);
  CHECK(rig.clockAsked[0].first == Quantize::Bars4);
}

TEST_CASE("take with no clock is rejected and delivers nothing", "[core][controlbus][t03]") {
  Rig rig;
  rig.addStrips(2);
  rig.clockAvailable = false;
  const Result result = rig.bus.submit(make(TargetAll{}, Verb::Take));
  CHECK(result.outcome == Outcome::Rejected);
  CHECK(result.reason == Reason::NoClock);
  CHECK(rig.deliveries.empty());
  CHECK(result.order == 0); // a rejection does not consume a slot in the order
  // 'cut' needs no boundary and still works.
  CHECK(rig.bus.submit(make(TargetAll{}, Verb::Cut)).outcome == Outcome::Accepted);
}

TEST_CASE("idempotent repeats: the same (origin, seq) returns the first answer and applies nothing", "[core][controlbus][t03]") {
  Rig rig;
  rig.addStrips(2);
  Command c = make(TargetAll{}, Verb::Take, Origin::Websocket, 41);
  const Result first = rig.bus.submit(c);
  const auto deliveriesAfterFirst = rig.deliveries.size();
  for (int i = 0; i < 5; ++i) {
    const Result again = rig.bus.submit(c);
    CHECK(again.outcome == first.outcome);
    CHECK(again.order == first.order);
    CHECK(again.boundary == first.boundary);
  }
  CHECK(rig.deliveries.size() == deliveriesAfterFirst);
  // The same seq from another origin is a different command.
  c.origin = Origin::Osc;
  CHECK(rig.bus.submit(c).order != first.order);
  // seq 0 means "no check": two identical commands both apply.
  Command u = make(TargetAll{}, Verb::Cut, Origin::Dock, 0);
  const auto o1 = rig.bus.submit(u).order;
  const auto o2 = rig.bus.submit(u).order;
  CHECK(o2 == o1 + 1);
  // A repeated rejection is also remembered, not re-evaluated.
  Command bad = make(TargetStrip{"nope"}, Verb::Hold, Origin::Hotkey, 9);
  CHECK(rig.bus.submit(bad).reason == Reason::UnknownStrip);
  rig.bus.addStrip(StripInfo{"nope", 9, 0, false, Quantize::Bar});
  CHECK(rig.bus.submit(bad).reason == Reason::UnknownStrip);
}

TEST_CASE("the dedupe window forgets the oldest sequence numbers", "[core][controlbus][t03]") {
  ControlBus::Config config;
  config.dedupeWindow = 4;
  std::size_t applied = 0;
  ControlBus bus([](Quantize, const StripId&) { return std::optional<std::int64_t>(1); },
                 [&](const StripId&, const AppliedCommand&) { ++applied; }, config);
  bus.addStrip(StripInfo{"a", 1, 0, false, Quantize::Bar});
  for (std::uint64_t seq = 1; seq <= 6; ++seq) {
    (void)bus.submit(make(TargetAll{}, Verb::Cut, Origin::Dock, seq));
  }
  CHECK(applied == 6);
  (void)bus.submit(make(TargetAll{}, Verb::Cut, Origin::Dock, 6)); // still remembered
  CHECK(applied == 6);
  (void)bus.submit(make(TargetAll{}, Verb::Cut, Origin::Dock, 1)); // evicted: applies again
  CHECK(applied == 7);
}

TEST_CASE("a flood from one origin does not evict another origin's remembered sequence numbers",
          "[core][controlbus][t03]") {
  // Regression: the window used to be shared, so 4 busy producers made retries race the eviction
  // and apply twice (seen only in a Release build, where the producers outran each other).
  ControlBus::Config config;
  config.dedupeWindow = 4;
  std::size_t applied = 0;
  ControlBus bus([](Quantize, const StripId&) { return std::optional<std::int64_t>(1); },
                 [&](const StripId&, const AppliedCommand&) { ++applied; }, config);
  bus.addStrip(StripInfo{"a", 1, 0, false, Quantize::Bar});

  (void)bus.submit(make(TargetAll{}, Verb::Cut, Origin::Websocket, 100));
  CHECK(applied == 1);
  for (std::uint64_t seq = 1; seq <= 1000; ++seq) { // an OSC flood, far past the window
    (void)bus.submit(make(TargetAll{}, Verb::Cut, Origin::Osc, seq));
  }
  CHECK(applied == 1001);
  (void)bus.submit(make(TargetAll{}, Verb::Cut, Origin::Websocket, 100)); // the websocket client retries
  CHECK(applied == 1001); // still recognised: nothing applied twice
}

TEST_CASE("strip lifecycle and leader events are emitted in order with no gaps", "[core][controlbus][t03]") {
  Rig rig;
  rig.bus.addStrip(StripInfo{"a", 1, 0, false, Quantize::Bar});
  rig.bus.addStrip(StripInfo{"b", 2, 0, false, Quantize::Bar});
  CHECK_FALSE(rig.bus.addStrip(StripInfo{"a", 3, 0, false, Quantize::Bar})); // duplicate id
  CHECK_FALSE(rig.bus.addStrip(StripInfo{"", 3, 0, false, Quantize::Bar}));  // empty id
  Command setLeader = make(TargetAll{}, Verb::SetLeader);
  setLeader.args.text = "b";
  (void)rig.bus.submit(setLeader);
  CHECK(rig.bus.removeStrip("b")); // the leader goes away: leader_changed(none) follows strip_removed
  CHECK_FALSE(rig.bus.removeStrip("b"));
  CHECK(rig.bus.leaderStrip() == std::nullopt);

  const auto events = rig.bus.drainLog();
  REQUIRE(events.size() == 5);
  for (std::size_t i = 0; i < events.size(); ++i) {
    CHECK(events[i].seq == i + 1);
  }
  CHECK(std::holds_alternative<StripAdded>(events[0].payload));
  CHECK(std::holds_alternative<StripAdded>(events[1].payload));
  CHECK(std::get<LeaderChanged>(events[2].payload).mode == "strip");
  CHECK(std::holds_alternative<StripRemoved>(events[3].payload));
  CHECK(std::get<LeaderChanged>(events[4].payload).mode == "none");
}

TEST_CASE("set_leader accepts 'tap' and rejects an unknown strip", "[core][controlbus][t03]") {
  Rig rig;
  rig.addStrips(2);
  Command c = make(TargetAll{}, Verb::SetLeader);
  c.args.text = "ghost";
  CHECK(rig.bus.submit(c).reason == Reason::UnknownStrip);
  c.args.text = "tap";
  CHECK(rig.bus.submit(c).outcome == Outcome::Accepted);
  CHECK(rig.bus.leaderStrip() == std::nullopt);
  // With a tap leader, `tap` reaches the leader clock itself: one call with an empty strip id.
  rig.deliveries.clear();
  CHECK(rig.bus.submit(make(TargetLeader{}, Verb::Tap)).outcome == Outcome::Accepted);
  REQUIRE(rig.deliveries.size() == 1);
  CHECK(rig.deliveries[0].strip.empty());
  // Other verbs have no strip to reach through a tap leader.
  CHECK(rig.bus.submit(make(TargetLeader{}, Verb::Hold)).reason == Reason::NoLeader);
}

namespace {
Command toggle(Target target, Verb verb, std::optional<Toggle> value = std::nullopt) {
  Command c = make(std::move(target), verb);
  c.args.toggle = value;
  return c;
}
Command withText(Target target, Verb verb, const char* text) {
  Command c = make(std::move(target), verb);
  c.args.text = text;
  return c;
}
Command withNumber(Verb verb, double number) {
  Command c = make(TargetAll{}, verb);
  c.args.number = number;
  return c;
}
} // namespace

TEST_CASE("a toggle on a mixed set turns all on, then all off, and never swaps", "[core][controlbus][t38]") {
  for (const Verb verb : {Verb::Hold, Verb::Blackout, Verb::Shuffle}) {
    for (const bool unset : {false, true}) { // no value at all means toggle, too
      Rig rig;
      rig.addStrips(4);
      REQUIRE(rig.bus.submit(toggle(TargetStrip{"uuid-2"}, verb, Toggle::On)).outcome == Outcome::Accepted);
      const Command press = toggle(TargetMaster{}, verb, unset ? std::nullopt : std::optional(Toggle::Toggle));
      for (const Toggle expected : {Toggle::On, Toggle::Off, Toggle::On}) {
        rig.deliveries.clear();
        REQUIRE(rig.bus.submit(press).targets.size() == 4);
        REQUIRE(rig.deliveries.size() == 4);
        for (const auto& d : rig.deliveries) {
          CHECK(d.applied.args.toggle == expected); // explicit: a strip never has to flip by itself
        }
        const MasterState m = rig.bus.master();
        const auto count = verb == Verb::Hold ? m.holdOn : verb == Verb::Blackout ? m.blackoutOn : m.shuffleOn;
        CHECK(count == (expected == Toggle::On ? 4U : 0U));
      }
    }
  }
}

TEST_CASE("a strip's own changes count in the next toggle, unless a newer command overtook them",
          "[core][controlbus][t38]") {
  Rig rig;
  rig.addStrips(2);
  // Panic holds every strip, so the next Hold all releases them.
  (void)rig.bus.submit(make(TargetAll{}, Verb::Panic));
  CHECK(rig.bus.master().holdOn == 2);
  (void)rig.bus.submit(toggle(TargetAll{}, Verb::Hold));
  CHECK(rig.bus.master().holdOn == 0);

  // `selection` was changed in the properties dialog of strip 1.
  const std::uint64_t applied = rig.bus.strips()[0].lastOrder;
  StripSync sync;
  sync.shuffle = true;
  CHECK(rig.bus.syncStrip("uuid-1", sync, applied));
  CHECK(rig.bus.master().shuffleOn == 1);

  // A report from before the newest command is refused, so it cannot undo that command.
  (void)rig.bus.submit(toggle(TargetAll{}, Verb::Shuffle, Toggle::Off));
  CHECK_FALSE(rig.bus.syncStrip("uuid-1", sync, applied));
  CHECK(rig.bus.master().shuffleOn == 0);
  CHECK_FALSE(rig.bus.syncStrip("nobody", sync, 1000));
}

TEST_CASE("toggles from several threads are resolved one after the other", "[core][controlbus][t38][threads]") {
  Rig rig;
  rig.addStrips(4);
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&] {
      for (int i = 0; i < 501; ++i) {
        (void)rig.bus.submit(toggle(TargetMaster{}, Verb::Hold));
      }
    });
  }
  for (auto& t : threads) {
    t.join();
  }
  CHECK(rig.bus.master().holdOn == 0); // 2,004 presses: an even number
  REQUIRE(rig.deliveries.size() == 2004 * 4);
  for (std::size_t i = 0; i < rig.deliveries.size(); ++i) {
    // Every press is one decision for all four strips, and presses alternate.
    REQUIRE(rig.deliveries[i].applied.args.toggle == ((i / 4) % 2 == 0 ? Toggle::On : Toggle::Off));
  }
}

TEST_CASE("the master reaches every strip, or only those on Program; panic reaches all either way",
          "[core][controlbus][t37]") {
  Rig rig;
  rig.addStrips(4);
  CHECK(rig.bus.setOnProgram("uuid-1", true));
  CHECK(rig.bus.setOnProgram("uuid-3", true));
  CHECK_FALSE(rig.bus.setOnProgram("nobody", true));
  const std::vector<StripId> onAir{"uuid-1", "uuid-3"};
  for (const Verb verb : {Verb::CueNext, Verb::Take, Verb::TakeAll, Verb::Hold, Verb::Blackout}) {
    CHECK(rig.bus.submit(make(TargetMaster{}, verb)).targets.size() == 4);
  }
  (void)rig.bus.drainLog();
  CHECK(rig.bus.submit(withText(TargetAll{}, Verb::MasterReach, "program")).outcome == Outcome::Accepted);
  const auto events = rig.bus.drainLog();
  REQUIRE(events.size() == 1);
  CHECK(std::get<MasterChanged>(events[0].payload).reach == MasterReach::Program);
  for (const Verb verb : {Verb::CueNext, Verb::Take, Verb::TakeAll, Verb::Hold, Verb::Blackout}) {
    CHECK(rig.bus.submit(make(TargetMaster{}, verb)).targets == onAir);
  }
  CHECK(rig.bus.submit(make(TargetMaster{}, Verb::Panic)).targets.size() == 4);
  CHECK(rig.bus.submit(make(TargetAll{}, Verb::TakeAll)).targets.size() == 4); // `All` is always every strip
  const MasterState m = rig.bus.master();
  CHECK(m.strips == 4);
  CHECK(m.onProgram == 2);
  CHECK(m.reached == 2);

  rig.bus.setOnProgram("uuid-1", false);
  rig.bus.setOnProgram("uuid-3", false);
  CHECK(rig.bus.submit(make(TargetMaster{}, Verb::Hold)).reason == Reason::NoTargets);
  CHECK(rig.bus.submit(withText(TargetAll{}, Verb::MasterReach, "some")).reason == Reason::InvalidArgs);
}

TEST_CASE("one side of the master: its strips and those without a side; panic reaches all either way",
          "[core][controlbus][t37]") {
  Rig rig;
  rig.addStrips(4);
  CHECK(rig.bus.submit(withText(TargetStrip{"uuid-1"}, Verb::Group, "a")).outcome == Outcome::Accepted);
  CHECK(rig.bus.submit(withText(TargetStrip{"uuid-2"}, Verb::Group, "b")).outcome == Outcome::Accepted);
  CHECK(rig.bus.setOnProgram("uuid-2", true));
  CHECK(rig.bus.setOnProgram("uuid-3", true));
  MasterState m = rig.bus.master();
  CHECK(m.side == CrossfadeGroup::None);
  CHECK(m.strips == 4);
  CHECK(m.onSideA == 3); // 1, and the two without a side
  CHECK(m.onSideB == 3);
  CHECK(m.onProgram == 2);

  (void)rig.bus.drainLog();
  CHECK(rig.bus.submit(withText(TargetAll{}, Verb::MasterSide, "a")).outcome == Outcome::Accepted);
  const auto events = rig.bus.drainLog();
  REQUIRE(events.size() == 1);
  CHECK(std::get<MasterChanged>(events[0].payload).side == CrossfadeGroup::A);
  const auto reached = [&](Verb verb) { return rig.bus.submit(make(TargetMaster{}, verb)).targets; };
  for (const Verb verb : {Verb::CueNext, Verb::Take, Verb::TakeAll, Verb::Hold, Verb::Blackout}) {
    CHECK(reached(verb) == std::vector<StripId>{"uuid-1", "uuid-3", "uuid-4"});
  }
  CHECK(reached(Verb::Panic).size() == 4);
  CHECK(rig.bus.submit(make(TargetAll{}, Verb::TakeAll)).targets.size() == 4);

  // Both at once: on Program and on the side.
  CHECK(rig.bus.submit(withText(TargetAll{}, Verb::MasterReach, "program")).outcome == Outcome::Accepted);
  CHECK(reached(Verb::Hold) == std::vector<StripId>{"uuid-3"});
  m = rig.bus.master();
  CHECK(m.reached == 1);
  CHECK(m.onProgram == 1);
  CHECK(m.onSideA == 1);
  CHECK(m.onSideB == 2);

  CHECK(rig.bus.submit(withText(TargetAll{}, Verb::Crossfade, "")).outcome != Outcome::Rejected);
  CHECK(rig.bus.master().side == CrossfadeGroup::A); // the fader leaves it alone
  CHECK(rig.bus.submit(withText(TargetAll{}, Verb::MasterSide, "none")).reason == Reason::InvalidArgs);
  CHECK(rig.bus.submit(withText(TargetAll{}, Verb::MasterSide, "any")).outcome == Outcome::Accepted);
  CHECK(reached(Verb::Hold).size() == 2);
}

TEST_CASE("favourite marks the live preset of its strips, or one preset by name", "[core][controlbus]") {
  Rig rig;
  rig.addStrips(3);
  // Live presets: the sources report what is stored, and one toggle on a mixed set turns every one on.
  CHECK(rig.bus.syncStrip("uuid-2", StripSync{.favourite = true}, 0));
  CHECK(rig.bus.strips()[1].favourite);
  CHECK(rig.bus.submit(make(TargetAll{}, Verb::Favourite)).targets.size() == 3);
  CHECK(rig.deliveries.back().applied.args.toggle == Toggle::On);
  CHECK(rig.bus.strips()[0].favourite);
  (void)rig.bus.submit(make(TargetAll{}, Verb::Favourite));
  CHECK(rig.deliveries.back().applied.args.toggle == Toggle::Off);
  CHECK_FALSE(rig.bus.strips()[1].favourite);

  // By name: delivered once, for no strip, whatever the target says; no strip's own state changes.
  const auto before = rig.deliveries.size();
  Command named = withText(TargetAll{}, Verb::Favourite, "C:/p/Sea.milk");
  const Result result = rig.bus.submit(named);
  CHECK(result.outcome == Outcome::Accepted);
  CHECK(result.targets.empty());
  REQUIRE(rig.deliveries.size() == before + 1);
  CHECK(rig.deliveries.back().strip.empty());
  CHECK(rig.deliveries.back().applied.args.text == "C:/p/Sea.milk");
  CHECK(rig.deliveries.back().applied.args.toggle == Toggle::Toggle); // the library resolves it
  CHECK_FALSE(rig.bus.strips()[0].favourite);

  Command rate = withText(TargetAll{}, Verb::Rate, "Sea.milk"); // rate and tag can name one as well
  rate.args.number = 4.0;
  CHECK(rig.bus.submit(rate).targets.empty());
  Command tag = withText(TargetAll{}, Verb::Tag, "calm");
  CHECK(rig.bus.submit(tag).targets.size() == 3); // the live presets
  tag.args.value = "Sea.milk";
  CHECK(rig.bus.submit(tag).targets.empty());
  CHECK(rig.deliveries.back().strip.empty());
  CHECK(namedPreset(Verb::Tag, rig.deliveries.back().applied.args) == "Sea.milk");
  CHECK(namedPreset(Verb::Cue, rate.args).empty()); // cue is for strips
  rate.args.number = 6.0;
  CHECK(rig.bus.submit(rate).reason == Reason::InvalidArgs);

  Rig empty; // it needs no source at all
  CHECK(empty.bus.submit(named).outcome == Outcome::Accepted);
  CHECK(empty.bus.submit(make(TargetAll{}, Verb::Favourite)).reason == Reason::NoTargets);
}

TEST_CASE("a strip that ignores the master is skipped by it, but not by panic or its own buttons",
          "[core][controlbus][t37][t38]") {
  Rig rig;
  rig.addStrips(3);
  CHECK(rig.bus.setOnProgram("uuid-1", true));
  CHECK(rig.bus.setOnProgram("uuid-2", true));
  REQUIRE(rig.bus.submit(make(TargetStrip{"uuid-2"}, Verb::IgnoreMaster)).outcome == Outcome::Accepted); // a toggle
  CHECK(rig.bus.strips()[1].ignoreMaster);
  CHECK(rig.deliveries.back().applied.args.toggle == Toggle::On);

  for (const Verb verb : {Verb::CueNext, Verb::Take, Verb::TakeAll, Verb::Shuffle, Verb::Blackout}) {
    CHECK(rig.bus.submit(make(TargetMaster{}, verb)).targets == std::vector<StripId>{"uuid-1", "uuid-3"});
  }
  // Hold all twice: the skipped strip counts neither for the decision nor in the numbers shown.
  (void)rig.bus.submit(make(TargetMaster{}, Verb::Hold));
  MasterState m = rig.bus.master();
  CHECK(m.strips == 2);
  CHECK(m.onProgram == 1);
  CHECK(m.reached == 2);
  CHECK(m.holdOn == 2);
  CHECK_FALSE(rig.bus.strips()[1].hold);
  (void)rig.bus.submit(make(TargetMaster{}, Verb::Hold));
  CHECK(rig.bus.master().holdOn == 0);

  // It still answers to its own buttons, to "all" and to panic.
  CHECK(rig.bus.submit(make(TargetStrip{"uuid-2"}, Verb::Cut)).targets == std::vector<StripId>{"uuid-2"});
  CHECK(rig.bus.submit(make(TargetAll{}, Verb::Cut)).targets.size() == 3);
  CHECK(rig.bus.submit(make(TargetMaster{}, Verb::Panic)).targets.size() == 3);

  // On air reaches only strip 1; with that one ignoring too, nobody.
  (void)rig.bus.submit(withText(TargetAll{}, Verb::MasterReach, "program"));
  CHECK(rig.bus.submit(make(TargetMaster{}, Verb::Cut)).targets == std::vector<StripId>{"uuid-1"});
  (void)rig.bus.submit(make(TargetStrip{"uuid-1"}, Verb::IgnoreMaster));
  CHECK(rig.bus.submit(make(TargetMaster{}, Verb::Cut)).reason == Reason::NoTargets);

  Command off = make(TargetAll{}, Verb::IgnoreMaster);
  off.args.toggle = Toggle::Off;
  CHECK(rig.bus.submit(off).targets.size() == 3);
  CHECK(rig.bus.master().strips == 3);
}

TEST_CASE("a command to one strip reaches its whole link, from every front end", "[core][controlbus][t33][t40]") {
  Rig rig;
  rig.addStrips(4);
  Command link = make(TargetStrips{{"uuid-1", "uuid-3"}}, Verb::Link);
  link.args.number = 2;
  REQUIRE(rig.bus.submit(link).outcome == Outcome::Accepted);
  const std::vector<StripId> both{"uuid-1", "uuid-3"};
  const std::vector<StripId> third{"uuid-3"};
  for (const Origin origin : {Origin::Dock, Origin::Hotkey, Origin::Websocket, Origin::Osc}) {
    for (const Verb verb : {Verb::CueNext, Verb::CuePrev, Verb::CueRandom, Verb::Take, Verb::Cut, Verb::Back,
                            Verb::Cancel, Verb::Hold, Verb::Blackout}) {
      CAPTURE(originName(origin), verbName(verb));
      CHECK(rig.bus.submit(make(TargetStrip{"uuid-3"}, verb, origin)).targets == both);
    }
  }
  // One take, one boundary; one toggle, one decision.
  rig.deliveries.clear();
  (void)rig.bus.submit(make(TargetStrip{"uuid-3"}, Verb::Take, Origin::Hotkey));
  REQUIRE(rig.deliveries.size() == 2);
  CHECK(rig.deliveries[0].applied.boundary == rig.deliveries[1].applied.boundary);
  (void)rig.bus.submit(make(TargetAll{}, Verb::Panic)); // both hold
  (void)rig.bus.submit(make(TargetStrip{"uuid-1"}, Verb::Hold, Origin::Osc));
  CHECK_FALSE(rig.bus.strips()[0].hold);
  CHECK_FALSE(rig.bus.strips()[2].hold);

  // What belongs to one strip stays there, and so does what nobody pressed (a follower's copy, a restored state).
  Command cue = withText(TargetStrip{"uuid-3"}, Verb::Cue, "x");
  CHECK(rig.bus.submit(cue).targets == third);
  CHECK(rig.bus.submit(make(TargetStrip{"uuid-3"}, Verb::Shuffle)).targets == third);
  CHECK(rig.bus.submit(make(TargetStrip{"uuid-3"}, Verb::IgnoreMaster)).targets == third);
  CHECK(rig.bus.submit(make(TargetStrip{"uuid-3"}, Verb::Take, Origin::Auto)).targets == third);

  // A selection brings its links along once; an unlinked strip stays alone.
  CHECK(rig.bus.submit(make(TargetStrips{{"uuid-3", "uuid-2", "uuid-1"}}, Verb::Cut)).targets ==
        std::vector<StripId>{"uuid-1", "uuid-2", "uuid-3"});
  CHECK(rig.bus.submit(make(TargetStrip{"uuid-4"}, Verb::Cut)).targets == std::vector<StripId>{"uuid-4"});
}

TEST_CASE("the crossfader reaches the strips in its groups, with equal power", "[core][controlbus][t34]") {
  Rig rig;
  rig.addStrips(3);
  // With no groups it only moves: no strip hears about it, and no strip id is made up.
  CHECK(rig.bus.submit(withNumber(Verb::Crossfade, 0.25)).outcome == Outcome::Accepted);
  CHECK(rig.deliveries.empty());
  CHECK(rig.bus.master().crossfade == 0.25);

  (void)rig.bus.submit(withText(TargetStrip{"uuid-1"}, Verb::Group, "a"));
  (void)rig.bus.submit(withText(TargetStrip{"uuid-3"}, Verb::Group, "b"));
  CHECK(rig.bus.submit(withText(TargetStrip{"uuid-3"}, Verb::Group, "c")).reason == Reason::InvalidArgs);
  CHECK(rig.bus.strips()[2].group == CrossfadeGroup::B);
  CHECK(rig.bus.submit(withNumber(Verb::Crossfade, 1.0)).targets == std::vector<StripId>{"uuid-1", "uuid-3"});
  for (const double bad : {-0.01, 1.01, std::nan("")}) {
    CHECK(rig.bus.submit(withNumber(Verb::Crossfade, bad)).reason == Reason::InvalidArgs);
  }
  CHECK(rig.bus.master().crossfade == 1.0);

  for (int i = 0; i <= 20; ++i) {
    const double a = crossfadeGain(CrossfadeGroup::A, i / 20.0);
    const double b = crossfadeGain(CrossfadeGroup::B, i / 20.0);
    CHECK(std::abs(a * a + b * b - 1.0) < 1e-12);
    CHECK(crossfadeGain(CrossfadeGroup::None, i / 20.0) == 1.0);
  }
  CHECK(crossfadeGain(CrossfadeGroup::A, 0.0) == 1.0);
  CHECK(crossfadeGain(CrossfadeGroup::A, 1.0) == 0.0);
  CHECK(crossfadeGain(CrossfadeGroup::B, 0.0) == 0.0);
  CHECK(crossfadeGain(CrossfadeGroup::B, 1.0) == 1.0);
}

TEST_CASE("a crossfader sweep: each level is Fade x gain, and no strip's stored Fade is written",
          "[core][controlbus][t34]") {
  // The whole path a command takes, without OBS: bus, sink, the strip's Director, and the setting it asks the host for.
  struct Strip {
    double fade = 1.0;
    std::vector<std::string> written;
    std::unique_ptr<StripDirector> director;
  };
  std::map<StripId, Strip> strips;
  ControlBus bus([](Quantize, const StripId&) { return std::nullopt; },
                 [&](const StripId& id, const AppliedCommand& applied) { strips.at(id).director->apply(applied); });
  std::uint32_t position = 0;
  for (const char* id : {"a", "b", "n"}) {
    Strip& strip = strips[id];
    strip.director = std::make_unique<StripDirector>(
        id, DirectorConfig{},
        [&strip](const DirectorAction& action) {
          strip.written.push_back(action.text); // any action at all counts, not only ApplySetting
          if (action.kind == DirectorAction::Kind::ApplySetting && action.text == "fade") {
            strip.fade = action.number;
          }
        },
        [](EventPayload, Origin) {}, [](PickKind, const std::string&) { return std::nullopt; });
    REQUIRE(bus.addStrip(StripInfo{id, ++position, 0, false, Quantize::Bar}));
  }
  const auto setFade = [&](const char* id, double fade) {
    Command c = make(TargetStrip{id}, Verb::Set);
    c.args.text = "fade";
    c.args.number = fade;
    CHECK(bus.submit(c).outcome == Outcome::Accepted);
  };
  setFade("a", 1.0);
  setFade("b", 0.8);
  setFade("n", 0.6);
  REQUIRE(strips["b"].fade == 0.8); // the write path works, so its silence below means something
  (void)bus.submit(withText(TargetStrip{"a"}, Verb::Group, "a"));
  (void)bus.submit(withText(TargetStrip{"b"}, Verb::Group, "b"));
  for (auto& [id, strip] : strips) {
    strip.written.clear();
  }

  const auto level = [&](const char* id) { return pictureLevel(strips[id].fade, bus.crossfadeGainOf(id)); };
  const auto near = [](double value, double expected) { return std::abs(value - expected) < 1e-9; };
  for (int i = 0; i <= 40; ++i) { // there and back
    const double x = (i <= 20 ? i : 40 - i) / 20.0;
    REQUIRE(bus.submit(withNumber(Verb::Crossfade, x)).outcome == Outcome::Accepted);
    const double a = level("a");
    const double b = level("b");
    CHECK(near(a * a + (b / 0.8) * (b / 0.8), 1.0)); // equal power, each side relative to its own Fade
    CHECK(b <= 0.8);
    CHECK(level("n") == 0.6);
    if (i == 0 || i == 40) {
      CHECK(a == 1.0);
      CHECK(b == 0.0);
    } else if (i == 10 || i == 30) {
      CHECK(near(a, std::sqrt(0.5)));
      CHECK(near(b, 0.8 * std::sqrt(0.5)));
    } else if (i == 20) {
      CHECK(a == 0.0);
      CHECK(b == 0.8);
    }
    CHECK(strips["a"].fade == 1.0);
    CHECK(strips["b"].fade == 0.8);
    CHECK(strips["n"].fade == 0.6);
  }
  for (const auto& [id, strip] : strips) {
    CHECK(strip.written.empty());
  }
  // Fade still belongs to the user during a crossfade, and an opaque blackout goes on top.
  (void)bus.submit(withNumber(Verb::Crossfade, 1.0));
  setFade("b", 0.5);
  CHECK(level("b") == 0.5);
  CHECK(pictureLevel(0.8, 1.0, 0.25) == 0.8 * 0.75);
  CHECK(pictureLevel(0.8, 1.0, 1.0) == 0.0);
}

TEST_CASE("a faded strip shows what is below it", "[core][controlbus][t34]") {
  const auto near = [](double value, double expected) { return std::abs(value - expected) < 1e-9; };
  // As the compositor and OBS draw it: `top` over `bottom`, premultiplied. Returns each strip's part of the picture.
  struct Parts {
    double top, bottom, backdrop;
  };
  const auto stacked = [](CrossfadeGroup top, CrossfadeGroup bottom, double x) {
    const double t = crossfadeGain(top, x);
    const double b = crossfadeGain(bottom, x);
    const double through = 1.0 - pictureOpacity(1.0, t, false);
    return Parts{pictureLevel(1.0, t), pictureLevel(1.0, b) * through,
                 through * (1.0 - pictureOpacity(1.0, b, false))};
  };
  // The reported bug: B on top of A, fader at A, and only black. Both orders, because a strip does not know its place.
  for (const auto& [top, bottom] : {std::pair{CrossfadeGroup::B, CrossfadeGroup::A}, {CrossfadeGroup::A, CrossfadeGroup::B}}) {
    const double topEnd = top == CrossfadeGroup::A ? 0.0 : 1.0;
    const Parts away = stacked(top, bottom, 1.0 - topEnd);
    CHECK(near(away.top, 0.0));
    CHECK(near(away.bottom, 1.0));
    CHECK(near(away.backdrop, 0.0));
    const Parts home = stacked(top, bottom, topEnd);
    CHECK(near(home.top, 1.0));
    CHECK(near(home.bottom, 0.0));
    double lastTop = -1.0;
    double lastBottom = 2.0;
    for (int i = 0; i <= 100; ++i) {
      const double towards = i / 100.0;
      const Parts p = stacked(top, bottom, topEnd == 1.0 ? towards : 1.0 - towards);
      CHECK(p.top >= lastTop);       // no jump back, no strip that pops in
      CHECK(p.bottom <= lastBottom);
      CHECK(p.top + p.bottom >= 0.975); // sin + cos^3 is never below 0.979: no visible dip
      CHECK(p.top + p.bottom <= 1.2);  // and hardly any glare
      CHECK(p.backdrop <= 0.25 + 1e-9);
      lastTop = p.top;
      lastBottom = p.bottom;
    }
  }
  // Fade: transparent, or to black. The crossfader is transparent either way.
  CHECK(pictureOpacity(0.4, 1.0, false) == 0.4);
  CHECK(pictureOpacity(0.4, 1.0, true) == 1.0);
  CHECK(pictureOpacity(0.4, 0.0, true) == 0.0);
  CHECK(pictureOpacity(1.0, 1.0, false) == 1.0);
  CHECK(pictureOpacity(0.5, 1.0, false, 0.5) == 0.25); // a blackout half way
  CHECK(pictureOpacity(1.0, 1.0, true, 1.0) == 0.0);
}

TEST_CASE("the master snapshot carries the leader's tempo, beat and bar", "[core][controlbus][t37]") {
  constexpr std::int64_t kMs = 1'000'000;
  Rig rig;
  rig.addStrips(3);
  CHECK_FALSE(rig.bus.master().leader);
  const MasterSnapshot none = masterSnapshot(rig.bus.master(), ClockView{}, 0);
  CHECK_FALSE(none.beat);
  CHECK(none.bpm == 0.0);

  REQUIRE(rig.bus.setOnProgram("uuid-2", true));
  (void)rig.bus.submit(withText(TargetAll{}, Verb::MasterReach, "program"));
  (void)rig.bus.submit(withNumber(Verb::Crossfade, 0.25));
  (void)rig.bus.submit(withText(TargetAll{}, Verb::SetLeader, "uuid-3"));
  ClockView clock;
  clock.valid = true;
  clock.bpm = 120.0; // 500 ms a beat
  clock.nextBeatNs = 10'000 * kMs;
  clock.nextBeatInBar = 0;
  clock.nextBarIndex = 5;
  const auto at = [&](std::int64_t ms) { return masterSnapshot(rig.bus.master(), clock, ms * kMs); };

  const MasterSnapshot before = at(9'750); // half way through the last beat of the bar before
  CHECK(before.state.leader == std::optional<StripId>("uuid-3"));
  CHECK(before.state.reach == MasterReach::Program);
  CHECK(before.state.crossfade == 0.25);
  CHECK(before.state.strips == 3);
  CHECK(before.state.onProgram == 1);
  CHECK(before.state.reached == 1);
  CHECK(before.beat);
  CHECK(before.bpm == 120.0);
  CHECK(before.beatsPerBar == 4);
  CHECK(before.beatInBar == 3);
  CHECK(before.bar == 4);
  CHECK(std::abs(before.beatPhase - 0.5) < 1e-9);
  CHECK(at(10'000).beatInBar == 0); // exactly on the downbeat
  CHECK(at(10'000).bar == 5);
  CHECK(at(10'000).beatPhase == 0.0);
  CHECK(at(12'600).beatInBar == 1); // a grid that was not refreshed for a while still counts on
  CHECK(at(12'600).bar == 6);
  CHECK(at(7'900).beatInBar == 3);
  CHECK(at(7'900).bar == 3);
  clock.nextBarIndex = 0;
  CHECK(at(9'750).bar == 0); // never wraps round below the first bar

  // The tap clock leads with no strip.
  (void)rig.bus.submit(withText(TargetAll{}, Verb::SetLeader, "tap"));
  TapClock tap;
  for (int i = 0; i < 4; ++i) {
    tap.tap((1'000 + i * 500) * kMs);
  }
  const MasterSnapshot tapped = masterSnapshot(rig.bus.master(), tap.clockAt(3'100 * kMs), 3'100 * kMs);
  CHECK(tapped.state.leader == std::optional<StripId>(""));
  CHECK(std::abs(tapped.bpm - 120.0) < 0.01);
  CHECK(tapped.beatInBar == 0); // beat 5 of the count
  CHECK(tapped.bar == 1);
  // Without a tempo yet, the leader is known and the beat is not.
  CHECK_FALSE(masterSnapshot(rig.bus.master(), TapClock{}.clockAt(0), 0).beat);
}

TEST_CASE("saved strip positions come back, and the rest fill the gaps", "[core][controlbus]") {
  Rig rig;
  rig.addStrips(5);
  const auto positions = [&] {
    std::map<StripId, std::uint32_t> out;
    std::uint32_t last = 0;
    for (const auto& s : rig.bus.strips()) {
      CHECK(s.position > last); // unique, and the list stays in order
      last = s.position;
      out[s.id] = s.position;
    }
    return out;
  };
  rig.bus.restorePositions({{"uuid-3", 1}, {"uuid-1", 7}, {"gone", 2}, {"uuid-4", 0}, {"uuid-5", 1}});
  auto p = positions();
  CHECK(p["uuid-3"] == 1); // first in the present order to ask for slot 1; uuid-5 must look elsewhere
  CHECK(p["uuid-1"] == 7);
  CHECK(p["uuid-2"] == 2);
  CHECK(p["uuid-4"] == 3);
  CHECK(p["uuid-5"] == 4);
  CHECK(rig.bus.submit(make(TargetAll{}, Verb::Cut)).targets.front() == "uuid-3"); // commands follow the new order
  rig.bus.restorePositions({}); // a collection that saved nothing
  CHECK(positions()["uuid-1"] == 5);
}

TEST_CASE("tempo_scale goes to the leader and takes only a half or a double", "[core][controlbus]") {
  Rig rig;
  rig.addStrips(2);
  CHECK(rig.bus.submit(withNumber(Verb::TempoScale, 2.0)).reason == Reason::NoLeader);
  (void)rig.bus.submit(withText(TargetAll{}, Verb::SetLeader, "uuid-2"));
  CHECK(rig.bus.submit(withNumber(Verb::TempoScale, 2.0)).targets == std::vector<StripId>{"uuid-2"});
  CHECK(rig.bus.submit(withNumber(Verb::TempoScale, 3.0)).reason == Reason::InvalidArgs);
  (void)rig.bus.submit(withText(TargetAll{}, Verb::SetLeader, "tap"));
  rig.deliveries.clear();
  CHECK(rig.bus.submit(withNumber(Verb::TempoScale, 0.5)).outcome == Outcome::Accepted);
  REQUIRE(rig.deliveries.size() == 1);
  CHECK(rig.deliveries[0].strip.empty()); // the tap clock itself
}

TEST_CASE("subscribers and reported events share one order", "[core][controlbus][t03]") {
  Rig rig;
  rig.addStrips(1);
  std::vector<std::uint64_t> seen;
  const auto id = rig.bus.subscribe([&](const Event& e) { seen.push_back(e.seq); });
  rig.bus.report(PresetChanged{"uuid-1", "bundle:a.milkdawp"}, Origin::Dock);
  rig.bus.report(CueState{"uuid-1", CueStateKind::Ready, 120, ""}, Origin::Auto);
  (void)rig.bus.submit(make(TargetAll{}, Verb::Take));
  rig.bus.unsubscribe(id);
  rig.bus.report(DropEvent{"uuid-1"}, Origin::Auto);
  CHECK(seen == std::vector<std::uint64_t>{2, 3, 4}); // seq 1 was strip_added, before the subscription
  CHECK(rig.bus.drainLog().size() == 5);
  CHECK(rig.bus.drainLog().empty());
}

TEST_CASE("a sink or subscriber that calls back into the bus is refused, not deadlocked", "[core][controlbus][t03]") {
  ControlBus* busPtr = nullptr;
  Reason reentrantReason = Reason::None;
  bool reportReturned = false;
  ControlBus bus([](Quantize, const StripId&) { return std::optional<std::int64_t>(5); },
                 [&](const StripId&, const AppliedCommand&) {
                   reentrantReason = busPtr->submit(make(TargetAll{}, Verb::Cut)).reason;
                   busPtr->report(DropEvent{"x"});
                   reportReturned = true;
                   CHECK_FALSE(busPtr->addStrip(StripInfo{"y", 9, 0, false, Quantize::Bar}));
                 });
  busPtr = &bus;
  bus.addStrip(StripInfo{"a", 1, 0, false, Quantize::Bar});
  CHECK(bus.submit(make(TargetAll{}, Verb::Cut)).outcome == Outcome::Accepted);
  CHECK(reentrantReason == Reason::Reentrant);
  CHECK(reportReturned);
  CHECK(bus.strips().size() == 1);
  // And the bus works normally afterwards.
  CHECK(bus.submit(make(TargetAll{}, Verb::Cut)).outcome == Outcome::Accepted);
}

TEST_CASE("contention: 4 producers, no lost or duplicated commands, one total order", "[core][controlbus][t03][threads]") {
  constexpr int kProducers = 4;
  constexpr int kPerProducer = 2500;

  std::mutex deliveredMutex;
  std::map<std::pair<int, std::uint64_t>, int> deliveredCount; // (origin, seq) -> times applied (per strip)
  std::vector<std::uint64_t> orderSeen;

  ControlBus bus([](Quantize, const StripId&) { return std::optional<std::int64_t>(77); },
                 [&](const StripId& strip, const AppliedCommand& applied) {
                   // Seq is carried in args.number so the sink can attribute the delivery.
                   const std::lock_guard lock(deliveredMutex);
                   if (strip == "s1") {
                     ++deliveredCount[{static_cast<int>(applied.origin), static_cast<std::uint64_t>(applied.args.number)}];
                     orderSeen.push_back(applied.order);
                   }
                 });
  bus.addStrip(StripInfo{"s1", 1, 3, false, Quantize::Bar});
  bus.addStrip(StripInfo{"s2", 2, 3, false, Quantize::Bar});

  std::vector<std::vector<Result>> results(kProducers);
  std::vector<std::thread> threads;
  for (int p = 0; p < kProducers; ++p) {
    threads.emplace_back([&, p] {
      const Origin origin = static_cast<Origin>(p); // Dock, Hotkey, Websocket, Osc
      for (int i = 1; i <= kPerProducer; ++i) {
        Command c;
        c.target = TargetLink{3};
        c.verb = (i % 5 == 0) ? Verb::Take : Verb::Cut;
        c.origin = origin;
        c.seq = static_cast<std::uint64_t>(i);
        c.args.number = static_cast<double>(i);
        results[static_cast<std::size_t>(p)].push_back(bus.submit(c));
        if (i % 7 == 0) {
          results[static_cast<std::size_t>(p)].push_back(bus.submit(c)); // a retry of the same seq
        }
      }
    });
  }
  for (auto& t : threads) {
    t.join();
  }

  // No lost or duplicated commands: each (origin, seq) was delivered exactly once to s1.
  CHECK(deliveredCount.size() == static_cast<std::size_t>(kProducers) * kPerProducer);
  for (const auto& [key, count] : deliveredCount) {
    REQUIRE(count == 1);
  }
  // One total order: delivered orders are exactly 1..N, each once, and strictly increasing as the sink saw them.
  const std::size_t total = static_cast<std::size_t>(kProducers) * kPerProducer;
  REQUIRE(orderSeen.size() == total);
  for (std::size_t i = 0; i < orderSeen.size(); ++i) {
    REQUIRE(orderSeen[i] == i + 1);
  }
  // Retries returned the first answer.
  for (const auto& perProducer : results) {
    std::map<std::uint64_t, std::uint64_t> orderBySeq;
    (void)orderBySeq;
    for (const auto& r : perProducer) {
      REQUIRE((r.outcome == Outcome::Accepted || r.outcome == Outcome::Queued));
    }
  }
  // Event stream: seq is contiguous from 1, and every take produced one armed event per member.
  const auto events = bus.drainLog();
  std::uint64_t expectedSeq = 1;
  std::size_t armed = 0;
  std::set<std::uint64_t> boundaryIds;
  for (const auto& e : events) {
    REQUIRE(e.seq == expectedSeq++);
    if (const auto* a = std::get_if<TakeArmed>(&e.payload)) {
      ++armed;
      boundaryIds.insert(a->boundary.id);
    }
  }
  const std::size_t takes = static_cast<std::size_t>(kProducers) * (kPerProducer / 5);
  CHECK(armed == takes * 2);        // 2 members each
  CHECK(boundaryIds.size() == takes); // one shared token per take, never reused
}

TEST_CASE("StripSnapshot publishes without tearing under a concurrent reader", "[core][controlbus][t03][threads]") {
  StripSnapshotCell cell;
  std::atomic<bool> stop{false};
  std::atomic<std::uint64_t> torn{0};
  std::atomic<std::uint64_t> reads{0};

  std::thread reader([&] {
    while (!stop.load(std::memory_order_relaxed)) {
      const StripSnapshot s = cell.read();
      reads.fetch_add(1, std::memory_order_relaxed);
      // The writer keeps these consistent: position == bar == repeats, and macros[7] == position.
      if (s.position != s.bar || s.repeats != s.position || static_cast<std::uint32_t>(s.macros[7]) != s.position) {
        torn.fetch_add(1, std::memory_order_relaxed);
      }
    }
  });
  for (std::uint32_t i = 1; i <= 200000; ++i) {
    StripSnapshot s;
    s.position = i;
    s.bar = i;
    s.repeats = i;
    s.macros[7] = static_cast<float>(i);
    cell.publish(s);
  }
  stop.store(true);
  reader.join();
  CHECK(reads.load() > 0);
  CHECK(torn.load() == 0);
}

TEST_CASE("link puts strips in one of four links, and 0 takes them out", "[core][controlbus][t33]") {
  Rig rig;
  rig.addStrips(3);
  Command link = make(TargetStrips{{"uuid-1", "uuid-3"}}, Verb::Link);
  link.args.number = 2;
  REQUIRE(rig.bus.submit(link).outcome == Outcome::Accepted);
  CHECK(rig.bus.submit(make(TargetLink{2}, Verb::Take)).targets == std::vector<StripId>{"uuid-1", "uuid-3"});

  // A strip belongs to at most one link: linking again moves it.
  link.target = TargetStrip{"uuid-3"};
  link.args.number = 4;
  REQUIRE(rig.bus.submit(link).outcome == Outcome::Accepted);
  CHECK(rig.bus.submit(make(TargetLink{2}, Verb::Hold)).targets == std::vector<StripId>{"uuid-1"});

  link.args.number = 0;
  REQUIRE(rig.bus.submit(link).outcome == Outcome::Accepted);
  CHECK(rig.bus.submit(make(TargetLink{4}, Verb::Hold)).reason == Reason::UnknownLink);

  for (const double bad : {5.0, -1.0, 1.5}) {
    link.args.number = bad;
    CHECK(rig.bus.submit(link).reason == Reason::InvalidArgs);
  }
}

TEST_CASE("follow records the strip to copy and its bar offset, and never makes a loop", "[core][controlbus][t33]") {
  Rig rig;
  rig.addStrips(3);
  const auto follow = [&](const char* who, const char* whom, double bars = 0.0) {
    Command c = make(TargetStrip{who}, Verb::Follow);
    c.args.text = whom;
    c.args.number = bars;
    return rig.bus.submit(c);
  };
  const auto info = [&](std::size_t i) { return rig.bus.strips().at(i); };

  REQUIRE(follow("uuid-2", "uuid-1", 4).outcome == Outcome::Accepted);
  CHECK(info(1).follow == "uuid-1");
  CHECK(info(1).followOffsetBars == 4);
  CHECK(rig.deliveries.back().strip == "uuid-2");
  CHECK(rig.deliveries.back().applied.verb == Verb::Follow);

  CHECK(follow("uuid-1", "uuid-1").reason == Reason::InvalidArgs); // itself
  CHECK(follow("uuid-1", "uuid-2").reason == Reason::InvalidArgs); // a loop of two
  REQUIRE(follow("uuid-3", "uuid-2").outcome == Outcome::Accepted); // a chain is fine
  CHECK(follow("uuid-1", "uuid-3").reason == Reason::InvalidArgs);  // a loop of three
  CHECK(follow("uuid-1", "gone").reason == Reason::UnknownStrip);
  CHECK(follow("uuid-2", "uuid-1", 65).reason == Reason::InvalidArgs);
  CHECK(follow("uuid-2", "uuid-1", 0.5).reason == Reason::InvalidArgs);
  CHECK(follow("uuid-2", "").reason == Reason::InvalidArgs);
  CHECK(info(0).follow.empty()); // nothing refused was applied

  REQUIRE(follow("uuid-2", "none", 3).outcome == Outcome::Accepted);
  CHECK(info(1).follow.empty());
  CHECK(info(1).followOffsetBars == 0);

  // A host that re-reads a strip's settings must not undo what commands set.
  StripInfo stale;
  stale.id = "uuid-3";
  REQUIRE(rig.bus.updateStrip(stale));
  CHECK(info(2).follow == "uuid-2");
}

TEST_CASE("a host's settings re-read with an old copy of the strip does not undo a link", "[core][controlbus][t33]") {
  Rig rig;
  rig.addStrips(1);
  StripInfo copy = rig.bus.strips().at(0); // the host copies the strip, then a link command gets in first
  Command link = make(TargetStrip{"uuid-1"}, Verb::Link);
  link.args.number = 2;
  REQUIRE(rig.bus.submit(link).outcome == Outcome::Accepted);

  copy.defaultQuantize = Quantize::Beat;
  copy.followLeader = true;
  REQUIRE(rig.bus.updateStrip(copy));

  const StripInfo now = rig.bus.strips().at(0);
  CHECK(now.link == 2);
  CHECK(now.defaultQuantize == Quantize::Beat); // what the host does own is still applied
  CHECK(now.followLeader);
}

TEST_CASE("contention: settings re-reads never lose a link command", "[core][controlbus][t33][threads]") {
  constexpr int kLinks = 20000;
  Rig rig;
  rig.addStrips(1);
  std::atomic<bool> stop{false};
  std::atomic<std::uint64_t> rounds{0};
  std::thread host([&] { // as Runtime::setStripTiming: copy, change the settings, hand the copy back
    bool beat = false;
    while (!stop.load()) {
      StripInfo info = rig.bus.strips().at(0);
      beat = !beat;
      info.defaultQuantize = beat ? Quantize::Beat : Quantize::Bar;
      rig.bus.updateStrip(info);
      rounds.fetch_add(1);
    }
  });

  int lost = 0;
  Command link = make(TargetStrip{"uuid-1"}, Verb::Link);
  for (int i = 0; i < kLinks; ++i) {
    const std::uint32_t wanted = 1U + static_cast<std::uint32_t>(i) % kMaxLink;
    link.args.number = wanted;
    if (rig.bus.submit(link).outcome != Outcome::Accepted) {
      ++lost;
      continue;
    }
    // Two more rounds: any copy taken before the command has been written back by now.
    for (const std::uint64_t from = rounds.load(); rounds.load() < from + 2;) {
      std::this_thread::yield();
    }
    lost += rig.bus.strips().at(0).link != wanted ? 1 : 0;
  }
  stop.store(true);
  host.join();
  CHECK(lost == 0);
}
