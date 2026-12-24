// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FrontendHotkeys.h"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <optional>
#include <string>
#include <vector>

#include "Runtime.h"
#include "milkdobs/core/HotkeyMap.h"

namespace milkdobs::obs {

namespace {

/// Persisted in every scene collection file: never rename (docs/07). OBS saves source hotkeys itself, but leaves
/// the ones a plugin registers with the frontend to the plugin.
constexpr const char* kSaveKey = "milkdobs_controller_v1";

struct Hotkey {
  std::string name;
  core::HotkeyAction action;
  obs_hotkey_id id = OBS_INVALID_HOTKEY_ID;
};
std::vector<Hotkey> gHotkeys; // filled once and then left alone: OBS keeps pointers to its elements

std::string label(const Hotkey& hotkey) {
  const std::string suffix = hotkey.name.substr(hotkey.name.rfind('.') + 1);
  if (hotkey.action.scope == core::HotkeyScope::Global) {
    return obs_module_text(("MilkDOBS.Hotkey.global." + suffix).c_str());
  }
  std::string text = obs_module_text(("MilkDOBS.Hotkey.strip." + suffix).c_str());
  const auto at = text.find("%1");
  if (at != std::string::npos) {
    text.replace(at, 2, std::to_string(hotkey.action.position));
  }
  return text;
}

/// Runs on OBS's hotkey thread: short bus calls only.
void onHotkey(void* data, obs_hotkey_id, obs_hotkey_t*, bool pressed) {
  if (!pressed) {
    return;
  }
  const auto& hotkey = *static_cast<const Hotkey*>(data);
  auto& bus = Runtime::instance().bus();
  core::Target target = core::TargetMaster{};
  if (hotkey.action.scope == core::HotkeyScope::Position) {
    std::optional<core::StripId> found;
    for (const auto& strip : bus.strips()) {
      if (strip.position == hotkey.action.position) {
        found = strip.id;
        break;
      }
    }
    if (!found) {
      return; // nothing in that slot
    }
    target = core::TargetStrip{*found};
  }
  for (const auto& command : core::buildHotkeyCommands(hotkey.action, target)) {
    const auto result = bus.submit(command);
    if (result.outcome == core::Outcome::Rejected) {
      blog(LOG_INFO, "[milkdobs] hotkey %s: %s rejected (%s)", hotkey.name.c_str(),
           std::string(core::verbName(command.verb)).c_str(), std::string(core::reasonName(result.reason)).c_str());
    }
  }
}

void submit(core::Verb verb, core::Target target, std::string text, double number = 0.0,
            std::optional<core::Toggle> toggle = std::nullopt) {
  core::Command command;
  command.verb = verb;
  command.target = std::move(target);
  command.args.text = std::move(text);
  command.args.number = number;
  command.args.toggle = toggle;
  command.origin = core::Origin::Auto; // restored, not performed
  (void)Runtime::instance().bus().submit(command); // a strip that no longer exists is refused, which is right
}

/// The master section's state (docs/06: kept per scene collection, keyed by source UUID).
void saveMaster(obs_data_t* mine) {
  const auto& bus = Runtime::instance().bus();
  const core::MasterState master = bus.master();
  obs_data_set_string(mine, "master_reach", std::string(core::masterReachName(master.reach)).c_str());
  obs_data_set_string(mine, "master_side", std::string(core::masterSideName(master.side)).c_str());
  obs_data_set_double(mine, "crossfade", master.crossfade);
  obs_data_t* groups = obs_data_create();
  obs_data_t* positions = obs_data_create();
  obs_data_t* links = obs_data_create();
  obs_data_t* ignoring = obs_data_create();
  obs_data_t* follows = obs_data_create();
  for (const auto& strip : bus.strips()) {
    if (strip.ignoreMaster) {
      obs_data_set_bool(ignoring, strip.id.c_str(), true);
    }
    if (strip.link != 0) {
      obs_data_set_int(links, strip.id.c_str(), strip.link);
    }
    if (!strip.follow.empty()) {
      obs_data_t* follow = obs_data_create();
      obs_data_set_string(follow, "source", strip.follow.c_str());
      obs_data_set_int(follow, "bars", strip.followOffsetBars);
      obs_data_set_obj(follows, strip.id.c_str(), follow);
      obs_data_release(follow);
    }
    obs_data_set_int(positions, strip.id.c_str(), strip.position);
    if (strip.group != core::CrossfadeGroup::None) {
      obs_data_set_string(groups, strip.id.c_str(), std::string(core::crossfadeGroupName(strip.group)).c_str());
    }
  }
  obs_data_set_obj(mine, "groups", groups);
  obs_data_set_obj(mine, "positions", positions);
  obs_data_set_obj(mine, "links", links);
  obs_data_set_obj(mine, "follows", follows);
  obs_data_set_obj(mine, "ignore_master", ignoring);
  obs_data_release(ignoring);
  obs_data_release(follows);
  obs_data_release(links);
  obs_data_release(positions);
  obs_data_release(groups);
  if (const auto leader = bus.leaderClock()) {
    obs_data_set_string(mine, "leader", leader->empty() ? "tap" : leader->c_str());
  }
}

/// Links and follows, by source UUID. Everyone is first let go, so that no saved order can look like a loop.
void loadLinks(obs_data_t* mine) {
  const auto strips = Runtime::instance().bus().strips();
  obs_data_t* links = mine != nullptr ? obs_data_get_obj(mine, "links") : nullptr;
  obs_data_t* follows = mine != nullptr ? obs_data_get_obj(mine, "follows") : nullptr;
  for (const auto& strip : strips) {
    submit(core::Verb::Follow, core::TargetStrip{strip.id}, "none");
    const long long link = links != nullptr ? obs_data_get_int(links, strip.id.c_str()) : 0;
    submit(core::Verb::Link, core::TargetStrip{strip.id}, {},
           static_cast<double>(link > 0 && link <= core::kMaxLink ? link : 0));
  }
  for (const auto& strip : strips) {
    if (obs_data_t* follow = follows != nullptr ? obs_data_get_obj(follows, strip.id.c_str()) : nullptr) {
      const std::string source = obs_data_get_string(follow, "source");
      const long long bars = obs_data_get_int(follow, "bars");
      if (!source.empty() && bars >= 0 && bars <= core::kMaxFollowOffsetBars) { // a gone source is refused
        submit(core::Verb::Follow, core::TargetStrip{strip.id}, source, static_cast<double>(bars));
      }
      obs_data_release(follow);
    }
  }
  obs_data_release(follows);
  obs_data_release(links);
}

/// `mine` is null for a collection that has never been saved with MilkDOBS loaded: everything is the default.
void loadMaster(obs_data_t* mine) {
  const std::string reach = mine != nullptr ? obs_data_get_string(mine, "master_reach") : "";
  submit(core::Verb::MasterReach, core::TargetAll{}, reach == "program" ? "program" : "all");
  const std::string side = mine != nullptr ? obs_data_get_string(mine, "master_side") : "";
  submit(core::Verb::MasterSide, core::TargetAll{}, side == "a" || side == "b" ? side : "any");
  if (obs_data_t* positions = mine != nullptr ? obs_data_get_obj(mine, "positions") : nullptr) {
    std::vector<std::pair<core::StripId, std::uint32_t>> saved;
    for (const auto& strip : Runtime::instance().bus().strips()) {
      const long long slot = obs_data_get_int(positions, strip.id.c_str());
      saved.emplace_back(strip.id, slot > 0 && slot <= 1000 ? static_cast<std::uint32_t>(slot) : 0U);
    }
    Runtime::instance().bus().restorePositions(saved);
    obs_data_release(positions);
  }
  obs_data_t* groups = mine != nullptr ? obs_data_get_obj(mine, "groups") : nullptr;
  for (const auto& strip : Runtime::instance().bus().strips()) {
    const std::string group = groups != nullptr ? obs_data_get_string(groups, strip.id.c_str()) : "";
    submit(core::Verb::Group, core::TargetStrip{strip.id}, group.empty() ? "none" : group);
  }
  obs_data_release(groups);
  // Always explicit: a collection that says nothing must not keep what the previous one had.
  obs_data_t* ignoring = mine != nullptr ? obs_data_get_obj(mine, "ignore_master") : nullptr;
  for (const auto& strip : Runtime::instance().bus().strips()) {
    const bool on = ignoring != nullptr && obs_data_get_bool(ignoring, strip.id.c_str());
    submit(core::Verb::IgnoreMaster, core::TargetStrip{strip.id}, {}, 0.0, on ? core::Toggle::On : core::Toggle::Off);
  }
  obs_data_release(ignoring);
  loadLinks(mine);
  const bool haveFade = mine != nullptr && obs_data_has_user_value(mine, "crossfade");
  submit(core::Verb::Crossfade, core::TargetAll{}, {}, haveFade ? obs_data_get_double(mine, "crossfade") : 0.5);
  const std::string leader = mine != nullptr ? obs_data_get_string(mine, "leader") : "";
  if (!leader.empty()) {
    submit(core::Verb::SetLeader, core::TargetAll{}, leader);
  }
}

void onSaveLoad(obs_data_t* collection, bool saving, void*) {
  if (saving) {
    obs_data_t* mine = obs_data_create();
    saveMaster(mine);
    obs_data_t* keys = obs_data_create();
    for (const auto& hotkey : gHotkeys) {
      obs_data_array_t* bindings = obs_hotkey_save(hotkey.id);
      if (obs_data_array_count(bindings) > 0) {
        obs_data_set_array(keys, hotkey.name.c_str(), bindings);
      }
      obs_data_array_release(bindings);
    }
    obs_data_set_obj(mine, "hotkeys", keys);
    obs_data_set_obj(collection, kSaveKey, mine);
    obs_data_release(keys);
    obs_data_release(mine);
    return;
  }
  obs_data_t* mine = obs_data_get_obj(collection, kSaveKey);
  loadMaster(mine);
  obs_data_t* keys = mine != nullptr ? obs_data_get_obj(mine, "hotkeys") : nullptr;
  for (const auto& hotkey : gHotkeys) {
    // A collection without a binding clears the one the previous collection had.
    obs_data_array_t* bindings = keys != nullptr ? obs_data_get_array(keys, hotkey.name.c_str()) : nullptr;
    if (bindings == nullptr) {
      bindings = obs_data_array_create();
    }
    obs_hotkey_load(hotkey.id, bindings);
    obs_data_array_release(bindings);
  }
  obs_data_release(keys);
  obs_data_release(mine);
}

/// OBS tells a module nothing when the next scene collection is new, so the master state has to go when the old one is
/// dropped: after its save, before the next load.
void onFrontendEvent(enum obs_frontend_event event, void*) {
  if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP) {
    loadMaster(nullptr);
  }
}

} // namespace

void registerFrontendHotkeys() {
  for (const auto& name : core::frontendHotkeyNames()) {
    if (const auto action = core::parseHotkey(name)) {
      gHotkeys.push_back(Hotkey{name, *action});
    }
  }
  for (auto& hotkey : gHotkeys) {
    hotkey.id = obs_hotkey_register_frontend(hotkey.name.c_str(), label(hotkey).c_str(), onHotkey, &hotkey);
  }
  obs_frontend_add_save_callback(onSaveLoad, nullptr);
  obs_frontend_add_event_callback(onFrontendEvent, nullptr);
  blog(LOG_INFO, "[milkdobs] %zu controller hotkeys registered", gHotkeys.size());
}

void unregisterFrontendHotkeys() {
  obs_frontend_remove_save_callback(onSaveLoad, nullptr);
  obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
  for (const auto& hotkey : gHotkeys) {
    obs_hotkey_unregister(hotkey.id); // waits out a running callback
  }
  gHotkeys.clear();
}

} // namespace milkdobs::obs
