// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/ControlBus.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace milkdobs::core {

namespace {

constexpr std::array<std::pair<Verb, std::string_view>, 27> kVerbs{{
    {Verb::Cue, "cue"},
    {Verb::CueNext, "cue_next"},
    {Verb::CuePrev, "cue_prev"},
    {Verb::CueRandom, "cue_random"},
    {Verb::Take, "take"},
    {Verb::Cut, "cut"},
    {Verb::Back, "back"},
    {Verb::Cancel, "cancel"},
    {Verb::Hold, "hold"},
    {Verb::Blackout, "blackout"},
    {Verb::Set, "set"},
    {Verb::Rate, "rate"},
    {Verb::Tag, "tag"},
    {Verb::Tap, "tap"},
    {Verb::SetLeader, "set_leader"},
    {Verb::Panic, "panic"},
    {Verb::TakeAll, "take_all"},
    {Verb::Shuffle, "shuffle"},
    {Verb::MasterReach, "master_reach"},
    {Verb::Crossfade, "crossfade"},
    {Verb::Group, "group"},
    {Verb::TempoScale, "tempo_scale"},
    {Verb::Link, "link"},
    {Verb::Follow, "follow"},
    {Verb::IgnoreMaster, "ignore_master"},
    {Verb::Favourite, "favourite"},
    {Verb::MasterSide, "master_side"},
}};

/// Set while this thread is inside a sink or subscriber, so a callback that
/// tries to submit gets a clear rejection instead of a deadlock.
thread_local bool tInsideBus = false;

struct InsideGuard {
  InsideGuard() { tInsideBus = true; }
  ~InsideGuard() { tInsideBus = false; }
  InsideGuard(const InsideGuard&) = delete;
  InsideGuard& operator=(const InsideGuard&) = delete;
};

bool isToggle(Verb verb) noexcept {
  return verb == Verb::Hold || verb == Verb::Blackout || verb == Verb::Shuffle || verb == Verb::IgnoreMaster ||
         verb == Verb::Favourite;
}

/// The state `verb` toggles on a strip.
bool& toggleOf(StripInfo& strip, Verb verb) noexcept {
  switch (verb) {
  case Verb::Hold:
    return strip.hold;
  case Verb::Blackout:
    return strip.blackout;
  case Verb::IgnoreMaster:
    return strip.ignoreMaster;
  case Verb::Favourite:
    return strip.favourite;
  default:
    return strip.shuffle;
  }
}

std::optional<CrossfadeGroup> parseGroup(std::string_view name) noexcept {
  for (const auto group : {CrossfadeGroup::None, CrossfadeGroup::A, CrossfadeGroup::B}) {
    if (crossfadeGroupName(group) == name) {
      return group;
    }
  }
  return std::nullopt;
}

Result rejected(Reason reason) {
  Result result;
  result.outcome = Outcome::Rejected;
  result.reason = reason;
  return result;
}

} // namespace

std::string_view originName(Origin origin) noexcept {
  switch (origin) {
  case Origin::Dock:
    return "dock";
  case Origin::Hotkey:
    return "hotkey";
  case Origin::Websocket:
    return "websocket";
  case Origin::Osc:
    return "osc";
  case Origin::Auto:
    return "auto";
  }
  return "auto";
}

std::string_view verbName(Verb verb) noexcept {
  for (const auto& [value, name] : kVerbs) {
    if (value == verb) {
      return name;
    }
  }
  return "cancel";
}

std::optional<Verb> parseVerb(std::string_view name) noexcept {
  for (const auto& [value, text] : kVerbs) {
    if (text == name) {
      return value;
    }
  }
  return std::nullopt;
}

bool actsOnLink(Verb verb) noexcept {
  switch (verb) {
  case Verb::CueNext:
  case Verb::CuePrev:
  case Verb::CueRandom:
  case Verb::Take:
  case Verb::Cut:
  case Verb::Back:
  case Verb::Cancel:
  case Verb::Hold:
  case Verb::Blackout:
    return true;
  default:
    return false;
  }
}

