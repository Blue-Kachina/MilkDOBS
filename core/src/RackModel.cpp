// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/RackModel.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace milkdobs::core {

namespace {

std::string numberText(double value) {
  char text[32] = {};
  const auto end = std::to_chars(text, text + sizeof(text), value).ptr;
  return std::string(text, end);
}

} // namespace

std::vector<Command> rackCommands(RackAction action, const Target& target, const RackValue& value) {
  std::vector<Command> out;
  const auto add = [&](Verb verb, const Target& to, std::optional<Toggle> toggle = std::nullopt) {
    Command command;
    command.verb = verb;
    command.target = to;
    command.args.toggle = toggle;
    command.origin = Origin::Dock;
    out.push_back(std::move(command));
  };
  const auto with = [&](Verb verb, const Target& to, std::string text, double number) {
    add(verb, to);
    out.back().args.text = std::move(text);
    out.back().args.number = number;
  };
  const auto set = [&](std::string key, std::string text, double number = 0.0) {
    with(Verb::Set, target, std::move(key), number);
    out.back().args.value = std::move(text);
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
    case RackAction::Cancel:
      add(Verb::Cancel, target);
      break;
    case RackAction::HalfTempo:
      with(Verb::TempoScale, TargetLeader{}, {}, 0.5);
      break;
    case RackAction::DoubleTempo:
      with(Verb::TempoScale, TargetLeader{}, {}, 2.0);
      break;
    case RackAction::Quantize:
      set("quantize", value.text);
      break;
    case RackAction::ReachAll:
      with(Verb::MasterReach, target, "all", 0.0);
      break;
    case RackAction::ReachOnAir:
      with(Verb::MasterReach, target, "program", 0.0);
      break;
    case RackAction::ReachSide:
      with(Verb::MasterSide, target, value.text, 0.0);
      break;
    case RackAction::Crossfade:
      with(Verb::Crossfade, target, {}, value.number);
      break;
    case RackAction::Fade:
      set("fade", numberText(value.number), value.number);
      break;
    case RackAction::Macro:
      if (value.index >= 1 && value.index <= 8) {
        set("macro_" + std::to_string(value.index), numberText(value.number), value.number);
      }
      break;
    case RackAction::Group:
      with(Verb::Group, target, value.text, 0.0);
      break;
    case RackAction::Leader:
      with(Verb::SetLeader, target, value.text, 0.0);
      break;
    case RackAction::Link:
      with(Verb::Link, target, {}, value.number);
      break;
    case RackAction::Follow:
      with(Verb::Follow, target, value.text.empty() ? "none" : value.text, value.number);
      break;
    case RackAction::Rate:
      with(Verb::Rate, target, {}, value.number);
      break;
    case RackAction::AutoMode:
      set("auto_mode", value.text);
      break;
    case RackAction::AudioInput:
      set("audio_source_uuid", value.text);
      break;
    case RackAction::IgnoreMaster:
      add(Verb::IgnoreMaster, target, Toggle::Toggle);
      break;
    case RackAction::Favourite:
      add(Verb::Favourite, target, value.number != 0.0 ? Toggle::On : Toggle::Off);
      break;
    case RackAction::FilterText:
      set("filter_text", value.text);
      break;
    case RackAction::FilterShow:
      set("filter_show", value.text);
      break;
    case RackAction::FilterTag:
      set("tag_filter", value.text);
      break;
    case RackAction::FilterClear:
      set("filter_text", {});
      set("filter_show", "all");
      set("tag_filter", {});
      break;
    case RackAction::IntervalBars:
      set("interval_bars", numberText(value.number), value.number);
      break;
    case RackAction::IntervalSeconds:
      set("interval_seconds", numberText(value.number), value.number);
      break;
    case RackAction::TextureInput:
      set("texture_source_uuid", value.text);
      break;
    case RackAction::MacroDrift:
      set("macro_drift", numberText(value.number), value.number);
      break;
    case RackAction::MacroDriftEvery:
      set("macro_drift_every", value.text);
      break;
  }
  return out;
}

bool actsOnLink(RackAction action) noexcept {
  switch (action) {
    case RackAction::Prev:
    case RackAction::Next:
    case RackAction::Random:
    case RackAction::Back:
    case RackAction::Take:
    case RackAction::Cut:
    case RackAction::Hold:
    case RackAction::Blackout:
    case RackAction::Cancel:
      return true;
    default:
      return false;
  }
}

