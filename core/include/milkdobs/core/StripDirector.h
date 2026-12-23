// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine Director / TransitionExecutor@9941b15 (docs/03): the
// "load at a sample position" executor becomes "arm a take for a boundary".

// The per-source cue/take state machine (docs/04 sections 3-4, docs/07 verbs,
// docs/08 boundaries). Pure: time is a number the caller passes in, decks and
// the preset library are callbacks, events go out through a callback. No OBS,
// Qt, GL or projectM, and no clock of its own, so a fake clock tests every case.
//
// Threading: one StripDirector belongs to its source's Director thread. The
// ControlBus sink must only enqueue the AppliedCommand; the Director thread
// then calls apply(). Nothing here runs on OBS's render path, and nothing here
// waits on a lock.
//
// Rules it keeps:
//  * A boundary is fixed when the take is armed. It only moves when the cue was
//    not READY in time, and then by exactly one boundary (a slip).
//  * It never delays a frame: a not-READY cue slips, the picture is untouched.
//  * Auto modes request the cue at least `estimate + safetyFrames` before the
//    boundary they target, with the estimate from PresetCompileTimeCache
//    (500 ms when the preset was never measured, docs/04).

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "milkdobs/core/Boundary.h"
#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/MusicVariables.h"
#include "milkdobs/core/PresetCompileTimeCache.h"
#include "milkdobs/core/TransitionCurves.h"

namespace milkdobs::core {

/// Persisted by name (`auto_mode` setting); never renumber or rename.
enum class AutoMode : std::uint8_t { Manual, Timed, Beat, Hybrid, Energy };
[[nodiscard]] std::string_view autoModeName(AutoMode mode) noexcept;
[[nodiscard]] std::optional<AutoMode> parseAutoMode(std::string_view name) noexcept;

struct DirectorConfig {
  AutoMode mode = AutoMode::Hybrid;
  std::uint32_t intervalBars = 8;     ///< Beat and Energy: bars between auto takes.
  double intervalSeconds = 30.0;      ///< Timed and Hybrid; also the fallback when the clock is lost.
  std::uint32_t jitterPct = 20;       ///< Timed and Hybrid: +-% on each interval.
  Quantize quantize = Quantize::Bar;  ///< Manual takes (the strip's setting).
  bool shuffling = false;             ///< `selection` is shuffle or weighted; `shuffle` on then changes nothing.
  bool takeBlend = true;              ///< `take_style`: blend, or cut.
  double blendBeats = 2.0;            ///< Blend length when the clock is valid.
  double blendSeconds = 2.0;          ///< Blend length otherwise.
  TransitionKind curve = TransitionKind::Crossfade;
  bool burnContinuity = true;
  std::uint32_t energyCooldownBars = 2; ///< Energy: no drop cut for this long after a take.
  PlannerConfig planner{16'666'667, 2, 500.0f}; ///< 500 ms for a preset never measured (docs/04).
  std::uint64_t seed = 1;             ///< Jitter and nothing else: same seed, same schedule.
};

/// What the Director asks of the rest of the strip. Delivered in order, on the
/// Director thread, through the ActionFn.
struct DirectorAction {
  enum class Kind : std::uint8_t {
    PrepareCue,   ///< Load `preset` into the CUE deck (replaces any earlier cue).
    CancelCue,    ///< Drop whatever CUE holds.
    Take,         ///< Start the blend now (this frame): see blendNs, curve, burn.
    Back,         ///< Instant swap with the parked previous preset.
    RateLive,     ///< Rate the LIVE preset `number` (0-5).
    TagLive,      ///< Add (`flag`) or remove the tag in `text` on the LIVE preset.
    FavouriteLive, ///< Make (`flag`) the LIVE preset a favourite, or no longer.
    ApplySetting, ///< Write `text` = `value` through the source's settings (UI thread).
  };
  Kind kind = Kind::CancelCue;
  std::string preset;        ///< PrepareCue; Take: the preset going live; Back: the preset going live.
  std::string text;          ///< TagLive tag; ApplySetting key.
  std::string value;         ///< ApplySetting value.
  double number = 0.0;       ///< RateLive.
  bool flag = false;         ///< TagLive: true to add. FavouriteLive: true for a favourite.
  std::int64_t blendNs = 0;  ///< Take: 0 is a cut.
  TransitionKind curve = TransitionKind::Crossfade;
  bool burn = false;         ///< Take: burn LIVE's newest output into CUE first (continuity).
  BoundaryToken boundary;    ///< Take: the boundary it fired on.
  std::int32_t errorFrames = 0; ///< Take: fired_at_V - Vb in frames (T14 wants 0).
};

enum class PickKind : std::uint8_t { Next, Previous, Random };

/// One video frame as the Director sees it.
struct DirectorFrame {
  std::int64_t nextFrameNs = 0; ///< Time of the frame about to be rendered (OBS video time).
  ClockView clock;              ///< The strip's grid, or the leader's when it follows.
};

/// What `preset_cue` holds in a saved collection, and `preset_cue_kind` beside it.
struct SavedCue {
  enum class Kind : std::uint8_t {
    None,
    Cue,    ///< The operator's cue: auto waits for it.
    Auto,   ///< Auto's own choice: auto takes it when it is due.
    Parked, ///< No cue. The preset before LIVE, which Back returns to.
  };
  Kind kind = Kind::None;
  std::string preset;
  bool operator==(const SavedCue&) const = default;
};

[[nodiscard]] std::string_view savedCueKindName(SavedCue::Kind kind) noexcept; ///< None is "unset".
/// `autoMode` decides for a collection without a kind (it may hold any of them): an operator's cue would stop auto until
/// somebody took it, so in the auto modes such a cue is auto's.
[[nodiscard]] SavedCue::Kind parseSavedCueKind(std::string_view name, AutoMode autoMode) noexcept;

class StripDirector {
public:
  using ActionFn = std::function<void(const DirectorAction&)>;
  using EventFn = std::function<void(EventPayload, Origin)>; ///< ControlBus::report fits.
  /// The strip's choice, or nullopt when nothing matches. `tag`: the tag a command asked for, instead of the strip's
  /// filter (usually empty). The filter itself is the host's: it knows the presets.
  using PickFn = std::function<std::optional<std::string>(PickKind, const std::string& tag)>;