const std::string& namedPreset(Verb verb, const Args& args) noexcept {
  static const std::string none;
  switch (verb) {
  case Verb::Rate:
  case Verb::Favourite:
    return args.text;
  case Verb::Tag:
    return args.value;
  default:
    return none;
  }
}

std::string_view reasonName(Reason reason) noexcept {
  switch (reason) {
  case Reason::None:
    return "none";
  case Reason::UnknownStrip:
    return "unknown_strip";
  case Reason::UnknownLink:
    return "unknown_link";
  case Reason::NoTargets:
    return "no_targets";
  case Reason::NoLeader:
    return "no_leader";
  case Reason::InvalidArgs:
    return "invalid_args";
  case Reason::NoClock:
    return "no_clock";
  case Reason::Reentrant:
    return "reentrant";
  }
  return "none";
}

std::string_view masterReachName(MasterReach reach) noexcept {
  return reach == MasterReach::Program ? "program" : "all";
}

std::string_view crossfadeGroupName(CrossfadeGroup group) noexcept {
  return group == CrossfadeGroup::A ? "a" : group == CrossfadeGroup::B ? "b" : "none";
}

std::string_view masterSideName(CrossfadeGroup side) noexcept {
  return side == CrossfadeGroup::None ? "any" : crossfadeGroupName(side);
}

double crossfadeGain(CrossfadeGroup group, double x) noexcept {
  const double angle = std::clamp(x, 0.0, 1.0) * std::numbers::pi / 2.0;
  switch (group) {
  case CrossfadeGroup::A:
    return x >= 1.0 ? 0.0 : std::cos(angle); // exactly 0 at the end stop
  case CrossfadeGroup::B:
    return std::sin(angle);
  case CrossfadeGroup::None:
    break;
  }
  return 1.0;
}

double pictureLevel(double fade, double crossGain, double dark) noexcept {
  return fade * crossGain * (1.0 - std::clamp(dark, 0.0, 1.0));
}

double pictureOpacity(double fade, double crossGain, bool fadeToBlack, double clear) noexcept {
  return (fadeToBlack ? 1.0 : fade) * crossGain * crossGain * (1.0 - std::clamp(clear, 0.0, 1.0));
}

MasterSnapshot masterSnapshot(MasterState state, const ClockView& leader, std::int64_t nowNs) {
  MasterSnapshot out;
  out.state = std::move(state);
  const std::int64_t period = leader.beatPeriodNs();
  if (!leader.valid || period <= 0 || leader.beatsPerBar == 0) {
    return out;
  }
  // Whole beats from the grid's next beat to now, rounded down: -1 while that beat is still ahead.
  const std::int64_t delta = nowNs - leader.nextBeatNs;
  const std::int64_t whole = delta / period - (delta % period < 0 ? 1 : 0);
  const auto perBar = static_cast<std::int64_t>(leader.beatsPerBar);
  const std::int64_t beats = static_cast<std::int64_t>(leader.nextBeatInBar) + whole; // since that bar's downbeat
  const std::int64_t bars = beats / perBar - (beats % perBar < 0 ? 1 : 0);
  const std::int64_t bar = static_cast<std::int64_t>(leader.nextBarIndex) + bars;
  out.beat = true;
  out.bpm = leader.bpm;
  out.beatPhase = static_cast<double>(delta - whole * period) / static_cast<double>(period);
  out.beatInBar = static_cast<std::uint32_t>(beats - bars * perBar);
  out.beatsPerBar = leader.beatsPerBar;
  out.bar = static_cast<std::uint64_t>(std::max<std::int64_t>(bar, 0)); // the beat before the first bar
  return out;
}

ControlBus::ControlBus(BoundaryFn boundary, SinkFn sink) : ControlBus(std::move(boundary), std::move(sink), Config{}) {}

ControlBus::ControlBus(BoundaryFn boundary, SinkFn sink, Config config)
    : boundaryFn_(std::move(boundary)), sink_(std::move(sink)), config_(config) {}

const StripInfo* ControlBus::findLocked(const StripId& id) const {
  for (const auto& strip : strips_) {
    if (strip.id == id) {
      return &strip;
    }
  }
  return nullptr;
}

