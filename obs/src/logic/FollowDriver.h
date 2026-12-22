// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Runs core::FollowPlanner against the bus (docs/06 "Follow"). It belongs to the host, not to the dock: a follower
// copies its source whether or not a dock exists. onEvent() is the bus subscriber; step() runs on a thread of the
// host's, never under the bus lock.

#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/RackModel.h"

namespace milkdobs::obs {

class FollowDriver {
public:
  /// The clock leader's bar `aheadNs` from now; nothing without a clock. Called from step().
  using BarFn = std::function<std::optional<std::uint64_t>(std::int64_t aheadNs)>;
  /// A take is reported a few frames before the downbeat it lands on. A change this close before one belongs to the
  /// bar that is about to start, so it waits for it.
  static constexpr std::int64_t kDownbeatNs = 150'000'000;

  FollowDriver(core::ControlBus& bus, BarFn bar) : bus_(bus), bar_(std::move(bar)) {}

  /// Keeps a PresetChanged. Short, and calls nothing: the bus holds its lock. True when step() has work.
  bool onEvent(const core::Event& event);
  /// Feeds what arrived to the planner and submits what is due. One thread. True while something waits for a later
  /// bar, so call again within a few tens of milliseconds.
  bool step();

private:
  core::ControlBus& bus_;
  BarFn bar_;
  std::mutex mutex_;
  std::vector<std::pair<core::StripId, std::string>> arrived_; // guarded by mutex_
  core::FollowPlanner planner_;                                // step()'s thread only
};

} // namespace milkdobs::obs
