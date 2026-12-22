// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Runtime.h"

#include <obs-module.h>
#include <util/platform.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <utility>

#include "dock/LibraryDock.Store.h"
#include "logic/AdapterLogic.h"

namespace milkdobs::obs {

namespace {

Runtime* gRuntime = nullptr;

std::string moduleDirectory() {
  HMODULE self = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&moduleDirectory), &self) == FALSE) {
    return {};
  }
  wchar_t buffer[MAX_PATH * 2] = {};
  const DWORD n = GetModuleFileNameW(self, buffer, static_cast<DWORD>(std::size(buffer)));
  if (n == 0 || n >= std::size(buffer)) {
    return {};
  }
  const std::u8string dir = std::filesystem::path(buffer).parent_path().generic_u8string();
  return {reinterpret_cast<const char*>(dir.data()), dir.size()};
}

std::filesystem::path utf8Path(const std::string& s) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string envOr(const char* name) {
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
    return {};
  }
  std::string out(value);
  std::free(value);
  return out;
}

} // namespace

Runtime::Runtime() {
  auto boundary = [this](core::Quantize q, const core::StripId& owner) -> std::optional<std::int64_t> {
    const std::int64_t next = lastV_.load(std::memory_order_relaxed) + interval_.load(std::memory_order_relaxed);
    if (q == core::Quantize::Drop) {
      return std::numeric_limits<std::int64_t>::max(); // armed until the Director hears one
    }
    core::ClockView clock;
    {
      const std::lock_guard lock(registryMutex_);
      const auto it = registry_.find(owner);
      if (it != registry_.end()) {
        clock = it->second->clock();
      } else if (owner.empty()) {
        clock = tapLeader_.clockAt(next);
      }
    }
    // With no beat (silence, no audio input) a take still works: it lands on the next frame, not never.
    return core::boundaryAtOrAfter(q, clock, next).value_or(next);
  };
  auto sink = [this](const core::StripId& strip, const core::AppliedCommand& applied) {
    const std::lock_guard lock(registryMutex_);
    const auto it = registry_.find(strip);
    if (it != registry_.end()) {
      it->second->enqueue(applied);
    } else if (strip.empty() && applied.verb == core::Verb::Tap) { // the tap leader is the Runtime's own clock
      tapLeader_.tap(static_cast<std::int64_t>(os_gettime_ns()));
    } else if (strip.empty() && applied.verb == core::Verb::TempoScale) {
      tapLeader_.scale(applied.args.number);
    } else if (strip.empty()) { // a preset by name: only queued here
      LibraryStore::instance().edit(applied.verb, applied.args);
    }
  };
  bus_ = std::make_unique<core::ControlBus>(boundary, sink);
  follow_ = std::make_unique<FollowDriver>(*bus_, [this](std::int64_t aheadNs) -> std::optional<std::uint64_t> {
    const core::MasterSnapshot s = masterSnapshot(static_cast<std::int64_t>(os_gettime_ns()) + aheadNs);
    return s.beat ? std::optional<std::uint64_t>(s.bar) : std::nullopt;
  });
  followSubscription_ = bus_->subscribe([this](const core::Event& event) {
    if (follow_->onEvent(event)) {
      {
        const std::lock_guard lock(followMutex_);
        followWake_ = true;
      }
      followCv_.notify_one();
    }
  });
  followThread_ = std::thread([this] { followMain(); });
}

void Runtime::followMain() {
  constexpr auto kTick = std::chrono::milliseconds(20); // well inside a beat at any tempo
  bool waiting = false;
  std::unique_lock lock(followMutex_);
  const auto woken = [this] { return followWake_ || followStop_; };
  while (!followStop_) {
    if (waiting) {
      followCv_.wait_for(lock, kTick, woken);
    } else {
      followCv_.wait(lock, woken);
    }
    if (followStop_) {
      break;
    }
    followWake_ = false;
    lock.unlock();
    waiting = follow_->step();
    lock.lock();
  }
}

Runtime::~Runtime() {
  bus_->unsubscribe(followSubscription_);
  {
    const std::lock_guard lock(followMutex_);
    followStop_ = true;
  }
  followCv_.notify_all();
  followThread_.join(); // it only ever waits on followCv_
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) {
    thread_.join(); // OBS holds no lock of ours here; the thread only waits on cv_
  }
}

Runtime& Runtime::instance() { return *gRuntime; }
void Runtime::create() { gRuntime = new Runtime(); }
void Runtime::destroy() {
  delete gRuntime;
  gRuntime = nullptr;
}

void Runtime::ensureStarted() {
  GlState expected = GlState::NotStarted;
  if (!state_.compare_exchange_strong(expected, GlState::Pending, std::memory_order_acq_rel)) {
    return;
  }
  const std::lock_guard lock(mutex_);
  thread_ = std::thread([this] { threadMain(); });
}