StripInfo* ControlBus::findLocked(const StripId& id) {
  return const_cast<StripInfo*>(std::as_const(*this).findLocked(id));
}

bool ControlBus::masterReaches(const StripInfo& strip) const noexcept {
  return !strip.ignoreMaster && (reach_ == MasterReach::All || strip.onProgram) && belongsToSide(strip.group, side_);
}

bool ControlBus::syncStrip(const StripId& id, const StripSync& state, std::uint64_t appliedOrder) {
  if (tInsideBus) {
    return false;
  }
  const std::lock_guard lock(mutex_);
  StripInfo* strip = findLocked(id);
  if (strip == nullptr || appliedOrder < strip->lastOrder) {
    return false;
  }
  strip->hold = state.hold.value_or(strip->hold);
  strip->blackout = state.blackout.value_or(strip->blackout);
  strip->shuffle = state.shuffle.value_or(strip->shuffle);
  strip->favourite = state.favourite.value_or(strip->favourite);
  return true;
}

bool ControlBus::setOnProgram(const StripId& id, bool onProgram) {
  if (tInsideBus) {
    return false;
  }
  const std::lock_guard lock(mutex_);
  StripInfo* strip = findLocked(id);
  if (strip == nullptr) {
    return false;
  }
  strip->onProgram = onProgram;
  return true;
}

void ControlBus::restorePositions(const std::vector<std::pair<StripId, std::uint32_t>>& saved) {
  if (tInsideBus) {
    return;
  }
  const std::lock_guard lock(mutex_);
  std::vector<std::uint32_t> used;
  std::vector<StripInfo*> rest;
  for (auto& strip : strips_) { // in the present order
    const auto it = std::find_if(saved.begin(), saved.end(), [&](const auto& entry) { return entry.first == strip.id; });
    if (it != saved.end() && it->second != 0 && std::find(used.begin(), used.end(), it->second) == used.end()) {
      strip.position = it->second;
      used.push_back(strip.position);
    } else {
      rest.push_back(&strip);
    }
  }
  std::uint32_t slot = 1;
  for (StripInfo* strip : rest) {
    while (std::find(used.begin(), used.end(), slot) != used.end()) {
      ++slot;
    }
    strip->position = slot++;
  }
  std::stable_sort(strips_.begin(), strips_.end(),
                   [](const StripInfo& a, const StripInfo& b) { return a.position < b.position; });
}

double ControlBus::crossfadeGainOf(const StripId& id) const {
  const std::lock_guard lock(mutex_);
  const StripInfo* strip = findLocked(id);
  return strip != nullptr ? crossfadeGain(strip->group, crossfade_) : 1.0;
}

MasterState ControlBus::master() const {
  const std::lock_guard lock(mutex_);
  MasterState out;
  out.reach = reach_;
  out.side = side_;
  out.crossfade = crossfade_;
  if (leader_.mode != Leader::Mode::None) {
    out.leader = leader_.strip;
  }
  for (const auto& strip : strips_) {
    if (strip.ignoreMaster) {
      continue;
    }
    ++out.strips;
    out.onProgram += strip.onProgram && belongsToSide(strip.group, side_) ? 1U : 0U;
    if (reach_ == MasterReach::All || strip.onProgram) {
      out.onSideA += belongsToSide(strip.group, CrossfadeGroup::A) ? 1U : 0U;
      out.onSideB += belongsToSide(strip.group, CrossfadeGroup::B) ? 1U : 0U;
    }
    if (masterReaches(strip)) {
      ++out.reached;
      out.holdOn += strip.hold ? 1U : 0U;
      out.blackoutOn += strip.blackout ? 1U : 0U;
      out.shuffleOn += strip.shuffle ? 1U : 0U;
    }
  }
  return out;
}

void ControlBus::emitLocked(EventPayload payload, Origin origin) {
  Event event;
  event.seq = nextEventSeq_++;
  event.origin = origin;
  event.payload = std::move(payload);
  log_.push_back(event);
  while (log_.size() > config_.eventLog) {
    log_.pop_front();
  }
  const InsideGuard guard;
  for (const auto& [id, fn] : subscribers_) {
    (void)id;
    if (fn) {
      fn(event);
    }
  }
}