  StripDirector(StripId id, DirectorConfig config, ActionFn action, EventFn event, PickFn pick);

  void setConfig(const DirectorConfig& config);
  [[nodiscard]] const DirectorConfig& config() const noexcept { return config_; }

  /// The `selection` setting changed. Unlike setConfig this leaves the auto schedule alone.
  void setShuffling(bool on) noexcept { config_.shuffling = on; }
  /// The strip's filter, or what it lets through, changed: auto's own choice that no longer `matches` is dropped, and auto
  /// picks again. What somebody cued stays, and so does a cue that somebody has asked to take.
  void filterChanged(const std::function<bool(const std::string& preset)>& matches);
  [[nodiscard]] bool blackoutOn() const noexcept { return blackoutTo_ > 0.5f; }

  /// The preset the source started with. It was never cued or taken, but Back after the first take returns to it.
  void setLivePreset(const std::string& preset) { live_ = preset; }

  /// What to save of the cue: the preset being prepared or READY, otherwise the parked one.
  [[nodiscard]] SavedCue savedCue() const;
  /// Brings a saved cue back through the normal path (PrepareCue, then onCueReady). Call it before the first tick, so auto
  /// has not picked anything yet. `nowNs`: the current video time. Does nothing when there is a cue already.
  void restoreCue(const SavedCue& saved, std::int64_t nowNs);

  /// A command the bus routed to this strip. Uses the time of the last tick.
  void apply(const AppliedCommand& applied);

  /// The CUE deck's progress. Stale reports (nothing was asked, or the cue was
  /// replaced) are ignored.
  void onCueReady(float loadMs);
  void onCueFailed(const std::string& reason);

  /// Energy mode: the section detector found a drop at this video time.
  void onDrop(std::int64_t atNs);
  /// The newest broadband onset (for the music variables; not used for decisions).
  void onOnset(std::int64_t atNs) noexcept { onset_ = OnsetView{true, atNs}; }

  /// Once per video frame, in order. Fires armed takes, slips them, runs auto modes.
  void tick(const DirectorFrame& frame);

  // --- What the dock and the host read (Director thread, or after copying) ---
  [[nodiscard]] const std::string& livePreset() const noexcept { return live_; }
  [[nodiscard]] const std::string& previousPreset() const noexcept { return previous_; }
  [[nodiscard]] const std::string& cuePreset() const noexcept { return cue_.preset; }
  [[nodiscard]] CueStateKind cueState() const noexcept;
  [[nodiscard]] bool armed() const noexcept { return armed_.active; }
  [[nodiscard]] const BoundaryToken& armedBoundary() const noexcept { return armed_.token; }
  [[nodiscard]] std::uint32_t armedSlips() const noexcept { return armed_.slips; }
  [[nodiscard]] bool hold() const noexcept { return hold_; }
  /// 1 when fully blacked out, 0 when not. Ramps over the blend time.
  [[nodiscard]] float blackoutLevel() const noexcept { return blackoutLevel_; }
  /// True for the "black" blackout mode (opaque); false for "alpha" (the source fades out).
  [[nodiscard]] bool blackoutOpaque() const noexcept { return blackoutBlack_; }
  [[nodiscard]] std::uint64_t missedDrops() const noexcept { return missedDrops_; }
  [[nodiscard]] const PresetCompileTimeCache& compileTimes() const noexcept { return compileTimes_; }
  [[nodiscard]] PresetCompileTimeCache& compileTimes() noexcept { return compileTimes_; }
  [[nodiscard]] const OnsetView& onset() const noexcept { return onset_; }

