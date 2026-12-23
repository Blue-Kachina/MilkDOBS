// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TestHook.h"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <dxgi1_4.h>
#include <psapi.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "ObsSettings.h"
#include "Runtime.h"
#include "dock/ControllerDock.h"
#include "dock/LibraryDock.h"
#include "logic/AdapterLogic.h"

namespace milkdobs::obs {

namespace {

std::mutex gMutex;
std::condition_variable gCv;
bool gStop = false;
bool gInstalled = false;
std::thread gThread;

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

/// Waits `ms` or until the hook is stopped. Returns false when stopped.
bool waitMs(std::int64_t ms) {
  std::unique_lock lock(gMutex);
  return !gCv.wait_for(lock, std::chrono::milliseconds(ms), [] { return gStop; });
}

void submitAll(core::Verb verb, const std::string& text, std::optional<bool> blend, std::int64_t position = 0) {
  core::Command command;
  command.target = core::TargetAll{};
  if (position > 0) {
    core::TargetStrip one; // stays empty (rejected as UnknownStrip) when there is no such position
    for (const auto& strip : Runtime::instance().bus().strips()) {
      if (strip.position == static_cast<std::uint32_t>(position)) {
        one.id = strip.id;
      }
    }
    command.target = one;
  }
  command.verb = verb;
  command.args.text = text;
  if (verb == core::Verb::Set) { // cmd set <key> <value>
    const auto space = text.find(' ');
    command.args.text = text.substr(0, space);
    command.args.value = space == std::string::npos ? std::string{} : text.substr(space + 1);
  }
  if (verb == core::Verb::Rate) { // cmd rate <stars> [preset]
    const auto space = text.find(' ');
    command.args.text = space == std::string::npos ? std::string{} : text.substr(space + 1);
  }
  command.args.number = std::strtod(text.c_str(), nullptr); // crossfade, tempo_scale, rate
  command.args.blend = blend;
  command.origin = core::Origin::Auto; // scripted: no front end of its own (docs/07 origins)
  const core::Result result = Runtime::instance().bus().submit(command);
  blog(LOG_INFO, "[milkdobs] test: %s -> %s%s%s (targets %zu)", std::string(core::verbName(verb)).c_str(),
       result.outcome == core::Outcome::Accepted ? "accepted"
       : result.outcome == core::Outcome::Queued ? "queued"
                                                 : "rejected",
       result.outcome == core::Outcome::Rejected ? " " : "",
       result.outcome == core::Outcome::Rejected ? std::string(core::reasonName(result.reason)).c_str() : "",
       result.targets.size());
}

std::size_t processThreads() {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return 0;
  }
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  std::size_t count = 0;
  const DWORD self = GetCurrentProcessId();
  for (BOOL ok = Thread32First(snapshot, &entry); ok != FALSE; ok = Thread32Next(snapshot, &entry)) {
    count += entry.th32OwnerProcessID == self ? 1 : 0;
  }
  CloseHandle(snapshot);
  return count;
}

/// This process's video memory on the first adapter (the one OBS uses unless told otherwise), in MB; -1 if unknown.
double processVideoMemoryMb() {
  double mb = -1.0;
  IDXGIFactory4* factory = nullptr;
  if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    IDXGIAdapter1* adapter = nullptr;
    if (SUCCEEDED(factory->EnumAdapters1(0, &adapter))) {
      IDXGIAdapter3* adapter3 = nullptr;
      if (SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&adapter3)))) {
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
          mb = static_cast<double>(info.CurrentUsage) / 1048576.0;
        }
        adapter3->Release();
      }
      adapter->Release();
    }
    factory->Release();
  }
  return mb;
}

