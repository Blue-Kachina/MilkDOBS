// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <map>
#include <memory>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/RackModel.h"
#include "milkdobs/core/StripDirector.h"

using namespace milkdobs::core;

namespace {

RackStrip strip(const std::string& id,
                std::uint32_t position,
                StripSnapshot::Tally tally = StripSnapshot::Tally::Program) {
  RackStrip s;
  s.info.id = id;
  s.info.position = position;
  copySnapshotText(s.snapshot.name, "Source " + id);
  s.snapshot.tally = tally;
  return s;
}

std::vector<RackStrip> strips(int count) {
  std::vector<RackStrip> out;
  for (int i = 1; i <= count; ++i) {
    out.push_back(strip("s" + std::to_string(i), static_cast<std::uint32_t>(i)));
  }
  return out;
}

std::vector<StripId> shown(const RackView& view) {
  std::vector<StripId> out;
  for (const auto& row : view.rows) {
    out.push_back(row.id);
  }
  return out;
}

using Ids = std::vector<StripId>;
constexpr std::int64_t kSecond = 1'000'000'000;

} // namespace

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
  CHECK(std::holds_alternative<TargetAll>(
      rackCommands(RackAction::Panic, TargetMaster{}).at(0).target));
  CHECK(std::holds_alternative<TargetLeader>(
      rackCommands(RackAction::Tap, TargetMaster{}).at(0).target));
}

