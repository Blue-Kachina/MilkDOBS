// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/HotkeyMap.h"

#include <algorithm>
#include <array>

namespace milkdobs::core {

namespace {

struct SourceEntry {
  std::string_view name;
  std::array<HotkeyStep, 2> steps;
  std::size_t count;
};

HotkeyStep step(Verb verb) { return HotkeyStep{verb, std::nullopt, 0}; }
HotkeyStep step(Verb verb, Toggle toggle) { return HotkeyStep{verb, toggle, 0}; }
HotkeyStep rate(int delta) { return HotkeyStep{Verb::Rate, std::nullopt, delta}; }

// Pairs: "milkdobs.hold" turns it on and "milkdobs.hold_off" turns it off, so a
// Stream Deck can bind the two halves of an OBS hotkey pair to separate keys.
const std::vector<SourceEntry>& sourceTable() {
  static const std::vector<SourceEntry> table{
      {"milkdobs.next", {step(Verb::CueNext), step(Verb::Take)}, 2},
      {"milkdobs.prev", {step(Verb::CuePrev), step(Verb::Take)}, 2},
      {"milkdobs.random", {step(Verb::CueRandom), step(Verb::Take)}, 2},
      {"milkdobs.back", {step(Verb::Back), {}}, 1},
      {"milkdobs.take", {step(Verb::Take), {}}, 1},
      {"milkdobs.cut", {step(Verb::Cut), {}}, 1},
      {"milkdobs.hold", {step(Verb::Hold, Toggle::On), {}}, 1},
      {"milkdobs.hold_off", {step(Verb::Hold, Toggle::Off), {}}, 1},
      {"milkdobs.blackout", {step(Verb::Blackout, Toggle::On), {}}, 1},
      {"milkdobs.blackout_off", {step(Verb::Blackout, Toggle::Off), {}}, 1},
      {"milkdobs.shuffle", {step(Verb::Shuffle, Toggle::On), {}}, 1},
      {"milkdobs.shuffle_off", {step(Verb::Shuffle, Toggle::Off), {}}, 1},
      {"milkdobs.tap", {step(Verb::Tap), {}}, 1},
      {"milkdobs.rate_up", {rate(+1), {}}, 1},
      {"milkdobs.rate_down", {rate(-1), {}}, 1},
  };
  return table;
}

const std::vector<SourceEntry>& globalTable() {
  static const std::vector<SourceEntry> table{
      {"milkdobs.global.take_all", {step(Verb::TakeAll), {}}, 1},
      {"milkdobs.global.next_all", {step(Verb::CueNext), step(Verb::Take)}, 2},
      {"milkdobs.global.prev_all", {step(Verb::CuePrev), step(Verb::Take)}, 2},
      {"milkdobs.global.random_all", {step(Verb::CueRandom), step(Verb::Take)}, 2},
      {"milkdobs.global.shuffle_all", {step(Verb::Shuffle, Toggle::Toggle), {}}, 1},
      {"milkdobs.global.hold_all", {step(Verb::Hold, Toggle::Toggle), {}}, 1},
      {"milkdobs.global.blackout_all", {step(Verb::Blackout, Toggle::Toggle), {}}, 1},
      {"milkdobs.global.panic", {step(Verb::Panic), {}}, 1},
      {"milkdobs.global.tap", {step(Verb::Tap), {}}, 1},
  };
  return table;
}

struct PositionEntry {
  std::string_view suffix;
  HotkeyStep step[2];
  std::size_t count;
};

const std::vector<PositionEntry>& positionTable() {
  static const std::vector<PositionEntry> table{
      {"next", {step(Verb::CueNext), step(Verb::Take)}, 2},
      {"prev", {step(Verb::CuePrev), step(Verb::Take)}, 2},
      {"shuffle", {step(Verb::Shuffle, Toggle::Toggle), {}}, 1},
      {"take", {step(Verb::Take), {}}, 1},
      {"cut", {step(Verb::Cut), {}}, 1},
      {"hold", {step(Verb::Hold, Toggle::Toggle), {}}, 1},
      {"blackout", {step(Verb::Blackout, Toggle::Toggle), {}}, 1},
  };
  return table;
}

} // namespace

const std::vector<std::string>& sourceHotkeyNames() {
  static const std::vector<std::string> names = [] {
    std::vector<std::string> out;
    for (const auto& entry : sourceTable()) {
      out.emplace_back(entry.name);
    }
    return out;
  }();
  return names;
}

const std::vector<std::string>& frontendHotkeyNames() {
  static const std::vector<std::string> names = [] {
    std::vector<std::string> out;
    for (const auto& entry : globalTable()) {
      out.emplace_back(entry.name);
    }
    for (std::uint32_t n = 1; n <= kMaxStripPositions; ++n) {
      for (const auto& entry : positionTable()) {
        out.push_back("milkdobs.strip" + std::to_string(n) + "." + std::string(entry.suffix));
      }
    }
    return out;
  }();
  return names;
}

std::optional<HotkeyAction> parseHotkey(std::string_view name) {
  for (const auto& entry : sourceTable()) {
    if (entry.name == name) {
      HotkeyAction action;
      action.scope = HotkeyScope::Source;
      action.steps.assign(entry.steps.begin(), entry.steps.begin() + static_cast<std::ptrdiff_t>(entry.count));
      return action;
    }
  }
  for (const auto& entry : globalTable()) {
    if (entry.name == name) {
      HotkeyAction action;
      action.scope = HotkeyScope::Global;
      action.steps.assign(entry.steps.begin(), entry.steps.begin() + static_cast<std::ptrdiff_t>(entry.count));
      return action;
    }
  }
  constexpr std::string_view prefix = "milkdobs.strip";
  if (name.substr(0, prefix.size()) == prefix) {
    std::string_view rest = name.substr(prefix.size());
    const auto dot = rest.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot > 1) {
      return std::nullopt; // exactly one digit: strip1..strip8 (no leading zeros, no strip10)
    }
    const char digit = rest[0];
    if (digit < '1' || digit > static_cast<char>('0' + kMaxStripPositions)) {
      return std::nullopt;
    }
    const std::string_view suffix = rest.substr(dot + 1);
    for (const auto& entry : positionTable()) {
      if (entry.suffix == suffix) {
        HotkeyAction action;
        action.scope = HotkeyScope::Position;
        action.position = static_cast<std::uint32_t>(digit - '0');
        action.steps.assign(entry.step, entry.step + entry.count);
        return action;
      }
    }
  }
  return std::nullopt;
}

std::vector<Command> buildHotkeyCommands(const HotkeyAction& action, const Target& target, int currentRating) {
  std::vector<Command> out;
  out.reserve(action.steps.size());
  for (const auto& s : action.steps) {
    Command command;
    command.verb = s.verb;
    command.origin = Origin::Hotkey;
    command.seq = 0;
    if (action.scope == HotkeyScope::Global) {
      command.target = s.verb == Verb::Tap     ? Target{TargetLeader{}}
                       : s.verb == Verb::Panic ? Target{TargetAll{}}
                                               : Target{TargetMaster{}};
    } else {
      command.target = target;
    }
    command.args.toggle = s.toggle;
    if (s.verb == Verb::Rate) {
      command.args.number = static_cast<double>(std::clamp(currentRating + s.rateDelta, 0, 5));
    }
    out.push_back(std::move(command));
  }
  return out;
}

} // namespace milkdobs::core