void logResources(const std::string& label) {
  const HANDLE self = GetCurrentProcess();
  DWORD handles = 0;
  GetProcessHandleCount(self, &handles);
  PROCESS_MEMORY_COUNTERS_EX memory{};
  GetProcessMemoryInfo(self, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
  blog(LOG_INFO, "[milkdobs] test: resources [%s] threads=%zu handles=%lu gdi=%lu user=%lu private_mb=%.1f vram_mb=%.1f",
       label.c_str(), processThreads(), handles, GetGuiResources(self, GR_GDIOBJECTS), GetGuiResources(self, GR_USEROBJECTS),
       static_cast<double>(memory.PrivateUsage) / 1048576.0, processVideoMemoryMb());
}

/// T11: switches scene collections on the UI thread, as the menu does.
void changeCollection(const std::string& name) {
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const std::unique_ptr<std::string> wanted(static_cast<std::string*>(param));
        bool exists = false;
        char** names = obs_frontend_get_scene_collections();
        for (char** n = names; n != nullptr && *n != nullptr; ++n) {
          exists = exists || *wanted == *n;
        }
        bfree(names);
        if (exists) {
          obs_frontend_set_current_scene_collection(wanted->c_str());
        } else {
          (void)obs_frontend_add_scene_collection(wanted->c_str());
        }
        char* now = obs_frontend_get_current_scene_collection();
        blog(now != nullptr && *wanted == now ? LOG_INFO : LOG_WARNING, "[milkdobs] test: collection is '%s'%s",
             now != nullptr ? now : "", exists ? "" : " (new)");
        bfree(now);
      },
      new std::string(name), true);
}

/// T50-T52: each strip's settings as OBS would save them now. obs_save_source runs the source's save callback first.
void logSettings(const std::string& label) {
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const std::string& tag = *static_cast<const std::string*>(param);
        for (const auto& strip : Runtime::instance().bus().strips()) {
          obs_source_t* source = obs_get_source_by_uuid(strip.id.c_str());
          if (source == nullptr) {
            continue;
          }
          obs_data_t* saved = obs_save_source(source);
          obs_data_t* settings = obs_data_get_obj(saved, "settings");
          blog(LOG_INFO, "[milkdobs] test: settings [%s] pos=%u uuid=%s %s", tag.c_str(), strip.position, strip.id.c_str(),
               core::toJson(readSettings(settings)).c_str());
          obs_data_release(settings);
          obs_data_release(saved);
          obs_source_release(source);
        }
      },
      const_cast<std::string*>(&label), true);
}

/// T51: OBS's "Duplicate" (a new source with copied settings) or "Paste (reference)" (the same source twice).
void duplicateStrip(std::int64_t position, bool reference) {
  struct Task {
    std::int64_t position;
    bool reference;
  } task{position, reference};
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const Task& t = *static_cast<const Task*>(param);
        obs_source_t* original = nullptr;
        for (const auto& strip : Runtime::instance().bus().strips()) {
          if (strip.position == static_cast<std::uint32_t>(t.position)) {
            original = obs_get_source_by_uuid(strip.id.c_str());
          }
        }
        obs_source_t* current = obs_frontend_get_current_scene();
        obs_scene_t* scene = obs_scene_from_source(current);
        bool done = false;
        if (original != nullptr && scene != nullptr) {
          if (t.reference) {
            done = obs_scene_add(scene, original) != nullptr;
          } else {
            const std::string name = std::string(obs_source_get_name(original)) + " copy";
            obs_source_t* copy = obs_source_duplicate(original, name.c_str(), false);
            done = copy != nullptr && obs_scene_add(scene, copy) != nullptr; // the scene keeps it alive
            obs_source_release(copy);
          }
        }
        int items = 0;
        if (scene != nullptr) {
          obs_scene_enum_items(
              scene,
              [](obs_scene_t*, obs_sceneitem_t*, void* count) {
                ++*static_cast<int*>(count);
                return true;
              },
              &items);
        }
        blog(done ? LOG_INFO : LOG_WARNING, "[milkdobs] test: duplicate %lld %s %s, scene items %d",
             static_cast<long long>(t.position), t.reference ? "ref" : "copy", done ? "done" : "FAILED", items);
        obs_source_release(current);
        obs_source_release(original);
      },
      &task, true);
}

/// The numbers OBS's Stats window shows (frontend/widgets/OBSBasicStats.cpp): "missed frames due to rendering lag" is
/// obs_get_lagged_frames() of obs_get_total_frames(); "skipped frames due to encoding lag" is the video output's
/// skipped frames of its total. All are counted since OBS started, so the analysis takes differences of two lines.
void logObsStats(const std::string& label) {
  video_t* video = obs_get_video();
  obs_video_info ovi{};
  obs_get_video_info(&ovi);
  blog(LOG_INFO,
       "[milkdobs] test: obsstats [%s] obs_total_frames=%u obs_lagged_frames=%u video_total_frames=%u "
       "video_skipped_frames=%u avg_frame_time_ms=%.3f active_fps=%.3f recording=%d steady_ns=%lld",
       label.c_str(), obs_get_total_frames(), obs_get_lagged_frames(),
       video != nullptr ? video_output_get_total_frames(video) : 0U,
       video != nullptr ? video_output_get_skipped_frames(video) : 0U,
       static_cast<double>(obs_get_average_frame_time_ns()) / 1e6, obs_get_active_fps(),
       obs_frontend_recording_active() ? 1 : 0,
       static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                  std::chrono::steady_clock::now().time_since_epoch())
                                  .count()));
  for (const auto& [uuid, endpoint] : Runtime::instance().strips()) {
    blog(LOG_INFO, "[milkdobs] test: stats %s", endpoint->statsLine().c_str());
  }
}