bool ControlBus::addStrip(const StripInfo& info, Origin origin) {
  if (tInsideBus) {
    return false;
  }
  const std::lock_guard lock(mutex_);
  if (info.id.empty() || findLocked(info.id) != nullptr) {
    return false;
  }
  StripInfo stored = info;
  if (stored.position == 0) {
    std::uint32_t highest = 0;
    for (const auto& strip : strips_) {
      highest = std::max(highest, strip.position);
    }
    stored.position = highest + 1;
  }
  strips_.push_back(stored);
  std::stable_sort(strips_.begin(), strips_.end(), [](const StripInfo& a, const StripInfo& b) {
    return a.position != b.position ? a.position < b.position : a.id < b.id;
  });
  emitLocked(StripAdded{stored.id, stored.position}, origin);
  return true;
}

bool ControlBus::removeStrip(const StripId& id, Origin origin) {
  if (tInsideBus) {
    return false;
  }
  const std::lock_guard lock(mutex_);
  const auto it = std::find_if(strips_.begin(), strips_.end(), [&](const StripInfo& s) { return s.id == id; });
  if (it == strips_.end()) {
    return false;
  }
  strips_.erase(it);
  emitLocked(StripRemoved{id}, origin);
  if (leader_.mode == Leader::Mode::Strip && leader_.strip == id) {
    leader_ = {};
    emitLocked(LeaderChanged{"none", {}}, origin);
  }
  return true;
}

bool ControlBus::updateStrip(const StripInfo& info) {
  if (tInsideBus) {
    return false;
  }
  const std::lock_guard lock(mutex_);
  for (auto& strip : strips_) {
    if (strip.id == info.id) {
      strip.followLeader = info.followLeader;
      strip.defaultQuantize = info.defaultQuantize;
      return true;
    }
  }
  return false;
}

std::vector<StripInfo> ControlBus::strips() const {
  const std::lock_guard lock(mutex_);
  return strips_;
}

std::optional<StripId> ControlBus::leaderStrip() const {
  const std::lock_guard lock(mutex_);
  if (leader_.mode == Leader::Mode::Strip) {
    return leader_.strip;
  }
  return std::nullopt;
}

std::optional<StripId> ControlBus::leaderClock() const {
  const std::lock_guard lock(mutex_);
  return leader_.mode == Leader::Mode::None ? std::nullopt : std::optional(leader_.strip);
}

bool ControlBus::argsValid(const Command& command) noexcept {
  const Args& a = command.args;
  switch (command.verb) {
  case Verb::Cue:
  case Verb::Set:
  case Verb::Tag:
  case Verb::SetLeader:
    return !a.text.empty();
  case Verb::Rate:
    return a.number >= 0.0 && a.number <= 5.0; // also rejects NaN
  case Verb::Blackout:
    return a.value.empty() || a.value == "alpha" || a.value == "black";
  case Verb::MasterReach:
    return a.text == "all" || a.text == "program";
  case Verb::MasterSide:
    return a.text == "any" || a.text == "a" || a.text == "b";
  case Verb::Crossfade:
    return a.number >= 0.0 && a.number <= 1.0; // also rejects NaN
  case Verb::Group:
    return parseGroup(a.text).has_value();
  case Verb::TempoScale:
    return a.number == 0.5 || a.number == 2.0;
  case Verb::Link:
    return a.number >= 0.0 && a.number <= kMaxLink && a.number == std::floor(a.number);
  case Verb::Follow:
    return !a.text.empty() && a.number >= 0.0 && a.number <= kMaxFollowOffsetBars && a.number == std::floor(a.number);
  default:
    return true;
  }
}

