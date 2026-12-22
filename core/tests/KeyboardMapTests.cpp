// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/KeyboardMap.h"

using namespace milkdobs::core;

namespace {

struct Row {
  KeyPress press;
  std::vector<Verb> verbs;
  bool master = false;
};

RackList selectionOfTwo() {
  RackList rack;
  std::vector<RackStrip> strips(3);
  for (std::uint32_t i = 0; i < 3; ++i) {
    strips[i].info.id = "s" + std::to_string(i + 1);
    strips[i].info.position = i + 1;
  }
  rack.update(strips, 0);
  rack.click("s1", SelectMode::Replace);
  rack.click("s3", SelectMode::Toggle);
  return rack;
}

KeyPress press(Key key, bool ctrl = false, bool shift = false) {
  KeyPress out;
  out.key = key;
  out.ctrl = ctrl;
  out.shift = shift;
  return out;
}

} // namespace

TEST_CASE("every key of docs/06 sends its commands to the selection or the master", "[keyboard]") {
  const std::vector<Row> table{
      {press(Key::Space), {Verb::Take}},
      {press(Key::Space, false, true), {Verb::Cut}},
      {press(Key::Left), {Verb::CuePrev, Verb::Take}},
      {press(Key::Right), {Verb::CueNext, Verb::Take}},
      {press(Key::Backspace), {Verb::Back}},
      {press(Key::R), {Verb::CueRandom, Verb::Take}},
      {press(Key::H), {Verb::Hold}},
      {press(Key::B), {Verb::Blackout}},
      {press(Key::B, false, true), {Verb::Blackout}, true},
      {press(Key::Enter), {Verb::TakeAll}, true},
      {press(Key::Escape), {Verb::Cancel}},
  };
  RackList rack = selectionOfTwo();
  for (std::size_t i = 0; i < table.size(); ++i) {
    CAPTURE(i);
    const auto action = mapKey(table[i].press);
    REQUIRE(action.has_value());
    const auto commands = applyKey(*action, rack);
    REQUIRE(commands.size() == table[i].verbs.size());
    for (std::size_t n = 0; n < commands.size(); ++n) {
      CHECK(commands[n].verb == table[i].verbs[n]);
      CHECK(commands[n].origin == Origin::Dock);
      if (table[i].master) {
        CHECK(std::holds_alternative<TargetMaster>(commands[n].target));
      } else {
        CHECK(std::get<TargetStrips>(commands[n].target).ids == std::vector<StripId>{"s1", "s3"});
      }
    }
  }
}

TEST_CASE("PANIC is Shift+Esc and reaches everything", "[keyboard]") {
  RackList rack; // nothing selected, nothing there
  const auto action = mapKey(press(Key::Escape, false, true));
  REQUIRE(action.has_value());
  const auto commands = applyKey(*action, rack);
  REQUIRE(commands.size() == 1);
  CHECK(commands[0].verb == Verb::Panic);
  CHECK(std::holds_alternative<TargetAll>(commands[0].target));
  CHECK_FALSE(mapKey(press(Key::Escape, true, false))); // Windows: the Start menu
  CHECK_FALSE(mapKey(press(Key::Escape, true, true)));  // Windows: Task Manager
}

TEST_CASE("number keys select, Ctrl adds, and / goes to the search", "[keyboard]") {
  RackList rack = selectionOfTwo();
  KeyPress two = press(Key::Digit);
  two.digit = 2;
  CHECK(applyKey(mapKey(two).value(), rack).empty());
  CHECK(rack.selection() == std::vector<StripId>{"s2"});
  KeyPress three = press(Key::Digit, true);
  three.digit = 3;
  CHECK(applyKey(mapKey(three).value(), rack).empty());
  CHECK(rack.selection() == std::vector<StripId>{"s2", "s3"});
  CHECK_FALSE(mapKey(press(Key::Digit))); // digit 0 is not in the table

  const auto search = mapKey(press(Key::Slash));
  REQUIRE(search.has_value());
  CHECK(search->kind == KeyAction::Kind::FocusSearch);
  CHECK(applyKey(*search, rack).empty());
}

TEST_CASE("keys outside the table, held keys and an empty selection do nothing", "[keyboard]") {
  CHECK_FALSE(mapKey(press(Key::Other)));
  CHECK_FALSE(mapKey(press(Key::R, true)));
  CHECK_FALSE(mapKey(press(Key::Left, false, true)));
  CHECK_FALSE(mapKey(press(Key::Space, true)));
  CHECK_FALSE(mapKey(press(Key::Enter, true)));
  KeyPress held = press(Key::Space);
  held.autoRepeat = true;
  CHECK_FALSE(mapKey(held));
  KeyPress alt = press(Key::H);
  alt.alt = true;
  CHECK_FALSE(mapKey(alt));

  RackList rack;
  CHECK(applyKey(mapKey(press(Key::Space)).value(), rack).empty());
  CHECK(applyKey(mapKey(press(Key::Right)).value(), rack).empty());
}

TEST_CASE("the keys act on a selected strip's whole link", "[keyboard][t33]") {
  RackList rack;
  std::vector<RackStrip> strips(3);
  for (std::uint32_t i = 0; i < 3; ++i) {
    strips[i].info.id = "s" + std::to_string(i + 1);
    strips[i].info.position = i + 1;
  }
  strips[0].info.link = strips[2].info.link = 1;
  rack.update(strips, 0);
  rack.click("s1", SelectMode::Replace);
  const auto commands = applyKey(mapKey(press(Key::H)).value(), rack);
  REQUIRE(commands.size() == 1);
  CHECK(std::get<TargetStrips>(commands[0].target).ids == std::vector<StripId>{"s1", "s3"});
}
