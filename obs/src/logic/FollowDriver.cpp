// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/FollowDriver.h"

#include <variant>

namespace milkdobs::obs {

bool FollowDriver::onEvent(const core::Event& event) {
  const auto* changed = std::get_if<core::PresetChanged>(&event.payload);
  if (changed == nullptr) {
    return false;
  }
  const std::lock_guard lock(mutex_);
  arrived_.emplace_back(changed->strip, changed->preset);
  return true;
}

bool FollowDriver::step() {
  const auto bar = bar_(0);
  const bool downbeatNear = bar && bar_(kDownbeatNs) != bar;
  std::vector<std::pair<core::StripId, std::string>> changes;
  bool held = false;
  {
    const std::lock_guard lock(mutex_);
    if (downbeatNear) {
      held = !arrived_.empty();
    } else {
      changes.swap(arrived_);
    }
  }
  // Not under mutex_: the bus takes its own lock, and calls onEvent() under it.
  const auto strips = bus_.strips();
  for (const auto& [source, preset] : changes) {
    planner_.sourceChanged(strips, source, preset, bar);
  }
  for (const auto& command : planner_.due(strips, bar)) {
    (void)bus_.submit(command); // a follower that has just gone is refused, which is right
  }
  return held || planner_.pending() > 0;
}

} // namespace milkdobs::obs
