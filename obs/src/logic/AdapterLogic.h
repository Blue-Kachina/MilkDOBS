// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the OBS adapter that are plain logic: no OBS, Qt, GL or projectM types, so they build and
// are tested with the portable suite (obs/tests). The OBS-facing code calls these and only adds the host calls.

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "milkdobs/core/AudioRing.h"
#include "milkdobs/core/LibraryModel.h"
#include "milkdobs/core/SettingsSchema.h"
#include "milkdobs/core/StripDirector.h"
#include "milkdobs/core/TransitionCurves.h"
#include "milkdobs/core/VisualControls.h"

namespace milkdobs::obs {

// ---- PCM window for one deck (docs/08 "Choosing the audio window for each frame") --------------------

/// Whether a deck is meant to be pulling audio every tick, and since when. A parked deck (warming a preset, waiting
/// as the CUE deck, or of a strip that OBS does not show) renders nothing by design, so the audio it passes over is not
/// lost. The strip's worker and the graphics thread write it, the deck's thread reads it.
class DeckFeed {
public:
  static constexpr std::uint32_t kRendering = 1;
  /// The deck starts or stops rendering every tick. Call before telling the deck.
  void setRendering(bool on) noexcept {
    std::uint32_t before = state_.load(std::memory_order_relaxed);
    while (!state_.compare_exchange_weak(before, ((before & ~kRendering) + 2) | (on ? kRendering : 0U),
                                         std::memory_order_release, std::memory_order_relaxed)) {
    }
  }
  /// It got no ticks for a while, because OBS did not show the strip. Call before its next tick.
  void resumed() noexcept { state_.fetch_add(2, std::memory_order_release); }
  /// Bit 0 (kRendering), and above it a count of the changes: for pullPcm.
  [[nodiscard]] std::uint32_t state() const noexcept { return state_.load(std::memory_order_acquire); }

private:
  std::atomic<std::uint32_t> state_{0};
};

/// One deck's private read position in the source's AudioRing. Deck thread only.
struct PcmCursor {
  std::int64_t nextFrame = -1; ///< First frame not yet fed; -1 before the first call or after a reset.
  std::uint32_t feed = 0;      ///< DeckFeed::state() at the last call.
};

struct PcmCounters {
  std::uint64_t late = 0;          ///< audioEnd was newer than the newest audio: fed what there was (audio_late).
  std::uint64_t noData = 0;        ///< Nothing stamped yet, or a discontinuity: fed nothing.
  std::uint64_t skippedFrames = 0; ///< Audio a rendering deck lost: more than maxFrames pending since its last frame.
  std::int64_t lateByNs = 0;       ///< When late: audioEnd minus the time stamped for the newest frame (else 0).
};

/// Copies into `out` (stereo interleaved) the frames that end at `audioEndNs` (= V - visual offset) and
/// have not been fed to this deck yet, at most `maxFrames` (the newest are kept). Returns the frame count.
/// A cursor that is reset (first call, discontinuity) starts `firstFeedFrames` before the end.
/// `feed` is the deck's DeckFeed::state(). Frames beyond maxFrames are dropped either way, and counted as skipped only
/// if the deck was rendering at the last call and has been ever since.
/// Wait-free: AudioRing's readers never lock.
std::size_t pullPcm(const core::AudioRing& ring, PcmCursor& cursor, std::int64_t audioEndNs, float* out,
                    std::size_t maxFrames, std::size_t firstFeedFrames, PcmCounters& counters,
                    std::uint32_t feed = DeckFeed::kRendering) noexcept;

// ---- The compositor's state (docs/02 TAKE, docs/04) -------------------------------------------------

/// What the graphics thread draws: one deck, or a crossfade from `from` to `live`. Published by the
/// source's worker through a seqlock (trivially copyable); read by video_render.
struct ComposeState {
  std::int8_t live = -1;            ///< Deck index shown (0 or 1); -1 before the first LIVE frame.
  std::int8_t from = -1;            ///< Deck shown until the take starts, and faded out during it; -1: none.
  std::int64_t blendStartNs = 0;    ///< OBS video time the take starts. May be ahead: `from` is shown until then.
  std::int64_t blendDurationNs = 0; ///< 0: a cut at blendStartNs.
  core::TransitionKind curve = core::TransitionKind::Crossfade;
  std::uint32_t generation = 0;     ///< Bumped on every change (diagnostics).
};

/// Progress of the take at video time `v`: 0 before it starts, 1 when it is over (or there is none).
[[nodiscard]] float liveWeight(const ComposeState& state, std::int64_t v) noexcept;
/// Whether the take has started, so `live` is what the viewer is looking at.
[[nodiscard]] bool takeStarted(const ComposeState& state, std::int64_t v) noexcept;
/// Whether `from` still contributes at `v` (so its mailbox must still be read and its deck kept rendering).
[[nodiscard]] bool blending(const ComposeState& state, std::int64_t v) noexcept;

// ---- Settings to the Director and the look (docs/05) ------------------------------------------------

/// The Director's configuration from validated settings, for a video frame of `frameNs`.
[[nodiscard]] core::DirectorConfig directorConfigFrom(const core::Settings& settings, std::int64_t frameNs,
                                                      std::uint64_t seed);
/// The folder that the installer wrote to presets-folder.txt (UTF-8, one line), with "/" as OBS writes paths. "" when
/// the text is none.
[[nodiscard]] std::string presetsFolderFrom(std::string_view text);
/// Which presets Next, Random and auto pick from.
[[nodiscard]] core::PresetFilter filterFrom(const core::Settings& settings);
/// Whether going from `before` to `after` needs new decks: their size and their mailbox depth are fixed when made.
[[nodiscard]] bool needsNewDecks(const core::Settings& before, const core::Settings& after);
/// The look_* controls.
[[nodiscard]] core::VisualControls visualControlsFrom(const core::Settings& settings);

/// The smoothed look of one strip, advanced once for each video frame (graphics thread only).
/// Adapted from MilkDAWp2 engine EffectsState@9941b15.
class LookState {
public:
  /// Glides towards `target` and turns the picture by the Rotation speed. Returns whether any post effect is on.
  bool advance(const core::VisualControls& target, float dtSeconds) noexcept;
  [[nodiscard]] const core::VisualControls& controls() const noexcept { return smoothed_; }
  [[nodiscard]] float angle() const noexcept { return angle_; }
  [[nodiscard]] bool active() const noexcept { return active_; }

private:
  core::VisualControls smoothed_;
  float angle_ = 0.0F;
  bool primed_ = false;
  bool active_ = false;
};

/// The groups of off-screen targets the look effects draw into. They are made before the look reaches video_render.
struct LookTargets {
  bool base = false;   ///< Any post effect: the take and two working copies.
  bool glow = false;
  bool trails = false; ///< Two frames of history.
  bool operator==(const LookTargets&) const = default;
};
/// What `target` needs on top of `have`. A group is never given up: a control that is turned off still glides to
/// neutral, and Rotation still turns back upright, for some frames afterwards.
[[nodiscard]] LookTargets lookTargetsFor(const core::VisualControls& target, const LookTargets& have) noexcept;

// ---- projectM location (docs/09 "Staging (Windows)") -------------------------------------------------

#if defined(_WIN32)
inline constexpr std::string_view kProjectMLibraryName = "projectM-4.dll";
inline constexpr std::string_view kModuleFileName = "milkdobs.dll";
#elif defined(__APPLE__)
inline constexpr std::string_view kProjectMLibraryName = "libprojectM-4.dylib";
inline constexpr std::string_view kModuleFileName = "milkdobs";
#else
inline constexpr std::string_view kProjectMLibraryName = "libprojectM-4.so";
inline constexpr std::string_view kModuleFileName = "milkdobs.so";
#endif

/// Candidate paths for the patched projectM library (kProjectMLibraryName), in the order they are tried:
/// 1. `overridePath` (the MILKDOBS_PROJECTM_DLL test hook), when not empty: it is the only candidate;
/// 2. macOS only: `<moduleDir>/../Frameworks/` (the plugin bundle);
/// 3. `<moduleDir>/milkdobs/` (legacy portable layout and the Flatpak extension: OBS loads every library in the shared
///    plugin folder as a module, so projectM must not sit directly in it);
/// 4. `<moduleDir>/` (per-plugin layout, plugins/milkdobs/, docs/09).
[[nodiscard]] std::vector<std::string> projectMCandidates(std::string_view moduleDir, std::string_view overridePath);

// ---- Render-time statistics (docs/11 "Instrumentation") ---------------------------------------------

/// A fixed ring of samples written by one thread (video_render) and summarised by another. No allocation
/// after construction, no locks. A summary taken while the writer runs may mix in one sample being written.
class SampleRing {
public:
  static constexpr std::size_t kCapacity = 4096;
  void add(std::uint32_t value) noexcept {
    const std::uint64_t n = count_.load(std::memory_order_relaxed);
    samples_[n % kCapacity].store(value, std::memory_order_relaxed);
    count_.store(n + 1, std::memory_order_release);
  }
  struct Summary {
    std::size_t n = 0;
    std::uint32_t p50 = 0;
    std::uint32_t p99 = 0;
    std::uint32_t max = 0;
  };
  [[nodiscard]] Summary summarize() const;
  [[nodiscard]] std::uint64_t count() const noexcept { return count_.load(std::memory_order_acquire); }

private:
  std::array<std::atomic<std::uint32_t>, kCapacity> samples_{};
  std::atomic<std::uint64_t> count_{0};
};

/// Percentiles of a copy of `values` (nearest rank). Empty input gives zeros.
[[nodiscard]] SampleRing::Summary summarizeValues(std::vector<std::uint32_t> values);

/// The frames each deck keeps a trace of (engine::Deck::Config::traceCapacity, allocated whole when the deck is made).
/// Only a test run reads them, for the deck summary and the repeat report that the judges parse, so only it pays for
/// them: about 16 MB a deck. 260,000 covers the 2-hour soak at 60 fps (T80), which needs about 230,000 a deck.
[[nodiscard]] constexpr std::size_t deckTraceCapacity(bool testRun) noexcept { return testRun ? 260'000 : 0; }

// ---- The test hook's script (CLAUDE.md: drive OBS through launch arguments or the plugin's own hooks) --

/// One line of a MILKDOBS_TEST_SCRIPT file.
struct ScriptStep {
  enum class Kind : std::uint8_t {
    Wait,       ///< wait <ms>
    WaitLive,   ///< wait_live <timeout ms>: until every source shows a LIVE frame
    Command,    ///< cmd <verb> [text], or cmdat <position> <verb> [text]: a ControlBus command (docs/07 names)
    Storm,      ///< storm <count> <interval ms> [cut|blend|alternate]: cue_random + take, repeated (T20: alternate)
    Stats,      ///< stats: log every source's counters
    Screenshot, ///< screenshot [program]: OBS's own screenshot of every MilkDOBS source, or of the program
    Quit,       ///< quit: close OBS's main window (a window message, never input injection)
    ObsStats,   ///< obsstats [label]: log libobs's own frame counters (the OBS Stats window's numbers)
    Record,     ///< record start|stop: OBS's own recording output, so encoding lag has an encoder to measure
    Audio,      ///< audio remove <name> | rename <old>|<new> | create <name>|<file> | mute <name>|on or off (T10, T11)
    Hotkey,     ///< hotkey <name>: runs that hotkey's callback through OBS, without any key press
    Resources,  ///< resources [label]: log this process's threads, handles, GDI and USER objects, memory and VRAM (T65)
    Collection, ///< collection <name>: switch to that scene collection, made empty if there is none (T11)
    Dock,       ///< dock show | hide | shot <name> | press <control> | set <control> <0-1> | rows <label> | watch on|off
    Scene,      ///< scene <verb> ...: scenes, groups, visibility and Studio mode through the frontend API (T30, T31)
    Churn,      ///< churn <count> <max lifetime ms>: create a private MilkDOBS source, release it while it starts (T65)
    Settings,   ///< settings [label]: log every strip's persisted settings as OBS would save them (T50, T51, T52)
    Duplicate,  ///< duplicate <position> copy|ref: OBS's Duplicate, or a second scene item for the same source (T51)
  };
  Kind kind = Kind::Wait;
  std::int64_t a = 0;
  std::int64_t b = 0; ///< for `cmdat`, the strip position (0: every strip)
  std::string verb;
  std::string text;
  int line = 0;
};

struct ParsedScript {
  std::vector<ScriptStep> steps;
  std::vector<std::string> errors; ///< "line N: ..." for every line that was not understood (it is skipped).
};

/// "<part of a preset id>:<ms>", the value of MILKDOBS_TEST_SLOW_CUE: the cue of a matching preset is reported READY
/// that much late, so a host test can have a strip that is not ready at its boundary (T32). `ms` is 0 when not understood.
struct SlowCue {
  std::string preset;
  std::int64_t ms = 0;
};
[[nodiscard]] SlowCue parseSlowCue(std::string_view value);

/// Blank lines and lines starting with '#' are ignored. Never throws.
[[nodiscard]] ParsedScript parseScript(std::string_view text);

// ---- Status (docs/02 "Status is a first-class output") ----------------------------------------------

enum class SourceStatus : std::uint8_t {
  Starting,
  Ok,
  NoProjectM,
  GlUnavailable,
  AudioSourceMissing,
  PresetFailed,
  NoPresets,
  InteropFallback, ///< Zero-copy was asked for but frames are read back; the detail says why (docs/09 Path W).
};
[[nodiscard]] std::string_view statusName(SourceStatus status) noexcept;
/// Whether the status replaces the picture (true) or is informational while frames are shown (false).
[[nodiscard]] bool statusBlocksPicture(SourceStatus status) noexcept;

} // namespace milkdobs::obs
