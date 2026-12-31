// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The controller dock's decisions that need no Qt (docs/06): which commands a control sends, what
// each row shows, which rows are selected, and how a follower copies the strip it follows.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/LibraryModel.h"

namespace milkdobs::core {

/// Every control of docs/06 that sends something, in the rack or under a row's More. `More` itself
/// and the view filter send nothing: they are the RackList's business.
enum class RackAction : std::uint8_t {
  Prev,
  Next,
  Random,
  Back,
  Take,
  Cut,
  TakeAll,
  Shuffle,
  Hold,
  Blackout,
  Tap,
  Panic,
  Cancel, ///< Esc: no button, but the keyboard table has it.
  HalfTempo,
  DoubleTempo,
  Quantize, ///< value.text: a quantize name.
  ReachAll,
  ReachOnAir,
  Crossfade,  ///< value.number: 0-1.
  Fade,       ///< value.number: 0-1.
  Macro,      ///< value.index: 1-8, value.number: 0-1.
  Group,      ///< value.text: "a", "b" or "none".
  Leader,     ///< value.text: a strip id or "tap".
  Link,       ///< value.number: 1-4, or 0 for none.
  Follow,     ///< value.text: the strip to follow ("" or "none": stop), value.number: offset bars.
  Rate,       ///< value.number: 0-5.
  AutoMode,   ///< value.text: "manual", "timed", "beat", "hybrid" or "energy".
  AudioInput, ///< value.text: the audio source's uuid.
  IgnoreMaster,
  Favourite, ///< The LIVE preset. value.number: 1 for a favourite, 0 for none.
  FilterText, ///< value.text: words to look for.
  FilterShow, ///< value.text: "all", "favourites", "rated", "recent" or "originals".
  FilterTag,  ///< value.text: a tag, or "" for any.
  FilterClear, ///< All three.
  ReachSide,   ///< value.text: "any", "a" or "b".
  IntervalBars,    ///< value.number: 1-64, for Beat and Energy.
  IntervalSeconds, ///< value.number: 1-3600, for Timed and Hybrid.
  TextureInput,    ///< value.text: a video source's uuid, or "" for none.
  MacroDrift,      ///< value.number: 0-1.
  MacroDriftEvery, ///< value.text: "beat", "bar" or "4bars".
};
inline constexpr RackAction kLastRackAction = RackAction::MacroDriftEvery;

/// What a control with a value sends along.
struct RackValue {
  double number = 0.0;
  std::string text{};
  std::uint32_t index = 0;
};

/// docs/06's table "Every control in the rack": one-step actions are a cue and a take. `Panic`
/// always reaches all strips, `Tap` and the tempo buttons the leader, whatever the target is. A
/// macro outside 1-8 sends nothing.
[[nodiscard]] std::vector<Command>
rackCommands(RackAction action, const Target& target, const RackValue& value = {});

/// True for the actions a linked strip passes on to its whole link: transport, TAKE, CUT, HOLD and
/// B/O (docs/06).
[[nodiscard]] bool actsOnLink(RackAction action) noexcept;

/// The tally of docs/06 from OBS's two questions: PGM when the source is active, PVW when it only
/// shows.
[[nodiscard]] StripSnapshot::Tally tallyOf(bool active, bool showing) noexcept;

/// A preset's name as shown: the file name without folder and extension.
[[nodiscard]] std::string presetTitle(std::string_view idOrPath);

/// The beat being played, 0 for the downbeat; nothing without a clock. `clock` may be a few beats
/// old.
[[nodiscard]] std::optional<std::uint32_t> beatInBarAt(const ClockView& clock,
                                                       std::int64_t nowNs) noexcept;

/// The quantize value that every strip the master reaches has, or nothing when they differ or there
/// are none.
[[nodiscard]] std::optional<Quantize> commonQuantize(const std::vector<StripInfo>& strips,
                                                     MasterReach reach,
                                                     CrossfadeGroup side = CrossfadeGroup::None) noexcept;

/// Copies text into a snapshot field. A name that does not fit is cut between characters, never
/// inside one (UTF-8).
template<std::size_t N> void copySnapshotText(char (&dst)[N], std::string_view src) noexcept {
  std::size_t n = src.size();
  if (n > N - 1) {
    n = N - 1;
    while (n > 0 && (static_cast<unsigned char>(src[n]) & 0xC0U) == 0x80U) {
      --n;
    }
  }
  std::memcpy(dst, src.data(), n);
  dst[n] = '\0';
}

// --- Rows ---------------------------------------------------------------------

inline constexpr std::int64_t kGhostNs = 3'000'000'000; ///< How long a removed strip's row stays.
/// This many visible strips make the rows minimal.
inline constexpr std::uint32_t kCompactRows = 9;
inline constexpr std::uint32_t kMinColumnWidth = 380; ///< Of one column of rows, in pixels.
inline constexpr int kDefaultThumbnailFps = 15;
inline constexpr int kMinThumbnailFps = 5;
inline constexpr int kMaxThumbnailFps = 30;
inline constexpr std::uint32_t kFullRateThumbnails = 4; ///< More than this and the rate drops.

/// How many columns of rows a rack of this width has (D23): at least one.
[[nodiscard]] std::uint32_t rackColumns(std::uint32_t widthPx) noexcept;
/// The rate each thumbnail is drawn at: the user's 5-30, shared out once more than four are
/// visible.
[[nodiscard]] int thumbnailRate(int setting, std::uint32_t visibleThumbnails) noexcept;

enum class ViewFilter : std::uint8_t { All, Program, ProgramOrPreview, Showing };
enum class SelectMode : std::uint8_t {
  Replace, ///< Click.
  Toggle,  ///< Ctrl-click.
  Range,   ///< Shift-click: from the last click to here, in the order shown.
  Add,     ///< Ctrl+digit.
};

/// What the dock gathers for one strip. `snapshot` carries the name and the tally, which the dock
/// asks OBS for.
struct RackStrip {
  StripInfo info;
  StripSnapshot snapshot;
  /// For the view filter: the tally alone cannot tell a preview from a projector.
  bool inPreviewScene = false;
  bool failed = false; ///< The source cannot show its picture: the row is amber.
  std::string statusText{};
};

/// Which line the row shows about its cue. The dock words and translates it.
enum class CueLabel : std::uint8_t {
  Removed,       ///< The ghost: the source is gone, OBS's undo brings it back.
  SourceProblem, ///< Show `statusText`.
  Empty,
  Preparing,
  ArmedWaiting, ///< It is taken as soon as it is ready.
  Ready,
  Armed, ///< It is taken on the next boundary.
  Failed,
};
enum class ModeLabel : std::uint8_t { Hold, Manual, Timed, Beat, Hybrid, Energy };

struct RackRow {
  StripId id;
  std::uint32_t position = 0;
  bool removed = false; ///< A ghost: nothing on it can be used.
  std::string name;
  StripSnapshot::Tally tally = StripSnapshot::Tally::None;
  CrossfadeGroup group = CrossfadeGroup::None;
  std::uint32_t link = 0;
  StripId follows;                   ///< Empty: nobody.
  std::uint32_t followsPosition = 0; ///< 0 when `follows` is not in the rack.
  std::uint32_t followOffsetBars = 0;
  std::string livePreset;
  std::uint8_t rating = 0;
  bool favourite = false;
  CueLabel cueLabel = CueLabel::Empty;
  std::string cuePreset;
  bool cueByHand = false; ///< Somebody asked for the cue. The row says nothing about an automatic one.
  Quantize quantize = Quantize::Bar;
  std::int64_t armedBoundaryNs = 0;
  ModeLabel mode = ModeLabel::Hybrid;
  bool takeEnabled = false; ///< TAKE and CUT.
  bool hold = false;
  bool blackout = false;
  bool shuffle = false;
  bool ignoreMaster = false;
  bool failed = false;
  std::string statusText;
  float audioLevel = 0.0F;
  float fade = 1.0F;
  std::array<float, 8> macros{};
  std::array<float, 8> macroDefaults{};
  std::array<std::string, 8> macroNames; ///< Empty: the LIVE preset does nothing with it.
  std::string filterText;
  std::string filterTag;
  LibraryTab filterShow = LibraryTab::All;
  bool filterOn = false;
  bool filterPending = false;
  std::uint32_t presets = 0; ///< In the strip's folder.
  std::uint32_t matches = 0; ///< That Next, Random and auto pick from.
  bool selected = false;
  bool open = false;
  bool thumbnail = false;  ///< The LIVE picture is drawn.
  /// Somebody cued a preset and it waits, or waited, for its take: the cue's picture and controls have a use. A one-step
  /// change (Next, auto) never sets it, and one that was set stays until the cue is gone, so nothing flickers.
  bool cueWaits = false;
  bool cuePreview = false;    ///< The open row's picture of the cue that waits, unless turned off for this strip.
  bool cuePreviewOff = false; ///< Turned off for this strip.
};

struct RackView {
  std::vector<RackRow> rows;
  std::uint32_t strips = 0;  ///< In the rack, filtered out or not.
  std::uint32_t visible = 0; ///< Shown, ghosts not counted.
  bool compact = false;      ///< Minimal rows: no thumbnail unless open.
  std::uint32_t thumbnails = 0;
  int thumbnailFps = kDefaultThumbnailFps;
};

/// The rows of the controller and what the user has done to the view: selection, the open row, the
/// filter. It reads strips and sends nothing; the dock can be closed and nothing changes. One
/// thread.
class RackList {
public:
  /// Next is a cue and a take, sent one after the other: a cue without a take is one that waits only after this long.
  static constexpr std::int64_t kCueSettleNs = 150'000'000;

