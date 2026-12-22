// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// M4 task 4: the hotkey names are a persisted contract (docs/05, docs/06). New in MilkDOBS.

#include <algorithm>
#include <set>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/HotkeyMap.h"

using namespace milkdobs::core;

TEST_CASE("the persisted source hotkey names are exactly the documented set", "[core][hotkeys]") {
  // Renaming or dropping any of these breaks users' OBS profiles.
  const std::vector<std::string> expected{
      "milkdobs.next",  "milkdobs.prev",    "milkdobs.random",   "milkdobs.back",       "milkdobs.take",
      "milkdobs.cut",   "milkdobs.hold",    "milkdobs.hold_off", "milkdobs.blackout",   "milkdobs.blackout_off",
      "milkdobs.shuffle", "milkdobs.shuffle_off", "milkdobs.tap", "milkdobs.rate_up", "milkdobs.rate_down"};
  CHECK(sourceHotkeyNames() == expected);
}

TEST_CASE("the frontend hotkey names cover the global set and strips 1 to 8", "[core][hotkeys]") {
  const auto& names = frontendHotkeyNames();
  for (const char* n : {"milkdobs.global.take_all", "milkdobs.global.hold_all", "milkdobs.global.blackout_all",
                        "milkdobs.global.panic", "milkdobs.global.tap", "milkdobs.global.next_all",
                        "milkdobs.global.prev_all", "milkdobs.global.random_all", "milkdobs.global.shuffle_all"}) {
    CHECK(std::find(names.begin(), names.end(), n) != names.end());
  }
  for (int n = 1; n <= 8; ++n) {
    for (const char* suffix : {"next", "prev", "take", "cut", "hold", "blackout", "shuffle"}) {
      const std::string name = "milkdobs.strip" + std::to_string(n) + "." + suffix;
      CHECK(std::find(names.begin(), names.end(), name) != names.end());
    }
  }
  CHECK(names.size() == 9 + 8 * 7);
}

TEST_CASE("every registered name is unique and parses", "[core][hotkeys]") {
  std::set<std::string> seen;
  for (const auto* list : {&sourceHotkeyNames(), &frontendHotkeyNames()}) {
    for (const auto& name : *list) {
      CHECK(seen.insert(name).second);
      const auto action = parseHotkey(name);
      REQUIRE(action.has_value());
      CHECK_FALSE(action->steps.empty());
    }
  }
}

TEST_CASE("names that are not MilkDOBS's are rejected", "[core][hotkeys]") {
  for (const char* bad : {"", "milkdobs", "milkdobs.", "milkdobs.nope", "Milkdobs.take", "milkdobs.global",
                          "milkdobs.global.nope", "milkdobs.strip.take", "milkdobs.strip0.take",
                          "milkdobs.strip9.take", "milkdobs.strip10.take", "milkdobs.strip01.take",
                          "milkdobs.strip1.nope", "milkdobs.strip1", "milkdobs.strip1.", "other.take"}) {
    CHECK_FALSE(parseHotkey(bad).has_value());
  }
}

TEST_CASE("next, prev and random cue and then take; the rest are one step", "[core][hotkeys]") {
  const auto next = parseHotkey("milkdobs.next");
  REQUIRE(next);
  REQUIRE(next->steps.size() == 2);
  CHECK(next->steps[0].verb == Verb::CueNext);
  CHECK(next->steps[1].verb == Verb::Take);
  CHECK(parseHotkey("milkdobs.prev")->steps[0].verb == Verb::CuePrev);
  CHECK(parseHotkey("milkdobs.random")->steps[0].verb == Verb::CueRandom);
  CHECK(parseHotkey("milkdobs.back")->steps.size() == 1);
  CHECK(parseHotkey("milkdobs.cut")->steps[0].verb == Verb::Cut);
  CHECK(parseHotkey("milkdobs.take")->steps[0].verb == Verb::Take);
}

TEST_CASE("pair hotkeys are explicit on and off, global ones toggle", "[core][hotkeys]") {
  CHECK(parseHotkey("milkdobs.hold")->steps[0].toggle == Toggle::On);
  CHECK(parseHotkey("milkdobs.hold_off")->steps[0].toggle == Toggle::Off);
  CHECK(parseHotkey("milkdobs.blackout")->steps[0].toggle == Toggle::On);
  CHECK(parseHotkey("milkdobs.blackout_off")->steps[0].toggle == Toggle::Off);
  CHECK(parseHotkey("milkdobs.global.hold_all")->steps[0].toggle == Toggle::Toggle);
  CHECK(parseHotkey("milkdobs.global.blackout_all")->steps[0].toggle == Toggle::Toggle);
  CHECK(parseHotkey("milkdobs.strip3.hold")->steps[0].toggle == Toggle::Toggle);
}