void Runtime::threadMain() {
  // 1. projectM, loaded at run time only (CLAUDE.md; docs/09).
  const std::string overridePath = envOr("MILKDOBS_PROJECTM_DLL");
  const auto candidates = projectMCandidates(moduleDirectory(), overridePath);
  std::string reason = "projectM-4.dll was not found next to milkdobs.dll";
  std::shared_ptr<const engine::ProjectMLibrary> library;
  std::string chosen;
  for (auto candidate : candidates) {
    for (auto& c : candidate) {
      c = c == '/' ? '\\' : c; // LoadLibraryEx wants backslashes with LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR
    }
    std::error_code ec;
    if (overridePath.empty() && !std::filesystem::exists(utf8Path(candidate), ec)) {
      continue;
    }
    auto result = engine::ProjectMLibrary::load(candidate);
    chosen = candidate;
    if (result.library) {
      library = std::move(result.library);
      break;
    }
    reason = result.unavailableReason + " (" + candidate + ")";
    break; // the first file that exists decides: a stock projectM must not be skipped silently (T61)
  }
  if (!library) {
    {
      const std::lock_guard lock(mutex_);
      reason_ = reason;
      projectMPath_ = chosen;
    }
    blog(LOG_WARNING, "[milkdobs] NoProjectM: %s", reason.c_str());
    state_.store(GlState::NoProjectM, std::memory_order_release);
  } else {
    {
      const std::lock_guard lock(mutex_);
      library_ = library;
      projectMPath_ = chosen;
      projectMVersion_ = library->version();
    }
    blog(LOG_INFO, "[milkdobs] projectM %s loaded from %s", library->version().c_str(), chosen.c_str());

    // 2. The root GL share context, with retries backing off 1 s, 5 s, 30 s (docs/02 "Failure containment").
    const bool forceFail = envOr("MILKDOBS_TEST_FAIL_GL") == "1"; // T62 test hook
    const int delays[] = {1, 5, 30};
    for (int attempt = 0;; ++attempt) {
      std::string error;
      std::unique_ptr<engine::GlContext> root;
      if (forceFail) {
        error = "GL context creation disabled by MILKDOBS_TEST_FAIL_GL";
      } else {
        root = engine::GlContext::createRoot(error);
      }
      if (root) {
        {
          const std::lock_guard lock(mutex_);
          renderer_ = root->renderer();
          root_ = std::move(root);
        }
        blog(LOG_INFO, "[milkdobs] GL root context ready: %s", renderer_.c_str());
        state_.store(GlState::Ready, std::memory_order_release);
        break;
      }
      {
        const std::lock_guard lock(mutex_);
        reason_ = error;
      }
      blog(LOG_WARNING, "[milkdobs] GLUnavailable (attempt %d): %s", attempt + 1, error.c_str());
      state_.store(GlState::GlUnavailable, std::memory_order_release);
      if (attempt >= 3) {
        break;
      }
      std::unique_lock lock(mutex_);
      if (cv_.wait_for(lock, std::chrono::seconds(delays[attempt]), [this] { return stopping_; })) {
        return;
      }
    }
  }

  std::unique_lock lock(mutex_);
  cv_.wait(lock, [this] { return stopping_; });
  // Destroy the root on the thread that created it. Every deck has stopped by now (sources are destroyed
  // before modules are unloaded).
  auto root = std::move(root_);
  lock.unlock();
  root.reset();
}

std::shared_ptr<const engine::ProjectMLibrary> Runtime::library() const {
  const std::lock_guard lock(mutex_);
  return library_;
}

std::string Runtime::unavailableReason() const {
  const std::lock_guard lock(mutex_);
  return reason_;
}

std::string Runtime::projectMPath() const {
  const std::lock_guard lock(mutex_);
  return projectMPath_;
}

std::string Runtime::projectMVersion() const {
  const std::lock_guard lock(mutex_);
  return projectMVersion_;
}

std::string Runtime::glRenderer() const {
  const std::lock_guard lock(mutex_);
  return renderer_;
}

std::uint32_t Runtime::addStrip(const std::string& uuid, std::shared_ptr<StripEndpoint> endpoint) {
  {
    const std::lock_guard lock(registryMutex_);
    registry_[uuid] = std::move(endpoint);
  }
  // The lowest free slot, so a new scene collection starts at 1 again and "strip 1" hotkeys keep their meaning.
  const std::lock_guard positions(positionMutex_);
  std::uint32_t position = 1;
  for (const auto& strip : bus_->strips()) { // in position order
    position += strip.position == position ? 1U : 0U;
  }
  core::StripInfo info;
  info.id = uuid;
  info.position = position;
  info.defaultQuantize = core::Quantize::Bar; // the schema's default, until the source's settings are read
  bus_->addStrip(info);
  return position;
}

core::ClockView Runtime::leaderClock(std::int64_t nowNs) const {
  return clockOf(bus_->leaderClock(), nowNs);
}

core::MasterSnapshot Runtime::masterSnapshot(std::int64_t nowNs) const {
  core::MasterState state = bus_->master();
  const core::ClockView clock = clockOf(state.leader, nowNs);
  return core::masterSnapshot(std::move(state), clock, nowNs);
}

/// Ask the bus for `leader` before calling this, never inside: the bus holds its lock when it takes registryMutex_.
core::ClockView Runtime::clockOf(const std::optional<core::StripId>& leader, std::int64_t nowNs) const {
  if (!leader) {
    return {};
  }
  const std::lock_guard lock(registryMutex_);
  if (leader->empty()) {
    return tapLeader_.clockAt(nowNs);
  }
  const auto it = registry_.find(*leader);
  return it != registry_.end() ? it->second->clock() : core::ClockView{};
}

void Runtime::setStripTiming(const std::string& uuid, core::Quantize quantize, bool followLeader) {
  for (core::StripInfo info : bus_->strips()) {
    if (info.id == uuid && (info.defaultQuantize != quantize || info.followLeader != followLeader)) {
      info.defaultQuantize = quantize;
      info.followLeader = followLeader;
      bus_->updateStrip(info);
    }
  }
}

void Runtime::removeStrip(const std::string& uuid) {
  bus_->removeStrip(uuid); // after this returns no sink call for it is running or will start
  const std::lock_guard lock(registryMutex_);
  registry_.erase(uuid);
}

std::vector<std::pair<std::string, std::shared_ptr<StripEndpoint>>> Runtime::strips() const {
  const std::lock_guard lock(registryMutex_);
  return {registry_.begin(), registry_.end()};
}

} // namespace milkdobs::obs
