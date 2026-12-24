// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The ControlBus (docs/07-control-api.md). Every user action, from any front
// end, is a Command; every observable change is an Event or appears in a
// StripSnapshot. No OBS, Qt, GL or projectM types appear here.

#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "milkdobs/core/Boundary.h"
#include "milkdobs/core/SeqlockSnapshot.h"

namespace milkdobs::core {

/// OBS source UUID (text). Keys everything: a strip is its source's UUID.
using StripId = std::string;

/// Who issued a command. Names are persisted in traces and websocket events.
enum class Origin : std::uint8_t { Dock, Hotkey, Websocket, Osc, Auto };
[[nodiscard]] std::string_view originName(Origin origin) noexcept;

/// Persisted by name (hotkeys, websocket, OSC); never renumber or rename.
enum class Verb : std::uint8_t {
  Cue,
  CueNext,
  CuePrev,
  CueRandom,
  Take,
  Cut,
  Back,
  Cancel,
  Hold,
  Blackout,
  Set,
  Rate,
  Tag,
  Tap,
  SetLeader,
  Panic,
  TakeAll,
  Shuffle,
  MasterReach,
  Crossfade,
  Group,
  TempoScale,
  Link,   ///< Put strips in link 1-4, or 0 for none.
  Follow, ///< Strips copy another strip's preset choices.
  IgnoreMaster, ///< The master skips these strips; panic does not (D37).
  Favourite,    ///< Mark a preset as a favourite: the one in `text`, or else each strip's LIVE one.
  MasterSide,   ///< Which side of the crossfader the master reaches; strips on neither side belong to both.
};
[[nodiscard]] std::string_view verbName(Verb verb) noexcept;
[[nodiscard]] std::optional<Verb> parseVerb(std::string_view name) noexcept;
/// True for the verbs a linked strip passes on to its whole link: transport, take, cut, cancel, hold and blackout
/// (docs/06). `cue` names one preset for one strip and is not among them.
[[nodiscard]] bool actsOnLink(Verb verb) noexcept;
struct Args;
/// The preset that `rate`, `tag` or `favourite` names; empty when it means each strip's LIVE one, and for other verbs.
[[nodiscard]] const std::string& namedPreset(Verb verb, const Args& args) noexcept;

enum class Toggle : std::uint8_t { Off, On, Toggle };

/// Arguments for every verb in one small struct; each verb reads what it needs
/// (docs/07's table). Unused fields stay default.
struct Args {
  std::string text;  ///< cue: preset id. cue_*: tag filter. set: key. tag: the tag. set_leader: strip id or "tap".
                     ///< master_reach: "all" or "program". master_side: "any", "a" or "b". group: "a", "b" or "none".
                     ///< follow: the strip to follow, or "none". favourite, rate: a preset id, or empty for LIVE.
  std::string value; ///< set: the value as text. blackout: mode ("alpha" or "black").
                     ///< tag: a preset id, or empty for LIVE.
  double number = 0.0; ///< rate: 0-5. set: numeric value. crossfade: 0-1. tempo_scale: 0.5 or 2. link: 0-4.
                       ///< follow: the offset in whole bars, 0-64.
  std::optional<Toggle> toggle;     ///< hold, blackout, shuffle, ignore_master, favourite, tag (add/remove maps to On/Off).
  std::optional<Quantize> quantize; ///< take, take_all: overrides the strip's setting.
  std::optional<bool> blend;        ///< take: true blend, false cut. Unset: the strip's setting.
};

// --- Targets -----------------------------------------------------------------
struct TargetStrip {
  StripId id;
};
struct TargetStrips {
  std::vector<StripId> ids;
};
struct TargetLink {
  std::uint32_t link = 0;
};
struct TargetAll {};
struct TargetLeader {};
/// The dock's master section: every strip within `master_reach` and `master_side` that does not ignore the master. `panic` reaches every strip even so.
struct TargetMaster {};
/// A command to one strip or a selection also reaches the strips linked to it, when actsOnLink(verb), from every front
/// end (D34). Origin::Auto is the exception: a restored state or a follower's copy is meant for that strip alone.
using Target = std::variant<TargetStrip, TargetStrips, TargetLink, TargetAll, TargetLeader, TargetMaster>;

struct Command {
  Target target = TargetAll{};
  Verb verb = Verb::Cancel;
  Args args;
  Origin origin = Origin::Dock;
  /// The sender's sequence number. A (origin, seq) already seen returns the first
  /// result and applies nothing (idempotent repeats). 0 disables the check.
  std::uint64_t seq = 0;
};

// --- Results -----------------------------------------------------------------
enum class Outcome : std::uint8_t { Accepted, Rejected, Queued };
enum class Reason : std::uint8_t {
  None,
  UnknownStrip,
  UnknownLink,
  NoTargets,
  NoLeader,
  InvalidArgs,
  NoClock,
  Reentrant, ///< Submitted from inside a sink or subscriber.
};
[[nodiscard]] std::string_view reasonName(Reason reason) noexcept;

/// One future video time shared by every member of a take. Members of a link,
/// a selection or "all" get the same id and time, so they fire together.
struct BoundaryToken {
  std::uint64_t id = 0; ///< 0: none.
  Quantize quantize = Quantize::Bar;
  std::int64_t videoNs = 0;
  [[nodiscard]] bool valid() const noexcept { return id != 0; }
  bool operator==(const BoundaryToken&) const = default;
};

struct Result {
  Outcome outcome = Outcome::Rejected;
  Reason reason = Reason::None;
  BoundaryToken boundary;       ///< Set when Queued.
  std::vector<StripId> targets; ///< Resolved, in strip-position order.
  std::uint64_t order = 0;      ///< Position in the bus's total order of accepted commands. 0 when rejected.
};

// --- Events ------------------------------------------------------------------
enum class CueStateKind : std::uint8_t { Empty, Preparing, Ready, Armed, Failed };

struct PresetChanged {
  StripId strip;
  std::string preset;
};
struct CueState {
  StripId strip;
  CueStateKind state = CueStateKind::Empty;
  std::uint32_t elapsedMs = 0;
  std::string reason;
};
struct TakeArmed {
  StripId strip;
  BoundaryToken boundary;
};
struct TakeFired {
  StripId strip;
  BoundaryToken boundary;
  std::int32_t errorFrames = 0; ///< fired_at_V - Vb, in frames. 0 is the target.
};
struct BeatEvent {
  StripId strip; ///< Empty: the leader's clock.
  std::uint64_t beat = 0;
  std::uint32_t bar = 0;
  float bpm = 0.0f;
};
struct DropEvent {
  StripId strip;
};
struct StatusEvent {
  StripId strip;
  std::string status;
  std::string text;
};
struct StripAdded {
  StripId strip;
  std::uint32_t position = 0;
};
struct StripRemoved {
  StripId strip;
};
struct LeaderChanged {
  std::string mode; ///< "none", "strip" or "tap".
  StripId strip;
};

enum class MasterReach : std::uint8_t { All, Program }; ///< Persisted by name: "all", "program".
[[nodiscard]] std::string_view masterReachName(MasterReach reach) noexcept;
enum class CrossfadeGroup : std::uint8_t { None, A, B }; ///< Persisted by name: "none", "a", "b".
[[nodiscard]] std::string_view crossfadeGroupName(CrossfadeGroup group) noexcept;
/// The master's side: persisted by name as "any" (None), "a" or "b".
[[nodiscard]] std::string_view masterSideName(CrossfadeGroup side) noexcept;
/// Whether a strip in `group` can be seen with the crossfader at `side`: one on neither side is there with both.
[[nodiscard]] constexpr bool belongsToSide(CrossfadeGroup group, CrossfadeGroup side) noexcept {
  return side == CrossfadeGroup::None || group == CrossfadeGroup::None || group == side;
}
struct MasterChanged {
  MasterReach reach = MasterReach::All;
  double crossfade = 0.5;
  CrossfadeGroup side = CrossfadeGroup::None;
};

using EventPayload = std::variant<PresetChanged, CueState, TakeArmed, TakeFired, BeatEvent, DropEvent, StatusEvent,
                                  StripAdded, StripRemoved, LeaderChanged, MasterChanged>;

struct Event {
  std::uint64_t seq = 0; ///< Total order of events on this bus, from 1, without gaps.
  Origin origin = Origin::Auto;
  EventPayload payload;
};

// --- Strips ------------------------------------------------------------------
/// Equal-power gain of a strip for crossfader position `x` (0: all A, 1: all B). A strip in no group is not touched: 1.
[[nodiscard]] double crossfadeGain(CrossfadeGroup group, double x) noexcept;
/// How bright a strip is drawn, in linear light: its own Fade, times the crossfader's gain, times the blackout (`dark`:
/// 0 none, 1 all of it). The only place where the three meet; none of them is ever written back (D27).
[[nodiscard]] double pictureLevel(double fade, double crossGain, double dark = 0.0) noexcept;
/// How much of what lies below a strip it covers (premultiplied alpha, D44). Fade counts unless it fades to black. The
/// crossfader's gain counts squared: the two equal-power gains then cover 1 between them, so the lower strip keeps
/// showing during a sweep. `clear` is a transparent blackout; a black one covers, so it is not passed here.
[[nodiscard]] double pictureOpacity(double fade, double crossGain, bool fadeToBlack, double clear = 0.0) noexcept;

struct StripInfo {
  StripId id;
  std::uint32_t position = 0;  ///< 1-based slot. Hotkeys and OSC follow this, not the UUID.
  std::uint32_t link = 0;      ///< 0: not linked. Set by `link`, never by updateStrip().
  bool followLeader = false;
  Quantize defaultQuantize = Quantize::Bar;
  // The bus owns what follows, so that one toggle on several strips is resolved once, under its lock (docs/07).
  // Commands change it; syncStrip() and setOnProgram() report what happened outside the bus.
  bool hold = false;
  bool blackout = false;
  bool shuffle = false;
  bool favourite = false; ///< The LIVE preset is one.
  bool onProgram = false;
  CrossfadeGroup group = CrossfadeGroup::None;
  bool ignoreMaster = false;   ///< Master commands skip this strip, except panic. Set by `ignore_master`.
  std::uint64_t lastOrder = 0; ///< The newest command delivered to this strip.
  StripId follow = {};         ///< Empty: follows nobody. Set by `follow`, never by updateStrip().
  std::uint32_t followOffsetBars = 0;
};

inline constexpr std::uint32_t kMaxLink = 4;            ///< Link 1 to Link 4 (docs/06).
inline constexpr std::uint32_t kMaxFollowOffsetBars = 64;

/// A strip's real state, where it can differ from what commands alone would give. Unset: nothing to say.
struct StripSync {
  std::optional<bool> hold = {};
  std::optional<bool> blackout = {};
  std::optional<bool> shuffle = {};
  std::optional<bool> favourite = {};
};

/// What the bus knows of the master section. masterSnapshot() adds the leader's beat, which only the host can read.
struct MasterState {
  MasterReach reach = MasterReach::All;
  double crossfade = 0.5;
  CrossfadeGroup side = CrossfadeGroup::None; ///< None: both sides.
  std::uint32_t strips = 0;     ///< Every strip that does not ignore the master, whatever the reach and side.
  std::uint32_t onProgram = 0;  ///< What reach "program" gives with this side.
  std::uint32_t onSideA = 0;    ///< What side A gives with this reach; strips on neither side count.
  std::uint32_t onSideB = 0;
  std::uint32_t reached = 0;    ///< What the master reaches now; the counts below are out of this.
  std::uint32_t holdOn = 0;
  std::uint32_t blackoutOn = 0;
  std::uint32_t shuffleOn = 0;
  std::optional<StripId> leader; ///< As ControlBus::leaderClock(): a strip, "" for the tap clock, nullopt for none.
};

/// The published master snapshot (docs/07 "Master snapshot"): what the dock and the remote front ends show.
struct MasterSnapshot {
  MasterState state;
  bool beat = false;             ///< False: nobody leads, or the leader has no beat. The fields below are then 0.
  double bpm = 0.0;
  double beatPhase = 0.0;        ///< 0 on the beat, rising to just below 1.
  std::uint32_t beatInBar = 0;   ///< From 0, the downbeat.
  std::uint32_t beatsPerBar = 0;
  std::uint64_t bar = 0;         ///< The bar being played, from 0.
};
/// The snapshot at `nowNs` from the bus's state and the leader's grid, on the same clock as `nowNs`.
[[nodiscard]] MasterSnapshot masterSnapshot(MasterState state, const ClockView& leader, std::int64_t nowNs);

/// What a sink receives for each resolved strip.
struct AppliedCommand {
  Verb verb = Verb::Cancel;
  Args args;
  Origin origin = Origin::Dock;
  std::uint64_t order = 0;
  BoundaryToken boundary;     ///< Valid for take and take_all, identical for every member.
  std::uint32_t memberCount = 1; ///< How many strips this command reached.
};

/// Fixed-size, trivially copyable view of one strip, published by its owner
/// through a seqlock and read by the dock, websocket and status (docs/07).
struct StripSnapshot {
  enum class Tally : std::uint8_t { None, Preview, Program };
  enum class Mode : std::uint8_t { Manual, Timed, Beat, Hybrid, Energy };
  char name[64] = {};
  char uuid[40] = {};
  std::uint32_t position = 0;
  Tally tally = Tally::None;
  std::uint8_t status = 0;
  CueStateKind cueState = CueStateKind::Empty;
  Mode mode = Mode::Hybrid;
  bool hold = false;
  bool blackout = false;
  bool shuffle = false;
  CrossfadeGroup group = CrossfadeGroup::None;
  bool armed = false;
  bool cueByHand = false; ///< Somebody asked for the cue (any front end): not auto, and not a follower's copy.
  char livePreset[128] = {};
  std::uint8_t liveRating = 0;
  bool liveFavourite = false;
  char cuePreset[128] = {};
  std::int64_t armedBoundaryNs = 0;
  float bpm = 0.0f;
  float beatPhase = 0.0f;
  std::uint32_t bar = 0;
  float audioLevel = 0.0f;
  float fade = 1.0f;
  std::array<float, 8> macros{};
  std::array<float, 8> macroDefaults{}; ///< Where the LIVE preset is as its author made it.
  char macroNames[8][24] = {};          ///< What each Macro does in the LIVE preset; empty: nothing.
  // The strip's filter (docs/06 "Filters"): what Next, Random and auto pick from.
  char filterText[128] = {};
  char filterTag[64] = {};
  std::uint8_t filterShow = 0;  ///< A LibraryTab.
  bool filterOn = false;        ///< It leaves something out, or may.
  bool filterPending = false;   ///< Its presets are still being looked up.
  std::uint32_t presets = 0;    ///< In the strip's folder.
  std::uint32_t matches = 0;    ///< Of them, those the filter lets through.
  std::uint64_t repeats = 0;
  float lastLoadMs = 0.0f;
};
using StripSnapshotCell = SeqlockSnapshot<StripSnapshot>;

// --- The bus -----------------------------------------------------------------
class ControlBus {
public:
  /// Returns the time of the next boundary of kind `q` on `clockOwner`'s grid
  /// (the leader's when strips follow it; an empty id is the tap clock), or nullopt when there is no clock.
  using BoundaryFn = std::function<std::optional<std::int64_t>(Quantize q, const StripId& clockOwner)>;
  /// Called once per resolved strip, in position order, in the bus's total
  /// order. Runs under the bus lock: keep it short (write atomics, wake a
  /// worker) and never call back into the bus.
  using SinkFn = std::function<void(const StripId& strip, const AppliedCommand& applied)>;
  /// Called for every event, in seq order, under the bus lock. Same rules.
  using EventFn = std::function<void(const Event&)>;