/// T65's lifecycle part: create a private source and release it after `lifetimeMs`, `count` times. With a short
/// lifetime the release lands while the first preset is PREPARING on a deck. Returns false if stopped.
bool churn(std::int64_t count, std::int64_t lifetimeMs) {
  std::string folder;
  const auto strips = Runtime::instance().strips();
  if (!strips.empty()) {
    obs_source_t* first = obs_get_source_by_uuid(strips.front().first.c_str());
    if (first != nullptr) {
      obs_data_t* settings = obs_source_get_settings(first);
      folder = obs_data_get_string(settings, "preset_folder");
      obs_data_release(settings);
      obs_source_release(first);
    }
  }
  const std::size_t threadsBefore = processThreads();
  blog(LOG_INFO, "[milkdobs] test: churn %lld x %lld ms, process threads before: %zu", static_cast<long long>(count),
       static_cast<long long>(lifetimeMs), threadsBefore);
  for (std::int64_t i = 0; i < count; ++i) {
    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "preset_folder", folder.c_str());
    obs_data_set_string(settings, "audio_source_uuid", "none");
    obs_source_t* source = obs_source_create_private("milkdobs_visualizer_v1", "MilkDOBS churn", settings);
    obs_data_release(settings);
    // Spread the lifetimes over 0..lifetimeMs so releases land in every start-up phase (scan, deck start, PREPARING).
    const bool keepGoing = waitMs((i * 7919) % (lifetimeMs + 1));
    obs_source_release(source); // OBS destroys it on its destruction task thread
    if (!keepGoing) {
      return false;
    }
  }
  if (!waitMs(5000)) { // let the last destructions finish
    return false;
  }
  blog(LOG_INFO, "[milkdobs] test: churn done, process threads after: %zu (before: %zu)", processThreads(),
       threadsBefore);
  return true;
}

/// Presses and releases a hotkey by name through OBS's own routing, on the UI thread as OBS does. No input injection.
void runHotkey(const std::string& name) {
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        struct Search {
          std::string name;
          std::vector<obs_hotkey_id> ids;
        } search{std::move(*static_cast<std::string*>(param)), {}};
        delete static_cast<std::string*>(param);
        obs_enum_hotkeys(
            [](void* data, obs_hotkey_id id, obs_hotkey_t* key) {
              auto& s = *static_cast<Search*>(data);
              if (s.name == obs_hotkey_get_name(key)) {
                s.ids.push_back(id);
              }
              return true;
            },
            &search);
        for (const auto id : search.ids) {
          obs_hotkey_trigger_routed_callback(id, true);
          obs_hotkey_trigger_routed_callback(id, false);
        }
        blog(search.ids.empty() ? LOG_WARNING : LOG_INFO, "[milkdobs] test: hotkey %s: %zu registered", search.name.c_str(),
             search.ids.size());
      },
      new std::string(name), false);
}

/// T11: removes, renames or creates a media source, on the UI thread like the user would.
void changeAudio(const std::string& verb, const std::string& text) {
  struct Task {
    std::string verb;
    std::string first;
    std::string second;
  };
  const auto bar = text.find('|');
  auto* task = new Task{verb, text.substr(0, bar), bar == std::string::npos ? std::string{} : text.substr(bar + 1)};
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const std::unique_ptr<Task> t(static_cast<Task*>(param));
        bool done = false;
        if (t->verb == "create") {
          obs_data_t* settings = obs_data_create();
          obs_data_set_string(settings, "local_file", t->second.c_str());
          obs_data_set_bool(settings, "is_local_file", true);
          obs_data_set_bool(settings, "looping", true);
          obs_source_t* made = obs_source_create("ffmpeg_source", t->first.c_str(), settings, nullptr);
          obs_data_release(settings);
          obs_source_t* current = obs_frontend_get_current_scene();
          obs_scene_t* scene = obs_scene_from_source(current);
          if (made != nullptr && scene != nullptr) {
            done = obs_scene_add(scene, made) != nullptr; // the scene keeps it alive
          }
          obs_source_release(current);
          obs_source_release(made);
        } else if (obs_source_t* source = obs_get_source_by_name(t->first.c_str())) {
          if (t->verb == "remove") {
            obs_source_remove(source);
          } else if (t->verb == "mute") {
            obs_source_set_muted(source, t->second == "on");
          } else {
            obs_source_set_name(source, t->second.c_str());
          }
          obs_source_release(source);
          done = true;
        }
        blog(done ? LOG_INFO : LOG_WARNING, "[milkdobs] test: audio %s '%s' %s", t->verb.c_str(), t->first.c_str(),
             done ? "done" : "FAILED");
      },
      task, false);
}