TEST_CASE("presetTitle drops the folder and only a preset extension", "[rack]") {
  CHECK(presetTitle("Dancer/Whirl/Geiss - v1.5 mix.milk") == "Geiss - v1.5 mix");
  CHECK(presetTitle("C:\\a\\b.milk2") == "b");
  CHECK(presetTitle("a/Geiss - v1.5 mix.milkdobs") == "Geiss - v1.5 mix");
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
  a.group = CrossfadeGroup::A;
  b.group = CrossfadeGroup::B;
  CHECK(commonQuantize({a, b}, MasterReach::All, CrossfadeGroup::B) == Quantize::Beat);
  b.ignoreMaster = true;
  CHECK(commonQuantize({a, b}, MasterReach::All) == Quantize::Bar);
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
  ControlBus bus([](Quantize, const StripId&) { return std::nullopt; },
                 [](const StripId&, const AppliedCommand&) {});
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

TEST_CASE("every control of docs/06 sends a command the bus takes", "[rack][bus]") {
  ControlBus bus([](Quantize, const StripId&) -> std::optional<std::int64_t> { return 5; },
                 [](const StripId&, const AppliedCommand&) {});
  for (const char* id : {"a", "b"}) {
    StripInfo info;
    info.id = id;
    info.position = id[0] == 'a' ? 1U : 2U;
    REQUIRE(bus.addStrip(info));
  }
  Command leader;
  leader.verb = Verb::SetLeader;
  leader.args.text = "a";
  REQUIRE(bus.submit(leader).outcome == Outcome::Accepted);

  // docs/06 "Every control in the rack", then the controls under More, with the verbs each one
  // sends.
  struct Control {
    RackAction action;
    RackValue value;
    std::vector<Verb> verbs;
  };
  const std::vector<Control> controls{
      {RackAction::Prev, {}, {Verb::CuePrev, Verb::Take}},
      {RackAction::Next, {}, {Verb::CueNext, Verb::Take}},
      {RackAction::Random, {}, {Verb::CueRandom, Verb::Take}},
      {RackAction::Back, {}, {Verb::Back}},
      {RackAction::Take, {}, {Verb::Take}},
      {RackAction::Cut, {}, {Verb::Cut}},
      {RackAction::TakeAll, {}, {Verb::TakeAll}},
      {RackAction::Shuffle, {}, {Verb::Shuffle}},
      {RackAction::Hold, {}, {Verb::Hold}},
      {RackAction::Blackout, {}, {Verb::Blackout}},
      {RackAction::Tap, {}, {Verb::Tap}},
      {RackAction::Panic, {}, {Verb::Panic}},
      {RackAction::Cancel, {}, {Verb::Cancel}},
      {RackAction::HalfTempo, {}, {Verb::TempoScale}},
      {RackAction::DoubleTempo, {}, {Verb::TempoScale}},
      {RackAction::Quantize, {0.0, "4bars", 0}, {Verb::Set}},
      {RackAction::ReachAll, {}, {Verb::MasterReach}},
      {RackAction::ReachOnAir, {}, {Verb::MasterReach}},
      {RackAction::Crossfade, {0.25, "", 0}, {Verb::Crossfade}},
      {RackAction::Fade, {0.8, "", 0}, {Verb::Set}},
      {RackAction::Macro, {0.5, "", 8}, {Verb::Set}},
      {RackAction::Group, {0.0, "b", 0}, {Verb::Group}},
      {RackAction::Leader, {0.0, "tap", 0}, {Verb::SetLeader}},
      {RackAction::Link, {2.0, "", 0}, {Verb::Link}},
      {RackAction::Follow, {1.0, "b", 0}, {Verb::Follow}},
      {RackAction::Rate, {5.0, "", 0}, {Verb::Rate}},
      {RackAction::AutoMode, {0.0, "energy", 0}, {Verb::Set}},
      {RackAction::AudioInput, {0.0, "audio-uuid", 0}, {Verb::Set}},
      {RackAction::IgnoreMaster, {}, {Verb::IgnoreMaster}},
      {RackAction::Favourite, {1.0, "", 0}, {Verb::Favourite}},
      {RackAction::FilterText, {0.0, "geiss", 0}, {Verb::Set}},
      {RackAction::FilterShow, {0.0, "rated", 0}, {Verb::Set}},
      {RackAction::FilterTag, {0.0, "calm", 0}, {Verb::Set}},
      {RackAction::FilterClear, {}, {Verb::Set, Verb::Set, Verb::Set}},
      {RackAction::ReachSide, {0.0, "b", 0}, {Verb::MasterSide}},
      {RackAction::IntervalBars, {16.0, "", 0}, {Verb::Set}},
      {RackAction::IntervalSeconds, {12.5, "", 0}, {Verb::Set}},
      {RackAction::TextureInput, {0.0, "camera-uuid", 0}, {Verb::Set}},
      {RackAction::MacroDrift, {0.4, "", 0}, {Verb::Set}},
      {RackAction::MacroDriftEvery, {0.0, "4bars", 0}, {Verb::Set}},
  };
  REQUIRE(controls.size() ==
          static_cast<std::size_t>(kLastRackAction) + 1); // a new action needs a row here
  for (std::size_t i = 0; i < controls.size(); ++i) {
    const Control& control = controls[i];
    CAPTURE(i);
    CHECK(static_cast<std::size_t>(control.action) == i);
    const auto commands = rackCommands(control.action, TargetStrip{"a"}, control.value);
    REQUIRE(commands.size() == control.verbs.size());
    for (std::size_t n = 0; n < commands.size(); ++n) {
      CHECK(commands[n].verb == control.verbs[n]);
      CHECK(commands[n].origin == Origin::Dock);
      CHECK(bus.submit(commands[n]).outcome != Outcome::Rejected);
    }
  }
}

TEST_CASE("rack controls with a value carry it", "[rack]") {
  const Target one = TargetStrip{"s"};
  const auto first = [&](RackAction action, const RackValue& value = {}) {
    return rackCommands(action, one, value).at(0);
  };
  CHECK(first(RackAction::HalfTempo).args.number == 0.5);
  CHECK(first(RackAction::DoubleTempo).args.number == 2.0);
  CHECK(std::holds_alternative<TargetLeader>(first(RackAction::HalfTempo).target));
  CHECK(first(RackAction::ReachAll).args.text == "all");
  CHECK(first(RackAction::ReachOnAir).args.text == "program");
  const Command fade = first(RackAction::Fade, {0.8, "", 0});
  CHECK(fade.args.text == "fade");
  CHECK(fade.args.value == "0.8");
  CHECK(fade.args.number == 0.8);
  CHECK(first(RackAction::Macro, {1.0, "", 3}).args.text == "macro_3");
  CHECK(rackCommands(RackAction::Macro, one, {1.0, "", 0}).empty());
  CHECK(rackCommands(RackAction::Macro, one, {1.0, "", 9}).empty());
  CHECK(first(RackAction::Quantize, {0.0, "beat", 0}).args.value == "beat");
  CHECK(first(RackAction::AutoMode, {0.0, "timed", 0}).args.text == "auto_mode");
  CHECK(first(RackAction::Follow).args.text == "none");
  CHECK(first(RackAction::FilterText, {0.0, "geiss", 0}).args.text == "filter_text");
  CHECK(first(RackAction::FilterShow, {0.0, "rated", 0}).args.value == "rated");
  CHECK(first(RackAction::FilterTag, {0.0, "calm", 0}).args.text == "tag_filter");
  CHECK(rackCommands(RackAction::FilterClear, one).at(1).args.value == "all");
  CHECK(first(RackAction::IntervalBars, {16.0, "", 0}).args.text == "interval_bars");
  CHECK(first(RackAction::IntervalBars, {16.0, "", 0}).args.value == "16");
  CHECK(first(RackAction::IntervalSeconds, {12.5, "", 0}).args.text == "interval_seconds");
  CHECK(first(RackAction::IntervalSeconds, {12.5, "", 0}).args.value == "12.5");
  CHECK(first(RackAction::TextureInput, {0.0, "camera-uuid", 0}).args.text == "texture_source_uuid");
  CHECK(first(RackAction::TextureInput).args.value.empty()); // none
  CHECK(first(RackAction::MacroDrift, {0.4, "", 0}).args.text == "macro_drift");
  CHECK(first(RackAction::MacroDriftEvery, {0.0, "4bars", 0}).args.text == "macro_drift_every");
  CHECK(first(RackAction::MacroDriftEvery, {0.0, "4bars", 0}).args.value == "4bars");
}

TEST_CASE("one side of the rack: its strips and those without a side, and no selection that nobody sees", "[rack]") {
  RackList rack;
  auto live = strips(3);
  live[0].info.group = CrossfadeGroup::A;
  live[1].info.group = CrossfadeGroup::B;
  rack.update(live, 0);
  rack.click("s1", SelectMode::Replace);
  rack.click("s3", SelectMode::Toggle);
  rack.setMaster(MasterReach::All, CrossfadeGroup::B);
  rack.update(live, kSecond);
  RackView view = rack.view(kSecond);
  CHECK(shown(view) == Ids{"s2", "s3"});
  CHECK(view.rows[1].selected);
  rack.setMaster(MasterReach::All, CrossfadeGroup::None);
  rack.update(live, 2 * kSecond);
  view = rack.view(2 * kSecond);
  CHECK(shown(view) == Ids{"s1", "s2", "s3"});
  CHECK_FALSE(view.rows[0].selected);

  // On air only hides rows in the same way, and both filters apply together.
  for (auto& strip : live) {
    strip.info.onProgram = strip.info.id != "s3";
  }
  rack.setMaster(MasterReach::Program, CrossfadeGroup::None);
  rack.update(live, 3 * kSecond);
  view = rack.view(3 * kSecond);
  CHECK(shown(view) == Ids{"s1", "s2"});
  CHECK(view.visible == 2);
  CHECK(view.strips == 3);
  CHECK(rack.selection().empty()); // s3 was selected
  rack.setMaster(MasterReach::Program, CrossfadeGroup::A);
  rack.update(live, 4 * kSecond);
  CHECK(shown(rack.view(4 * kSecond)) == Ids{"s1"});
}

TEST_CASE(
    "one strip per source, keyed by uuid: renames keep the slot, a removed one leaves a ghost",
    "[rack][t30]") {
  RackList rack;
  auto live = strips(3);
  rack.update(live, 0);
  rack.click("s2", SelectMode::Replace);
  rack.toggleOpen("s2");

  copySnapshotText(live[1].snapshot.name, "Renamed");
  rack.update({live[2], live[0], live[1]}, kSecond); // the order they arrive in does not matter
  RackView view = rack.view(kSecond);
  CHECK(shown(view) == Ids{"s1", "s2", "s3"});
  CHECK(view.rows[1].name == "Renamed");
  CHECK(view.rows[1].position == 2);
  CHECK(view.rows[1].selected);
  CHECK(view.rows[1].open);

  // Deleted: a ghost for three seconds, and its number is not given away.
  rack.update({live[0], live[2]}, 2 * kSecond);
  view = rack.view(2 * kSecond);
  REQUIRE(shown(view) == Ids{"s1", "s2", "s3"});
  CHECK(view.rows[1].removed);
  CHECK(view.rows[1].cueLabel == CueLabel::Removed);
  CHECK_FALSE(view.rows[1].takeEnabled);
  CHECK_FALSE(view.rows[1].selected);
  CHECK_FALSE(view.rows[1].thumbnail);
  CHECK(view.visible == 2);
  CHECK(rack.selection().empty());
  CHECK_FALSE(rack.openRow());
  CHECK(rack.freePosition(2 * kSecond) == 4);
  CHECK(shown(rack.view(5 * kSecond - 1)) == Ids{"s1", "s2", "s3"});
  CHECK(shown(rack.view(5 * kSecond)) == Ids{"s1", "s3"});
  CHECK(rack.freePosition(5 * kSecond) == 2);

  // Undone in OBS before the ghost goes: the same uuid, so the ghost turns back into the strip.
  rack.update(live, 3 * kSecond);
  view = rack.view(3 * kSecond);
  REQUIRE(view.rows.size() == 3);
  CHECK_FALSE(view.rows[1].removed);

  // A duplicate is a new uuid and so a new strip; another collection starts clean.
  auto copy = live;
  copy.push_back(strip("s2-copy", 4));
  rack.update(copy, 4 * kSecond);
  CHECK(rack.view(4 * kSecond).strips == 4);
  rack.click("s1", SelectMode::Replace);
  rack.reset();
  rack.update(strips(12), 5 * kSecond);
  view = rack.view(5 * kSecond);
  CHECK(view.rows.size() == 12);
  CHECK(rack.selection().empty());
}

TEST_CASE("tally: PGM is active, PVW is showing but not active", "[rack][t31]") {
  CHECK(tallyOf(true, true) == StripSnapshot::Tally::Program);
  CHECK(tallyOf(true, false) == StripSnapshot::Tally::Program);
  CHECK(tallyOf(false, true) == StripSnapshot::Tally::Preview);
  CHECK(tallyOf(false, false) == StripSnapshot::Tally::None);
}

TEST_CASE("a row says what its cue, its mode and its source are doing", "[rack]") {
  RackList rack;
  auto s = strip("a", 1);
  const auto row = [&] {
    rack.update({s}, 0);
    return rack.view(0).rows.at(0);
  };
  CHECK(row().cueLabel == CueLabel::Empty);
  CHECK_FALSE(row().takeEnabled);
  s.snapshot.cueState = CueStateKind::Preparing;
  copySnapshotText(s.snapshot.cuePreset, "Grid Pulse");
  CHECK(row().cueLabel == CueLabel::Preparing);
  CHECK(row().takeEnabled); // TAKE while preparing arms it
  CHECK(row().cuePreset == "Grid Pulse");
  s.snapshot.armed = true;
  CHECK(row().cueLabel == CueLabel::ArmedWaiting);
  s.snapshot.cueState = CueStateKind::Armed;
  s.info.defaultQuantize = Quantize::Beat;
  CHECK(row().cueLabel == CueLabel::Armed);
  CHECK(row().quantize == Quantize::Beat);
  s.snapshot.armed = false;
  s.snapshot.cueState = CueStateKind::Ready;
  CHECK(row().cueLabel == CueLabel::Ready);
  s.snapshot.cueState = CueStateKind::Failed;
  CHECK(row().cueLabel == CueLabel::Failed);
  CHECK_FALSE(row().takeEnabled);

  s.snapshot.cueState = CueStateKind::Ready;
  s.failed = true;
  s.statusText = "projectM not found";
  CHECK(row().cueLabel == CueLabel::SourceProblem);
  CHECK(row().statusText == "projectM not found");
  CHECK_FALSE(row().takeEnabled);

  const std::pair<StripSnapshot::Mode, ModeLabel> modes[] = {
      {StripSnapshot::Mode::Manual, ModeLabel::Manual},
      {StripSnapshot::Mode::Timed, ModeLabel::Timed},
      {StripSnapshot::Mode::Beat, ModeLabel::Beat},
      {StripSnapshot::Mode::Hybrid, ModeLabel::Hybrid},
      {StripSnapshot::Mode::Energy, ModeLabel::Energy}};
  for (const auto& [mode, label] : modes) {
    s.snapshot.mode = mode;
    CHECK(row().mode == label);
  }
  // The bus's word on hold wins over an older snapshot.
  s.info.hold = true;
  s.info.blackout = true;
  s.info.shuffle = true;
  CHECK(row().mode == ModeLabel::Hold);
  CHECK(row().hold);
  CHECK(row().blackout);
  CHECK(row().shuffle);
}

TEST_CASE("selection: click, ctrl-click, shift-click and the number keys", "[rack]") {
  RackList rack;
  rack.update(strips(5), 0);
  rack.click("s2", SelectMode::Replace);
  rack.click("s4", SelectMode::Toggle);
  CHECK(rack.selection() == Ids{"s2", "s4"});
  rack.click("s4", SelectMode::Toggle);
  CHECK(rack.selection() == Ids{"s2"});
  rack.click("s2", SelectMode::Replace);
  rack.click("s4", SelectMode::Range);
  CHECK(rack.selection() == Ids{"s2", "s3", "s4"});
  rack.click("s1", SelectMode::Range); // from the same start, the other way
  CHECK(rack.selection() == Ids{"s1", "s2"});
  CHECK(rack.selectPosition(5, false));
  CHECK(rack.selection() == Ids{"s5"});
  CHECK(rack.selectPosition(1, true));
  CHECK(rack.selectPosition(1, true)); // adding twice does not take it out again
  CHECK(rack.selection() == Ids{"s1", "s5"});
  CHECK_FALSE(rack.selectPosition(9, false));
  CHECK(rack.selection() == Ids{"s1", "s5"});
  rack.click("gone", SelectMode::Replace);
  CHECK(rack.selection() == Ids{"s1", "s5"});
  rack.clearSelection();
  CHECK(rack.selection().empty());
  CHECK_FALSE(rack.selectionTarget(RackAction::Take));
}

TEST_CASE("linked strips act as one for transport and take on one boundary", "[rack][t33][bus]") {
  std::map<StripId, BoundaryToken> taken;
  std::uint64_t boundaries = 0;
  ControlBus bus(
      [&](Quantize, const StripId&) -> std::optional<std::int64_t> {
        return static_cast<std::int64_t>(++boundaries);
      },
      [&](const StripId& id, const AppliedCommand& applied) {
        if (applied.verb == Verb::Take) {
          taken[id] = applied.boundary;
        }
      });
  auto live = strips(4);
  for (const std::size_t i : {0U, 2U}) {
    live[i].info.link = 2;
  }
  for (const auto& s : live) {
    REQUIRE(bus.addStrip(s.info));
  }
  RackList rack;
  rack.update(live, 0);
  const auto press = [&](RackAction action, const Target& target) {
    std::vector<Result> results;
    for (const auto& command : rackCommands(action, target)) {
      results.push_back(bus.submit(command));
    }
    return results;
  };

  CHECK(press(RackAction::Take, rack.rowTarget("s1", RackAction::Take)).at(0).targets ==
        Ids{"s1", "s3"});
  CHECK(taken.at("s1") == taken.at("s3"));
  CHECK(std::holds_alternative<TargetStrip>(rack.rowTarget("s2", RackAction::Take)));
  // Fade, group, shuffle and macros stay with the strip.
  for (const RackAction own :
       {RackAction::Fade, RackAction::Group, RackAction::Shuffle, RackAction::Macro}) {
    CHECK(std::holds_alternative<TargetStrip>(rack.rowTarget("s1", own)));
  }

  // A selection brings its links with it, in one command and so on one boundary.
  rack.click("s3", SelectMode::Replace);
  rack.click("s4", SelectMode::Toggle);
  taken.clear();
  const auto results = press(RackAction::Take, rack.selectionTarget(RackAction::Take).value());
  CHECK(results.at(0).targets == Ids{"s1", "s3", "s4"});
  CHECK(taken.at("s1") == taken.at("s4"));
  CHECK(
      press(RackAction::Shuffle, rack.selectionTarget(RackAction::Shuffle).value()).at(0).targets ==
      Ids{"s3", "s4"});
}

TEST_CASE("view filter and program first", "[rack]") {
  RackList rack;
  std::vector<RackStrip> live{strip("off", 1, StripSnapshot::Tally::None),
                              strip("pvw", 2, StripSnapshot::Tally::Preview),
                              strip("pgm", 3, StripSnapshot::Tally::Program),
                              strip("projector", 4, StripSnapshot::Tally::Preview)};
  live[1].inPreviewScene = true;
  rack.update(live, 0);
  CHECK(shown(rack.view(0)) == Ids{"off", "pvw", "pgm", "projector"});
  rack.setProgramFirst(true);
  CHECK(shown(rack.view(0)) == Ids{"pgm", "off", "pvw", "projector"});
  rack.setProgramFirst(false);
  rack.setFilter(ViewFilter::Program);
  CHECK(shown(rack.view(0)) == Ids{"pgm"});
  CHECK(rack.view(0).strips == 4);
  rack.setFilter(ViewFilter::ProgramOrPreview);
  CHECK(shown(rack.view(0)) == Ids{"pvw", "pgm"});
  rack.setFilter(ViewFilter::Showing);
  CHECK(shown(rack.view(0)) == Ids{"pvw", "pgm", "projector"});

  // A shift-click runs over the rows shown, not the hidden ones between them.
  rack.click("pvw", SelectMode::Replace);
  rack.click("projector", SelectMode::Range);
  CHECK(rack.selection() == Ids{"pvw", "pgm", "projector"});
}

TEST_CASE("only a cue that somebody made and that waits opens the cue's controls, and they stay until it is gone",
          "[rack]") {
  RackList rack;
  auto live = strips(1);
  StripSnapshot& s = live[0].snapshot;
  std::int64_t now = 0;
  const auto waits = [&](std::int64_t laterMs) {
    now += laterMs * 1'000'000;
    rack.update(live, now);
    return rack.view(now).rows.at(0).cueWaits;
  };
  CHECK_FALSE(waits(1000));

  // Next: cued, and armed a moment later. Nothing may flash, however long the bar is.
  s.cueState = CueStateKind::Preparing;
  s.cueByHand = true;
  CHECK_FALSE(waits(33));
  CHECK_FALSE(waits(33));
  s.armed = true;
  CHECK_FALSE(waits(33));
  s.cueState = CueStateKind::Armed;
  CHECK_FALSE(waits(2000));
  s = StripSnapshot{};
  CHECK_FALSE(waits(33));

  // Auto's own cue, and a follower's copy, which waits for bars without being armed.
  s.cueState = CueStateKind::Ready;
  CHECK_FALSE(waits(33));
  CHECK_FALSE(waits(5000));
  s = StripSnapshot{};
  waits(33);

  // From the library: it waits, is taken, and is shown until the take has happened.
  s.cueState = CueStateKind::Preparing;
  s.cueByHand = true;
  CHECK_FALSE(waits(33));
  CHECK(waits(200));
  s.cueState = CueStateKind::Ready;
  CHECK(waits(33));
  s.armed = true;
  CHECK(waits(2000));
  s = StripSnapshot{};
  CHECK_FALSE(waits(33));

  // One that failed cannot be taken; nor can one of a source without a picture.
  s.cueState = CueStateKind::Ready;
  s.cueByHand = true;
  waits(33);
  CHECK(waits(200));
  live[0].failed = true;
  CHECK_FALSE(waits(33));
  live[0].failed = false;
  waits(33);
  CHECK(waits(200));
  s.cueState = CueStateKind::Failed;
  CHECK_FALSE(waits(33));

  // The settling starts again with each cue, and another collection forgets everything.
  s.cueState = CueStateKind::Ready;
  waits(33);
  CHECK(waits(200));
  rack.reset();
  CHECK_FALSE(waits(33));
}

TEST_CASE("scale: thumbnails, minimal rows from nine strips, one open row and the columns",
          "[rack]") {
  RackList rack;
  auto live = strips(8);
  for (auto& s : live) {
    s.snapshot.cueState = CueStateKind::Ready;
    s.snapshot.cueByHand = true;
  }
  rack.update(live, 0);
  rack.update(live, RackList::kCueSettleNs);
  RackView view = rack.view(0);
  CHECK_FALSE(view.compact);
  CHECK(view.thumbnails == 8);
  CHECK(view.thumbnailFps == 7); // 15, shared out over eight
  CHECK(std::none_of(
      view.rows.begin(), view.rows.end(), [](const RackRow& r) { return r.cuePreview; }));

  rack.toggleOpen("s1");
  rack.toggleOpen("s2"); // one row at a time
  view = rack.view(0);
  CHECK_FALSE(view.rows[0].open);
  CHECK(view.rows[1].open);
  CHECK(std::count_if(view.rows.begin(), view.rows.end(), [](const RackRow& r) {
          return r.cuePreview;
        }) == 1);
  rack.setCuePreview("s2", false);
  CHECK_FALSE(rack.view(0).rows[1].cuePreview);
  CHECK(rack.view(0).rows[1].cuePreviewOff);
  rack.setCuePreview("s2", true);
  CHECK(rack.view(0).rows[1].cuePreview);
  live[1].snapshot.cueState = CueStateKind::Empty; // nothing to show
  rack.update(live, RackList::kCueSettleNs);
  CHECK_FALSE(rack.view(0).rows[1].cuePreview);

  rack.update(strips(9), 0);
  view = rack.view(0);
  CHECK(view.compact);
  CHECK(view.thumbnails == 1); // only the open row
  CHECK(view.rows[1].thumbnail);
  CHECK_FALSE(view.rows[0].thumbnail);
  CHECK(view.thumbnailFps == 15);
  rack.toggleOpen("s2");
  CHECK(rack.view(0).thumbnails == 0);

  CHECK(thumbnailRate(30, 4) == 30);
  CHECK(thumbnailRate(30, 8) == 15);
  CHECK(thumbnailRate(5, 16) == 5);
  CHECK(thumbnailRate(100, 1) == 30);
  CHECK(thumbnailRate(0, 1) == 5);
  CHECK(rackColumns(0) == 1);
  CHECK(rackColumns(400) == 1);
  CHECK(rackColumns(759) == 1);
  CHECK(rackColumns(760) == 2);
  CHECK(rackColumns(1600) == 4);
}

TEST_CASE("a follower copies the preset and takes it the given bars later", "[rack][t33]") {
  std::vector<StripInfo> infos(3);
  infos[0].id = "lead";
  infos[1].id = "now";
  infos[1].follow = "lead";
  infos[2].id = "later";
  infos[2].follow = "lead";
  infos[2].followOffsetBars = 4;

  FollowPlanner planner;
  const auto text = [](const std::vector<Command>& commands) {
    std::vector<std::string> out;
    for (const auto& c : commands) {
      const std::string who = std::get<TargetStrip>(c.target).id;
      CHECK(c.origin == Origin::Auto);
      out.push_back(who + (c.verb == Verb::Cue
                               ? " cue " + c.args.text
                               : " take " + std::string(quantizeName(c.args.quantize.value()))));
    }
    std::sort(out.begin(), out.end());
    return out;
  };
  using Lines = std::vector<std::string>;

  planner.sourceChanged(infos, "lead", "a", 10);
  CHECK(text(planner.due(infos, 10)) == Lines{"later cue a", "now cue a", "now take now"});
  CHECK(planner.pending() == 1);
  CHECK(planner.due(infos, 11).empty());
  CHECK(planner.due(infos, 12).empty());
  // In bar 13 a take on the next bar lands on the downbeat of bar 14, four after the source's.
  CHECK(text(planner.due(infos, 13)) == Lines{"later take bar"});
  CHECK(planner.due(infos, 13).empty());
  CHECK(planner.due(infos, 14).empty());
  CHECK(planner.pending() == 0);

  // Changes faster than the offset queue up: one cue at a time, each on its own bar.
  infos.erase(infos.begin() + 1);
  planner.sourceChanged(infos, "lead", "b", 20);
  CHECK(text(planner.due(infos, 20)) == Lines{"later cue b"});
  planner.sourceChanged(infos, "lead", "c", 21);
  CHECK(planner.due(infos, 21).empty()); // b still holds the cue deck
  CHECK(text(planner.due(infos, 23)) == Lines{"later take bar"});
  planner.sourceChanged(infos, "later", "b", 24); // b has landed
  CHECK(text(planner.due(infos, 24)) ==
        Lines{"later cue c", "later take bar"}); // c lands on bar 25
  CHECK(planner.due(infos, 25).empty());

  // Never told that the copy landed (it slipped, say): the next cue waits a whole bar rather than
  // replace it.
  planner.clear();
  planner.sourceChanged(infos, "lead", "x", 30);
  planner.sourceChanged(infos, "lead", "y", 31);
  CHECK(text(planner.due(infos, 30)) == Lines{"later cue x"});
  CHECK(text(planner.due(infos, 33)) == Lines{"later take bar"});
  CHECK(planner.due(infos, 34).empty());
  CHECK(text(planner.due(infos, 35)) == Lines{"later cue y", "later take bar"});
  planner.clear();

  // Without a clock there are no bars to count: at once. So too when the clock starts again.
  planner.sourceChanged(infos, "lead", "d", std::nullopt);
  CHECK(text(planner.due(infos, std::nullopt)) == Lines{"later cue d", "later take now"});
  CHECK(planner.due(infos, std::nullopt).empty());
  planner.sourceChanged(infos, "lead", "e", 100);
  CHECK(text(planner.due(infos, 2)) == Lines{"later cue e", "later take now"});
  CHECK(planner.due(infos, 3).empty());
}

TEST_CASE("HOLD, unfollow and removal drop what a follower was waiting for", "[rack][t33]") {
  std::vector<StripInfo> infos(2);
  infos[0].id = "lead";
  infos[1].id = "f";
  infos[1].follow = "lead";
  infos[1].followOffsetBars = 8;
  const auto queue = [&](FollowPlanner& planner, const char* preset) {
    planner.sourceChanged(infos, "lead", preset, 0);
    CHECK(planner.due(infos, 0).size() == 1); // the cue
    CHECK(planner.pending() == 1);
  };
  {
    FollowPlanner planner;
    queue(planner, "a");
    infos[1].hold = true; // PANIC sets it on everything
    CHECK(planner.due(infos, 7).empty());
    CHECK(planner.pending() == 0);
    planner.sourceChanged(infos, "lead", "b", 8);
    CHECK(planner.pending() == 0);
    infos[1].hold = false;
  }
  {
    FollowPlanner planner;
    queue(planner, "a");
    infos[1].follow.clear();
    CHECK(planner.due(infos, 7).empty());
    CHECK(planner.pending() == 0);
    infos[1].follow = "lead";
  }
  {
    FollowPlanner planner;
    queue(planner, "a");
    CHECK(planner.due({infos[0]}, 7).empty());
    CHECK(planner.pending() == 0);
    queue(planner, "a"); // back again
    planner.clear();
    CHECK(planner.pending() == 0);
  }
}

// docs/11 T32. The "slip together" / "fire ready ones" switch of docs/06 is not in the code.
TEST_CASE("TAKE ALL: the ready strips fire on one boundary and the one that is not slips",
          "[rack][t32][bus]") {
  constexpr std::int64_t kFrame = 16'666'667;
  ClockView clock;
  clock.valid = true;
  clock.bpm = 120.0; // a bar is 2 s
  std::int64_t now = 0;
  const auto clockAt = [&](std::int64_t t) {
    const std::int64_t beat = t / (kSecond / 2) + 1;
    clock.nextBeatNs = beat * (kSecond / 2);
    clock.nextBeatInBar = static_cast<std::uint32_t>(beat % 4);
    clock.nextBarIndex = static_cast<std::uint64_t>(beat / 4);
    return clock;
  };
  std::map<StripId, std::unique_ptr<StripDirector>> directors;
  std::map<StripId, std::vector<BoundaryToken>> fired;
  ControlBus bus(
      [&](Quantize q, const StripId&) { return boundaryAtOrAfter(q, clockAt(now), now); },
      [&](const StripId& id, const AppliedCommand& applied) { directors.at(id)->apply(applied); });
  DirectorConfig manual;
  manual.mode = AutoMode::Manual;
  for (std::uint32_t i = 1; i <= 4; ++i) {
    const StripId id = "s" + std::to_string(i);
    directors[id] = std::make_unique<StripDirector>(
        id,
        manual,
        [&fired, id](const DirectorAction& a) {
          if (a.kind == DirectorAction::Kind::Take) {
            fired[id].push_back(a.boundary);
          }
        },
        [](EventPayload, Origin) {},
        [](PickKind, const std::string&) -> std::optional<std::string> { return std::nullopt; });
    StripInfo info;
    info.id = id;
    info.position = i;
    REQUIRE(bus.addStrip(info));
  }
  const auto runUntil = [&](std::int64_t end) {
    for (; now < end; now += kFrame) {
      for (auto& [id, director] : directors) {
        director->tick(DirectorFrame{now, clockAt(now)});
      }
    }
  };
  runUntil(kSecond / 10);
  Command cue;
  cue.verb = Verb::Cue;
  cue.args.text = "preset";
  REQUIRE(bus.submit(cue).outcome == Outcome::Accepted);
  for (const char* ready : {"s1", "s2", "s3"}) {
    directors.at(ready)->onCueReady(10.0F);
  }
  const Result all = bus.submit(rackCommands(RackAction::TakeAll, TargetMaster{}).at(0));
  REQUIRE(all.outcome == Outcome::Queued);
  CHECK(all.targets.size() == 4);
  runUntil(all.boundary.videoNs + kSecond / 2);
  for (const char* ready : {"s1", "s2", "s3"}) {
    REQUIRE(fired[ready].size() == 1);
    CHECK(fired[ready][0] == all.boundary);
  }
  CHECK(fired["s4"].empty());
  directors.at("s4")->onCueReady(10.0F);
  runUntil(all.boundary.videoNs + 5 * kSecond);
  REQUIRE(fired["s4"].size() == 1);
  CHECK(fired["s4"][0].id == all.boundary.id);
  CHECK(fired["s4"][0].videoNs == all.boundary.videoNs + 2 * kSecond); // exactly one bar later
}