  /// The strips there are now. One that was there before and is gone leaves a ghost for three
  /// seconds.
  void update(std::vector<RackStrip> strips, std::int64_t nowNs);
  /// Another scene collection: no ghosts, no selection, nothing open.
  void reset();

  void click(const StripId& id, SelectMode mode);
  /// The strip in slot `position` (the keys 1-9). False when the slot is empty; nothing changes
  /// then.
  bool selectPosition(std::uint32_t position, bool add);
  void clearSelection();
  /// More: opens this row and closes the other one, or closes it.
  void toggleOpen(const StripId& id);
  void setFilter(ViewFilter filter) noexcept { filter_ = filter; }
  /// The master's side (docs/06 "Side"): only its strips are shown, and from the next update only they stay selected, so
  /// that a key never acts on a row that this hides.
  void setMaster(MasterReach reach, CrossfadeGroup side) noexcept {
    reach_ = reach;
    side_ = side;
  }
  void setProgramFirst(bool on) noexcept { programFirst_ = on; }
  void setThumbnailSetting(int fps) noexcept { thumbnailSetting_ = fps; }
  void setCuePreview(const StripId& id, bool on);

  [[nodiscard]] RackView view(std::int64_t nowNs) const;
  /// In position order.
  [[nodiscard]] std::vector<StripId> selection() const;
  [[nodiscard]] const std::optional<StripId>& openRow() const noexcept { return open_; }
  /// What a row's control acts on: its whole link for transport, otherwise the strip.
  [[nodiscard]] Target rowTarget(const StripId& id, RackAction action) const;
  /// The selection, with the linked strips when `action` reaches them, as one target so that a take
  /// shares one boundary. Nothing when nothing is selected.
  [[nodiscard]] std::optional<Target> selectionTarget(RackAction action) const;
  /// The lowest slot that neither a strip nor a ghost holds (a removed strip keeps its number for
  /// three seconds).
  [[nodiscard]] std::uint32_t freePosition(std::int64_t nowNs) const;

private:
  struct Ghost {
    RackStrip strip;
    std::int64_t untilNs = 0;
  };
  [[nodiscard]] const RackStrip* find(const StripId& id) const;
  [[nodiscard]] bool shows(const RackStrip& strip) const noexcept;
  /// Live strips and unexpired ghosts that pass the filter, in the order shown.
  [[nodiscard]] std::vector<std::pair<const RackStrip*, bool>> ordered(std::int64_t nowNs) const;