TEST_CASE("scope and position come out of the name", "[core][hotkeys]") {
  CHECK(parseHotkey("milkdobs.take")->scope == HotkeyScope::Source);
  CHECK(parseHotkey("milkdobs.global.panic")->scope == HotkeyScope::Global);
  const auto p = parseHotkey("milkdobs.strip7.cut");
  REQUIRE(p);
  CHECK(p->scope == HotkeyScope::Position);
  CHECK(p->position == 7);
  CHECK(p->steps[0].verb == Verb::Cut);
}

TEST_CASE("built commands carry the Hotkey origin and the right target", "[core][hotkeys]") {
  const auto source = buildHotkeyCommands(*parseHotkey("milkdobs.next"), TargetStrip{"uuid-a"});
  REQUIRE(source.size() == 2);
  for (const auto& c : source) {
    CHECK(c.origin == Origin::Hotkey);
    REQUIRE(std::holds_alternative<TargetStrip>(c.target));
    CHECK(std::get<TargetStrip>(c.target).id == "uuid-a");
  }

  const auto all = buildHotkeyCommands(*parseHotkey("milkdobs.global.take_all"), TargetStrip{"ignored"});
  REQUIRE(all.size() == 1);
  CHECK(all[0].verb == Verb::TakeAll);
  CHECK(std::holds_alternative<TargetMaster>(all[0].target)); // like the dock's button: within the master's reach (07)
  CHECK(std::holds_alternative<TargetAll>(buildHotkeyCommands(*parseHotkey("milkdobs.global.panic"), TargetAll{})[0].target));

  const auto nextAll = buildHotkeyCommands(*parseHotkey("milkdobs.global.next_all"), TargetAll{});
  REQUIRE(nextAll.size() == 2);
  CHECK(nextAll[0].verb == Verb::CueNext);
  CHECK(nextAll[1].verb == Verb::Take);
  CHECK(std::holds_alternative<TargetMaster>(nextAll[1].target));

  const auto tap = buildHotkeyCommands(*parseHotkey("milkdobs.global.tap"), TargetAll{});
  CHECK(std::holds_alternative<TargetLeader>(tap[0].target));

  const auto position = buildHotkeyCommands(*parseHotkey("milkdobs.strip2.take"), TargetStrip{"uuid-b"});
  CHECK(std::get<TargetStrip>(position[0].target).id == "uuid-b"); // the caller resolved the slot
}

TEST_CASE("rate hotkeys step the rating and stay within 0 to 5", "[core][hotkeys]") {
  const auto up = *parseHotkey("milkdobs.rate_up");
  const auto down = *parseHotkey("milkdobs.rate_down");
  CHECK(buildHotkeyCommands(up, TargetAll{}, 3)[0].args.number == 4.0);
  CHECK(buildHotkeyCommands(up, TargetAll{}, 5)[0].args.number == 5.0);
  CHECK(buildHotkeyCommands(down, TargetAll{}, 3)[0].args.number == 2.0);
  CHECK(buildHotkeyCommands(down, TargetAll{}, 0)[0].args.number == 0.0);
  // The bus accepts what the hotkey builds, at the limits.
  ControlBus bus([](Quantize, const StripId&) { return std::optional<std::int64_t>{0}; },
                 [](const StripId&, const AppliedCommand&) {});
  REQUIRE(bus.addStrip(StripInfo{"s", 1}));
  for (const int rating : {0, 5}) {
    for (const auto* action : {&up, &down}) {
      auto cmds = buildHotkeyCommands(*action, TargetStrip{"s"}, rating);
      CHECK(bus.submit(cmds[0]).outcome == Outcome::Accepted);
    }
  }
}

TEST_CASE("a hotkey submitted to the bus reaches the strips like any other front end", "[core][hotkeys]") {
  std::vector<std::pair<StripId, Verb>> seen;
  ControlBus bus([](Quantize, const StripId&) { return std::optional<std::int64_t>{1'000'000'000}; },
                 [&](const StripId& id, const AppliedCommand& a) { seen.emplace_back(id, a.verb); });
  REQUIRE(bus.addStrip(StripInfo{"a", 1}));
  REQUIRE(bus.addStrip(StripInfo{"b", 2}));
  for (const auto& c : buildHotkeyCommands(*parseHotkey("milkdobs.global.take_all"), TargetAll{})) {
    const Result r = bus.submit(c);
    CHECK(r.outcome == Outcome::Queued);
    CHECK(r.targets.size() == 2);
  }
  REQUIRE(seen.size() == 2);
  CHECK(seen[0].second == Verb::TakeAll);
}