StripSnapshot::Tally tallyOf(bool active, bool showing) noexcept {
  return active    ? StripSnapshot::Tally::Program
         : showing ? StripSnapshot::Tally::Preview
                   : StripSnapshot::Tally::None;
}

std::string presetTitle(std::string_view idOrPath) {
  const auto slash = idOrPath.find_last_of("/\\");
  std::string_view name = slash == std::string_view::npos ? idOrPath : idOrPath.substr(slash + 1);
  for (const std::string_view extension :
       {".milk", ".milk2", ".milkdawp", ".milkdobs"}) { // names may contain dots of their own
    if (name.size() > extension.size() &&
        name.substr(name.size() - extension.size()) == extension) {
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

std::optional<Quantize> commonQuantize(const std::vector<StripInfo>& strips,
                                       MasterReach reach,
                                       CrossfadeGroup side) noexcept {
  std::optional<Quantize> common;
  for (const auto& strip : strips) {
    if (strip.ignoreMaster || (reach == MasterReach::Program && !strip.onProgram) || !belongsToSide(strip.group, side)) {
      continue;
    }
    if (common && *common != strip.defaultQuantize) {
      return std::nullopt;
    }
    common = strip.defaultQuantize;
  }
  return common;
}

// --- Rows ---------------------------------------------------------------------

std::uint32_t rackColumns(std::uint32_t widthPx) noexcept {
  return std::max(1U, widthPx / kMinColumnWidth);
}

int thumbnailRate(int setting, std::uint32_t visibleThumbnails) noexcept {
  const int rate = std::clamp(setting, kMinThumbnailFps, kMaxThumbnailFps);
  if (visibleThumbnails <= kFullRateThumbnails) {
    return rate;
  }
  const auto shared = static_cast<std::uint32_t>(rate) * kFullRateThumbnails / visibleThumbnails;
  return std::max(kMinThumbnailFps, static_cast<int>(shared));
}

namespace {

bool before(const StripInfo& a, const StripInfo& b) noexcept {
  return a.position != b.position ? a.position < b.position : a.id < b.id;
}

RackRow rowOf(const RackStrip& strip, bool removed) {
  const StripInfo& info = strip.info;
  const StripSnapshot& s = strip.snapshot;
  RackRow row;
  row.id = info.id;
  row.position = info.position;
  row.removed = removed;
  row.name = s.name;
  row.tally = removed ? StripSnapshot::Tally::None : s.tally;
  // The bus's record is newer than the snapshot for everything it owns.
  row.group = info.group;
  row.link = info.link;
  row.follows = info.follow;
  row.followOffsetBars = info.followOffsetBars;
  row.hold = info.hold;
  row.blackout = info.blackout;
  row.shuffle = info.shuffle;
  row.ignoreMaster = info.ignoreMaster;
  row.quantize = info.defaultQuantize;
  row.livePreset = s.livePreset;
  row.rating = s.liveRating;
  row.favourite = s.liveFavourite;
  row.cuePreset = s.cuePreset;
  row.cueByHand = s.cueByHand;
  row.armedBoundaryNs = s.armedBoundaryNs;
  row.mode = info.hold ? ModeLabel::Hold : static_cast<ModeLabel>(static_cast<int>(s.mode) + 1);
  row.failed = strip.failed;
  row.statusText = strip.statusText;
  row.audioLevel = s.audioLevel;
  row.fade = s.fade;
  row.macros = s.macros;
  row.macroDefaults = s.macroDefaults;
  for (std::size_t i = 0; i < row.macroNames.size(); ++i) {
    row.macroNames[i] = s.macroNames[i];
  }
  row.filterText = s.filterText;
  row.filterTag = s.filterTag;
  row.filterShow = static_cast<LibraryTab>(s.filterShow);
  row.filterOn = s.filterOn;
  row.filterPending = s.filterPending;
  row.presets = s.presets;
  row.matches = s.matches;
  if (removed) {
    row.cueLabel = CueLabel::Removed;
  } else if (strip.failed) {
    row.cueLabel = CueLabel::SourceProblem;
  } else {
    switch (s.cueState) {
      case CueStateKind::Empty:
        row.cueLabel = CueLabel::Empty;
        break;
      case CueStateKind::Preparing:
        row.cueLabel = s.armed ? CueLabel::ArmedWaiting : CueLabel::Preparing;
        break;
      case CueStateKind::Ready:
        row.cueLabel = s.armed ? CueLabel::Armed : CueLabel::Ready;
        break;
      case CueStateKind::Armed:
        row.cueLabel = CueLabel::Armed;
        break;
      case CueStateKind::Failed:
        row.cueLabel = CueLabel::Failed;
        break;
    }
  }
  row.takeEnabled = !removed && !strip.failed && s.cueState != CueStateKind::Empty &&
                    s.cueState != CueStateKind::Failed;
  return row;
}

} // namespace

void RackList::update(std::vector<RackStrip> strips, std::int64_t nowNs) {
  std::sort(strips.begin(), strips.end(), [](const RackStrip& a, const RackStrip& b) {
    return before(a.info, b.info);
  });
  std::set<StripId> present;
  for (const auto& strip : strips) {
    present.insert(strip.info.id);
  }
  std::erase_if(ghosts_, [&](const Ghost& g) {
    return g.untilNs <= nowNs || present.contains(g.strip.info.id);
  });
  for (auto& old : strips_) {
    if (!present.contains(old.info.id)) {
      selected_.erase(old.info.id);
      if (open_ == old.info.id) {
        open_.reset();
      }
      if (anchor_ == old.info.id) {
        anchor_.reset();
      }
      ghosts_.push_back(Ghost{std::move(old), nowNs + kGhostNs});
    }
  }
  strips_ = std::move(strips);
  nowNs_ = nowNs;
  for (const auto& strip : strips_) {
    if (!inReach(strip.info)) {
      selected_.erase(strip.info.id);
    }
  }
  std::erase_if(cueSince_, [&](const auto& entry) { return !present.contains(entry.first); });
  std::erase_if(cueWaits_, [&](const StripId& id) { return !present.contains(id); });
  for (const auto& strip : strips_) {
    const StripId& id = strip.info.id;
    const StripSnapshot& s = strip.snapshot;
    if (strip.failed || s.cueState == CueStateKind::Empty || s.cueState == CueStateKind::Failed) {
      cueSince_.erase(id);
      cueWaits_.erase(id);
    } else if (!s.cueByHand || s.armed || s.cueState == CueStateKind::Armed) {
      cueSince_.erase(id); // not waiting now, but one that did stays shown until it is gone
    } else if (nowNs - cueSince_.try_emplace(id, nowNs).first->second >= kCueSettleNs) {
      cueWaits_.insert(id);
    }
  }
}

void RackList::reset() {
  strips_.clear();
  ghosts_.clear();
  selected_.clear();
  noCuePreview_.clear();
  cueSince_.clear();
  cueWaits_.clear();
  open_.reset();
  anchor_.reset();
}

const RackStrip* RackList::find(const StripId& id) const {
  const auto it = std::find_if(
      strips_.begin(), strips_.end(), [&](const RackStrip& s) { return s.info.id == id; });
  return it == strips_.end() ? nullptr : &*it;
}

bool RackList::shows(const RackStrip& strip) const noexcept {
  if (!inReach(strip.info)) {
    return false;
  }
  switch (filter_) {
    case ViewFilter::All:
      break;
    case ViewFilter::Program:
      return strip.snapshot.tally == StripSnapshot::Tally::Program;
    case ViewFilter::ProgramOrPreview:
      return strip.snapshot.tally == StripSnapshot::Tally::Program || strip.inPreviewScene;
    case ViewFilter::Showing:
      return strip.snapshot.tally != StripSnapshot::Tally::None;
  }
  return true;
}

std::vector<std::pair<const RackStrip*, bool>> RackList::ordered(std::int64_t nowNs) const {
  std::vector<std::pair<const RackStrip*, bool>> out;
  for (const auto& strip : strips_) {
    if (shows(strip)) {
      out.emplace_back(&strip, false);
    }
  }
  for (const auto& ghost : ghosts_) {
    if (ghost.untilNs > nowNs && shows(ghost.strip)) {
      out.emplace_back(&ghost.strip, true);
    }
  }
  std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) {
    if (programFirst_) {
      const bool onA = a.first->snapshot.tally == StripSnapshot::Tally::Program;
      const bool onB = b.first->snapshot.tally == StripSnapshot::Tally::Program;
      if (onA != onB) {
        return onA;
      }
    }
    return before(a.first->info, b.first->info);
  });
  return out;
}

void RackList::click(const StripId& id, SelectMode mode) {
  if (find(id) == nullptr) {
    return;
  }
  if (mode == SelectMode::Range && anchor_) {
    const auto rows = ordered(nowNs_);
    const auto at = [&](const StripId& wanted) {
      return std::find_if(rows.begin(), rows.end(), [&](const auto& row) {
        return !row.second && row.first->info.id == wanted;
      });
    };
    auto from = at(*anchor_);
    auto to = at(id);
    if (from != rows.end() && to != rows.end()) {
      if (to < from) {
        std::swap(from, to);
      }
      selected_.clear();
      for (auto it = from; it <= to; ++it) {
        if (!it->second) {
          selected_.insert(it->first->info.id);
        }
      }
      return; // the anchor stays: a second shift-click moves the other end
    }
  }
  anchor_ = id;
  if (mode == SelectMode::Toggle) {
    if (selected_.erase(id) == 0) {
      selected_.insert(id);
    }
    return;
  }
  if (mode != SelectMode::Add) {
    selected_.clear();
  }
  selected_.insert(id);
}

bool RackList::selectPosition(std::uint32_t position, bool add) {
  for (const auto& strip : strips_) {
    if (strip.info.position == position) {
      click(strip.info.id, add ? SelectMode::Add : SelectMode::Replace);
      return true;
    }
  }
  return false;
}

void RackList::clearSelection() {
  selected_.clear();
  anchor_.reset();
}

void RackList::toggleOpen(const StripId& id) {
  if (open_ == id || find(id) == nullptr) {
    open_.reset();
  } else {
    open_ = id;
  }
}

void RackList::setCuePreview(const StripId& id, bool on) {
  if (on) {
    noCuePreview_.erase(id);
  } else {
    noCuePreview_.insert(id);
  }
}

RackView RackList::view(std::int64_t nowNs) const {
  RackView out;
  out.strips = static_cast<std::uint32_t>(strips_.size());
  const auto rows = ordered(nowNs);
  for (const auto& entry : rows) {
    out.visible += entry.second ? 0 : 1;
  }
  out.compact = out.visible >= kCompactRows;
  for (const auto& [strip, removed] : rows) {
    RackRow row = rowOf(*strip, removed);
    for (const auto& other : strips_) {
      if (!row.follows.empty() && other.info.id == row.follows) {
        row.followsPosition = other.info.position;
      }
    }
    if (!removed) {
      row.selected = selected_.contains(row.id);
      row.open = open_ == row.id;
      row.thumbnail = !out.compact || row.open;
      row.cuePreviewOff = noCuePreview_.contains(row.id);
      row.cueWaits = cueWaits_.contains(row.id);
      row.cuePreview = row.open && row.cueWaits && !row.cuePreviewOff;
      out.thumbnails += row.thumbnail ? 1 : 0;
    }
    out.rows.push_back(std::move(row));
  }
  out.thumbnailFps = thumbnailRate(thumbnailSetting_, out.thumbnails);
  return out;
}

std::vector<StripId> RackList::selection() const {
  std::vector<StripId> out;
  for (const auto& strip : strips_) {
    if (selected_.contains(strip.info.id)) {
      out.push_back(strip.info.id);
    }
  }
  return out;
}

Target RackList::rowTarget(const StripId& id, RackAction action) const {
  const RackStrip* strip = find(id);
  if (strip != nullptr && strip->info.link != 0 && actsOnLink(action)) {
    return TargetLink{strip->info.link};
  }
  return TargetStrip{id};
}

std::optional<Target> RackList::selectionTarget(RackAction action) const {
  std::set<std::uint32_t> links;
  for (const auto& strip : strips_) {
    if (actsOnLink(action) && strip.info.link != 0 && selected_.contains(strip.info.id)) {
      links.insert(strip.info.link);
    }
  }
  TargetStrips target;
  for (const auto& strip : strips_) {
    if (selected_.contains(strip.info.id) || links.contains(strip.info.link)) {
      target.ids.push_back(strip.info.id);
    }
  }
  if (target.ids.empty()) {
    return std::nullopt;
  }
  return Target{std::move(target)};
}

std::uint32_t RackList::freePosition(std::int64_t nowNs) const {
  std::set<std::uint32_t> held;
  for (const auto& strip : strips_) {
    held.insert(strip.info.position);
  }
  for (const auto& ghost : ghosts_) {
    if (ghost.untilNs > nowNs) {
      held.insert(ghost.strip.info.position);
    }
  }
  std::uint32_t position = 1;
  while (held.contains(position)) {
    ++position;
  }
  return position;
}

// --- Follow -------------------------------------------------------------------

void FollowPlanner::sourceChanged(const std::vector<StripInfo>& strips,
                                  const StripId& source,
                                  const std::string& preset,
                                  std::optional<std::uint64_t> bar) {
  // A follower's own change: the copy it was waiting for has landed, and the next one may use its
  // CUE deck.
  if (const auto own = waiting_.find(source); own != waiting_.end() && !own->second.empty()) {
    const Step& head = own->second.front();
    if (head.taken && head.preset == preset) {
      own->second.pop_front();
    }
  }
  for (const auto& strip : strips) {
    if (strip.follow != source || source.empty() || strip.hold) {
      continue;
    }
    auto& queue = waiting_[strip.id];
    if (strip.followOffsetBars == 0) {
      queue.clear(); // only the newest matters
    }
    Step step;
    step.source = source;
    step.preset = preset;
    step.changedBar = bar;
    step.offsetBars = strip.followOffsetBars;
    step.dueBar = bar.value_or(0) + strip.followOffsetBars;
    queue.push_back(std::move(step));
  }
}

std::vector<Command> FollowPlanner::due(const std::vector<StripInfo>& strips,
                                        std::optional<std::uint64_t> bar) {
  std::vector<Command> out;
  const auto send = [&](const StripId& follower, Verb verb) -> Command& {
    Command command;
    command.verb = verb;
    command.target = TargetStrip{follower};
    command.origin = Origin::Auto;
    out.push_back(std::move(command));
    return out.back();
  };
  for (auto it = waiting_.begin(); it != waiting_.end();) {
    const auto strip = std::find_if(
        strips.begin(), strips.end(), [&](const StripInfo& s) { return s.id == it->first; });
    auto& queue = it->second;
    if (strip == strips.end() || strip->hold ||
        (!queue.empty() && strip->follow != queue.front().source)) {
      it = waiting_.erase(it);
      continue;
    }
    while (!queue.empty()) {
      Step& step = queue.front();
      if (step.taken) {
        // Normally popped when the follower's own change arrives. A cue sent before then would
        // replace the one that is armed, so without that word wait a whole bar past the boundary.
        if (bar && step.takenBar && *bar >= *step.takenBar && *bar <= *step.takenBar + 1) {
          break;
        }
        queue.pop_front();
        continue;
      }
      if (!step.cued) {
        send(it->first, Verb::Cue).args.text = step.preset;
        step.cued = true;
      }
      // No bars, or a clock that started again: there is nothing to wait for.
      const bool noGrid = !bar || !step.changedBar || *bar < *step.changedBar;
      if (noGrid || *bar + 1 >= step.dueBar) {
        const bool atOnce = noGrid || (step.offsetBars == 0 && *bar >= step.dueBar);
        send(it->first, Verb::Take).args.quantize = atOnce ? Quantize::Now : Quantize::Bar;
        step.taken = true;
        step.takenBar = atOnce ? std::nullopt : bar;
      }
      break;
    }
    it = queue.empty() ? waiting_.erase(it) : std::next(it);
  }
  return out;
}

void FollowPlanner::clear() {
  waiting_.clear();
}

std::size_t FollowPlanner::pending() const noexcept {
  std::size_t count = 0;
  for (const auto& [follower, queue] : waiting_) {
    count += static_cast<std::size_t>(
        std::count_if(queue.begin(), queue.end(), [](const Step& step) { return !step.taken; }));
  }
  return count;
}

} // namespace milkdobs::core