  std::vector<RackStrip> strips_; // by position, then id
  std::map<StripId, std::int64_t> cueSince_; // cued by hand and not armed since; kept while the cue is there
  std::set<StripId> cueWaits_;
  std::vector<Ghost> ghosts_;
  std::set<StripId> selected_;
  std::set<StripId> noCuePreview_;
  std::optional<StripId> open_;
  std::optional<StripId> anchor_; // where a shift-click starts
  std::int64_t nowNs_ = 0;        // of the last update
  ViewFilter filter_ = ViewFilter::All;
  MasterReach reach_ = MasterReach::All;
  CrossfadeGroup side_ = CrossfadeGroup::None;
  [[nodiscard]] bool inReach(const StripInfo& info) const noexcept {
    return belongsToSide(info.group, side_) && (reach_ == MasterReach::All || info.onProgram);
  }
  bool programFirst_ = false;
  int thumbnailSetting_ = kDefaultThumbnailFps;
};

// --- Follow -------------------------------------------------------------------

/// Copies a strip's preset choices to the strips that follow it, a number of bars later (docs/06
/// "Follow"). The host tells it every strip's LIVE preset changes (PresetChanged, followers' too:
/// that is how it knows a copy has landed) and asks it each beat what to send now; it sends `cue`
/// at once, so the follower can compile, and `take` in time to land on the right downbeat. A
/// follower on HOLD (so also after PANIC) copies nothing and forgets what was waiting. Without a
/// clock there are no bars: it takes at once. One thread.
class FollowPlanner {
public:
  /// `source`'s LIVE is now `preset` (a preset id, not its title), in bar `bar` of the clock. Call
  /// it once for each change.
  void sourceChanged(const std::vector<StripInfo>& strips,
                     const StripId& source,
                     const std::string& preset,
                     std::optional<std::uint64_t> bar);
  /// The commands to submit now that the clock is in bar `bar`.
  [[nodiscard]] std::vector<Command> due(const std::vector<StripInfo>& strips,
                                         std::optional<std::uint64_t> bar);
  void clear();
  [[nodiscard]] std::size_t pending() const noexcept; ///< Copies not yet taken.

private:
  struct Step {
    StripId source;
    std::string preset;
    std::optional<std::uint64_t> changedBar; // the source's
    std::uint64_t dueBar = 0;
    std::uint32_t offsetBars = 0;
    bool cued = false;
    bool taken = false;
    std::optional<std::uint64_t> takenBar;
  };
  std::map<StripId, std::deque<Step>> waiting_; // by follower
};

} // namespace milkdobs::core