/// T30, T31: scenes, groups, visibility and Studio mode, as a user changes them, on the UI thread. See parseScript.
void changeScene(const std::string& verb, const std::string& text) {
  struct Task {
    std::string verb;
    std::string text;
  } task{verb, text};
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const Task& t = *static_cast<const Task*>(param);
        std::vector<std::string> names;
        for (std::size_t at = 0;;) {
          const auto bar = t.text.find('|', at);
          names.push_back(t.text.substr(at, bar - at));
          if (bar == std::string::npos) {
            break;
          }
          at = bar + 1;
        }
        bool done = false;
        if (t.verb == "studio") {
          obs_frontend_set_preview_program_mode(t.text == "on");
          done = obs_frontend_preview_program_mode_active() == (t.text == "on");
        } else if (t.verb == "new") {
          obs_scene_t* scene = obs_scene_create(names[0].c_str()); // OBS lists it, and holds it
          done = scene != nullptr;
          obs_scene_release(scene);
        } else if (obs_source_t* owner = obs_get_source_by_name(names[0].c_str())) {
          obs_scene_t* scene = obs_scene_from_source(owner);
          if (t.verb == "program") {
            obs_frontend_set_current_scene(owner);
            done = scene != nullptr;
          } else if (t.verb == "preview") {
            obs_frontend_set_current_preview_scene(owner);
            done = scene != nullptr && obs_frontend_preview_program_mode_active();
          } else if (scene != nullptr && t.verb == "add") {
            obs_source_t* source = obs_get_source_by_name(names[1].c_str());
            done = source != nullptr && obs_scene_add(scene, source) != nullptr;
            obs_source_release(source);
          } else if (scene != nullptr && t.verb == "source") {
            const auto strips = Runtime::instance().bus().strips();
            obs_source_t* first = strips.empty() ? nullptr : obs_get_source_by_uuid(strips.front().id.c_str());
            obs_data_t* settings = obs_data_create();
            if (first != nullptr) { // the same preset folder and audio as the others
              obs_data_t* theirs = obs_source_get_settings(first);
              obs_data_apply(settings, theirs);
              obs_data_release(theirs);
              obs_source_release(first);
            }
            obs_source_t* made = obs_source_create("milkdobs_visualizer_v1", names[1].c_str(), settings, nullptr);
            obs_data_release(settings);
            done = made != nullptr && obs_scene_add(scene, made) != nullptr; // the scene keeps it alive
            obs_source_release(made);
          } else if (scene != nullptr) {
            obs_sceneitem_t* item = obs_scene_find_source_recursive(scene, names[1].c_str());
            if (item == nullptr) {
              done = false;
            } else if (t.verb == "remove") {
              obs_sceneitem_remove(item);
              done = true;
            } else if (t.verb == "hide" || t.verb == "show") {
              obs_sceneitem_set_visible(item, t.verb == "show");
              done = true;
            } else if (t.verb == "group") {
              done = obs_scene_insert_group(scene, names[2].c_str(), &item, 1) != nullptr;
            }
          }
          obs_source_release(owner);
        }
        blog(done ? LOG_INFO : LOG_WARNING, "[milkdobs] test: scene %s %s %s", t.verb.c_str(), t.text.c_str(),
             done ? "done" : "FAILED");
      },
      &task, true);
}

