// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/RackModel.h"

using namespace milkdobs::core;

TEST_CASE("rack buttons send the commands of docs/06", "[rack]") {
  const auto next = rackCommands(RackAction::Next, TargetMaster{});
  REQUIRE(next.size() == 2);
  CHECK(next[0].verb == Verb::CueNext);
  CHECK(next[1].verb == Verb::Take);
  for (const auto& command : next) {
    CHECK(std::holds_alternative<TargetMaster>(command.target));
    CHECK(command.origin == Origin::Dock);
  }
  const auto hold = rackCommands(RackAction::Hold, TargetStrip{"s"});
  REQUIRE(hold.size() == 1);
  CHECK(hold[0].args.toggle == Toggle::Toggle);
  CHECK(std::get<TargetStrip>(hold[0].target).id == "s");
  // Panic ignores the reach, and tap belongs to the leader.
  CHECK(std::holds_alternative<TargetAll>(rackCommands(RackAction::Panic, TargetMaster{}).at(0).target));
  CHECK(std::holds_alternative<TargetLeader>(rackCommands(RackAction::Tap, TargetMaster{}).at(0).target));
}

TEST_CASE("presetTitle drops the folder and only a preset extension", "[rack]") {
  CHECK(presetTitle("Dancer/Whirl/Geiss - v1.5 mix.milk") == "Geiss - v1.5 mix");
  CHECK(presetTitle("C:\\a\\b.milk2") == "b");
  CHECK(presetTitle("Mr. X") == "Mr. X");
  CHECK(presetTitle(".milk") == ".milk");
  CHECK(presetTitle("").empty());
}

TEST_CASE("beatInBarAt counts from a clock that is behind or ahead", "[rack]") {
  ClockView clock;
  CHECK_FALSE(beatInBarAt(clock, 0));
  clock.valid = true;
  clock.bpm = 120.0; // 500 ms a beat
  clock.nextBeatNs = 10'000'000'000;
  clock.nextBeatInBar = 0;
  CHECK(beatInBarAt(clock, 9'999'999'999) == 3U); // the last beat of the bar before
  CHECK(beatInBarAt(clock, 10'000'000'000) == 0U);
  CHECK(beatInBarAt(clock, 10'499'999'999) == 0U);
  CHECK(beatInBarAt(clock, 10'500'000'000) == 1U);
  CHECK(beatInBarAt(clock, 12'000'000'000) == 0U);
  CHECK(beatInBarAt(clock, 7'000'000'000) == 2U);
}

TEST_CASE("commonQuantize looks only at the strips the master reaches", "[rack]") {
  StripInfo a;
  a.defaultQuantize = Quantize::Bar;
  a.onProgram = true;
  StripInfo b;
  b.defaultQuantize = Quantize::Beat;
  CHECK_FALSE(commonQuantize({}, MasterReach::All));
  CHECK_FALSE(commonQuantize({a, b}, MasterReach::All));
  CHECK(commonQuantize({a, b}, MasterReach::Program) == Quantize::Bar);
}

TEST_CASE("copySnapshotText never cuts a character in half", "[rack]") {
  char text[5];
  copySnapshotText(text, "abc\xC3\xA9");
  CHECK(std::string(text) == "abc");
  copySnapshotText(text, "ab\xC3\xA9");
  CHECK(std::string(text) == "ab\xC3\xA9");
  copySnapshotText(text, "");
  CHECK(std::string(text).empty());
}

TEST_CASE("crossfadeGainOf follows the fader and the strip's side, not its reach", "[rack][bus]") {
  ControlBus bus([](Quantize, const StripId&) { return std::nullopt; }, [](const StripId&, const AppliedCommand&) {});
  StripInfo a;
  a.id = "a";
  a.position = 1;
  a.group = CrossfadeGroup::A;
  StripInfo none;
  none.id = "n";
  none.position = 2;
  REQUIRE(bus.addStrip(a));
  REQUIRE(bus.addStrip(none));
  Command fade;
  fade.verb = Verb::Crossfade;
  fade.args.number = 1.0;
  REQUIRE(bus.submit(fade).outcome == Outcome::Accepted);
  CHECK(bus.crossfadeGainOf("a") == Catch::Approx(0.0).margin(1e-9));
  CHECK(bus.crossfadeGainOf("n") == Catch::Approx(1.0));
  CHECK(bus.crossfadeGainOf("gone") == Catch::Approx(1.0));
}
