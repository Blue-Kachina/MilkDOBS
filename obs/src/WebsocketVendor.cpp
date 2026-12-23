// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WebsocketVendor.h"

#include <atomic>
#include <cassert> // obs-websocket-api.h uses assert and strlen without including them
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <obs-websocket-api.h>
#include <shared_mutex>
#include <string>
#include <util/platform.h>
#include <vector>

#include "Runtime.h"
#include "dock/LibraryDock.Store.h"
#include "logic/AdapterLogic.h"
#include "milkdobs/core/EventPump.h"
#include "milkdobs/core/Playlist.h"
#include "milkdobs/core/RackModel.h"
#include "milkdobs/core/RemoteJson.h"

namespace milkdobs::obs {

namespace {

// --- Where GetMaster's beat comes from
// ---------------------------------------------------------------------------
/// The clock leader's beat in the master snapshot; nothing when nobody leads or has no beat.
/// The snapshot counts the beat in the bar from 0, the remote replies from 1.
std::optional<core::LeaderBeat> masterLeaderBeat() {
  const auto now = static_cast<std::int64_t>(os_gettime_ns()); // OBS video time's base
  const core::MasterSnapshot master = Runtime::instance().masterSnapshot(now);
  if (!master.beat) {
    return std::nullopt;
  }
  return core::LeaderBeat{master.bpm, master.beatInBar + 1, master.bar, master.beatsPerBar};
}

std::atomic<bool> gBeatEvents{false}; // off by default (docs/07)

/// ListPresets reads the folder itself: the sources keep their lists on their own threads.
/// Rescanned at most every 30 s, so a chat bot that pages through a large pack does not walk the
/// disk each time. Ratings and tags are not kept here: they change, and the library store has them.
class PresetCache {
public:
  struct Found {
    std::string path; ///< Absolute: what the library store knows the preset by.
    core::PresetEntry entry;
  };

  std::vector<Found> get(const std::string& folder) {
    const std::lock_guard lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (folder != folder_ || now - scanned_ > std::chrono::seconds(30)) {
      entries_.clear();
      folder_.clear(); // stays empty if the scan throws
      for (auto& found : core::Playlist::scanFolder(folder)) {
        core::PresetEntry entry;
        entry.id = found.relativePath;
        entry.name = core::presetTitle(found.relativePath);
        entries_.push_back(Found{std::move(found.absolutePath), std::move(entry)});
      }
      folder_ = folder;
      scanned_ = now;
    }
    return entries_;
  }

private:
  std::mutex mutex_;
  std::string folder_;
  std::chrono::steady_clock::time_point scanned_{};
  std::vector<Found> entries_;
};

/// Called on obs-websocket's threads.
class ObsRemoteHost final : public core::RemoteHost {
public:
  std::vector<core::StripInfo> stripInfos() override { return Runtime::instance().bus().strips(); }

  std::optional<core::StripView> stripView(const core::StripInfo& info) override {
    for (const auto& [uuid, endpoint] : Runtime::instance().strips()) {
      if (uuid != info.id) {
        continue;
      }
      core::StripView view;
      view.info = info;
      view.snapshot = endpoint->snapshot();
      view.statusText = endpoint->statusText();
      view.status = std::string(statusName(static_cast<SourceStatus>(view.snapshot.status)));
      if (obs_source_t* source = obs_get_source_by_uuid(uuid.c_str())) {
        view.name = obs_source_get_name(source);
        view.tally = obs_source_active(source)    ? core::StripSnapshot::Tally::Program
                     : obs_source_showing(source) ? core::StripSnapshot::Tally::Preview
                                                  : core::StripSnapshot::Tally::None;
        obs_source_release(source);
      }
      return view;
    }
    return std::nullopt;
  }

  core::Result submit(const core::Command& command) override {
    return Runtime::instance().bus().submit(command);
  }

  std::vector<core::PresetEntry> presets(const core::StripId& strip) override {
    std::string folder;
    if (obs_source_t* source = obs_get_source_by_uuid(strip.c_str())) {
      obs_data_t* settings = obs_source_get_settings(source);
      folder = obs_data_get_string(settings, "preset_folder");
      obs_data_release(settings);
      obs_source_release(source);
    }
    if (folder.empty()) {
      return {};
    }
    std::vector<core::PresetEntry> entries;
    for (auto& [path, entry] : presets_.get(folder)) {
      LibraryStore::instance().describe(path, entry);
      entries.push_back(std::move(entry));
    }
    return entries;
  }

  std::string leaderName() override {
    const auto leader = Runtime::instance().bus().leaderClock();
    return !leader ? "none" : leader->empty() ? "tap" : *leader;
  }

  std::optional<core::LeaderBeat> leaderBeat() override {
    const std::int64_t now = nowNs();
    return core::leaderBeatAt(Runtime::instance().leaderClock(now), now);
  }