  struct Config {
    std::size_t dedupeWindow = 256; ///< Sequence numbers remembered for each origin.
    std::size_t eventLog = 8192;    ///< Recent events kept for drainLog() and late subscribers.
  };

  ControlBus(BoundaryFn boundary, SinkFn sink); // not a default argument: GCC and Clang reject `= {}` here
  ControlBus(BoundaryFn boundary, SinkFn sink, Config config);

  // Strip registry. Each emits its event.
  bool addStrip(const StripInfo& info, Origin origin = Origin::Auto);
  bool removeStrip(const StripId& id, Origin origin = Origin::Auto);
  /// The settings the host owns: `followLeader` and `defaultQuantize`, nothing else (no event). `info` may be an old
  /// copy, so what commands set (link, follow and the rest) is left alone.
  bool updateStrip(const StripInfo& info);
  [[nodiscard]] std::vector<StripInfo> strips() const;
  /// A strip's worker reports state the bus cannot know (panic stopping a fade, `selection` changed in the
  /// properties). `appliedOrder` is the last command the strip had applied; if a newer one is already on its way
  /// the report is out of date and is refused (false): report again after applying it.
  bool syncStrip(const StripId& id, const StripSync& state, std::uint64_t appliedOrder);
  /// The PGM tally, for `master_reach` = program. Takes the bus lock: a worker calls it, never video_tick.
  bool setOnProgram(const StripId& id, bool onProgram);
  [[nodiscard]] MasterState master() const;
  /// What the crossfader multiplies this strip's Fade by (D27): 1 on neither side or for an unknown strip.
  [[nodiscard]] double crossfadeGainOf(const StripId& id) const;
  /// Puts strips back in the slots a scene collection saved, so "strip 2" is the same source after a restart. Strips
  /// without a saved slot fill the lowest free ones, in their present order. Unknown ids, slot 0 and a slot already
  /// given out are ignored: the file may be edited or come from another machine.
  void restorePositions(const std::vector<std::pair<StripId, std::uint32_t>>& saved);