  /// Fills the Director-owned fields of a snapshot (cue, arm, mode, hold, blackout,
  /// fade, beat). The caller adds name, uuid, position, tally, audio level, macros.
  void fillSnapshot(StripSnapshot& out, const ClockView& clock, std::int64_t frameNs) const noexcept;

private:
  struct Cue {
    std::string preset;
    enum class State : std::uint8_t { Empty, Preparing, Ready, Failed } state = State::Empty;
    std::int64_t requestedNs = 0;
    std::uint32_t elapsedMs = 0;
    bool fromAuto = false;
    bool byHand = false; ///< For the dock only; a follower's copy is neither this nor fromAuto.
  };
  struct Arm {
    bool active = false;
    BoundaryToken token;
    bool hardCut = false;
    std::optional<bool> blendOverride;
    Origin origin = Origin::Dock;
    std::uint32_t slips = 0;
    bool fireNow = false; ///< A second `take` while armed: fire on the next frame when READY.
    std::int64_t notBeforeNs = 0; ///< Quantize::Now only: do not fire before this time (a timed auto take).
  };

  void startCue(const std::string& preset, Origin origin, bool fromAuto);
  void clearCue(Origin origin, bool emitState);
  void armTake(const BoundaryToken& token, bool hardCut, std::optional<bool> blendOverride, Origin origin);
  void disarm();
  void report(EventPayload payload, Origin origin) const;
  void status(const char* status, const std::string& text, Origin origin = Origin::Auto) const;
  void emitCueState(CueStateKind kind, const std::string& reason, Origin origin) const;
  void act(const DirectorAction& action) const;
  void applySet(const AppliedCommand& applied);
  void fire(const DirectorFrame& frame);
  void stepArm(const DirectorFrame& frame);
  void stepAuto(const DirectorFrame& frame);
  void stepBlackout(std::int64_t frameNs);
  void stepBeat(const DirectorFrame& frame);
  void rescheduleAuto(std::int64_t baseNs);
  [[nodiscard]] std::int64_t leadNs(const std::string& preset) const;
  [[nodiscard]] std::int64_t blendDurationNs(const ClockView& clock) const noexcept;
  [[nodiscard]] double nextUnit() noexcept; ///< Uniform in [0, 1), identical on every platform.
  [[nodiscard]] std::int64_t jitteredIntervalNs() noexcept;
  [[nodiscard]] std::int64_t energyCooldownNs(const ClockView& clock) const noexcept;

  StripId id_;
  DirectorConfig config_;
  ActionFn actionFn_;
  EventFn eventFn_;
  PickFn pickFn_;

  std::string live_;
  std::string previous_;
  Cue cue_;
  Arm armed_;
  bool hold_ = false;
  PresetCompileTimeCache compileTimes_;
  OnsetView onset_;

  bool haveFrame_ = false;
  ClockView lastClock_;
  std::int64_t lastFrameNs_ = 0;
  std::int64_t lastFireNs_ = 0;
  std::int64_t lastDropCutNs_ = 0;
  bool haveDropCut_ = false;
  std::uint64_t rng_;
  std::uint64_t nextLocalToken_ = 1;

  // Auto scheduling.
  bool autoTargetSet_ = false;
  std::int64_t autoTargetNs_ = 0;
  std::string autoCandidate_;
  std::int64_t autoPickRetryNs_ = 0; ///< No pick attempt before this time (nothing matched last time).
  bool autoStarved_ = false;         ///< That nothing matches has been said.
  std::uint64_t missedDrops_ = 0;

  // Blackout.
  float blackoutLevel_ = 0.0f;
  float blackoutFrom_ = 0.0f;
  float blackoutTo_ = 0.0f;
  std::int64_t blackoutStartNs_ = 0;
  std::int64_t blackoutDurationNs_ = 0;
  bool blackoutBlack_ = false; ///< Mode: "black" (opaque) rather than "alpha".

  // Beat events.
  bool havePendingBeat_ = false;
  std::int64_t pendingBeatNs_ = 0;
  std::uint64_t pendingBeatIndex_ = 0;
  std::uint32_t pendingBar_ = 0;
};

} // namespace milkdobs::core