  std::optional<core::LeaderBeat> masterLeaderBeat() override { return obs::masterLeaderBeat(); }
  core::MasterState master() override { return Runtime::instance().bus().master(); }
  void setBeatEvents(bool on) override { gBeatEvents.store(on, std::memory_order_relaxed); }
  std::int64_t nowNs() override {
    return static_cast<std::int64_t>(os_gettime_ns());
  } // OBS video time's base

private:
  PresetCache presets_;
};

ObsRemoteHost* gHost = nullptr;
obs_websocket_vendor gVendor = nullptr;
core::EventPump* gPump = nullptr;
std::atomic<bool> gClosing{false};
std::shared_mutex
    gRequests; // shared while a request runs; taken alone to wait the running ones out
bool gExitCallback = false;

/// obs_data from JSON text, or an empty object.
obs_data_t* toData(const std::string& json) {
  obs_data_t* data = obs_data_create_from_json(json.c_str());
  return data != nullptr ? data : obs_data_create();
}

/// One vendor request, on an obs-websocket thread. `type` is the request type's name.
void onRequest(obs_data_t* request, obs_data_t* response, void* type) {
  if (gClosing.load(std::memory_order_acquire)) {
    return;
  }
  const std::shared_lock running(gRequests);
  if (gClosing.load(std::memory_order_acquire)) {
    return;
  }
  const char* name = static_cast<const char*>(type);
  std::string reply;
  try { // no exception may cross back into obs-websocket
    const char* json = request != nullptr ? obs_data_get_json(request) : nullptr;
    reply = core::handleRemoteRequest(name, json != nullptr ? json : "", *gHost);
  } catch (const std::exception& error) {
    blog(LOG_WARNING, "[milkdobs] websocket %s failed: %s", name, error.what());
    reply = R"({"result":"rejected","reason":"internal_error"})";
  }
  obs_data_t* data = toData(reply);
  obs_data_apply(response, data);
  obs_data_release(data);
}

/// Stops everything that could call us or that we could call. `obsWebsocketThere` is false at
/// module unload, when it may already be gone.
void close(bool obsWebsocketThere) {
  if (gVendor == nullptr) {
    return;
  }
  gClosing.store(true, std::memory_order_release);
  {
    const std::unique_lock wait(gRequests);
  } // the running requests
  gPump->stop();
  if (obsWebsocketThere) {
    for (const char* type : core::kRemoteRequestTypes) {
      obs_websocket_vendor_unregister_request(gVendor, type);
    }
  }
  gVendor = nullptr;
}

void onFrontendEvent(enum obs_frontend_event event, void*) {
  if (event == OBS_FRONTEND_EVENT_EXIT) {
    close(true);
  }
}

bool testWithoutWebsocket() { // T41 "obs-websocket absent", without touching the portable OBS's
                              // files
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, "MILKDOBS_TEST_NO_WEBSOCKET") != 0 || value == nullptr) {
    return false;
  }
  const bool yes = std::strcmp(value, "1") == 0;
  std::free(value);
  return yes;
}

} // namespace

void startWebsocketVendor() {
  // The name is persisted: clients send it with every request.
  gVendor = testWithoutWebsocket()
                ? nullptr
                : obs_websocket_register_vendor(std::string(core::kRemoteVendorName).c_str());
  if (gVendor == nullptr) {
    blog(LOG_INFO, "[milkdobs] obs-websocket is not available: the websocket vendor API is off");
    return;
  }
  gClosing.store(false, std::memory_order_release);
  gBeatEvents.store(false, std::memory_order_relaxed);
  gHost = new ObsRemoteHost();
  int registered = 0;
  for (const char* type : core::kRemoteRequestTypes) {
    registered +=
        obs_websocket_vendor_register_request(gVendor, type, onRequest, const_cast<char*>(type))
            ? 1
            : 0;
  }
  gPump = new core::EventPump();
  gPump->start(
      Runtime::instance().bus(),
      [](const core::Event& event) { // under the bus lock
        return !std::holds_alternative<core::BeatEvent>(event.payload) ||
               gBeatEvents.load(std::memory_order_relaxed);
      },
      [](const core::Event& event) {
        if (const auto out = core::remoteEvent(event, Runtime::instance().bus().strips())) {
          obs_data_t* data = toData(out->json);
          obs_websocket_vendor_emit_event(gVendor, out->name.c_str(), data);
          obs_data_release(data);
        }
      });
  obs_frontend_add_event_callback(onFrontendEvent, nullptr);
  gExitCallback = true;
  blog(LOG_INFO,
       "[milkdobs] obs-websocket vendor '%s': %d of %zu requests registered",
       std::string(core::kRemoteVendorName).c_str(),
       registered,
       std::size(core::kRemoteRequestTypes));
}

void stopWebsocketVendor() {
  if (gExitCallback) {
    obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
    gExitCallback = false;
  }
  close(false);
  if (gPump != nullptr && gPump->dropped() != 0) {
    blog(LOG_INFO,
         "[milkdobs] websocket: %llu events dropped by a full queue",
         static_cast<unsigned long long>(gPump->dropped()));
  }
  delete gPump;
  gPump = nullptr;
  delete gHost;
  gHost = nullptr;
}

} // namespace milkdobs::obs
