// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "logic/FollowDriver.h"
#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/TapClock.h"
#include "milkdobs/engine/GlContext.h"
#include "milkdobs/engine/ProjectM.h"

namespace milkdobs::obs {

/// What a strip (one VisualizerSource) exposes to the Runtime: where commands go, and its counters for
/// the test hook. Every function here is short and never blocks on GL or a deck.
class StripEndpoint {
public:
  virtual ~StripEndpoint() = default;
  /// Called by the ControlBus sink, under the bus lock: queue and wake, nothing else.
  virtual void enqueue(const core::AppliedCommand& command) = 0;
  /// True once the source has shown a LIVE frame.
  [[nodiscard]] virtual bool showingLive() const = 0;
  /// The strip's beat grid on OBS video time. Lock-free: the bus asks under its own lock.
  [[nodiscard]] virtual core::ClockView clock() const = 0;
  /// What the dock and the remote front ends show (docs/07 "Snapshot"). Lock-free; the name, the tally and the
  /// position are left empty: OBS and the bus know those.
  [[nodiscard]] virtual core::StripSnapshot snapshot() const = 0;
  /// The status in words, "" when there is nothing to add. Not for the render path.
  [[nodiscard]] virtual std::string statusText() const = 0;
  /// The absolute path of the LIVE preset, "" before there is one.
  [[nodiscard]] virtual std::string livePath() const = 0;
  /// Every tag of the presets in the source's folder, sorted, for the filter's list; null until they are known.
  [[nodiscard]] virtual std::shared_ptr<const std::vector<std::string>> presetTags() const = 0;
  /// One line of counters for the log (test hook "stats").
  [[nodiscard]] virtual std::string statsLine() const = 0;
};

/// One per OBS process (docs/02 "Runtime objects"): the projectM library, the root GL share context, the
/// ControlBus and the strip registry. Created in obs_module_load, destroyed in obs_module_unload.
///
/// projectM and the root context are created lazily, when the first source asks, on the Runtime's own
/// thread: a GlContext must be destroyed on the thread that made it (its hidden window belongs there), and
/// OBS should start fast (docs/05 "Registration").
class Runtime {
public:
  enum class GlState : std::uint8_t { NotStarted, Pending, Ready, NoProjectM, GlUnavailable };

  Runtime();
  ~Runtime();
  Runtime(const Runtime&) = delete;
  Runtime& operator=(const Runtime&) = delete;

  static Runtime& instance();
  static void create();
  static void destroy();

  /// Starts the projectM load and root context creation, once. Any thread; never blocks.
  void ensureStarted();
  [[nodiscard]] GlState glState() const noexcept { return state_.load(std::memory_order_acquire); }
  /// Valid once glState() is Ready (and stays valid until the Runtime is destroyed).
  [[nodiscard]] std::shared_ptr<const engine::ProjectMLibrary> library() const;
  [[nodiscard]] const engine::GlContext* root() const noexcept { return root_.get(); }
  /// The reason for NoProjectM or GlUnavailable, or "" (thread-safe copy).
  [[nodiscard]] std::string unavailableReason() const;
  [[nodiscard]] std::string projectMPath() const;
  [[nodiscard]] std::string projectMVersion() const;
  [[nodiscard]] std::string glRenderer() const;

  // ---- The ControlBus and its strips (docs/07) ----
  [[nodiscard]] core::ControlBus& bus() noexcept { return *bus_; }
  /// Registers a strip under its source UUID. Returns its 1-based position.
  std::uint32_t addStrip(const std::string& uuid, std::shared_ptr<StripEndpoint> endpoint);
  void removeStrip(const std::string& uuid);
  /// The strip's `quantize` and `follow_leader` settings, which the bus needs to place a take.
  void setStripTiming(const std::string& uuid, core::Quantize quantize, bool followLeader);
  /// The leader's grid at `nowNs`, or an invalid clock when nobody leads. A worker calls it, never the render path.
  [[nodiscard]] core::ClockView leaderClock(std::int64_t nowNs) const;
  /// The master snapshot of docs/07 at `nowNs` (OBS time), for the dock and the remote front ends. It is made when
  /// asked, so it is never stale and works with no strip at all. It takes two short locks: not for the render path,
  /// nor from a bus sink or subscriber.
  [[nodiscard]] core::MasterSnapshot masterSnapshot(std::int64_t nowNs) const;
  [[nodiscard]] std::vector<std::pair<std::string, std::shared_ptr<StripEndpoint>>> strips() const;

  /// The newest OBS video time and frame interval seen by any source's video_tick (for the "now" boundary).
  void noteVideoTime(std::int64_t v, std::int64_t interval) noexcept {
    lastV_.store(v, std::memory_order_relaxed);
    interval_.store(interval, std::memory_order_relaxed);
  }

private:
  void threadMain();
  void followMain();
  [[nodiscard]] core::ClockView clockOf(const std::optional<core::StripId>& leader, std::int64_t nowNs) const;

  std::atomic<GlState> state_{GlState::NotStarted};
  mutable std::mutex mutex_;
  std::condition_variable cv_;
  bool stopping_ = false;
  std::thread thread_;
  std::shared_ptr<const engine::ProjectMLibrary> library_;
  std::unique_ptr<engine::GlContext> root_;
  std::string reason_;
  std::string projectMPath_;
  std::string projectMVersion_;
  std::string renderer_;

  std::unique_ptr<core::ControlBus> bus_;
  mutable std::mutex registryMutex_;
  std::unordered_map<std::string, std::shared_ptr<StripEndpoint>> registry_;
  core::TapClock tapLeader_; ///< Guarded by registryMutex_.
  std::mutex positionMutex_; ///< One strip at a time picks its slot. Taken before the bus lock, never after.
  std::atomic<std::int64_t> lastV_{0};
  std::atomic<std::int64_t> interval_{16'666'667};

  // Follow (docs/06): copies are planned on a thread of their own, woken by the bus's preset changes.
  std::unique_ptr<FollowDriver> follow_;
  std::uint64_t followSubscription_ = 0;
  std::mutex followMutex_; ///< Taken under the bus lock (the subscriber), so never held while calling the bus.
  std::condition_variable followCv_;
  bool followWake_ = false;
  bool followStop_ = false;
  std::thread followThread_;
};

} // namespace milkdobs::obs
