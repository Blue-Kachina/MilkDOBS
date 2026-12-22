// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/RackModel.h"

namespace milkdobs::core {

std::vector<Command> rackCommands(RackAction action, const Target& target) {
  std::vector<Command> out;
  const auto add = [&](Verb verb, const Target& to, std::optional<Toggle> toggle = std::nullopt) {
    Command command;
    command.verb = verb;
    command.target = to;
    command.args.toggle = toggle;
    command.origin = Origin::Dock;
    out.push_back(std::move(command));
  };
  switch (action) {
  case RackAction::Prev:
    add(Verb::CuePrev, target);
    add(Verb::Take, target);
    break;
  case RackAction::Next:
    add(Verb::CueNext, target);
    add(Verb::Take, target);
    break;
  case RackAction::Random:
    add(Verb::CueRandom, target);
    add(Verb::Take, target);
    break;
  case RackAction::Back:
    add(Verb::Back, target);
    break;
  case RackAction::Take:
    add(Verb::Take, target);
    break;
  case RackAction::Cut:
    add(Verb::Cut, target);
    break;
  case RackAction::TakeAll:
    add(Verb::TakeAll, target);
    break;
  case RackAction::Shuffle:
    add(Verb::Shuffle, target, Toggle::Toggle);
    break;
  case RackAction::Hold:
    add(Verb::Hold, target, Toggle::Toggle);
    break;
  case RackAction::Blackout:
    add(Verb::Blackout, target, Toggle::Toggle);
    break;
  case RackAction::Tap:
    add(Verb::Tap, TargetLeader{});
    break;
  case RackAction::Panic:
    add(Verb::Panic, TargetAll{});
    break;
  }
  return out;
}

std::string presetTitle(std::string_view idOrPath) {
  const auto slash = idOrPath.find_last_of("/\\");
  std::string_view name = slash == std::string_view::npos ? idOrPath : idOrPath.substr(slash + 1);
  for (const std::string_view extension : {".milk", ".milk2", ".milkdawp"}) { // names may contain dots of their own
    if (name.size() > extension.size() && name.substr(name.size() - extension.size()) == extension) {
      name.remove_suffix(extension.size());
      break;
    }
  }
  return std::string(name);
}

std::optional<std::uint32_t> beatInBarAt(const ClockView& clock, std::int64_t nowNs) noexcept {
  const std::int64_t period = clock.beatPeriodNs();
  if (!clock.valid || period <= 0 || clock.beatsPerBar == 0) {
    return std::nullopt;
  }
  // Whole beats from the next beat to now, rounded down: -1 while that beat is still ahead.
  const std::int64_t delta = nowNs - clock.nextBeatNs;
  const std::int64_t beats = delta >= 0 ? delta / period : -((-delta + period - 1) / period);
  const auto n = static_cast<std::int64_t>(clock.beatsPerBar);
  return static_cast<std::uint32_t>((((clock.nextBeatInBar + beats) % n) + n) % n);
}

std::optional<Quantize> commonQuantize(const std::vector<StripInfo>& strips, MasterReach reach) noexcept {
  std::optional<Quantize> common;
  for (const auto& strip : strips) {
    if (reach == MasterReach::Program && !strip.onProgram) {
      continue;
    }
    if (common && *common != strip.defaultQuantize) {
      return std::nullopt;
    }
    common = strip.defaultQuantize;
  }
  return common;
}

} // namespace milkdobs::core
