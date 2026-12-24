// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine Director / TransitionExecutor@9941b15 (docs/03).

#include "milkdobs/core/StripDirector.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

#include "milkdobs/core/LibraryModel.h"
#include "milkdobs/core/MusicVariables.h"

namespace milkdobs::core {

namespace {

constexpr std::array<std::pair<AutoMode, std::string_view>, 5> kModeNames{{
    {AutoMode::Manual, "manual"},
    {AutoMode::Timed, "timed"},
    {AutoMode::Beat, "beat"},
    {AutoMode::Hybrid, "hybrid"},
    {AutoMode::Energy, "energy"},
}};

constexpr std::int64_t kNever = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kAutoRetryNs = 5'000'000'000LL; // nothing to pick, or the auto cue failed
constexpr std::int64_t kNoClockCooldownNs = 4'000'000'000LL;
constexpr std::uint64_t kLocalTokenBit = 1ULL << 63; // never collides with the bus's ids

std::int64_t secondsToNs(double seconds) noexcept {
  return static_cast<std::int64_t>(std::llround(seconds * 1.0e9));
}

template <std::size_t N> void copyText(char (&dst)[N], const std::string& src) noexcept {
  const std::size_t n = std::min(src.size(), N - 1);
  std::memcpy(dst, src.data(), n);
  dst[n] = '\0';
}

bool parseBool(const std::string& text, bool fallback) noexcept {
  if (text == "true" || text == "1" || text == "on") {
    return true;
  }
  if (text == "false" || text == "0" || text == "off") {
    return false;
  }
  return fallback;
}

double numberOf(const Args& args) noexcept {
  if (args.value.empty()) {
    return args.number;
  }
  char* end = nullptr;
  const double parsed = std::strtod(args.value.c_str(), &end);
  return end != args.value.c_str() ? parsed : args.number;
}

} // namespace

std::string_view autoModeName(AutoMode mode) noexcept {
  for (const auto& [value, name] : kModeNames) {
    if (value == mode) {
      return name;
    }
  }
  return "hybrid";
}

std::optional<AutoMode> parseAutoMode(std::string_view name) noexcept {
  for (const auto& [value, text] : kModeNames) {
    if (text == name) {
      return value;
    }
  }
  return std::nullopt;
}

std::string_view savedCueKindName(SavedCue::Kind kind) noexcept {
  switch (kind) {
  case SavedCue::Kind::Cue:
    return "cue";
  case SavedCue::Kind::Auto:
    return "auto";
  case SavedCue::Kind::Parked:
    return "parked";
  case SavedCue::Kind::None:
    break;
  }
  return "unset";
}

SavedCue::Kind parseSavedCueKind(std::string_view name, AutoMode autoMode) noexcept {
  for (const auto kind : {SavedCue::Kind::Cue, SavedCue::Kind::Auto, SavedCue::Kind::Parked}) {
    if (savedCueKindName(kind) == name) {
      return kind;
    }
  }
  return autoMode == AutoMode::Manual ? SavedCue::Kind::Cue : SavedCue::Kind::Auto;
}

StripDirector::StripDirector(StripId id, DirectorConfig config, ActionFn action, EventFn event, PickFn pick)
    : id_(std::move(id)), config_(config), actionFn_(std::move(action)), eventFn_(std::move(event)),
      pickFn_(std::move(pick)), rng_(config.seed ^ 0x9E3779B97F4A7C15ULL) {}

void StripDirector::setConfig(const DirectorConfig& config) {
  config_ = config;
  autoTargetSet_ = false;
}

void StripDirector::filterChanged(const std::function<bool(const std::string&)>& matches) {
  if (!autoCandidate_.empty() && !matches(autoCandidate_)) {
    autoCandidate_.clear();
  }
  autoPickRetryNs_ = 0;
  autoStarved_ = false;
  if (cue_.state == Cue::State::Empty || !cue_.fromAuto || matches(cue_.preset) ||
      (armed_.active && armed_.origin != Origin::Auto)) {
    return;
  }
  disarm();
  clearCue(Origin::Auto, true);
}

// --- output helpers ---------------------------------------------------------

void StripDirector::report(EventPayload payload, Origin origin) const {
  if (eventFn_) {
    eventFn_(std::move(payload), origin);
  }
}

void StripDirector::act(const DirectorAction& action) const {
  if (actionFn_) {
    actionFn_(action);
  }
}

void StripDirector::status(const char* statusText, const std::string& text, Origin origin) const {
  report(StatusEvent{id_, statusText, text}, origin);
}

void StripDirector::emitCueState(CueStateKind kind, const std::string& reason, Origin origin) const {
  report(CueState{id_, kind, cue_.elapsedMs, reason}, origin);
}

CueStateKind StripDirector::cueState() const noexcept {
  switch (cue_.state) {
  case Cue::State::Empty:
    return CueStateKind::Empty;
  case Cue::State::Preparing:
    return CueStateKind::Preparing;
  case Cue::State::Ready:
    return armed_.active ? CueStateKind::Armed : CueStateKind::Ready;
  case Cue::State::Failed:
    return CueStateKind::Failed;
  }
  return CueStateKind::Empty;
}

// --- cue and arm ------------------------------------------------------------

void StripDirector::startCue(const std::string& preset, Origin origin, bool fromAuto) {
  cue_ = Cue{};
  cue_.preset = preset;
  cue_.state = Cue::State::Preparing;
  cue_.requestedNs = lastFrameNs_;
  cue_.fromAuto = fromAuto;
  cue_.byHand = !fromAuto && origin != Origin::Auto;
  DirectorAction a;
  a.kind = DirectorAction::Kind::PrepareCue;
  a.preset = preset;
  act(a);
  emitCueState(CueStateKind::Preparing, {}, origin);
}

void StripDirector::clearCue(Origin origin, bool emitState) {
  if (cue_.state == Cue::State::Empty) {
    return;
  }
  DirectorAction a;
  a.kind = DirectorAction::Kind::CancelCue;
  act(a);
  cue_ = Cue{};
  if (emitState) {
    emitCueState(CueStateKind::Empty, "cancelled", origin);
  }
}

void StripDirector::armTake(const BoundaryToken& token, bool hardCut, std::optional<bool> blendOverride,
                            Origin origin) {
  armed_ = Arm{};
  armed_.active = true;
  armed_.token = token;
  armed_.hardCut = hardCut;
  armed_.blendOverride = blendOverride;
  armed_.origin = origin;
  report(TakeArmed{id_, token}, origin);
  if (cue_.state == Cue::State::Ready) {
    emitCueState(CueStateKind::Armed, {}, origin);
  }
}

void StripDirector::disarm() {
  if (!armed_.active) {
    return;
  }
  const Origin origin = armed_.origin;
  armed_ = Arm{};
  if (cue_.state == Cue::State::Ready) {
    emitCueState(CueStateKind::Ready, "disarmed", origin);
  }
}

void StripDirector::onCueReady(float loadMs) {
  if (cue_.state != Cue::State::Preparing) {
    return; // stale: cancelled, replaced or already reported
  }
  cue_.state = Cue::State::Ready;
  const std::int64_t waited = std::max<std::int64_t>(lastFrameNs_ - cue_.requestedNs, 0);
  cue_.elapsedMs = static_cast<std::uint32_t>(waited / 1'000'000);
  compileTimes_.record(cue_.preset, loadMs);
  emitCueState(armed_.active ? CueStateKind::Armed : CueStateKind::Ready, {}, Origin::Auto);
}

void StripDirector::onCueFailed(const std::string& reason) {
  if (cue_.state != Cue::State::Preparing) {
    return;
  }
  cue_.state = Cue::State::Failed;
  emitCueState(CueStateKind::Failed, reason, Origin::Auto);
}

SavedCue StripDirector::savedCue() const {
  if (cue_.state == Cue::State::Preparing || cue_.state == Cue::State::Ready) {
    return {cue_.fromAuto ? SavedCue::Kind::Auto : SavedCue::Kind::Cue, cue_.preset};
  }
  if (!previous_.empty() && previous_ != live_) {
    return {SavedCue::Kind::Parked, previous_};
  }
  return {};
}

void StripDirector::restoreCue(const SavedCue& saved, std::int64_t nowNs) {
  if (saved.kind == SavedCue::Kind::None || saved.preset.empty()) {
    return;
  }
  if (saved.kind == SavedCue::Kind::Parked) {
    if (previous_.empty()) {
      previous_ = saved.preset;
    }
    return;
  }
  if (cue_.state != Cue::State::Empty) {
    return; // the operator was faster
  }
  lastFrameNs_ = std::max(lastFrameNs_, nowNs); // the preparation time is counted from here
  startCue(saved.preset, Origin::Auto, saved.kind == SavedCue::Kind::Auto);
  cue_.byHand = saved.kind == SavedCue::Kind::Cue; // it was waiting for its take when OBS closed
}

// --- commands ---------------------------------------------------------------

void StripDirector::apply(const AppliedCommand& applied) {
  const Origin origin = applied.origin;
  const Args& args = applied.args;
  switch (applied.verb) {
  case Verb::Cue:
    startCue(args.text, origin, false);
    break;
  case Verb::CueNext:
  case Verb::CuePrev:
  case Verb::CueRandom: {
    const PickKind kind = applied.verb == Verb::CueNext   ? PickKind::Next
                          : applied.verb == Verb::CuePrev ? PickKind::Previous
                                                          : PickKind::Random;
    const auto picked = pickFn_ ? pickFn_(kind, args.text) : std::nullopt;
    if (!picked) {
      status("no_preset", "nothing matches", origin);
    } else {
      startCue(*picked, origin, false);
    }
    break;
  }
  case Verb::Take:
  case Verb::TakeAll: {
    if (cue_.state == Cue::State::Empty) {
      if (applied.verb == Verb::Take) {
        status("no_cue", "take without a cue", origin);
      }
      break;
    }
    if (cue_.state == Cue::State::Failed) {
      status("cue_failed", cue_.preset, origin);
      break;
    }
    if (armed_.active && applied.verb == Verb::Take) {
      // "Fire now if already armed" (docs/07): the next frame, once READY.
      armed_.fireNow = true;
      armed_.origin = origin;
      if (args.blend) {
        armed_.blendOverride = args.blend;
      }
      break;
    }
    if (!applied.boundary.valid()) {
      status("no_boundary", "take without a boundary", origin);
      break;
    }
    armTake(applied.boundary, false, args.blend, origin);
    break;
  }
  case Verb::Cut: {
    if (cue_.state == Cue::State::Empty) {
      status("no_cue", "cut without a cue", origin);
      break;
    }
    if (cue_.state == Cue::State::Failed) {
      status("cue_failed", cue_.preset, origin);
      break;
    }
    BoundaryToken token;
    token.id = kLocalTokenBit | nextLocalToken_++;
    token.quantize = Quantize::Now;
    token.videoNs = lastFrameNs_;
    armTake(token, true, std::nullopt, origin);
    break;
  }
  case Verb::Back: {
    if (previous_.empty()) {
      status("no_previous", "nothing parked", origin);
      break;
    }
    std::swap(live_, previous_);
    DirectorAction a;
    a.kind = DirectorAction::Kind::Back;
    a.preset = live_;
    act(a);
    report(PresetChanged{id_, live_}, origin);
    break;
  }
  case Verb::Cancel:
    disarm();
    clearCue(origin, true);
    break;
  case Verb::Hold: {
    const bool before = hold_;
    const Toggle t = args.toggle.value_or(Toggle::Toggle);
    hold_ = t == Toggle::Toggle ? !hold_ : t == Toggle::On;
    if (hold_ != before) {
      if (hold_ && armed_.active && armed_.origin == Origin::Auto) {
        disarm(); // an auto take that has not fired is paused with the rest of auto
      }
      autoTargetSet_ = false;
      lastFireNs_ = lastFrameNs_; // a released hold starts a fresh interval
      status("hold", hold_ ? "on" : "off", origin);
    }
    break;
  }
  case Verb::Blackout: {
    const Toggle t = args.toggle.value_or(Toggle::Toggle);
    const float target = t == Toggle::Toggle ? (blackoutTo_ > 0.5f ? 0.0f : 1.0f) : (t == Toggle::On ? 1.0f : 0.0f);
    blackoutBlack_ = args.value == "black";
    blackoutFrom_ = blackoutLevel_;
    blackoutTo_ = target;
    blackoutStartNs_ = lastFrameNs_;
    blackoutDurationNs_ = blendDurationNs(lastClock_);
    status("blackout", target > 0.5f ? "on" : "off", origin);
    break;
  }
  case Verb::Set:
    applySet(applied);
    break;
  case Verb::Rate: {
    DirectorAction a;
    a.kind = DirectorAction::Kind::RateLive;
    a.number = args.number;
    act(a);
    break;
  }
  case Verb::Tag: {
    DirectorAction a;
    a.kind = DirectorAction::Kind::TagLive;
    a.text = args.text;
    a.flag = args.toggle.value_or(Toggle::On) != Toggle::Off;
    act(a);
    break;
  }
  case Verb::Favourite: { // the bus has resolved a toggle
    DirectorAction a;
    a.kind = DirectorAction::Kind::FavouriteLive;
    a.flag = args.toggle.value_or(Toggle::On) != Toggle::Off;
    act(a);
    break;
  }
  case Verb::Panic:
    disarm();
    clearCue(origin, true);
    hold_ = true;
    autoTargetSet_ = false;
    blackoutFrom_ = blackoutLevel_; // a fade in progress stops where it is; what is live does not change
    blackoutTo_ = blackoutLevel_;
    status("panic", "cancelled cue and arm, hold on", origin);
    break;
  case Verb::Shuffle: {
    // The bus always sends an explicit value. "weighted" counts as on, and turning on what is on keeps it.
    const Toggle t = args.toggle.value_or(Toggle::Toggle);
    const bool on = t == Toggle::Toggle ? !config_.shuffling : t == Toggle::On;
    if (on != config_.shuffling) {
      DirectorAction a;
      a.kind = DirectorAction::Kind::ApplySetting;
      a.text = "selection";
      a.value = on ? "shuffle" : "sequential";
      act(a);
      config_.shuffling = on;
      status("shuffle", on ? "on" : "off", origin);
    }
    break;
  }
  case Verb::Crossfade:   // the compositor's business, not the schedule's
  case Verb::Group:       // kept by the bus
  case Verb::MasterReach: // handled by the bus
  case Verb::MasterSide:  // handled by the bus
  case Verb::Link:        // kept by the bus
  case Verb::IgnoreMaster: // kept by the bus
  case Verb::Follow:      // kept by the bus; FollowPlanner sends the copies
  case Verb::TempoScale:  // the strip's analysis owns the grid
    break;
  case Verb::Tap:       // M5: the clock leader owns tap
  case Verb::SetLeader: // handled by the bus; nothing for a strip to do
    break;
  }
}

void StripDirector::applySet(const AppliedCommand& applied) {
  const Args& args = applied.args;
  const std::string& key = args.text;
  bool ok = true;
  if (key == "auto_mode") {
    if (const auto m = parseAutoMode(args.value)) {
      config_.mode = *m;
      autoTargetSet_ = false;
    } else {
      ok = false;
    }
  } else if (key == "quantize") {
    if (const auto q = parseQuantize(args.value)) {
      config_.quantize = *q;
    } else {
      ok = false;
    }
  } else if (key == "interval_bars") {
    const double n = numberOf(args);
    ok = n >= 1.0 && n <= 64.0;
    if (ok) {
      config_.intervalBars = static_cast<std::uint32_t>(std::llround(n));
      autoTargetSet_ = false;
    }
  } else if (key == "interval_seconds") {
    const double n = numberOf(args);
    ok = n >= 1.0 && n <= 3600.0;
    if (ok) {
      config_.intervalSeconds = n;
      autoTargetSet_ = false;
    }
  } else if (key == "jitter_pct") {
    const double n = numberOf(args);
    ok = n >= 0.0 && n <= 100.0;
    if (ok) {
      config_.jitterPct = static_cast<std::uint32_t>(std::llround(n));
    }
  } else if (key == "take_style") {
    ok = args.value == "blend" || args.value == "cut";
    if (ok) {
      config_.takeBlend = args.value == "blend";
    }
  } else if (key == "blend_beats") {
    const double n = numberOf(args);
    ok = n >= 0.25 && n <= 64.0;
    if (ok) {
      config_.blendBeats = n;
    }
  } else if (key == "blend_seconds") {
    const double n = numberOf(args);
    ok = n >= 0.05 && n <= 60.0;
    if (ok) {
      config_.blendSeconds = n;
    }
  } else if (key == "blend_curve") {
    if (const auto c = parseTransition(args.value)) {
      config_.curve = *c;
    } else {
      ok = false;
    }
  } else if (key == "burn_continuity") {
    config_.burnContinuity = parseBool(args.value, config_.burnContinuity);
  } else if (key == "filter_show") {
    ok = parseLibraryTab(args.value).has_value();
  }
  // Every other key (macros, look_*, audio, ...) belongs to the host's settings.
  if (!ok) {
    status("invalid_setting", key + "=" + args.value, applied.origin);
    return;
  }
  DirectorAction a;
  a.kind = DirectorAction::Kind::ApplySetting;
  a.text = key;
  a.value = args.value;
  a.number = args.number;
  act(a);
}

void StripDirector::onDrop(std::int64_t atNs) {
  report(DropEvent{id_}, Origin::Auto);
  if (config_.mode != AutoMode::Energy || hold_) {
    return;
  }
  if (haveDropCut_ && atNs - lastDropCutNs_ < energyCooldownNs(lastClock_)) {
    return;
  }
  if (armed_.active && armed_.origin != Origin::Auto) {
    return; // the operator's take is pending: it wins
  }
  if (cue_.state != Cue::State::Ready || !cue_.fromAuto) {
    ++missedDrops_;
    status("drop_missed", cue_.state == Cue::State::Ready ? "operator cue" : "cue_not_ready");
    return;
  }
  BoundaryToken token;
  token.id = kLocalTokenBit | nextLocalToken_++;
  token.quantize = Quantize::Now;
  token.videoNs = std::max(atNs, lastFrameNs_);
  armTake(token, true, std::nullopt, Origin::Auto); // a hard cut on the drop (docs: Energy)
  lastDropCutNs_ = atNs;
  haveDropCut_ = true;
}

// --- per frame --------------------------------------------------------------

std::int64_t StripDirector::blendDurationNs(const ClockView& clock) const noexcept {
  const std::int64_t period = clock.beatPeriodNs();
  if (clock.valid && period > 0) {
    return std::max<std::int64_t>(static_cast<std::int64_t>(std::llround(config_.blendBeats * static_cast<double>(period))), 0);
  }
  return std::max<std::int64_t>(secondsToNs(config_.blendSeconds), 0);
}

std::int64_t StripDirector::leadNs(const std::string& preset) const {
  const auto estimate = compileTimes_.estimateMs(preset);
  const float ms = estimate && *estimate >= 0.0f ? *estimate : config_.planner.unknownEstimateMs;
  return static_cast<std::int64_t>(std::llround(static_cast<double>(ms) * 1.0e6)) +
         static_cast<std::int64_t>(config_.planner.safetyFrames) * config_.planner.frameNs;
}

double StripDirector::nextUnit() noexcept {
  // splitmix64: identical on every platform, unlike the standard distributions.
  rng_ += 0x9E3779B97F4A7C15ULL;
  std::uint64_t z = rng_;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  z ^= z >> 31;
  return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
}

std::int64_t StripDirector::jitteredIntervalNs() noexcept {
  const double spread = static_cast<double>(config_.jitterPct) / 100.0;
  const double factor = 1.0 + spread * (2.0 * nextUnit() - 1.0);
  return std::max<std::int64_t>(secondsToNs(config_.intervalSeconds * factor), 1'000'000);
}

std::int64_t StripDirector::energyCooldownNs(const ClockView& clock) const noexcept {
  const std::int64_t period = clock.beatPeriodNs();
  if (clock.valid && period > 0) {
    return static_cast<std::int64_t>(config_.energyCooldownBars) * static_cast<std::int64_t>(clock.beatsPerBar) * period;
  }
  return kNoClockCooldownNs;
}

void StripDirector::tick(const DirectorFrame& frame) {
  if (!haveFrame_) {
    haveFrame_ = true;
    lastFireNs_ = frame.nextFrameNs; // the first interval runs from the first frame
  }
  lastFrameNs_ = frame.nextFrameNs;
  lastClock_ = frame.clock;
  stepBeat(frame);
  stepBlackout(frame.nextFrameNs);
  stepArm(frame);
  stepAuto(frame);
}

void StripDirector::stepBeat(const DirectorFrame& frame) {
  const ClockView& clock = frame.clock;
  if (!clock.valid || clock.beatPeriodNs() <= 0 || clock.beatsPerBar == 0) {
    havePendingBeat_ = false;
    return;
  }
  const auto bpb = static_cast<std::uint64_t>(clock.beatsPerBar);
  const std::uint64_t clockIndex = clock.nextBarIndex * bpb + clock.nextBeatInBar;
  if (!havePendingBeat_ || frame.nextFrameNs < pendingBeatNs_) {
    havePendingBeat_ = true; // the clock's newest view of the coming beat is authoritative
    pendingBeatNs_ = clock.nextBeatNs;
    pendingBeatIndex_ = clockIndex;
    pendingBar_ = static_cast<std::uint32_t>(pendingBeatIndex_ / bpb);
    return;
  }
  report(BeatEvent{id_, pendingBeatIndex_, pendingBar_, static_cast<float>(clock.bpm)}, Origin::Auto);
  if (clock.nextBeatNs > pendingBeatNs_) {
    pendingBeatNs_ = clock.nextBeatNs;
    pendingBeatIndex_ = clockIndex;
  } else {
    pendingBeatNs_ += clock.beatPeriodNs(); // the clock has not caught up yet: run on at its tempo
    ++pendingBeatIndex_;
  }
  pendingBar_ = static_cast<std::uint32_t>(pendingBeatIndex_ / bpb);
}

void StripDirector::stepBlackout(std::int64_t frameNs) {
  if (blackoutLevel_ == blackoutTo_) {
    return;
  }
  if (blackoutDurationNs_ <= 0) {
    blackoutLevel_ = blackoutTo_;
    return;
  }
  const double frac = std::clamp(static_cast<double>(frameNs - blackoutStartNs_) / static_cast<double>(blackoutDurationNs_), 0.0, 1.0);
  blackoutLevel_ = frac >= 1.0 ? blackoutTo_ : blackoutFrom_ + (blackoutTo_ - blackoutFrom_) * static_cast<float>(frac);
}

void StripDirector::stepArm(const DirectorFrame& frame) {
  if (!armed_.active) {
    return;
  }
  if (cue_.state == Cue::State::Failed) {
    status("cue_failed", cue_.preset, armed_.origin);
    disarm();
    return;
  }
  if (cue_.state == Cue::State::Empty) {
    disarm(); // the cue was cleared underneath the arm
    return;
  }
  const bool ready = cue_.state == Cue::State::Ready;
  BoundaryToken& token = armed_.token;

  if (armed_.fireNow) {
    token.videoNs = frame.nextFrameNs;
    if (ready) {
      fire(frame);
    }
    return;
  }
  if (token.quantize == Quantize::Now) {
    // "As soon as READY" (or at a fixed time for a timed auto take): waiting costs no slip.
    if (armed_.notBeforeNs >= frame.nextFrameNs + config_.planner.frameNs) {
      return; // the time lands in a later frame
    }
    token.videoNs = std::max(frame.nextFrameNs, armed_.notBeforeNs);
    if (ready) {
      fire(frame);
    }
    return;
  }
  if (token.quantize == Quantize::Drop && token.videoNs == kNever) {
    if (!frame.clock.nextDropNs) {
      return; // still no predicted drop: keep waiting, the picture is untouched
    }
    token.videoNs = *frame.clock.nextDropNs;
    report(TakeArmed{id_, token}, armed_.origin);
  }

  switch (decideTake(token.videoNs, frame.nextFrameNs, config_.planner, ready)) {
  case TakeAction::Wait:
  case TakeAction::Expired:
    return;
  case TakeAction::Fire:
    fire(frame);
    return;
  case TakeAction::Slip: {
    // One boundary later, never more (docs/04 section 3).
    const std::int64_t horizon = frame.nextFrameNs + config_.planner.frameNs;
    auto next = slipOnce(token.quantize, frame.clock, token.videoNs);
    for (int guard = 0; next && *next < horizon && guard < 8; ++guard) {
      next = slipOnce(token.quantize, frame.clock, *next);
    }
    if (!next) {
      if (token.quantize == Quantize::Drop) {
        token.videoNs = kNever; // wait for the next predicted drop
        status("slip", "cue_not_ready", armed_.origin);
        ++armed_.slips;
      } else {
        status("clock_lost", "take falls back to now", armed_.origin);
        token.quantize = Quantize::Now;
        token.videoNs = frame.nextFrameNs;
      }
      return;
    }
    ++armed_.slips;
    token.videoNs = *next;
    status("slip", "cue_not_ready", armed_.origin);
    if (armed_.slips == 2) {
      status("slow_preset", cue_.preset, armed_.origin);
      const std::int64_t waited = std::max<std::int64_t>(frame.nextFrameNs - cue_.requestedNs, 0);
      compileTimes_.recordAtLeast(cue_.preset, static_cast<float>(waited / 1'000'000));
    }
    report(TakeArmed{id_, token}, armed_.origin);
    return;
  }
  }
}

void StripDirector::fire(const DirectorFrame& frame) {
  const std::int64_t frameNs = config_.planner.frameNs > 0 ? config_.planner.frameNs : 1;
  const std::int64_t boundary = armed_.token.videoNs;
  std::int32_t error = 0;
  if (boundary < frame.nextFrameNs) {
    error = static_cast<std::int32_t>((frame.nextFrameNs - boundary + frameNs - 1) / frameNs); // late, whole frames
  }
  const bool cut = armed_.hardCut || (armed_.blendOverride ? !*armed_.blendOverride : !config_.takeBlend);

  DirectorAction a;
  a.kind = DirectorAction::Kind::Take;
  a.preset = cue_.preset;
  a.blendNs = cut ? 0 : blendDurationNs(frame.clock);
  a.curve = config_.curve;
  a.burn = config_.burnContinuity;
  a.boundary = armed_.token;
  a.errorFrames = error;
  act(a);

  const Origin origin = armed_.origin;
  report(TakeFired{id_, armed_.token, error}, origin);
  previous_ = std::move(live_);
  live_ = std::move(cue_.preset);
  report(PresetChanged{id_, live_}, origin);
  cue_ = Cue{};
  emitCueState(CueStateKind::Empty, "taken", origin);
  armed_ = Arm{};
  lastFireNs_ = frame.nextFrameNs;
  autoTargetSet_ = false;
  autoCandidate_.clear();
}

void StripDirector::rescheduleAuto(std::int64_t baseNs) {
  const ClockView& clock = lastClock_;
  const bool beatGrid = clock.valid && clock.beatPeriodNs() > 0 && clock.beatsPerBar > 0 &&
                        (config_.mode == AutoMode::Beat || config_.mode == AutoMode::Energy);
  if (beatGrid) {
    // intervalBars bars after the last take, then snapped forward to a downbeat at
    // or after half a bar before that, i.e. to the nearest one.
    const std::int64_t bar = static_cast<std::int64_t>(clock.beatsPerBar) * clock.beatPeriodNs();
    autoTargetNs_ = baseNs + static_cast<std::int64_t>(config_.intervalBars) * bar - bar / 2;
  } else {
    autoTargetNs_ = baseNs + jitteredIntervalNs();
  }
  autoTargetSet_ = true;
}

void StripDirector::stepAuto(const DirectorFrame& frame) {
  if (config_.mode == AutoMode::Manual || hold_) {
    return;
  }
  if (cue_.state == Cue::State::Failed && cue_.fromAuto) {
    status("auto_cue_failed", cue_.preset);
    clearCue(Origin::Auto, true);
    autoTargetNs_ = frame.nextFrameNs + kAutoRetryNs;
    autoTargetSet_ = true;
    autoCandidate_.clear();
    return;
  }
  if (armed_.active) {
    return;
  }
  if (cue_.state != Cue::State::Empty && !cue_.fromAuto) {
    return; // the operator's cue is waiting: auto does not touch it
  }
  // Energy keeps a cue READY so a drop, which cannot be predicted, can cut at once.
  if (config_.mode == AutoMode::Energy && cue_.state == Cue::State::Empty && frame.nextFrameNs >= autoPickRetryNs_) {
    if (const auto picked = pickFn_ ? pickFn_(PickKind::Next, {}) : std::nullopt) {
      startCue(*picked, Origin::Auto, true);
    } else {
      autoPickRetryNs_ = frame.nextFrameNs + kAutoRetryNs;
    }
  }
  if (!autoTargetSet_) {
    rescheduleAuto(lastFireNs_);
  }

  const ClockView& clock = frame.clock;
  const bool beatKind = clock.valid && config_.mode != AutoMode::Timed;
  const Quantize kind = beatKind ? Quantize::Bar : Quantize::Now;

  std::string candidate = cue_.state != Cue::State::Empty ? cue_.preset : autoCandidate_;
  if (candidate.empty()) {
    if (frame.nextFrameNs < autoPickRetryNs_) {
      return;
    }
    const auto picked = pickFn_ ? pickFn_(PickKind::Next, {}) : std::nullopt;
    if (!picked) {
      if (!std::exchange(autoStarved_, true)) {
        status("no_preset", "auto found nothing to pick"); // once: a filter can leave nothing for a whole show
      }
      autoPickRetryNs_ = frame.nextFrameNs + kAutoRetryNs;
      return;
    }
    autoStarved_ = false;
    autoCandidate_ = *picked;
    candidate = autoCandidate_;
  }

  std::int64_t b0 = autoTargetNs_;
  if (kind != Quantize::Now) {
    b0 = boundaryAtOrAfter(kind, clock, autoTargetNs_).value_or(autoTargetNs_);
  }
  const std::int64_t lead = cue_.state == Cue::State::Ready
                                ? static_cast<std::int64_t>(config_.planner.safetyFrames) * config_.planner.frameNs
                                : leadNs(candidate);
  if (frame.nextFrameNs < b0 - lead - config_.planner.frameNs) {
    // Not yet. The first frame at or after (b0 - lead - one frame) is at most `lead` before
    // the boundary, so the request is never later than estimate + safety frames (T05).
    return;
  }
  const std::int64_t earliest = std::max(b0, frame.nextFrameNs + lead);
  std::int64_t boundary = earliest;
  if (kind != Quantize::Now) {
    boundary = boundaryAtOrAfter(kind, clock, earliest).value_or(earliest);
  }
  if (boundary > b0) {
    status("auto_late", "preparation did not fit before the target boundary");
  }
  if (cue_.state == Cue::State::Empty) {
    startCue(candidate, Origin::Auto, true);
  }
  BoundaryToken token;
  token.id = kLocalTokenBit | nextLocalToken_++;
  token.quantize = kind;
  token.videoNs = boundary;
  armTake(token, false, std::nullopt, Origin::Auto);
  if (kind == Quantize::Now) {
    armed_.notBeforeNs = boundary; // a timed take fires at its time, not as soon as READY
  }
  autoCandidate_.clear();
}

// --- snapshot ---------------------------------------------------------------

void StripDirector::fillSnapshot(StripSnapshot& out, const ClockView& clock, std::int64_t frameNs) const noexcept {
  out.cueState = cueState();
  out.mode = static_cast<StripSnapshot::Mode>(config_.mode);
  out.hold = hold_;
  out.blackout = blackoutTo_ > 0.5f;
  out.shuffle = config_.shuffling;
  out.armed = armed_.active;
  out.cueByHand = cue_.state != Cue::State::Empty && cue_.byHand;
  out.armedBoundaryNs = armed_.active ? armed_.token.videoNs : 0;
  copyText(out.livePreset, live_);
  copyText(out.cuePreset, cue_.preset);
  const PresetAudioInputs music = musicVariablesAt(clock, onset_, frameNs);
  out.bpm = static_cast<float>(music.bpm);
  out.beatPhase = static_cast<float>(music.beatPhase);
  out.bar = clock.valid ? static_cast<std::uint32_t>(clock.nextBarIndex) : 0;
}

} // namespace milkdobs::core