void run(std::string path) {
  std::ifstream in(std::filesystem::path(path), std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  const ParsedScript script = parseScript(text.str());
  blog(LOG_INFO, "[milkdobs] test: script %s, %zu steps, %zu errors", path.c_str(), script.steps.size(),
       script.errors.size());
  for (const auto& error : script.errors) {
    blog(LOG_WARNING, "[milkdobs] test: %s", error.c_str());
  }
  for (const auto& step : script.steps) {
    switch (step.kind) {
    case ScriptStep::Kind::Wait:
      if (!waitMs(step.a)) {
        return;
      }
      break;
    case ScriptStep::Kind::WaitLive: {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(step.a);
      bool live = false;
      while (!live && std::chrono::steady_clock::now() < deadline) {
        const auto strips = Runtime::instance().strips();
        live = !strips.empty();
        for (const auto& [uuid, endpoint] : strips) {
          live = live && endpoint->showingLive();
        }
        if (!live && !waitMs(50)) {
          return;
        }
      }
      blog(live ? LOG_INFO : LOG_WARNING, "[milkdobs] test: wait_live %s", live ? "LIVE frames shown" : "TIMED OUT");
      break;
    }
    case ScriptStep::Kind::Command: {
      const auto verb = core::parseVerb(step.verb);
      if (!verb) {
        blog(LOG_WARNING, "[milkdobs] test: line %d: unknown verb '%s'", step.line, step.verb.c_str());
        break;
      }
      submitAll(*verb, step.text, std::nullopt, step.b);
      break;
    }
    case ScriptStep::Kind::Storm: {
      // "alternate" is T20's mix: a blend on even takes, a cut on odd ones. Absolute deadlines keep the interval
      // from drifting with the time each submit takes.
      auto next = std::chrono::steady_clock::now();
      for (std::int64_t i = 0; i < step.a; ++i) {
        const std::optional<bool> blend = step.text.empty()          ? std::nullopt
                                          : step.text == "alternate" ? std::optional<bool>(i % 2 == 0)
                                                                     : std::optional<bool>(step.text == "blend");
        submitAll(core::Verb::CueRandom, {}, std::nullopt);
        submitAll(core::Verb::Take, {}, blend);
        next += std::chrono::milliseconds(step.b);
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(next - std::chrono::steady_clock::now());
        if (left.count() > 0 && !waitMs(left.count())) {
          return;
        }
      }
      break;
    }
    case ScriptStep::Kind::ObsStats:
      logObsStats(step.text);
      break;
    case ScriptStep::Kind::Record:
      if (step.text == "start") {
        obs_frontend_recording_start();
        // Starting the output is asynchronous; wait for it so the next step measures with an encoder running.
        for (int i = 0; i < 100 && !obs_frontend_recording_active(); ++i) {
          if (!waitMs(100)) {
            return;
          }
        }
        blog(obs_frontend_recording_active() ? LOG_INFO : LOG_WARNING, "[milkdobs] test: recording %s",
             obs_frontend_recording_active() ? "active" : "DID NOT START");
      } else {
        obs_frontend_recording_stop();
        for (int i = 0; i < 300 && obs_frontend_recording_active(); ++i) {
          if (!waitMs(100)) {
            return;
          }
        }
        blog(LOG_INFO, "[milkdobs] test: recording %s", obs_frontend_recording_active() ? "STILL ACTIVE" : "stopped");
      }
      break;
    case ScriptStep::Kind::Stats:
      for (const auto& [uuid, endpoint] : Runtime::instance().strips()) {
        blog(LOG_INFO, "[milkdobs] test: stats %s", endpoint->statsLine().c_str());
      }
      {
        const core::MasterState m = Runtime::instance().bus().master();
        blog(LOG_INFO, "[milkdobs] test: master reach=%s strips=%u on_program=%u reached=%u hold=%u blackout=%u shuffle=%u",
             std::string(core::masterReachName(m.reach)).c_str(), m.strips, m.onProgram, m.reached, m.holdOn, m.blackoutOn,
             m.shuffleOn);
        std::string slots;
        for (const auto& strip : Runtime::instance().bus().strips()) {
          slots += " " + std::to_string(strip.position) + "=" + strip.id + "/" + std::string(core::crossfadeGroupName(strip.group)) +
                   "/link" + std::to_string(strip.link) + (strip.ignoreMaster ? "/ignores_master" : "");
        }
        const auto leader = Runtime::instance().bus().leaderClock();
        blog(LOG_INFO, "[milkdobs] test: controller crossfade=%.3f leader=%s slots:%s", m.crossfade,
             !leader ? "none" : leader->empty() ? "tap" : leader->c_str(), slots.c_str());
        const core::MasterSnapshot s = Runtime::instance().masterSnapshot(static_cast<std::int64_t>(os_gettime_ns()));
        blog(LOG_INFO, "[milkdobs] test: leader clock beat=%d bpm=%.2f bar=%llu beat_in_bar=%u phase=%.2f", s.beat ? 1 : 0,
             s.bpm, static_cast<unsigned long long>(s.bar), s.beatInBar, s.beatPhase);
      }
      break;
    case ScriptStep::Kind::Screenshot:
      if (step.text == "program") {
        obs_frontend_take_screenshot(); // the mix a viewer gets: how stacked strips cover each other
        blog(LOG_INFO, "[milkdobs] test: screenshot requested for the program");
        break;
      }
      for (const auto& [uuid, endpoint] : Runtime::instance().strips()) {
        obs_source_t* source = obs_get_source_by_uuid(uuid.c_str());
        if (source != nullptr) {
          obs_frontend_take_source_screenshot(source); // OBS's own screenshot, saved to the profile's recording path
          obs_source_release(source);
          blog(LOG_INFO, "[milkdobs] test: screenshot requested for %s", uuid.c_str());
        }
      }
      break;
    case ScriptStep::Kind::Audio:
      changeAudio(step.verb, step.text);
      break;
    case ScriptStep::Kind::Settings:
      logSettings(step.text);
      break;
    case ScriptStep::Kind::Scene:
      changeScene(step.verb, step.text);
      break;
    case ScriptStep::Kind::Duplicate:
      duplicateStrip(step.a, step.text == "ref");
      break;
    case ScriptStep::Kind::Resources:
      logResources(step.text);
      break;
    case ScriptStep::Kind::Collection:
      changeCollection(step.text);
      break;
    case ScriptStep::Kind::Dock:
      if (step.text.starts_with("library.")) {
        testLibraryDock(step.verb, step.text);
      } else {
        testControllerDock(step.verb, step.text);
      }
      break;
    case ScriptStep::Kind::Hotkey:
      runHotkey(step.text);
      break;
    case ScriptStep::Kind::Churn:
      if (!churn(step.a, step.b)) {
        return;
      }
      break;
    case ScriptStep::Kind::Quit:
      blog(LOG_INFO, "[milkdobs] test: quit");
      // Ask on the UI thread for the main window's current handle (Qt may have re-created it since loading) and
      // close it: a window message to OBS's own window, not input injection.
      obs_queue_task(
          OBS_TASK_UI,
          [](void*) {
            auto* window = static_cast<HWND>(obs_frontend_get_main_window_handle());
            const BOOL valid = window != nullptr ? IsWindow(window) : FALSE;
            blog(LOG_INFO, "[milkdobs] test: closing main window %p (valid %d)", static_cast<void*>(window), valid);
            if (valid) {
              PostMessageW(window, WM_CLOSE, 0, 0);
            }
          },
          nullptr, false);
      return;
    }
  }
  blog(LOG_INFO, "[milkdobs] test: script finished");
}

void stopThread() {
  {
    const std::lock_guard lock(gMutex);
    gStop = true;
  }
  gCv.notify_all();
  if (gThread.joinable() && gThread.get_id() != std::this_thread::get_id()) {
    gThread.join(); // the thread only waits on gCv or makes short non-blocking calls
  }
}

void onFrontendEvent(enum obs_frontend_event event, void*) {
  if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
    const std::string path = envOr("MILKDOBS_TEST_SCRIPT");
    if (path.empty()) {
      return;
    }
    const std::lock_guard lock(gMutex);
    if (!gThread.joinable() && !gStop) {
      gThread = std::thread([path] { run(path); });
    }
  } else if (event == OBS_FRONTEND_EVENT_EXIT) {
    stopThread(); // not uninstall: the frontend is walking its callback list right now
  }
}

} // namespace

void installTestHook() {
  if (envOr("MILKDOBS_TEST_SCRIPT").empty()) {
    return;
  }
  blog(LOG_INFO, "[milkdobs] test hook armed (MILKDOBS_TEST_SCRIPT is set)");
  obs_frontend_add_event_callback(&onFrontendEvent, nullptr);
  gInstalled = true;
}

void uninstallTestHook() {
  stopThread();
  if (gInstalled) {
    obs_frontend_remove_event_callback(&onFrontendEvent, nullptr);
    gInstalled = false;
  }
}

} // namespace milkdobs::obs