ControlBus::Resolved ControlBus::resolve(const Target& target, Verb verb, Origin origin) const {
  Resolved out;
  const auto sortedIds = [&](std::vector<const StripInfo*> picked) {
    std::sort(picked.begin(), picked.end(), [](const StripInfo* a, const StripInfo* b) {
      return a->position != b->position ? a->position < b->position : a->id < b->id;
    });
    for (const auto* strip : picked) {
      out.ids.push_back(strip->id);
    }
  };
  // Linked strips act as one, whoever sends the command (D34).
  const auto withLinks = [&](std::vector<const StripInfo*> picked) {
    if (origin != Origin::Auto && actsOnLink(verb)) {
      const std::size_t named = picked.size();
      for (const auto& strip : strips_) {
        const bool linked = strip.link != 0 && std::any_of(picked.begin(), picked.begin() + static_cast<std::ptrdiff_t>(named),
                                                           [&](const StripInfo* p) { return p->link == strip.link; });
        if (linked && std::find(picked.begin(), picked.end(), &strip) == picked.end()) {
          picked.push_back(&strip);
        }
      }
    }
    return picked;
  };
  const bool master = std::holds_alternative<TargetMaster>(target);
  // take_all means every strip unless the master sends it, which respects its reach; panic never does.
  const bool forceAll = (verb == Verb::TakeAll && !master) || (verb == Verb::Panic && master);

  if (master && !forceAll) {
    for (const auto& strip : strips_) { // already in position order
      if (masterReaches(strip)) {
        out.ids.push_back(strip.id);
      }
    }
    out.reason = out.ids.empty() ? Reason::NoTargets : Reason::None;
    return out;
  }

  if (forceAll || std::holds_alternative<TargetAll>(target)) {
    std::vector<const StripInfo*> all;
    for (const auto& strip : strips_) {
      all.push_back(&strip);
    }
    if (all.empty()) {
      out.reason = Reason::NoTargets;
    }
    sortedIds(std::move(all));
    return out;
  }
  if (const auto* one = std::get_if<TargetStrip>(&target)) {
    const StripInfo* strip = findLocked(one->id);
    if (strip == nullptr) {
      out.reason = Reason::UnknownStrip;
      return out;
    }
    sortedIds(withLinks({strip}));
    return out;
  }
  if (const auto* many = std::get_if<TargetStrips>(&target)) {
    if (many->ids.empty()) {
      out.reason = Reason::NoTargets;
      return out;
    }
    std::vector<const StripInfo*> picked;
    for (const auto& id : many->ids) {
      const StripInfo* strip = findLocked(id);
      if (strip == nullptr) {
        out.reason = Reason::UnknownStrip; // all or nothing: a partial selection is never applied
        return out;
      }
      if (std::find(picked.begin(), picked.end(), strip) == picked.end()) {
        picked.push_back(strip);
      }
    }
    sortedIds(withLinks(std::move(picked)));
    return out;
  }
  if (const auto* link = std::get_if<TargetLink>(&target)) {
    std::vector<const StripInfo*> picked;
    if (link->link != 0) {
      for (const auto& strip : strips_) {
        if (strip.link == link->link) {
          picked.push_back(&strip);
        }
      }
    }
    if (picked.empty()) {
      out.reason = Reason::UnknownLink;
      return out;
    }
    sortedIds(std::move(picked));
    return out;
  }
  // Leader.
  if (leader_.mode == Leader::Mode::Strip) {
    out.ids.push_back(leader_.strip);
  } else if (leader_.mode == Leader::Mode::Tap && (verb == Verb::Tap || verb == Verb::TempoScale)) {
    // The tap clock itself: no strip. The sink is called once with an empty id.
  } else {
    out.reason = Reason::NoLeader;
  }
  return out;
}

/// Whether `followers` may follow `leader`: it must exist, and nobody may end up following themselves.
Reason ControlBus::followAllowed(const StripId& leader, const std::vector<StripId>& followers) const {
  const StripInfo* next = findLocked(leader);
  if (next == nullptr) {
    return Reason::UnknownStrip;
  }
  // The bus never makes a cycle, but strips are added with whatever was saved: bound the walk.
  for (std::size_t hop = 0; next != nullptr && hop <= strips_.size(); ++hop) {
    if (std::find(followers.begin(), followers.end(), next->id) != followers.end()) {
      return Reason::InvalidArgs;
    }
    next = next->follow.empty() ? nullptr : findLocked(next->follow);
  }
  return Reason::None;
}