  [[nodiscard]] Result submit(const Command& command);

  /// Strips and decks publish what happened (cue state, preset changes, beats,
  /// fired takes). The bus stamps seq and forwards to subscribers.
  void report(EventPayload payload, Origin origin = Origin::Auto);

  /// Returns a subscription id. Subscribers see events from this point on.
  std::uint64_t subscribe(EventFn fn);
  void unsubscribe(std::uint64_t id);

  /// Events recorded since the last call, oldest first.
  [[nodiscard]] std::vector<Event> drainLog();

  [[nodiscard]] std::optional<StripId> leaderStrip() const;
  /// Whose grid the followers use: a strip, "" for the tap clock, or nullopt for no leader.
  [[nodiscard]] std::optional<StripId> leaderClock() const;

private:
  struct Resolved {
    Reason reason = Reason::None;
    std::vector<StripId> ids;
  };
  struct Leader {
    enum class Mode : std::uint8_t { None, Strip, Tap } mode = Mode::None;
    StripId strip;
  };

  Resolved resolve(const Target& target, Verb verb, Origin origin) const;
  [[nodiscard]] static bool argsValid(const Command& command) noexcept;
  void emitLocked(EventPayload payload, Origin origin);
  const StripInfo* findLocked(const StripId& id) const;
  StripInfo* findLocked(const StripId& id);
  [[nodiscard]] bool masterReaches(const StripInfo& strip) const noexcept;
  [[nodiscard]] Reason followAllowed(const StripId& leader, const std::vector<StripId>& followers) const;

  BoundaryFn boundaryFn_;
  SinkFn sink_;
  Config config_;

  mutable std::mutex mutex_;
  std::vector<StripInfo> strips_; // kept sorted by position, then id
  Leader leader_;
  MasterReach reach_ = MasterReach::All;
  CrossfadeGroup side_ = CrossfadeGroup::None;
  double crossfade_ = 0.5;
  std::uint64_t nextOrder_ = 1;
  std::uint64_t nextBoundaryId_ = 1;
  std::uint64_t nextEventSeq_ = 1;
  std::uint64_t nextSubscription_ = 1;
  std::vector<std::pair<std::uint64_t, EventFn>> subscribers_;
  std::deque<Event> log_;
  // Idempotence memory, one window per origin: a flood from one front end (an OSC burst)
  // must not evict another origin's recent sequence numbers and so re-open its retries.
  struct SeenWindow {
    std::unordered_map<std::uint64_t, Result> results;
    std::deque<std::uint64_t> order;
  };
  std::array<SeenWindow, 5> seen_; // indexed by Origin
};

} // namespace milkdobs::core