Result ControlBus::submit(const Command& command) {
  if (tInsideBus) {
    return rejected(Reason::Reentrant);
  }
  const std::lock_guard lock(mutex_);

  SeenWindow& seen = seen_[static_cast<std::size_t>(command.origin)];
  if (command.seq != 0) {
    const auto found = seen.results.find(command.seq);
    if (found != seen.results.end()) {
      return found->second; // an idempotent repeat: the first answer, nothing applied
    }
  }

  const auto remember = [&](const Result& result) {
    if (command.seq == 0) {
      return;
    }
    seen.results[command.seq] = result;
    seen.order.push_back(command.seq);
    while (seen.order.size() > config_.dedupeWindow) {
      seen.results.erase(seen.order.front());
      seen.order.pop_front();
    }
  };
  const auto fail = [&](Reason reason) {
    Result result = rejected(reason);
    remember(result);
    return result;
  };

  if (!argsValid(command)) {
    return fail(Reason::InvalidArgs);
  }

  Result result;
  result.outcome = Outcome::Accepted;

  if (command.verb == Verb::SetLeader) {
    Leader next;
    if (command.args.text == "tap") {
      next.mode = Leader::Mode::Tap;
    } else if (findLocked(command.args.text) != nullptr) {
      next.mode = Leader::Mode::Strip;
      next.strip = command.args.text;
    } else {
      return fail(Reason::UnknownStrip);
    }
    result.order = nextOrder_++;
    leader_ = next;
    emitLocked(LeaderChanged{next.mode == Leader::Mode::Tap ? "tap" : "strip", next.strip}, command.origin);
    remember(result);
    return result;
  }

  if (command.verb == Verb::MasterReach || command.verb == Verb::MasterSide) {
    if (command.verb == Verb::MasterReach) {
      reach_ = command.args.text == "program" ? MasterReach::Program : MasterReach::All;
    } else {
      side_ = parseGroup(command.args.text).value_or(CrossfadeGroup::None); // "any" is no group
    }
    result.order = nextOrder_++;
    emitLocked(MasterChanged{reach_, crossfade_, side_}, command.origin);
    remember(result);
    return result;
  }

  if (!namedPreset(command.verb, command.args).empty()) {
    // A preset by name belongs to no strip: the host's library gets it once, with an empty id, and resolves a toggle.
    result.order = nextOrder_++;
    AppliedCommand named;
    named.verb = command.verb;
    named.args = command.args;
    if (command.verb == Verb::Favourite) {
      named.args.toggle = command.args.toggle.value_or(Toggle::Toggle);
    }
    named.origin = command.origin;
    named.order = result.order;
    if (sink_) {
      const InsideGuard guard;
      sink_(StripId{}, named);
    }
    remember(result);
    return result;
  }

  // The crossfader reaches the strips in A and B; tempo_scale fixes the leader's grid. Neither uses the target.
  Resolved resolved;
  if (command.verb == Verb::Crossfade) {
    for (const auto& strip : strips_) {
      if (strip.group != CrossfadeGroup::None) {
        resolved.ids.push_back(strip.id);
      }
    }
  } else {
    resolved = resolve(command.verb == Verb::TempoScale ? Target{TargetLeader{}} : command.target, command.verb,
                       command.origin);
  }
  if (resolved.reason != Reason::None) {
    return fail(resolved.reason);
  }

  if (command.verb == Verb::Follow && command.args.text != "none") {
    const Reason reason = followAllowed(command.args.text, resolved.ids);
    if (reason != Reason::None) {
      return fail(reason);
    }
  }

  BoundaryToken token;
  if (command.verb == Verb::Take || command.verb == Verb::TakeAll) {
    // One clock decides for the whole group: the leader's when a member follows it,
    // otherwise the first member's. One token then goes to every member.
    StripId anchor = resolved.ids.front();
    if (leader_.mode != Leader::Mode::None) {
      for (const auto& id : resolved.ids) {
        const StripInfo* strip = findLocked(id);
        if (strip != nullptr && strip->followLeader) {
          anchor = leader_.strip; // empty for the tap clock
          break;
        }
      }
    }
    // The leader supplies the grid only. How the take is quantized is the target's
    // own setting (the first member's, for a group).
    const StripInfo* firstMember = findLocked(resolved.ids.front());
    const Quantize q =
        command.args.quantize.value_or(firstMember != nullptr ? firstMember->defaultQuantize : Quantize::Bar);
    const auto when = boundaryFn_ ? boundaryFn_(q, anchor) : std::nullopt;
    if (!when) {
      return fail(Reason::NoClock);
    }
    token.id = nextBoundaryId_++;
    token.quantize = q;
    token.videoNs = *when;
    result.outcome = Outcome::Queued;
    result.boundary = token;
  }

  result.order = nextOrder_++;
  result.targets = resolved.ids;

  AppliedCommand applied;
  applied.verb = command.verb;
  applied.args = command.args;
  if (isToggle(command.verb)) {
    // One decision for the whole group: off only when every member is on. A mixed set never swaps (docs/07).
    const Toggle asked = command.args.toggle.value_or(Toggle::Toggle);
    bool on = asked == Toggle::On;
    if (asked == Toggle::Toggle) {
      on = !std::all_of(resolved.ids.begin(), resolved.ids.end(),
                        [&](const StripId& id) { return toggleOf(*findLocked(id), command.verb); });
    }
    applied.args.toggle = on ? Toggle::On : Toggle::Off;
    for (const auto& id : resolved.ids) {
      toggleOf(*findLocked(id), command.verb) = on;
    }
  }
  for (const auto& id : resolved.ids) {
    StripInfo& strip = *findLocked(id);
    strip.lastOrder = result.order;
    if (command.verb == Verb::Panic) {
      strip.hold = true;
    } else if (command.verb == Verb::Group) {
      strip.group = *parseGroup(command.args.text);
    } else if (command.verb == Verb::Link) {
      strip.link = static_cast<std::uint32_t>(command.args.number);
    } else if (command.verb == Verb::Follow) {
      strip.follow = command.args.text == "none" ? StripId{} : command.args.text;
      strip.followOffsetBars = strip.follow.empty() ? 0 : static_cast<std::uint32_t>(command.args.number);
    }
  }
  if (command.verb == Verb::Crossfade) {
    crossfade_ = command.args.number;
    emitLocked(MasterChanged{reach_, crossfade_, side_}, command.origin);
  }
  applied.origin = command.origin;
  applied.order = result.order;
  applied.boundary = token;
  applied.memberCount = static_cast<std::uint32_t>(std::max<std::size_t>(resolved.ids.size(), 1));

  {
    const InsideGuard guard;
    if (resolved.ids.empty() && command.verb != Verb::Crossfade) {
      if (sink_) {
        sink_(StripId{}, applied); // the tap leader's own clock
      }
    }
    for (const auto& id : resolved.ids) {
      if (sink_) {
        sink_(id, applied);
      }
    }
  }
  if (token.valid()) {
    for (const auto& id : resolved.ids) {
      emitLocked(TakeArmed{id, token}, command.origin);
    }
  }

  remember(result);
  return result;
}

void ControlBus::report(EventPayload payload, Origin origin) {
  if (tInsideBus) {
    return; // a sink or subscriber reporting from inside the bus would deadlock; queue it on its own thread instead
  }
  const std::lock_guard lock(mutex_);
  emitLocked(std::move(payload), origin);
}

std::uint64_t ControlBus::subscribe(EventFn fn) {
  const std::lock_guard lock(mutex_);
  const std::uint64_t id = nextSubscription_++;
  subscribers_.emplace_back(id, std::move(fn));
  return id;
}

void ControlBus::unsubscribe(std::uint64_t id) {
  const std::lock_guard lock(mutex_);
  subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
                                    [&](const auto& entry) { return entry.first == id; }),
                     subscribers_.end());
}

std::vector<Event> ControlBus::drainLog() {
  const std::lock_guard lock(mutex_);
  std::vector<Event> out(log_.begin(), log_.end());
  log_.clear();
  return out;
}

} // namespace milkdobs::core
