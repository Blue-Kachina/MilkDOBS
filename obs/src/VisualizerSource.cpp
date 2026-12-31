// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The `milkdobs_visualizer` source (docs/05): one source, two decks (LIVE and CUE), delivery by
// readback (Path R) or shared textures (Path W, docs/09), pacing from video_tick, a crossfade compositor and the status card.
//
// Threads (docs/02 "Threads"):
// - OBS UI: create, update, properties, save. Validates settings, stores atomics, wakes the worker.
// - OBS graphics: video_tick and video_render. Lock-free: atomics, the decks' mailboxes, seqlocks.
// - The worker (one per source) is the Director thread: audio analysis, core::StripDirector, preset files, deck
//   creation, cue loads, takes, the audio tap's (re)binding and the status card. video_tick wakes it once a frame.
//   Everything slow happens here or on the decks. It never sleeps through a frame once LIVE is up.
// - Two deck threads (milkdobs_engine::Deck): every projectM and GL call.

#include "VisualizerSource.h"

#include <util/platform.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "AudioTap.h"
#include "Compositor.h"
#include "CuePreviewSource.h"
#include "ObsSettings.h"
#include "OsSupport.h"
#include "Runtime.h"
#include "StatusImage.h"
#include "TextureInput.h"
#include "dock/LibraryDock.Store.h"
#include "logic/AdapterLogic.h"
#include "logic/AtomicPointer.h"
#include "logic/DisplayLogic.h"
#include "milkdobs/core/AudioRing.h"
#include "milkdobs/core/Fft.h"
#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/FrameMailbox.h"
#include "milkdobs/core/HotkeyMap.h"
#include "milkdobs/core/MacroDrift.h"
#include "milkdobs/core/MacroLock.h"
#include "milkdobs/core/Playlist.h"
#include "milkdobs/core/PresetFile.h"
#include "milkdobs/core/RackModel.h"
#include "milkdobs/core/SeqlockSnapshot.h"
#include "milkdobs/core/SettingsSchema.h"
#include "milkdobs/core/StripAnalysis.h"
#include "milkdobs/core/StripDirector.h"
#include "milkdobs/core/TransitionCurves.h"
#include "milkdobs/engine/Deck.h"
#include "milkdobs/engine/FramePublisher.h"
#include "milkdobs/engine/InteropPublisher.h"

namespace milkdobs::obs {

namespace {

/// MILKDOBS_TEST_SEED (a test hook, like MILKDOBS_TEST_SCRIPT): a fixed seed for the random preset choice.
std::uint32_t testSeed() {
  const std::string value = environmentValue("MILKDOBS_TEST_SEED");
  return value.empty() ? std::random_device{}() : static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
}

/// Whether MILKDOBS_TEST_SCRIPT is set: a test run, whose frame traces somebody will read.
bool isTestRun() {
  static const bool set = !environmentValue("MILKDOBS_TEST_SCRIPT").empty();
  return set;
}

/// MILKDOBS_TEST_SLOW_CUE (a test hook for T32): "<part of a preset id>:<ms>", see parseSlowCue.
const SlowCue& testSlowCue() {
  static const SlowCue slow = [] {
    const std::string value = environmentValue("MILKDOBS_TEST_SLOW_CUE");
    return value.empty() ? SlowCue{} : parseSlowCue(value);
  }();
  return slow;
}

/// MILKDOBS_TEST_INTEROP_FAIL (a test hook for T24): makes zero-copy fail at the named step.
struct InteropTestFault {
  engine::InteropFault engine = engine::InteropFault::None;
  bool share = false; ///< OBS cannot make the shared textures.
  bool read = false;  ///< OBS cannot lock them any more after 300 frames.
};
InteropTestFault testInteropFault() {
  InteropTestFault fault;
  const std::string name = environmentValue("MILKDOBS_TEST_INTEROP_FAIL");
  if (!name.empty()) {
    fault.engine = name == "extension"  ? engine::InteropFault::NoExtension
                   : name == "adapter"  ? engine::InteropFault::AdapterMismatch
                   : name == "register" ? engine::InteropFault::Registration
                   : name == "publish"  ? engine::InteropFault::Publish
                                        : engine::InteropFault::None;
    fault.share = name == "share";
    fault.read = name == "read";
  }
  return fault;
}

} // namespace

namespace {

using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

constexpr const char* kSourceId = "milkdobs_visualizer";
constexpr std::size_t kRingFrames = 65536; // docs/08 "The ring"
// The Director decides two frames ahead: the worker may wake up to a whole frame late and a take still starts on time.
constexpr std::int64_t kLookaheadFrames = 2;
constexpr std::chrono::milliseconds kChoiceWait{500};
// The incoming deck starts rendering this many frames before its boundary: the burn handshake (2-3 frames) and the
// first three fresh frames through the readback pipeline (4-5) have to fit.
constexpr std::int64_t kPrerollFrames = 14;
constexpr int kCuePreviewFps = 15; // docs/04 "The CUE deck renders only while..."

fs::path utf8Path(const std::string& s) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string utf8String(const fs::path& p) {
  const std::u8string s = p.generic_u8string();
  return {reinterpret_cast<const char*>(s.data()), s.size()};
}

std::string shortId(const std::string& uuid) { return uuid.substr(0, std::min<std::size_t>(uuid.size(), 8)); }

class VisualizerSource;

/// What OBS's private data pointer holds: the strip is shared with the Runtime registry and the test hook,
/// which may keep it a moment longer than OBS does (they only read its counters then).
struct Holder {
  std::shared_ptr<VisualizerSource> self;
};

/// What the decks read for each frame besides the beat. Not nested in the class: GCC and Clang only count a nested struct's
/// default values once the outer class is complete, and SeqlockSnapshot needs them inside it.
struct Knobs {
  float speed = 1.0F;
  float drift = 0.0F; ///< `macro_drift` (D60)
  core::DriftEvery driftEvery = core::DriftEvery::Bar;
};
/// Macro 1-8 of one deck. Each deck has its own: during a blend the outgoing picture keeps the values it was seen with.
struct MacroValues {
  std::array<float, core::kMacroCount> value{};
  // Of the deck's preset, for drift (D60). The settings carry only `value`.
  std::uint8_t named = 0;  ///< Bit N: the preset has a control on macro N.
  std::uint64_t preset = 0; ///< The load it came with.
  std::uint64_t seed = 0;
};

class VisualizerSource final : public StripEndpoint, public CuePicture {
public:
  VisualizerSource(obs_data_t* settings, obs_source_t* source);
  ~VisualizerSource() override;

  void start(Holder* holder);
  void shutdown();

  // ---- OBS UI thread ----
  void update(obs_data_t* settings);
  void save(obs_data_t* settings);
  obs_properties_t* properties();
  void submit(core::Verb verb, core::Origin origin, std::optional<bool> blend = std::nullopt,
              std::optional<core::Quantize> quantize = std::nullopt);
  void submit(const core::Command& command);

  // ---- OBS graphics thread ----
  void videoTick();
  void videoRender();
  [[nodiscard]] std::uint32_t width() const noexcept { return outWidth_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::uint32_t height() const noexcept { return outHeight_.load(std::memory_order_relaxed); }

  /// obs_source_info::enum_active_sources. Any thread.
  void enumActive(obs_source_enum_proc_t callback, void* param) { textureInput_.enumActive(callback, param); }

  // ---- CuePicture ----
  [[nodiscard]] std::uint32_t cueWidth() const noexcept override { return width(); }
  [[nodiscard]] std::uint32_t cueHeight() const noexcept override { return height(); }
  void drawCue() override;

  // ---- StripEndpoint ----
  void enqueue(const core::AppliedCommand& command) override;
  [[nodiscard]] bool showingLive() const override { return framesShown_.load(std::memory_order_acquire) > 0; }
  [[nodiscard]] std::string statsLine() const override;
  [[nodiscard]] core::ClockView clock() const override { return music_.read().clock; }
  [[nodiscard]] core::StripSnapshot snapshot() const override { return snapshot_.read(); }
  [[nodiscard]] std::string statusText() const override {
    const std::lock_guard lock(infoMutex_);
    return statusDetail_;
  }
  [[nodiscard]] std::string livePath() const override {
    const std::lock_guard lock(infoMutex_);
    return livePath_;
  }
  [[nodiscard]] std::shared_ptr<const std::vector<std::string>> presetTags() const override {
    const std::lock_guard lock(infoMutex_);
    return presetTags_;
  }

private:
  struct Slot {
    std::string preset; // absolute path of what the deck holds (or is loading)
    std::uint64_t token = 0;
    bool loading = false;
    bool plain = false; // without its controls: with them it did not compile
    core::PresetMacros macros;
    MacroValues values; // what deckMacros_ holds: the worker's copy
  };
  /// A take the Director has fired (or a Back), until the compositor has been told.
  struct PendingTake {
    bool active = false;
    bool back = false;
    std::string preset;
    std::int64_t blendNs = 0;
    core::TransitionKind curve = core::TransitionKind::Crossfade;
    bool burn = false;
    core::BoundaryToken boundary;
    std::int64_t fireV = 0; // the frame it should start on
  };
  enum class Preroll : std::uint8_t { None, Snapshot, Rendering };
  struct HotkeyBinding {
    Holder* holder = nullptr;
    core::HotkeyAction action;
  };

  // worker
  void workerMain();
  void applySettings(const core::Settings& settings);
  void tryBuildDecks();
  [[nodiscard]] bool makeDeckTexture(std::size_t slot, int width, int height);
  [[nodiscard]] std::optional<engine::InteropTarget> makeSharedTextures(std::size_t slot, int width, int height,
                                                                        std::size_t count, std::string& reason);
  void freeSharedTextures(std::size_t slot);
  void updateDelivery();
  /// The deck whose preset has the name shown: from the first frame of a blend, the incoming one.
  [[nodiscard]] int incomingOrLive() const noexcept { return settleV_ != 0 ? 1 - live_ : live_; }
  void setPlaying(); ///< Ok, or InteropFallback with its reason.
  void destroyDecks();
  void rescan(const std::string& folder);
  void applySelection();
  void useFilter(core::PresetFilter filter, bool newList);
  void takeChoice();
  /// `command` picks by a filter or a tag whose presets are still being looked up. That takes milliseconds, so it waits
  /// for them, but never longer than kChoiceWait.
  [[nodiscard]] bool waitsForChoice(const core::AppliedCommand& command) const;
  [[nodiscard]] std::optional<std::size_t> playlistIndex(const std::string& preset) const;
  void syncBus();
  void publishSnapshot(std::int64_t v);
  void startInitial();
  void restoreCue(std::int64_t v);
  void noteCue();
  bool requestLoad(int slot, const std::string& path, bool plain = false);
  bool retryPlain(int slot);
  void publishMacros(int slot);
  [[nodiscard]] MacroValues macrosOf(const core::Settings& settings) const;
  void applyMacros();
  void saveMacros();
  bool waitForToken(int slot, std::uint64_t token);
  void handleCommand(const core::AppliedCommand& command);
  void configureDirector();
  [[nodiscard]] std::optional<std::string> pick(core::PickKind kind, const std::string& tag);
  void onAction(const core::DirectorAction& action);
  void onEvent(core::EventPayload payload, core::Origin origin);
  void stepDirector(std::int64_t v, std::int64_t interval);
  void stepDecks(std::int64_t v, std::int64_t interval);
  [[nodiscard]] bool stepPreroll(engine::Deck& incoming, bool burn);
  void stopPreroll(engine::Deck& incoming);
  /// engine::Deck::setRendering, noted for the audio counters first.
  void setRendering(std::size_t slot, bool on) noexcept;
  void cueFailed(const std::string& reason);
  [[nodiscard]] bool heldForTest(const Slot& slot, std::int64_t v);
  void commitTake(std::int64_t v, std::int64_t interval);
  void finishTake(std::int64_t interval);
  void queueSetting(const std::string& key, const core::DirectorAction& action);
  void registerHotkeys();
  void wakeWorker() noexcept;
  void maintainTap();
  void setStatus(SourceStatus status, const std::string& detail);
  [[nodiscard]] std::string presetId(const std::string& path) const;
  [[nodiscard]] std::string resolvePresetId(const std::string& id) const;
  [[nodiscard]] engine::Deck::Config deckConfig(int index);
  [[nodiscard]] bool stopping() const;

  // graphics
  void forgetDestroyedDecks();
  void pullDeck(int index, bool countsRepeats, bool fading);
  [[nodiscard]] bool takePicture(std::size_t i, bool onAir);
  void acquireHidden(std::size_t i, engine::Deck* deck) noexcept;
  void feedTextureInput();
  [[nodiscard]] bool takeShared(std::size_t i, int sharedSlot);
  [[nodiscard]] gs_texture_t* pictureOf(int index) const noexcept {
    const auto i = static_cast<std::size_t>(index);
    return showsShared_[i] ? sharedPicture_[i] : tex_[i];
  }
  void drawStatus(std::uint32_t w, std::uint32_t h);

  obs_source_t* source_;
  std::string uuid_;
  std::string name_;
  Holder* holder_ = nullptr;
  std::vector<std::unique_ptr<HotkeyBinding>> bindings_; // stable addresses: OBS keeps the pointers
  std::vector<obs_hotkey_id> hotkeys_;
  std::vector<obs_hotkey_pair_id> hotkeyPairs_;

  core::AudioRing ring_;
  AudioTap tap_;
  std::uint32_t sampleRate_ = 48000;
  TextureInput textureInput_;

  // UI -> worker
  AtomicPointer<std::shared_ptr<const core::Settings>> pendingSettings_;
  std::atomic<std::uint32_t> outWidth_{1920};
  std::atomic<std::uint32_t> outHeight_{1080};
  std::atomic<float> fade_{1.0F};
  std::atomic<bool> fadeToBlack_{false}; ///< `fade_mode`: Fade keeps covering what is below (D44).
  std::atomic<bool> showStatus_{true};
  std::atomic<std::int64_t> visualOffsetNs_{0};

  // worker
  std::thread worker_;
  mutable std::mutex queueMutex_;
  std::deque<core::AppliedCommand> queue_;
  std::atomic<std::uint32_t> wakeSeq_{0};
  std::atomic<bool> stop_{false};
  core::Settings settings_;
  bool haveSettings_ = false;
  std::array<std::unique_ptr<engine::Deck>, 2> decks_;
  std::array<DeckFeed, 2> deckFeeds_; // whether each deck is meant to be pulling audio: for audio_skipped_frames
  std::array<Slot, 2> slots_;
  int live_ = 0;
  bool decksReady_ = false;
  bool liveStarted_ = false;
  Clock::time_point nextDeckAttempt_{};
  int deckAttempts_ = 0;
  std::string folder_;
  std::unique_ptr<core::Playlist> playlist_;
  std::shared_ptr<ChoiceWatch> choiceWatch_ = std::make_shared<ChoiceWatch>(); // the loader answers in it
  core::PresetFilter filter_;
  std::uint64_t choiceAsk_ = 0;  // the newest question
  std::uint64_t choiceList_ = 0; // the first question about the present playlist: older answers are about another
  std::shared_ptr<const StripChoice> choice_;
  Clock::time_point choiceAskedAt_{};
  std::deque<core::AppliedCommand> commands_; // taken from queue_, in order
  std::vector<std::string> textureDirs_;
  std::mt19937 rng_{testSeed()}; // MILKDOBS_TEST_SEED makes T20's random presets repeatable; otherwise random
  std::uint64_t nextToken_ = 1;
  const std::uint32_t directorSeed_ = testSeed();
  std::unique_ptr<core::StripDirector> director_;
  std::unique_ptr<core::StripAnalysis> analysis_;
  std::int64_t configuredInterval_ = 0;
  bool configuredShowing_ = false;
  std::int64_t lastStepV_ = 0;
  std::string wantCue_;      // the preset the Director wants on CUE ("": none)
  bool macrosResent_ = false; // saveMacros was asked again for settings that name another preset
  bool cueReported_ = true;  // the Director knows how that load ended
  PendingTake pending_;      // fired, waiting for the incoming deck's fresh frames
  PendingTake running_;      // on screen now, until settleV_
  std::int64_t settleV_ = 0; // when the outgoing deck stops contributing (0: no take is running)
  Preroll preroll_ = Preroll::None;
  std::uint64_t heldToken_ = 0; // MILKDOBS_TEST_SLOW_CUE: the load whose READY is being held back
  std::int64_t heldUntilV_ = 0;
  Clock::time_point prerollSince_{};
  std::uint64_t publishedBefore_ = 0;
  std::uint32_t snapshotBefore_ = 0;
  std::array<std::uint64_t, 2> burnsRequested_{};
  std::string initialPreset_;
  std::optional<core::SavedCue> cueToRestore_; // from the loaded settings, until the Director has it
  core::SavedCue notedCue_;                    // what cueId_ was made from
  std::string notedCueFolder_;
  Clock::time_point lastTapCheck_{};
  // What the bus was last told about this strip (worker thread only).
  std::uint64_t appliedOrder_ = 0;
  bool followLeader_ = false;
  bool reportShuffle_ = true;
  bool reportedHold_ = false;
  bool liveFavourite_ = false;                 // of the last snapshot
  std::optional<bool> reportedFavourite_ = false; // unset: the bus may be wrong, report again
  bool reportedBlackout_ = false;
  bool reportedActive_ = false;
  SourceStatus shownStatus_ = SourceStatus::Starting;
  std::string shownDetail_ = "-";
  std::string interopReason_; // why zero-copy was asked for and is not used ("": it is, or it was not asked for)
  const InteropTestFault interopFault_ = testInteropFault();
  std::atomic<std::uint64_t> takes_{0}; // the worker writes, statsLine() reads
  std::atomic<std::uint64_t> cueFailures_{0};
  std::atomic<std::uint64_t> cueSlowTakes_{0};
  std::atomic<std::uint64_t> onsets_{0};

  mutable std::mutex infoMutex_; // live/cue names for save, properties and stats; never the render path
  std::string liveId_;
  std::string cueId_; // what `preset_cue` saves, and its kind
  core::SavedCue::Kind cueKind_ = core::SavedCue::Kind::None;
  bool cueKnown_ = false; // false: the loaded settings still say it
  std::string statusDetail_;
  std::shared_ptr<const std::vector<std::string>> presetTags_;
  std::string livePath_; // of the preset whose name the snapshot carries

  // worker -> graphics
  std::array<std::atomic<engine::Deck*>, 2> deckPtrs_{};
  std::atomic<int> inUse_{0};
  std::atomic<std::uint32_t> deckEpoch_{0}; // moves when decks are destroyed: frames acquired before that are gone
  core::SeqlockSnapshot<ComposeState> compose_;
  std::uint32_t composeGeneration_ = 0;
  core::SeqlockSnapshot<core::MusicView> music_; // also read by both decks and the ControlBus
  core::SeqlockSnapshot<Knobs> knobs_;
  core::SeqlockSnapshot<core::ClockView> driftClock_; ///< The leader's grid for a follower, else this source's own.
  std::array<core::SeqlockSnapshot<MacroValues>, 2> deckMacros_;
  core::SeqlockSnapshot<core::VisualControls> lookTarget_;
  core::StripSnapshotCell snapshot_;
  std::atomic<float> crossGain_{1.0F}; ///< The crossfader's part (D27). The strip's own Fade never changes.
  std::atomic<float> blackout_{0.0F};
  std::atomic<bool> blackoutOpaque_{false};
  core::FrameMailbox statusMailbox_;
  std::atomic<SourceStatus> status_{SourceStatus::Starting};

  // graphics -> others
  std::atomic<std::int64_t> currentV_{0};
  std::atomic<std::int64_t> intervalNs_{16'666'667};
  std::atomic<std::uint64_t> ticks_{0};
  std::atomic<bool> showing_{false};
  std::atomic<std::uint64_t> framesShown_{0};
  std::atomic<std::uint64_t> repeats_{0};
  std::atomic<std::int64_t> firedV_{0}; // the video time of the first frame that showed the newest take
  // When each repeat happened (steady clock, ns), so the summary at destroy can tell the repeats whose own frame was
  // too heavy for the tick (docs/11 T20) from the others. A store into a preallocated slot: render-path safe.
  static constexpr std::size_t kRepeatLog = 8192;
  std::array<std::atomic<std::int64_t>, kRepeatLog> repeatTimes_{};
  // What the source and the visible deck looked like at each repeat, for the offline diagnosis (docs/11 T20, finding 4f).
  // Written by the graphics thread only, read at destroy after it has stopped: no atomics needed, no allocation later.
  struct RepeatRecord {
    std::int64_t wallNs = 0;        // steady clock when video_render found nothing new
    std::int64_t videoNs = 0;       // OBS video time of this tick
    std::int64_t staleVideoNs = 0;  // video time of the frame being shown again
    std::int64_t tickGapNs = 0;     // wall time since the previous video_tick (a late OBS tick shows up here)
    std::uint64_t tick = 0;
    std::uint64_t staleNumber = 0;  // that frame's number
    std::uint64_t deckFrames = 0;   // frames the deck had rendered by now
    std::uint64_t throttled = 0;    // ticks it skipped because the GPU was behind
    std::uint64_t skipped = 0;      // ticks it did not render at all
    std::int8_t deck = 0;
    std::uint8_t fading = 0;
    std::uint8_t rendering = 0;
    std::uint8_t state = 0;         // engine::DeckState
  };
  std::vector<RepeatRecord> repeatRecs_;
  // The wall time between consecutive video ticks: a hitch in OBS's own graphics thread, independent of the decks.
  std::int64_t lastTickWallNs_ = 0;
  std::int64_t tickGapNs_ = 0;
  std::uint64_t tickGapOver15_ = 0; // gaps over 1.5 intervals
  std::uint64_t tickGapOver25_ = 0; // gaps over 2.5 intervals
  std::int64_t tickGapMaxNs_ = 0;
  SampleRing renderUs_;

  // deck threads -> others
  std::atomic<std::uint64_t> audioLate_{0};
  std::atomic<std::uint64_t> audioSkipped_{0};
  SampleRing audioLateByUs_; // both decks write it: a statistic, so an occasional lost sample does not matter

  // Made and replaced by the worker inside the graphics context, before the deck can be seen; video_render only fills
  // and draws them (docs/05: it allocates nothing).
  std::array<gs_texture_t*, 2> tex_{nullptr, nullptr};
  std::array<int, 2> texWidth_{0, 0};
  std::array<int, 2> texHeight_{0, 0};
  gs_texture_t* statusTex_ = nullptr; // made with the source
  // Zero-copy (docs/09 Path W), made the same way: one keyed-mutex texture for each slot of the deck's mailbox, which the
  // deck writes on its own device, and the copy of the newest one that is drawn. Drawing a copy keeps the last good
  // picture when a texture is locked, and locks once for each frame however often the source is drawn.
  std::array<std::array<gs_texture_t*, core::FrameMailbox::slotCountFor(core::FrameMailbox::kMaxSlackFrames)>, 2> shared_{};
  std::array<gs_texture_t*, 2> sharedPicture_{nullptr, nullptr};
  std::atomic<bool> sharedReadFailed_{false};  // graphics -> worker: go back to readback
  std::atomic<std::uint64_t> sharedBusy_{0};   // frames not taken because the texture was locked (0 in normal use)
  std::atomic<bool> deliversShared_{false};    // both decks, for the diagnostics

  // graphics thread only
  std::uint64_t lastPulledTick_ = 0;
  std::array<core::FrameMailbox::Acquired, 2> acquired_{}; // taken in video_tick, uploaded in video_render
  std::array<bool, 2> uploadPending_{false, false};
  std::uint32_t acquiredEpoch_ = 0;
  std::array<bool, 2> haveFrame_{false, false};
  std::array<bool, 2> showsShared_{false, false}; // which texture holds the deck's picture
  FrameCap cueFrames_{kCuePreviewFps};
  std::uint64_t cueDrawnTick_ = 0; // when the cue preview was last drawn (0: never)
  int sharedBusyInARow_ = 0;
  [[maybe_unused]] std::uint64_t sharedReads_ = 0; // Windows only, like takeShared()
  Compositor compositor_;
  LookState look_;
  std::int64_t lastLookV_ = 0;
  std::uint32_t firedGeneration_ = 0;
  gs_eparam_t* defaultImage_ = nullptr;
  gs_eparam_t* opaqueImage_ = nullptr;
};

// ---------------------------------------------------------------------------------------------------------
// Construction and teardown

VisualizerSource::VisualizerSource(obs_data_t* settings, obs_source_t* source)
    : source_(source), ring_(kRingFrames, 2, audio_output_get_sample_rate(obs_get_audio())), tap_(ring_),
      textureInput_(source) {
  uuid_ = obs_source_get_uuid(source);
  const char* name = obs_source_get_name(source);
  name_ = name != nullptr ? name : "";
  sampleRate_ = audio_output_get_sample_rate(obs_get_audio());
  repeatRecs_.resize(kRepeatLog);
  ComposeState none;
  compose_.publish(none);

  obs_enter_graphics();
  defaultImage_ = gs_effect_get_param_by_name(obs_get_base_effect(OBS_EFFECT_DEFAULT), "image");
  opaqueImage_ = gs_effect_get_param_by_name(obs_get_base_effect(OBS_EFFECT_OPAQUE), "image");
  statusTex_ = gs_texture_create(kStatusWidth, kStatusHeight, GS_BGRA, 1, nullptr, GS_DYNAMIC);
  obs_leave_graphics();

  // The documented default audio input is the first desktop-audio source (docs/05). "" means "not chosen
  // yet"; the list stores "none" for an explicit None.
  if (std::strlen(obs_data_get_string(settings, "audio_source_uuid")) == 0) {
    obs_source_t* desktop = obs_get_output_source(1);
    if (desktop != nullptr) {
      obs_data_set_string(settings, "audio_source_uuid", obs_source_get_uuid(desktop));
      obs_data_set_string(settings, "audio_source_name", obs_source_get_name(desktop));
      obs_source_release(desktop);
    }
  }
  analysis_ = std::make_unique<core::StripAnalysis>(static_cast<double>(sampleRate_));
  update(settings);
}

VisualizerSource::~VisualizerSource() = default;

void VisualizerSource::start(Holder* holder) {
  holder_ = holder;
  registerHotkeys();
  const std::uint32_t position = Runtime::instance().addStrip(uuid_, holder->self);
  blog(LOG_INFO, "[milkdobs] source '%s' (%s) created, strip %u", name_.c_str(), uuid_.c_str(), position);
  worker_ = std::thread([this] { workerMain(); });
}

void VisualizerSource::registerHotkeys() {
  // The names and what they do come from core::HotkeyMap (docs/05 "Hotkeys for each source": a persisted contract).
  static const auto run = [](void* data) {
    const auto& binding = *static_cast<HotkeyBinding*>(data);
    auto& self = *binding.holder->self;
    for (const core::Command& command : core::buildHotkeyCommands(binding.action, core::TargetStrip{self.uuid_})) {
      self.submit(command);
    }
  };
  const auto bind = [&](const std::string& name) -> HotkeyBinding* {
    const auto action = core::parseHotkey(name);
    if (!action) {
      return nullptr;
    }
    bindings_.push_back(std::make_unique<HotkeyBinding>(HotkeyBinding{holder_, *action}));
    return bindings_.back().get();
  };
  const auto label = [](const std::string& name) { return obs_module_text(("MilkDOBS.Hotkey." + name.substr(9)).c_str()); };
  const auto& names = core::sourceHotkeyNames();
  for (std::size_t i = 0; i < names.size(); ++i) {
    const std::string& name = names[i];
    HotkeyBinding* first = bind(name);
    if (first == nullptr) {
      continue;
    }
    if (i + 1 < names.size() && names[i + 1] == name + "_off") {
      const std::string& off = names[++i];
      HotkeyBinding* second = bind(off);
      const auto pressed = [](void* data, obs_hotkey_pair_id, obs_hotkey_t*, bool down) {
        if (down) {
          run(data);
        }
        return down;
      };
      hotkeyPairs_.push_back(obs_hotkey_pair_register_source(source_, name.c_str(), label(name), off.c_str(), label(off),
                                                             pressed, pressed, first, second));
    } else {
      hotkeys_.push_back(obs_hotkey_register_source(
          source_, name.c_str(), label(name),
          [](void* data, obs_hotkey_id, obs_hotkey_t*, bool down) {
            if (down) {
              run(data);
            }
          },
          first));
    }
  }
}

void VisualizerSource::shutdown() {
  // docs/02 lifecycle "destroy": stop the inputs first, then join, then free GPU objects. No OBS lock is held.
  for (const auto id : hotkeys_) {
    obs_hotkey_unregister(id); // waits out a running hotkey callback
  }
  for (const auto id : hotkeyPairs_) {
    obs_hotkey_pair_unregister(id);
  }
  hotkeys_.clear();
  hotkeyPairs_.clear();
  Runtime::instance().removeStrip(uuid_);
  tap_.detach();
  stop_.store(true, std::memory_order_release);
  wakeWorker();
  if (worker_.joinable()) {
    worker_.join(); // the worker stops and joins both decks before it returns
  }
  blog(LOG_INFO, "[milkdobs] source '%s' destroyed: %s", name_.c_str(), statsLine().c_str());
  obs_enter_graphics();
  for (auto& t : tex_) {
    gs_texture_destroy(t);
    t = nullptr;
  }
  gs_texture_destroy(statusTex_);
  statusTex_ = nullptr;
  obs_leave_graphics();
  freeSharedTextures(0);
  freeSharedTextures(1);
  textureInput_.release();
}

// ---------------------------------------------------------------------------------------------------------
// OBS UI thread

void VisualizerSource::update(obs_data_t* data) {
  const core::LoadResult loaded = core::loadSettings(readSettings(data));
  for (const auto& issue : loaded.issues) {
    if (issue.kind != core::IssueKind::Migrated) {
      blog(LOG_WARNING, "[milkdobs] %s: setting '%s' reset to its default (%s)", name_.c_str(), issue.key.c_str(),
           issue.detail.c_str());
    }
  }
  const core::Settings& s = loaded.settings;
  std::uint32_t w = static_cast<std::uint32_t>(s.integer("width"));
  std::uint32_t h = static_cast<std::uint32_t>(s.integer("height"));
  if (s.text("size_mode") == "canvas") {
    obs_video_info ovi{};
    if (obs_get_video_info(&ovi)) {
      w = ovi.base_width;
      h = ovi.base_height;
    }
  }
  outWidth_.store(std::max<std::uint32_t>(w, 16), std::memory_order_relaxed);
  outHeight_.store(std::max<std::uint32_t>(h, 16), std::memory_order_relaxed);
  fade_.store(static_cast<float>(s.number("fade")), std::memory_order_relaxed);
  fadeToBlack_.store(s.text("fade_mode") == "black", std::memory_order_relaxed);
  showStatus_.store(s.boolean("show_status"), std::memory_order_relaxed);
  visualOffsetNs_.store(s.integer("visual_offset_ms") * 1'000'000, std::memory_order_relaxed);
  tap_.setGain(static_cast<float>(std::pow(10.0, s.number("audio_gain_db") / 20.0)));
  tap_.setIgnoreMute(s.boolean("audio_ignore_mute"));
  pendingSettings_.store(std::make_shared<const core::Settings>(s));
  wakeWorker();
}

void VisualizerSource::wakeWorker() noexcept {
  wakeSeq_.fetch_add(1, std::memory_order_release);
  wakeSeq_.notify_one();
}

void VisualizerSource::save(obs_data_t* data) {
  const std::lock_guard lock(infoMutex_);
  // Defaults are not saved, so a document says which version wrote it only if this does. Never lowered (05).
  obs_data_set_int(data, "settings_version",
                   std::max<long long>(obs_data_get_int(data, "settings_version"), core::kSettingsVersion));
  // `data` still holds what was loaded. Until LIVE is up and the saved cue has been handed to the Director it stays: a save
  // in between must not lose either (T50).
  if (!liveId_.empty()) {
    obs_data_set_string(data, "preset_live", liveId_.c_str());
  }
  if (cueKnown_) {
    obs_data_set_string(data, "preset_cue", cueId_.c_str());
    obs_data_set_string(data, "preset_cue_kind", std::string(core::savedCueKindName(cueKind_)).c_str());
  }
}

void VisualizerSource::submit(core::Verb verb, core::Origin origin, std::optional<bool> blend,
                              std::optional<core::Quantize> quantize) {
  core::Command command;
  command.target = core::TargetStrip{uuid_};
  command.verb = verb;
  command.origin = origin;
  command.args.blend = blend;
  command.args.quantize = quantize;
  submit(command);
}

void VisualizerSource::submit(const core::Command& command) {
  const core::Result result = Runtime::instance().bus().submit(command);
  if (result.outcome == core::Outcome::Rejected) {
    blog(LOG_WARNING, "[milkdobs] %s: %s rejected (%s)", name_.c_str(), std::string(core::verbName(command.verb)).c_str(),
         std::string(core::reasonName(result.reason)).c_str());
  }
}

void VisualizerSource::enqueue(const core::AppliedCommand& command) {
  {
    const std::lock_guard lock(queueMutex_);
    queue_.push_back(command);
  }
  wakeWorker();
}

// ---------------------------------------------------------------------------------------------------------
// OBS graphics thread: lock-free, no allocation in the steady state, no logging, no waiting.

void VisualizerSource::videoTick() {
  const auto v = static_cast<std::int64_t>(obs_get_video_frame_time());
  const auto interval = static_cast<std::int64_t>(obs_get_frame_interval_ns());
  currentV_.store(v, std::memory_order_relaxed);
  intervalNs_.store(interval, std::memory_order_relaxed);
  ticks_.fetch_add(1, std::memory_order_release);
  Runtime::instance().noteVideoTime(v, interval);
  const bool showing = obs_source_showing(source_);
  showing_.store(showing, std::memory_order_relaxed);
  wakeWorker(); // the Director steps once for each frame, shown or not
  if (!showing) {
    lastTickWallNs_ = 0;
    return; // decks park: with no tick they render nothing (docs/02 show/hide)
  }
  if (lastTickWallNs_ == 0) { // OBS did not show the strip: what its decks pass over is not lost audio
    for (DeckFeed& feed : deckFeeds_) {
      feed.resumed();
    }
  }
  {
    const std::int64_t wall = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
    tickGapNs_ = lastTickWallNs_ != 0 ? wall - lastTickWallNs_ : 0;
    lastTickWallNs_ = wall;
    tickGapMaxNs_ = std::max(tickGapMaxNs_, tickGapNs_);
    tickGapOver15_ += tickGapNs_ > interval * 3 / 2 ? 1U : 0U;
    tickGapOver25_ += tickGapNs_ > interval * 5 / 2 ? 1U : 0U;
  }
  inUse_.fetch_add(1, std::memory_order_seq_cst);
  forgetDestroyedDecks();
  // Take this tick's frames BEFORE waking the decks (docs/04, finding 5a). A deck publishes about 1 ms after its tick,
  // which is also when video_render runs: read there, the mailbox race showed a frame one tick early now and then, and
  // the next tick had nothing new. Here the last publish is most of an interval old and the next cannot have started.
  for (std::size_t i = 0; i < deckPtrs_.size(); ++i) {
    engine::Deck* deck = deckPtrs_[i].load(std::memory_order_seq_cst);
    if (deck != nullptr) {
      acquired_[i] = deck->mailbox().acquire(); // swaps an index: no copy
      uploadPending_[i] = uploadPending_[i] || acquired_[i].fresh;
    }
  }
  for (auto& ptr : deckPtrs_) {
    engine::Deck* deck = ptr.load(std::memory_order_seq_cst);
    if (deck != nullptr) {
      deck->tick(v, interval);
    }
  }
  inUse_.fetch_sub(1, std::memory_order_seq_cst);
}

/// Call with inUse_ held. A frame acquired from a deck that has been destroyed since is freed memory: drop it, and the
/// texture's claim to be that deck's picture.
void VisualizerSource::forgetDestroyedDecks() {
  const std::uint32_t epoch = deckEpoch_.load(std::memory_order_seq_cst);
  if (epoch != acquiredEpoch_) {
    acquiredEpoch_ = epoch;
    acquired_ = {};
    uploadPending_ = {};
    haveFrame_ = {};
    sharedBusyInARow_ = 0;
  }
}

/// Copies the frame in shared texture `sharedSlot` into the deck's picture, on the GPU. It never waits: if the deck's device
/// holds the texture (which the mailbox rules out in normal use) the last picture stays.
bool VisualizerSource::takeShared([[maybe_unused]] std::size_t i, [[maybe_unused]] int sharedSlot) {
#ifdef _WIN32
  const auto slot = static_cast<std::size_t>(sharedSlot);
  gs_texture_t* from = slot < shared_[i].size() ? shared_[i][slot] : nullptr;
  if (from == nullptr || sharedPicture_[i] == nullptr) {
    return false;
  }
  const bool forced = interopFault_.read && ++sharedReads_ > 300;
  if (forced || gs_texture_acquire_sync(from, 0, 0) != 0) {
    sharedBusy_.fetch_add(1, std::memory_order_relaxed);
    if (++sharedBusyInARow_ >= engine::FramePublisher::kMaxBusyInARow) {
      sharedReadFailed_.store(true, std::memory_order_release);
    }
    return false;
  }
  gs_copy_texture(sharedPicture_[i], from);
  gs_texture_release_sync(from, 0);
  sharedBusyInARow_ = 0;
  showsShared_[i] = true;
  return true;
#else
  return false; // never asked for: makeSharedTextures() refuses here
#endif
}

/// Makes the frame acquired from deck `i` its picture, if there is a new one. False: nothing new.
bool VisualizerSource::takePicture(std::size_t i, bool onAir) {
  const core::MailboxFrame* frame = uploadPending_[i] ? acquired_[i].frame : nullptr;
  if (frame == nullptr) {
    return false;
  }
  if (frame->sharedSlot >= 0) {
    if (!takeShared(i, frame->sharedSlot)) {
      return false;
    }
  } else if (frame->rgba.empty()) {
    return false;
  } else if (tex_[i] != nullptr && texWidth_[i] == frame->width && texHeight_[i] == frame->height) {
    // Bottom row first (glReadPixels order): OBS flips while uploading (docs/09 Path R).
    gs_texture_set_image(tex_[i], frame->rgba.data(), static_cast<std::uint32_t>(frame->width) * 4, true);
    showsShared_[i] = false;
  } else {
    uploadPending_[i] = false; // makeDeckTexture() gave this deck a texture of its own size: any other is not shown
    return true;
  }
  uploadPending_[i] = false;
  haveFrame_[i] = true;
  if (onAir) {
    framesShown_.fetch_add(1, std::memory_order_release);
  }
  return true;
}

/// While OBS does not show the strip, video_tick leaves the mailboxes alone, but the dock may still draw it: then the
/// frame its decks parked with is taken here. Call with inUse_ held; the graphics thread is the only reader either way.
void VisualizerSource::acquireHidden(std::size_t i, engine::Deck* deck) noexcept {
  if (deck != nullptr && !showing_.load(std::memory_order_relaxed)) {
    acquired_[i] = deck->mailbox().acquire();
    uploadPending_[i] = uploadPending_[i] || acquired_[i].fresh;
  }
}

/// Once per frame that OBS shows: the preset texture, for the decks that render and sample it.
void VisualizerSource::feedTextureInput() {
  const std::uint64_t tick = ticks_.load(std::memory_order_relaxed);
  const bool cueWatched = cueDrawnTick_ != 0 && tick - cueDrawnTick_ < 30;
  std::array<engine::Deck*, 2> wanted{};
  inUse_.fetch_add(1, std::memory_order_seq_cst);
  for (std::size_t i = 0; i < wanted.size(); ++i) {
    engine::Deck* deck = deckPtrs_[i].load(std::memory_order_seq_cst);
    wanted[i] = deck != nullptr && deck->samplesInput() && (deck->rendering() || cueWatched) ? deck : nullptr;
  }
  const bool any = wanted[0] != nullptr || wanted[1] != nullptr;
  if (any) {
    textureInput_.deliver(wanted);
  }
  inUse_.fetch_sub(1, std::memory_order_seq_cst); // before other sources render: the worker may be waiting for the decks
  if (any) {
    textureInput_.capture(width(), height());
  } else {
    textureInput_.idle();
  }
}

void VisualizerSource::drawCue() {
  const core::StripSnapshot strip = snapshot_.read();
  if (strip.cueState != core::CueStateKind::Ready && strip.cueState != core::CueStateKind::Armed) {
    return; // the CUE deck then holds the previous LIVE preset, or one that is still being prepared
  }
  const ComposeState cs = compose_.read();
  const std::int64_t v = currentV_.load(std::memory_order_relaxed);
  if (cs.live < 0 || blending(cs, v)) {
    return; // both decks are on screen
  }
  const int cue = 1 - cs.live;
  const auto i = static_cast<std::size_t>(cue);
  cueDrawnTick_ = ticks_.load(std::memory_order_relaxed);
  inUse_.fetch_add(1, std::memory_order_seq_cst);
  forgetDestroyedDecks();
  engine::Deck* deck = deckPtrs_[i].load(std::memory_order_seq_cst);
  if (deck != nullptr) {
    acquireHidden(i, deck);
    (void)takePicture(i, false);
    if (!deck->rendering() && cueFrames_.due(v)) {
      deck->requestFrame(); // at the next tick; a hidden strip gets none and keeps the picture it was prepared with
    }
  }
  inUse_.fetch_sub(1, std::memory_order_seq_cst);
  gs_texture_t* picture = deck != nullptr && haveFrame_[i] ? pictureOf(cue) : nullptr;
  if (picture == nullptr) {
    return;
  }
  const bool srgb = gs_framebuffer_srgb_enabled();
  gs_enable_framebuffer_srgb(false); // the values go through as they are
  gs_effect_t* effect = obs_get_base_effect(OBS_EFFECT_OPAQUE);
  gs_effect_set_texture(opaqueImage_, picture);
  while (gs_effect_loop(effect, "Draw")) {
    gs_draw_sprite(picture, 0, width(), height());
  }
  gs_enable_framebuffer_srgb(srgb);
}

void VisualizerSource::pullDeck(int index, bool countsRepeats, bool fading) {
  engine::Deck* deck = deckPtrs_[static_cast<std::size_t>(index)].load(std::memory_order_seq_cst);
  const auto i = static_cast<std::size_t>(index);
  if (deck == nullptr) {
    haveFrame_[i] = false;
    return;
  }
  acquireHidden(i, deck);
  const core::FrameMailbox::Acquired acquired = acquired_[i];
  // A dock thumbnail draws a hidden strip too: its decks are parked, so nothing new is not a repeat.
  if (!takePicture(i, true) && countsRepeats && haveFrame_[i] && showing_.load(std::memory_order_relaxed)) {
    const std::uint64_t slot = repeats_.fetch_add(1, std::memory_order_relaxed);
    if (slot < kRepeatLog) {
      const std::int64_t wall =
          std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
      repeatTimes_[slot].store(wall, std::memory_order_relaxed);
      RepeatRecord& rec = repeatRecs_[slot];
      rec.wallNs = wall;
      rec.videoNs = currentV_.load(std::memory_order_relaxed);
      rec.tickGapNs = tickGapNs_;
      rec.tick = ticks_.load(std::memory_order_relaxed);
      rec.staleVideoNs = acquired.frame != nullptr ? acquired.frame->videoTimeNs : 0;
      rec.staleNumber = acquired.frame != nullptr ? acquired.frame->number : 0;
      rec.deckFrames = deck->framesRendered();
      rec.throttled = deck->gpuThrottledTicks();
      rec.skipped = deck->ticksSkipped();
      rec.deck = static_cast<std::int8_t>(index);
      rec.fading = fading ? 1 : 0;
      rec.rendering = deck->rendering() ? 1 : 0;
      rec.state = static_cast<std::uint8_t>(deck->state());
    }
  }
}

void VisualizerSource::drawStatus(std::uint32_t w, std::uint32_t h) {
  if (statusTex_ == nullptr || !showStatus_.load(std::memory_order_relaxed)) {
    return;
  }
  gs_effect_t* effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
  gs_effect_set_texture(defaultImage_, statusTex_);
  while (gs_effect_loop(effect, "Draw")) {
    gs_draw_sprite(statusTex_, 0, w, h);
  }
}

void VisualizerSource::videoRender() {
  const std::uint64_t start = os_gettime_ns();
  const ComposeState cs = compose_.read();
  const std::int64_t v = currentV_.load(std::memory_order_relaxed);
  const std::uint64_t tick = ticks_.load(std::memory_order_acquire);
  const bool fading = blending(cs, v);
  const bool started = takeStarted(cs, v);
  const bool newFrame = tick != lastPulledTick_;
  if (started && cs.from >= 0 && cs.generation != firedGeneration_) {
    firedGeneration_ = cs.generation;
    firedV_.store(v, std::memory_order_release); // measured where it is seen (docs/11 T14)
  }

  // Take the newest frames once per OBS frame, however many times the source is drawn (projectors, scenes).
  if (newFrame) {
    lastPulledTick_ = tick;
    inUse_.fetch_add(1, std::memory_order_seq_cst);
    forgetDestroyedDecks();
    // A repeat counts for the deck the viewer is looking at: the outgoing one until the take starts.
    if (cs.live >= 0) {
      pullDeck(cs.live, started, fading);
    }
    if (fading) {
      pullDeck(cs.from, !started, fading);
    }
    inUse_.fetch_sub(1, std::memory_order_seq_cst);
    const core::FrameMailbox::Acquired card = statusMailbox_.acquire();
    if (card.fresh && card.frame != nullptr && !card.frame->rgba.empty() && statusTex_ != nullptr) {
      gs_texture_set_image(statusTex_, card.frame->rgba.data(), kStatusWidth * 4, false);
    }
  }

  const std::uint32_t w = width();
  const std::uint32_t h = height();
  const bool liveReady = cs.live >= 0 && haveFrame_[static_cast<std::size_t>(cs.live)] &&
                         pictureOf(cs.live) != nullptr;
  if (newFrame) {
    const float dt = lastLookV_ != 0 ? static_cast<float>(static_cast<double>(v - lastLookV_) * 1e-9) : 0.0F;
    lastLookV_ = v;
    (void)look_.advance(lookTarget_.read(), dt);
  }
  if (!liveReady || statusBlocksPicture(status_.load(std::memory_order_relaxed)) || !effectsReady()) {
    drawStatus(w, h);
  } else {
    Compositor::Frame frame;
    frame.live = pictureOf(cs.live);
    if (fading && haveFrame_[static_cast<std::size_t>(cs.from)] && pictureOf(cs.from) != nullptr) {
      frame.from = pictureOf(cs.from);
      frame.weights = core::evaluateBlend(cs.curve, liveWeight(cs, v));
      frame.lumaWipe = cs.curve == core::TransitionKind::LumaWipe;
    }
    const float dark = blackout_.load(std::memory_order_relaxed);
    const bool opaque = blackoutOpaque_.load(std::memory_order_relaxed);
    const double fade = fade_.load(std::memory_order_relaxed);
    const double gain = crossGain_.load(std::memory_order_relaxed);
    frame.level = static_cast<float>(core::pictureLevel(fade, gain, dark));
    frame.opacity = static_cast<float>(
        core::pictureOpacity(fade, gain, fadeToBlack_.load(std::memory_order_relaxed), opaque ? 0.0F : dark));
    frame.width = w;
    frame.height = h;
    compositor_.draw(frame, look_, newFrame);
  }
  if (newFrame && showing_.load(std::memory_order_relaxed)) {
    feedTextureInput();
  }
  renderUs_.add(static_cast<std::uint32_t>(std::min<std::uint64_t>((os_gettime_ns() - start) / 1000, 0xFFFFFFFFULL)));
}

// ---------------------------------------------------------------------------------------------------------
// Worker thread

bool VisualizerSource::stopping() const { return stop_.load(std::memory_order_acquire); }

void VisualizerSource::setStatus(SourceStatus status, const std::string& detail) {
  if (status == shownStatus_ && detail == shownDetail_) {
    return;
  }
  shownStatus_ = status;
  shownDetail_ = detail;
  status_.store(status, std::memory_order_release);
  {
    const std::lock_guard lock(infoMutex_);
    statusDetail_ = detail;
  }
  const std::string name(statusName(status));
  blog(status == SourceStatus::Ok || status == SourceStatus::Starting ? LOG_INFO : LOG_WARNING,
       "[milkdobs] %s: status %s%s%s", name_.c_str(), name.c_str(), detail.empty() ? "" : ": ", detail.c_str());
  core::MailboxFrame& card = statusMailbox_.beginWrite();
  if (renderStatusImage(name, detail, card.rgba)) {
    card.width = kStatusWidth;
    card.height = kStatusHeight;
    statusMailbox_.commit();
  }
  Runtime::instance().bus().report(core::StatusEvent{uuid_, name, detail});
}

std::string VisualizerSource::presetId(const std::string& path) const {
  // Persist folder-relative IDs, never absolute machine paths (docs/05 save/load).
  std::error_code ec;
  const fs::path rel = fs::relative(utf8Path(path), utf8Path(folder_), ec);
  if (ec || rel.empty() || utf8String(rel).rfind("..", 0) == 0) {
    return path;
  }
  return utf8String(rel);
}

std::string VisualizerSource::resolvePresetId(const std::string& id) const {
  if (id.empty()) {
    return {};
  }
  const fs::path p = utf8Path(id);
  return p.is_absolute() ? utf8String(p) : utf8String(utf8Path(folder_) / p);
}

engine::Deck::Config VisualizerSource::deckConfig(int index) {
  engine::Deck::Config c;
  c.name = shortId(uuid_) + (index == 0 ? "-A" : "-B");
  c.width = static_cast<int>(width());
  c.height = static_cast<int>(height());
  obs_video_info ovi{};
  c.fps = obs_get_video_info(&ovi) && ovi.fps_den != 0 ? static_cast<int>(ovi.fps_num / ovi.fps_den) : 60;
  c.warmupFrames = 3;
  c.maxFramesInFlight = 2;
  c.deliverySlackFrames = static_cast<int>(settings_.integer("delivery_slack_frames")); // 1 by default: D16
  c.threadPriority = index == live_ ? 1 : -1; // docs/02 "Thread priorities"
  c.traceCapacity = deckTraceCapacity(isTestRun());
  c.textureSearchPaths = textureDirs_;
  auto drift = std::make_shared<core::MacroDrift>(); // this deck's thread only
  c.inputs = [this, index, drift](std::int64_t v) {
    const core::MusicView music = music_.read();
    const Knobs knobs = knobs_.read();
    engine::FrameInputs inputs;
    inputs.music = core::musicVariablesAt(music.clock, music.onset, v);
    const MacroValues macros = deckMacros_[static_cast<std::size_t>(index)].read();
    core::DriftFrame frame;
    frame.values = macros.value;
    frame.named = macros.named;
    frame.preset = macros.preset;
    frame.seed = macros.seed;
    frame.amount = knobs.drift;
    frame.every = knobs.driftEvery;
    frame.clock = driftClock_.read();
    frame.frameNs = v;
    const auto drifted = drift->apply(frame);
    std::copy(drifted.begin(), drifted.end(), inputs.macros.begin());
    inputs.speed = knobs.speed;
    return inputs;
  };
  const std::size_t firstFeed = static_cast<std::size_t>(sampleRate_ / static_cast<std::uint32_t>(std::max(c.fps, 1)));
  auto cursor = std::make_shared<PcmCursor>(); // this deck's thread only
  DeckFeed* feed = &deckFeeds_[static_cast<std::size_t>(index)];
  feed->setRendering(false); // a new deck is parked
  c.pcm = [this, cursor, firstFeed, feed](std::int64_t v, float* out, std::size_t maxFrames) -> std::size_t {
    PcmCounters counters;
    const std::size_t n = pullPcm(ring_, *cursor, v - visualOffsetNs_.load(std::memory_order_relaxed), out, maxFrames,
                                  firstFeed, counters, feed->state());
    if (counters.late != 0) {
      audioLate_.fetch_add(counters.late, std::memory_order_relaxed);
      audioLateByUs_.add(static_cast<std::uint32_t>(std::clamp<std::int64_t>(counters.lateByNs / 1000, 0, 10'000'000)));
    }
    if (counters.skippedFrames != 0) {
      audioSkipped_.fetch_add(counters.skippedFrames, std::memory_order_relaxed);
    }
    return n;
  };
  return c;
}

/// Gives deck `slot` a texture of its size. It holds OBS's graphics lock for one texture creation, and only when the size
/// changed. The deck must not be in deckPtrs_ yet.
bool VisualizerSource::makeDeckTexture(std::size_t slot, int width, int height) {
  if (tex_[slot] != nullptr && texWidth_[slot] == width && texHeight_[slot] == height) {
    return true; // only this thread writes them, so reading here needs no lock
  }
  obs_enter_graphics();
  gs_texture_destroy(tex_[slot]);
  tex_[slot] = gs_texture_create(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), GS_RGBA, 1,
                                 nullptr, GS_DYNAMIC);
  texWidth_[slot] = width;
  texHeight_[slot] = height;
  const bool made = tex_[slot] != nullptr;
  obs_leave_graphics();
  return made;
}

void VisualizerSource::freeSharedTextures(std::size_t slot) {
  if (sharedPicture_[slot] == nullptr && shared_[slot][0] == nullptr) {
    return;
  }
  obs_enter_graphics();
  for (auto& t : shared_[slot]) {
    gs_texture_destroy(t);
    t = nullptr;
  }
  gs_texture_destroy(sharedPicture_[slot]);
  sharedPicture_[slot] = nullptr;
  obs_leave_graphics();
}

/// Makes the textures for zero-copy delivery of deck `slot` and says where the deck finds them. Empty, with the reason, if
/// OBS cannot share textures. Like makeDeckTexture() it holds the graphics lock for one texture at a time.
std::optional<engine::InteropTarget> VisualizerSource::makeSharedTextures(std::size_t slot, [[maybe_unused]] int width,
                                                                          [[maybe_unused]] int height,
                                                                          [[maybe_unused]] std::size_t count,
                                                                          std::string& reason) {
  freeSharedTextures(slot); // never reused: after a failure a mutex may be stuck
#ifdef _WIN32
  const auto w = static_cast<std::uint32_t>(width);
  const auto h = static_cast<std::uint32_t>(height);
  engine::InteropTarget target;
  target.forced = interopFault_.engine;
  obs_enter_graphics();
  const bool d3d11 = gs_get_device_type() == GS_DEVICE_DIRECT3D_11;
  if (d3d11) {
    target.adapterLuid = engine::adapterLuidOf(gs_get_device_obj());
    sharedPicture_[slot] = gs_texture_create(w, h, GS_RGBA, 1, nullptr, 0);
  }
  bool ok = sharedPicture_[slot] != nullptr;
  obs_leave_graphics();
  if (!d3d11) {
    reason = "OBS does not render with Direct3D 11";
    return std::nullopt;
  }
  for (std::size_t i = 0; ok && i < count; ++i) {
    obs_enter_graphics();
    gs_texture_t* t = gs_texture_create(w, h, GS_RGBA, 1, nullptr, GS_SHARED_KM_TEX);
    shared_[slot][i] = t;
    // libobs locks a new keyed-mutex texture for itself; the deck's device needs it free.
    ok = t != nullptr && gs_texture_release_sync(t, 0) == 0;
    const std::uint32_t handle = ok ? gs_texture_get_shared_handle(t) : GS_INVALID_HANDLE;
    obs_leave_graphics();
    ok = ok && handle != GS_INVALID_HANDLE && handle != 0;
    target.sharedHandles.push_back(handle);
  }
  if (!ok || interopFault_.share) {
    freeSharedTextures(slot);
    reason = "OBS could not make shared textures";
    return std::nullopt;
  }
  return target;
#else
  reason = "zero-copy delivery works on Windows only";
  return std::nullopt;
#endif
}

/// Once per pass of the worker: carries out a fallback the graphics thread asked for, and notices one a deck made.
void VisualizerSource::updateDelivery() {
  const bool readFailed = sharedReadFailed_.exchange(false, std::memory_order_acq_rel);
  bool all = true;
  for (const auto& deck : decks_) {
    if (readFailed) {
      deck->requestReadback("OBS could not lock the shared textures");
    }
    if (!deck->deliversShared()) {
      all = false;
      if (interopReason_.empty()) {
        interopReason_ = settings_.text("delivery_path") == "zero_copy" ? deck->interopFailure() : std::string{};
      }
    }
  }
  deliversShared_.store(all, std::memory_order_relaxed);
  if (shownStatus_ == SourceStatus::Ok || shownStatus_ == SourceStatus::InteropFallback) {
    setPlaying();
  }
}

void VisualizerSource::setPlaying() {
  setStatus(interopReason_.empty() ? SourceStatus::Ok : SourceStatus::InteropFallback, interopReason_);
}

void VisualizerSource::tryBuildDecks() {
  if (Clock::now() < nextDeckAttempt_) {
    return;
  }
  Runtime& runtime = Runtime::instance();
  switch (runtime.glState()) {
  case Runtime::GlState::NotStarted:
  case Runtime::GlState::Pending:
    return;
  case Runtime::GlState::NoProjectM:
    setStatus(SourceStatus::NoProjectM, runtime.unavailableReason());
    nextDeckAttempt_ = Clock::now() + std::chrono::seconds(5);
    return;
  case Runtime::GlState::GlUnavailable:
    setStatus(SourceStatus::GlUnavailable, runtime.unavailableReason());
    nextDeckAttempt_ = Clock::now() + std::chrono::seconds(1);
    return;
  case Runtime::GlState::Ready:
    break;
  }
  if (!playlist_ || playlist_->empty()) {
    return; // nothing to show yet: decks are made once there is a preset (status NoPresets says why)
  }
  std::string error;
  interopReason_.clear();
  sharedReadFailed_.store(false, std::memory_order_relaxed);
  for (int i = 0; i < 2; ++i) {
    engine::Deck::Config config = deckConfig(i);
    const int deckWidth = config.width;
    const int deckHeight = config.height;
    if (settings_.text("delivery_path") == "zero_copy") {
      config.interop = makeSharedTextures(static_cast<std::size_t>(i), deckWidth, deckHeight,
                                          core::FrameMailbox::slotCountFor(config.deliverySlackFrames), interopReason_);
    } else {
      freeSharedTextures(static_cast<std::size_t>(i));
    }
    auto deck = std::make_unique<engine::Deck>(runtime.library(), *runtime.root(), std::move(config));
    bool ok = deck->start(error);
    if (ok && !makeDeckTexture(static_cast<std::size_t>(i), deckWidth, deckHeight)) {
      deck->stop();
      error = "OBS could not create a " + std::to_string(deckWidth) + "x" + std::to_string(deckHeight) + " texture";
      ok = false;
    }
    if (!ok) {
      for (auto& d : decks_) {
        if (d) {
          d->stop();
          d.reset();
        }
      }
      const int delays[] = {1, 5, 30};
      const int delay = delays[std::min(deckAttempts_, 2)];
      ++deckAttempts_;
      nextDeckAttempt_ = Clock::now() + std::chrono::seconds(delay);
      setStatus(SourceStatus::GlUnavailable, error + " (retrying in " + std::to_string(delay) + " s)");
      return;
    }
    decks_[static_cast<std::size_t>(i)] = std::move(deck);
  }
  deckAttempts_ = 0;
  slots_ = {};
  live_ = 0;
  for (std::size_t i = 0; i < 2; ++i) {
    deckPtrs_[i].store(decks_[i].get(), std::memory_order_seq_cst);
  }
  decksReady_ = true;
  liveStarted_ = false;
}

void VisualizerSource::destroyDecks() {
  for (auto& ptr : deckPtrs_) {
    ptr.store(nullptr, std::memory_order_seq_cst);
  }
  deckEpoch_.fetch_add(1, std::memory_order_seq_cst);
  ComposeState none;
  none.generation = ++composeGeneration_;
  compose_.publish(none);
  for (std::size_t i = 0; i < decks_.size(); ++i) {
    if (decks_[i]) {
      decks_[i]->requestBurn({}); // forget a picture that belongs to the other deck: it is about to be freed
    }
  }
  // The graphics thread holds a deck pointer for microseconds; wait until it has let go before stopping.
  while (inUse_.load(std::memory_order_seq_cst) != 0) {
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  struct Span {
    std::int64_t begin;
    std::int64_t end;
  };
  std::vector<Span> heavy; // frames that took 0.9 x the interval or more, of either deck
  std::vector<Span> heavyGpu; // frames whose measured GPU span was that long
  std::vector<Span> skipped; // ticks a deck did not render: a symptom, not proof of a heavy preset
  std::array<std::vector<engine::FrameTrace>, 2> traceCopy; // each deck's frames, for the per-repeat dump below
  const std::int64_t intervalNs = intervalNs_.load(std::memory_order_relaxed);
  const double intervalMs = static_cast<double>(intervalNs) / 1e6;
  for (std::size_t i = 0; i < decks_.size(); ++i) {
    auto& deck = decks_[i];
    if (!deck) {
      continue;
    }
    deck->stop();
    // Deck frame-time summary (docs/11 "deck frame time p50/p99/max"); logged here, off the render path.
    std::vector<std::uint32_t> us;
    const std::size_t n = deck->frameTraceCount();
    us.reserve(n);
    if (i < traceCopy.size()) {
      traceCopy[i].assign(deck->frameTraces().begin(), deck->frameTraces().begin() + static_cast<std::ptrdiff_t>(n));
    }
    for (std::size_t k = 0; k < n; ++k) {
      const engine::FrameTrace& trace = deck->frameTraces()[k];
      us.push_back(static_cast<std::uint32_t>(trace.renderMs * 1000.0F));
      if (trace.cpuHeavy(intervalMs)) {
        heavy.push_back({trace.startNs, trace.startNs + static_cast<std::int64_t>(trace.renderMs * 1e6F)});
      }
      // The GPU span of the frame published in this call (gpuMs < 0: none), ending about when it was published. A preset
      // that costs the GPU a whole tick throttles the deck even though the CPU time per frame is small; the bench showed
      // this is where most "unexplained" repeats came from.
      if (trace.gpuHeavy(intervalMs)) {
        // slowestGpuMs is at least gpuMs, and also covers a frame that was replaced before it was published.
        heavyGpu.push_back({trace.slowestSubmitNs, trace.slowestRetiredNs});
      }
      if (trace.skippedTicks > 0) {
        skipped.push_back({trace.startNs - intervalNs, trace.startNs});
      }
    }
    const auto s = summarizeValues(std::move(us));
    if (isTestRun()) {
      blog(LOG_INFO,
           "[milkdobs] %s deck %c: frames %llu, gpu-throttled ticks %llu, skipped ticks %llu, frame us p50 %u p99 %u max %u "
           "(traced %zu, >= 0.9 interval: %zu so far)",
           name_.c_str(), i == 0 ? 'A' : 'B', static_cast<unsigned long long>(deck->framesRendered()),
           static_cast<unsigned long long>(deck->gpuThrottledTicks()), static_cast<unsigned long long>(deck->ticksSkipped()),
           s.p50, s.p99, s.max, n, heavy.size());
    } else { // no traces: the heavy= and gpuheavy= of the repeat lines below say nothing
      blog(LOG_INFO, "[milkdobs] %s deck %c: frames %llu, gpu-throttled ticks %llu, skipped ticks %llu (frame times not traced)",
           name_.c_str(), i == 0 ? 'A' : 'B', static_cast<unsigned long long>(deck->framesRendered()),
           static_cast<unsigned long long>(deck->gpuThrottledTicks()), static_cast<unsigned long long>(deck->ticksSkipped()));
    }
    deck.reset();
  }
  // One line per repeat: "heavy=1" when a frame of either deck that took 0.9 x the interval or more overlapped the
  // three intervals before it, "gpuheavy=1" the same for a measured GPU span. T20 excuses both (a preset too heavy for
  // the tick) and reports them separately. "skipped=1" (a deck missed a tick) alone excuses nothing.
  const std::uint64_t repeats = std::min<std::uint64_t>(repeats_.load(), kRepeatLog);
  for (std::uint64_t k = 0; k < repeats; ++k) {
    const std::int64_t t = repeatTimes_[k].load(std::memory_order_relaxed);
    bool attributable = false;
    for (const Span& span : heavy) {
      attributable = attributable || (span.end >= t - 3 * intervalNs && span.begin <= t);
    }
    // The index comes first: OBS collapses log lines that start alike into "Last log entry repeated for N more lines".
    const auto justBefore = [&](const Span& span) { return span.end >= t - 3 * intervalNs && span.begin <= t; };
    const bool gpuAttributable = std::any_of(heavyGpu.begin(), heavyGpu.end(), justBefore);
    const bool afterSkip = std::any_of(skipped.begin(), skipped.end(), justBefore);
    blog(LOG_INFO, "[milkdobs] repeat #%llu %s steady_ns=%lld heavy=%d gpuheavy=%d skipped=%d", static_cast<unsigned long long>(k),
         name_.c_str(), static_cast<long long>(t), attributable ? 1 : 0, gpuAttributable ? 1 : 0, afterSkip ? 1 : 0);
    // The detail of this repeat and the visible deck's frames for the 6 ticks of video time before it (finding 4f).
    const RepeatRecord& rec = repeatRecs_[k];
    blog(LOG_INFO,
         "[milkdobs] rdetail #%llu deck=%d fading=%d rendering=%d state=%d tick=%llu v=%lld stale_v=%lld stale_age_ticks=%.2f "
         "stale_no=%llu tick_gap_ms=%.2f deck_frames=%llu throttled=%llu skipped=%llu",
         static_cast<unsigned long long>(k), static_cast<int>(rec.deck), static_cast<int>(rec.fading),
         static_cast<int>(rec.rendering), static_cast<int>(rec.state), static_cast<unsigned long long>(rec.tick),
         static_cast<long long>(rec.videoNs), static_cast<long long>(rec.staleVideoNs),
         intervalNs > 0 ? static_cast<double>(rec.videoNs - rec.staleVideoNs) / static_cast<double>(intervalNs) : 0.0,
         static_cast<unsigned long long>(rec.staleNumber), static_cast<double>(rec.tickGapNs) / 1e6,
         static_cast<unsigned long long>(rec.deckFrames), static_cast<unsigned long long>(rec.throttled),
         static_cast<unsigned long long>(rec.skipped));
    if (rec.deck >= 0 && static_cast<std::size_t>(rec.deck) < traceCopy.size()) {
      const auto& frames = traceCopy[static_cast<std::size_t>(rec.deck)];
      // The frames are in time order; find the last one that started before the repeat and walk back.
      std::size_t hi = frames.size();
      while (hi > 0 && frames[hi - 1].startNs > t) {
        --hi;
      }
      const std::size_t lo = hi > 8 ? hi - 8 : 0;
      hi = std::min(hi + 2, frames.size()); // and two after it: a late frame's GPU time is only known then
      for (std::size_t f = lo; f < hi; ++f) {
        const engine::FrameTrace& fr = frames[f];
        blog(LOG_INFO,
             "[milkdobs] rframe #%llu %+.1fms v=%lld render=%.2f projectm=%.2f poll=%.2f pub=%d gpu=%.2f s2p=%.2f skip=%u gpumax=%.2f",
             static_cast<unsigned long long>(k), static_cast<double>(fr.startNs - t) / 1e6,
             static_cast<long long>(fr.videoTimeNs), static_cast<double>(fr.renderMs), static_cast<double>(fr.projectmMs),
             static_cast<double>(fr.pollMs), static_cast<int>(fr.published), static_cast<double>(fr.gpuMs),
             static_cast<double>(fr.submitToPublishMs), fr.skippedTicks, static_cast<double>(fr.slowestGpuMs));
      }
    }
  }
  blog(LOG_INFO, "[milkdobs] %s ticks: gap max %.2f ms, over 1.5 intervals %llu, over 2.5 intervals %llu", name_.c_str(),
       static_cast<double>(tickGapMaxNs_) / 1e6, static_cast<unsigned long long>(tickGapOver15_),
       static_cast<unsigned long long>(tickGapOver25_));
  decksReady_ = false;
  liveStarted_ = false;
  wantCue_.clear();
  cueReported_ = true;
  pending_ = {};
  running_ = {};
  settleV_ = 0;
  preroll_ = Preroll::None;
  burnsRequested_ = {};
}

void VisualizerSource::rescan(const std::string& folder) {
  folder_ = folder;
  textureDirs_.clear();
  std::vector<core::PlaylistEntry> entries;
  std::error_code ec;
  if (!folder.empty() && fs::is_directory(utf8Path(folder), ec)) {
    entries = core::Playlist::scanFolder(folder);
    // MilkDrop texture packs usually sit beside the preset folders ("Presets/" and "Textures/").
    fs::path dir = utf8Path(folder);
    textureDirs_.push_back(utf8String(dir));
    for (int up = 0; up < 3 && dir.has_parent_path() && dir.parent_path() != dir; ++up) {
      dir = dir.parent_path();
      for (const char* name : {"Textures", "textures"}) {
        if (fs::is_directory(dir / name, ec)) {
          textureDirs_.push_back(utf8String(dir / name));
        }
      }
    }
  }
  char* bundled = obs_module_file("textures");
  if (bundled != nullptr) {
    textureDirs_.emplace_back(bundled);
    bfree(bundled);
  }
  playlist_ = std::make_unique<core::Playlist>(std::move(entries));
  applySelection();
  std::vector<std::string> paths;
  paths.reserve(playlist_->size());
  for (std::size_t i = 0; i < playlist_->size(); ++i) {
    paths.push_back(playlist_->at(i).absolutePath);
  }
  LibraryStore::instance().setChoices(choiceWatch_, folder, std::move(paths));
  useFilter(filter_, true);
  blog(LOG_INFO, "[milkdobs] %s: %zu presets in '%s'", name_.c_str(), playlist_->size(), folder.c_str());
  if (playlist_->empty()) {
    setStatus(SourceStatus::NoPresets,
              folder.empty() ? "No preset folder is set" : "No .milkdobs, .milkdawp or .milk presets in " + folder);
  } else if (shownStatus_ == SourceStatus::NoPresets) {
    if (liveStarted_) {
      setPlaying();
    } else {
      setStatus(SourceStatus::Starting, {});
    }
  }
}

void VisualizerSource::applySelection() {
  const std::string policy = haveSettings_ ? settings_.text("selection") : "sequential";
  playlist_->setPolicy(policy == "shuffle"    ? core::PlaylistPolicy::ShuffleNoRepeat
                       : policy == "weighted" ? core::PlaylistPolicy::Weighted
                                              : core::PlaylistPolicy::Sequential);
  if (director_) {
    director_->setShuffling(policy != "sequential");
  }
  reportShuffle_ = true;
}

/// The loader works out what the filter lets through; until it has, what it let through before stays.
void VisualizerSource::useFilter(core::PresetFilter filter, bool newList) {
  if (!newList && filter == filter_) {
    return;
  }
  filter_ = std::move(filter);
  ++choiceAsk_;
  choiceAskedAt_ = Clock::now();
  if (newList) {
    choiceList_ = choiceAsk_;
    choice_ = nullptr;
  }
  LibraryStore::instance().choose(choiceWatch_, choiceAsk_, filter_);
}

void VisualizerSource::takeChoice() {
  auto answer = choiceWatch_->take();
  if (!answer || answer->ask < choiceList_ || !playlist_ || answer->choice.matches.size() != playlist_->size()) {
    return;
  }
  choice_ = std::move(answer);
  const core::PresetChoice& choice = choice_->choice;
  for (std::size_t i = 0; i < playlist_->size(); ++i) {
    playlist_->setSelectionInfo(i, choice.weights[i], playlist_->at(i).autoSelect); // one that failed stays out
  }
  {
    const std::lock_guard lock(infoMutex_);
    presetTags_ = choice_->tags;
  }
  if (choice_->ask < choiceAsk_) {
    return; // for a filter that has been replaced: the newest answer is on its way
  }
  const bool active = filter_.active();
  playlist_->setFilter(active ? choice.matches : std::vector<char>{});
  if (director_) {
    director_->filterChanged([&](const std::string& preset) {
      const auto index = playlistIndex(preset);
      return !active || (index && choice.matches[*index] != 0);
    });
  }
}

bool VisualizerSource::waitsForChoice(const core::AppliedCommand& command) const {
  if (command.verb != core::Verb::CueNext && command.verb != core::Verb::CueRandom) {
    return false;
  }
  const bool asked = filter_.active() || !command.args.text.empty();
  const bool pending = !choice_ || choice_->ask < choiceAsk_;
  return asked && pending && playlist_ && !playlist_->empty() && Clock::now() - choiceAskedAt_ < kChoiceWait;
}

std::optional<std::size_t> VisualizerSource::playlistIndex(const std::string& preset) const {
  const auto same = [](char a, char b) { return a == b || ((a == '/' || a == '\\') && (b == '/' || b == '\\')); };
  for (std::size_t i = 0; i < playlist_->size(); ++i) {
    const std::string& path = playlist_->at(i).absolutePath;
    if (std::equal(path.begin(), path.end(), preset.begin(), preset.end(), same)) {
      return i;
    }
  }
  return std::nullopt;
}

/// Tells the bus what it cannot know from commands alone (docs/07: it resolves toggles and the master's reach).
/// Commands applied so far go with it: if a newer one is queued the bus refuses, and the next pass reports again.
void VisualizerSource::publishSnapshot(std::int64_t v) {
  core::StripSnapshot s;
  const core::MusicView music = music_.read();
  if (director_) {
    director_->fillSnapshot(s, music.clock, v);
  }
  // Names as shown: a folder-relative path would be cut off before the part that matters.
  core::copySnapshotText(s.uuid, uuid_);
  {
    const std::lock_guard lock(infoMutex_);
    core::copySnapshotText(s.livePreset, core::presetTitle(liveId_));
    const core::PresetInfo info = LibraryStore::instance().infoOf(liveId_); // keyed by file name
    s.liveRating = static_cast<std::uint8_t>(info.rating);
    s.liveFavourite = info.favourite;
    liveFavourite_ = info.favourite;
    if (const std::string& path = slots_[static_cast<std::size_t>(incomingOrLive())].preset; livePath_ != path) {
      livePath_ = path;
    }
  }
  core::copySnapshotText(s.cuePreset, director_ ? core::presetTitle(director_->cuePreset()) : std::string{});
  s.status = static_cast<std::uint8_t>(shownStatus_);
  s.audioLevel = static_cast<float>(music.level);
  s.fade = fade_.load(std::memory_order_relaxed);
  const Slot& shown = slots_[static_cast<std::size_t>(incomingOrLive())];
  s.macros = shown.values.value;
  for (std::size_t i = 0; i < s.macros.size(); ++i) {
    s.macroDefaults[i] = shown.macros.defaults[i].value_or(0.0F);
    core::copySnapshotText(s.macroNames[i], shown.macros.names[i]);
  }
  core::copySnapshotText(s.filterText, filter_.text);
  core::copySnapshotText(s.filterTag, filter_.tag);
  s.filterShow = static_cast<std::uint8_t>(filter_.show);
  s.filterOn = filter_.active();
  s.filterPending = !choice_ || choice_->ask < choiceAsk_;
  s.presets = playlist_ ? static_cast<std::uint32_t>(playlist_->size()) : 0;
  s.matches = !s.filterOn ? s.presets : choice_ ? static_cast<std::uint32_t>(choice_->choice.count) : 0;
  s.repeats = repeats_.load(std::memory_order_relaxed);
  snapshot_.publish(s);
}

void VisualizerSource::syncBus() {
  auto& bus = Runtime::instance().bus();
  crossGain_.store(static_cast<float>(bus.crossfadeGainOf(uuid_)), std::memory_order_relaxed);
  const bool active = obs_source_active(source_);
  if (active != reportedActive_ && bus.setOnProgram(uuid_, active)) {
    reportedActive_ = active;
  }
  core::StripSync state;
  state.hold = director_ && director_->hold();
  state.blackout = director_ && director_->blackoutOn();
  if (reportShuffle_ && haveSettings_) {
    state.shuffle = settings_.text("selection") != "sequential";
  }
  state.favourite = liveFavourite_;
  if (!state.shuffle && state.hold == reportedHold_ && state.blackout == reportedBlackout_ &&
      state.favourite == reportedFavourite_) {
    return;
  }
  if (bus.syncStrip(uuid_, state, appliedOrder_)) {
    reportShuffle_ = false;
    reportedHold_ = *state.hold;
    reportedFavourite_ = state.favourite;
    reportedBlackout_ = *state.blackout;
  }
}

void VisualizerSource::applySettings(const core::Settings& s) {
  const bool first = !haveSettings_;
  const bool newDecks = !first && needsNewDecks(settings_, s);
  const bool folderChanged = first || settings_.text("preset_folder") != s.text("preset_folder");
  const bool audioChanged = first || settings_.text("audio_source_uuid") != s.text("audio_source_uuid");
  const bool textureChanged = first || settings_.text("texture_source_uuid") != s.text("texture_source_uuid");
  bool directorChanged = first;
  for (const char* key : {"auto_mode", "interval_bars", "interval_seconds", "jitter_pct", "quantize", "take_style",
                          "blend_beats", "blend_seconds", "blend_curve", "burn_continuity", "follow_leader"}) {
    directorChanged = directorChanged || settings_.values.at(key) != s.values.at(key);
  }
  settings_ = s;
  haveSettings_ = true;
  if (directorChanged) {
    configureDirector(); // only then: it restarts the auto schedule, and a macro may move every frame
  }
  applyMacros();
  Knobs knobs;
  const core::VisualControls look = visualControlsFrom(s);
  knobs.speed = look.speed;
  knobs.drift = static_cast<float>(s.number("macro_drift"));
  knobs.driftEvery = core::parseDriftEvery(s.text("macro_drift_every")).value_or(core::DriftEvery::Bar);
  knobs_.publish(knobs);
  compositor_.prepare(width(), height(), look); // first: video_render must find the targets ready
  lookTarget_.publish(look);
  if (first) {
    initialPreset_ = s.text("preset_live");
    cueToRestore_ = core::SavedCue{core::parseSavedCueKind(s.text("preset_cue_kind"),
                                                           core::parseAutoMode(s.text("auto_mode")).value_or(core::AutoMode::Manual)),
                                   s.text("preset_cue")};
  }
  if (folderChanged) {
    filter_ = filterFrom(s);
    rescan(s.text("preset_folder"));
  } else if (playlist_) {
    applySelection();
    useFilter(filterFrom(s), false);
  }
  if (newDecks && decksReady_) {
    // M3: the decks are rebuilt with the new size or delivery slack (resize-beside-old is later work, docs/04). The LIVE preset
    // is reloaded first thing on the new decks.
    const std::lock_guard lock(infoMutex_);
    initialPreset_ = liveId_;
  }
  if (newDecks && decksReady_) {
    destroyDecks();
  }
  if (textureChanged) {
    lastTapCheck_ = {}; // the texture input is looked after together with the tap
  }
  if (audioChanged) {
    lastTapCheck_ = {};
    analysis_->clearTap(); // it was tapped to the old input
  }
}

MacroValues VisualizerSource::macrosOf(const core::Settings& settings) const {
  MacroValues values;
  for (std::size_t i = 0; i < values.value.size(); ++i) {
    values.value[i] = static_cast<float>(settings.number("macro_" + std::to_string(i + 1)));
  }
  return values;
}

void VisualizerSource::publishMacros(int slot) {
  deckMacros_[static_cast<std::size_t>(slot)].publish(slots_[static_cast<std::size_t>(slot)].values);
}

/// The settings' macros belong to one preset (`macro_preset`). They reach the deck that shows it and no other: an update
/// that was under way when a take fired must not move the new picture.
void VisualizerSource::applyMacros() {
  if (!liveStarted_) {
    return; // the first load reads them
  }
  std::string live;
  {
    const std::lock_guard lock(infoMutex_);
    live = liveId_;
  }
  if (settings_.text("macro_preset") == live) {
    macrosResent_ = false;
    slots_[static_cast<std::size_t>(incomingOrLive())].values.value = macrosOf(settings_).value;
    publishMacros(incomingOrLive());
  } else if (!macrosResent_) {
    macrosResent_ = true; // once: a name the settings cannot hold must not send them round for ever
    saveMacros();
  }
}

/// Puts the macros of the preset on screen into the source's settings, where they are saved and every front end reads them.
void VisualizerSource::saveMacros() {
  struct Task {
    obs_weak_source_t* source;
    std::string preset;
    MacroValues macros;
  };
  std::string live;
  {
    const std::lock_guard lock(infoMutex_);
    live = liveId_;
  }
  const MacroValues& values = slots_[static_cast<std::size_t>(incomingOrLive())].values;
  if (settings_.text("macro_preset") == live && macrosOf(settings_).value == values.value) {
    return;
  }
  auto* task = new Task{obs_source_get_weak_source(source_), live, values};
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const std::unique_ptr<Task> t(static_cast<Task*>(param));
        obs_source_t* source = obs_weak_source_get_source(t->source);
        obs_weak_source_release(t->source);
        if (source == nullptr) {
          return; // destroyed in the meantime
        }
        obs_data_t* data = obs_data_create();
        obs_data_set_string(data, "macro_preset", t->preset.c_str());
        for (std::size_t i = 0; i < t->macros.value.size(); ++i) {
          obs_data_set_double(data, ("macro_" + std::to_string(i + 1)).c_str(), static_cast<double>(t->macros.value[i]));
        }
        obs_source_update(source, data);
        obs_data_release(data);
        obs_source_release(source);
      },
      task, false);
}

/// A preset that does not compile with its controls is tried once as its author wrote it.
bool VisualizerSource::retryPlain(int slot) {
  const Slot failed = slots_[static_cast<std::size_t>(slot)];
  if (failed.plain || failed.preset.empty()) {
    return false;
  }
  blog(LOG_INFO, "[milkdobs] %s: %s does not compile with macros; trying it without", name_.c_str(), failed.preset.c_str());
  return requestLoad(slot, failed.preset, true);
}

bool VisualizerSource::requestLoad(int slot, const std::string& path, bool plain) {
  std::ifstream in(utf8Path(path), std::ios::binary);
  std::ostringstream text;
  if (in) {
    text << in.rdbuf();
  }
  if (!in || text.str().empty()) {
    blog(LOG_WARNING, "[milkdobs] %s: could not read preset %s", name_.c_str(), path.c_str());
    return false;
  }
  core::LoadablePreset preset = plain ? core::plainPreset(text.str()) : core::loadablePreset(text.str());
  const std::uint64_t token = nextToken_++;
  auto& s = slots_[static_cast<std::size_t>(slot)];
  s.preset = path;
  s.token = token;
  s.loading = true;
  s.plain = plain;
  s.macros = std::move(preset.macros);
  if (!liveStarted_ && settings_.text("macro_preset") == presetId(path)) {
    s.values.value = macrosOf(settings_).value; // the picture the collection was saved with
  } else {
    const auto start = core::macrosAfterPresetChange(false, s.macros.defaults);
    for (std::size_t i = 0; i < start.size(); ++i) {
      s.values.value[i] = start[i].value_or(0.0F);
    }
  }
  s.values.named = 0;
  for (std::size_t i = 0; i < s.macros.names.size(); ++i) {
    s.values.named |= static_cast<std::uint8_t>((s.macros.names[i].empty() ? 0U : 1U) << i);
  }
  s.values.preset = token;
  s.values.seed = std::hash<std::string>{}(uuid_ + '\n' + presetId(path));
  publishMacros(slot); // before the deck's warm-up frames read them
  decks_[static_cast<std::size_t>(slot)]->requestLoad(std::make_shared<const std::string>(std::move(preset.text)), token, true);
  return true;
}

bool VisualizerSource::waitForToken(int slot, std::uint64_t token) {
  const auto deadline = Clock::now() + std::chrono::seconds(120);
  const engine::Deck& deck = *decks_[static_cast<std::size_t>(slot)];
  while (deck.completedToken() != token) {
    if (stopping() || Clock::now() > deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2)); // before anything is on screen
  }
  return deck.state() == engine::DeckState::Ready;
}

void VisualizerSource::startInitial() {
  // The first LIVE preset compiles before anyone sees it: the source shows "Starting" until then.
  std::string path = resolvePresetId(initialPreset_);
  std::error_code ec;
  if (path.empty() || !fs::is_regular_file(utf8Path(path), ec)) {
    playlist_->setCurrentIndex(playlist_->openingIndex());
    path = playlist_->at(playlist_->currentIndex()).absolutePath;
  }
  for (int attempt = 0; attempt < 10 && !stopping(); ++attempt) {
    bool loaded = requestLoad(live_, path);
    if (loaded && !waitForToken(live_, slots_[static_cast<std::size_t>(live_)].token)) {
      loaded = !stopping() && retryPlain(live_) && waitForToken(live_, slots_[static_cast<std::size_t>(live_)].token);
    }
    if (loaded) {
      auto& deck = *decks_[static_cast<std::size_t>(live_)];
      slots_[static_cast<std::size_t>(live_)].loading = false;
      deck.mailbox().requestReserve();
      setRendering(static_cast<std::size_t>(live_), true);
      if (director_) {
        director_->setLivePreset(path);
        wantCue_ = director_->cuePreset(); // decks rebuilt at a new size: the cue has to be loaded again
        cueReported_ = director_->cueState() != core::CueStateKind::Preparing;
      }
      ComposeState cs;
      cs.live = static_cast<std::int8_t>(live_);
      cs.generation = ++composeGeneration_;
      compose_.publish(cs);
      liveStarted_ = true;
      const std::string id = presetId(path);
      {
        const std::lock_guard lock(infoMutex_);
        liveId_ = id;
      }
      saveMacros();
      blog(LOG_INFO, "[milkdobs] %s: LIVE preset %s", name_.c_str(), id.c_str());
      Runtime::instance().bus().report(core::PresetChanged{uuid_, id});
      LibraryStore::instance().notePlayed(path);
      const engine::LoadRecord load = deck.lastLoad();
      LibraryStore::instance().notePrepared(path, static_cast<float>(static_cast<double>(load.endNs - load.startNs) / 1e6));
      return;
    }
    if (stopping()) {
      return;
    }
    blog(LOG_WARNING, "[milkdobs] %s: first preset failed to load: %s", name_.c_str(), path.c_str());
    path = playlist_->at(playlist_->advanceNext(rng_)).absolutePath;
  }
  if (!stopping()) {
    setStatus(SourceStatus::PresetFailed, "10 presets in a row failed to load");
    liveStarted_ = true; // stop retrying; a cue command can still bring a preset in
  }
}

/// Once, when LIVE is up: the cue the collection was saved with goes to the Director, which prepares it like any other cue
/// (the CUE deck compiles it; LIVE and OBS's threads are not involved).
void VisualizerSource::restoreCue(std::int64_t v) {
  core::SavedCue saved = std::move(*cueToRestore_);
  cueToRestore_.reset();
  if (saved.preset.empty()) {
    return;
  }
  saved.preset = resolvePresetId(saved.preset);
  std::error_code ec;
  if (!fs::is_regular_file(utf8Path(saved.preset), ec)) {
    // Not a failed cue: that would keep auto waiting for an operator who never asked for it.
    blog(LOG_WARNING, "[milkdobs] %s: the saved cue is gone: %s", name_.c_str(), saved.preset.c_str());
    return;
  }
  director_->restoreCue(saved, v);
}

/// Keeps what save() writes in step with the Director. While a take runs it stays as it is: LIVE is still the old preset.
void VisualizerSource::noteCue() {
  if (!director_ || cueToRestore_ || pending_.active || settleV_ != 0) {
    return;
  }
  core::SavedCue now = director_->savedCue();
  if (cueKnown_ && now == notedCue_ && folder_ == notedCueFolder_) {
    return; // only this thread writes cueKnown_
  }
  const std::string id = now.preset.empty() ? std::string{} : presetId(now.preset);
  {
    const std::lock_guard lock(infoMutex_);
    cueId_ = id;
    cueKind_ = now.kind;
    cueKnown_ = true;
  }
  notedCue_ = std::move(now);
  notedCueFolder_ = folder_;
}

void VisualizerSource::configureDirector() {
  const bool showing = showing_.load(std::memory_order_relaxed);
  const std::int64_t interval = intervalNs_.load(std::memory_order_relaxed);
  core::DirectorConfig config = directorConfigFrom(settings_, interval, directorSeed_);
  if (!showing) {
    config.mode = core::AutoMode::Manual; // nobody is watching: auto waits, the operator's takes still work
  }
  configuredShowing_ = showing;
  configuredInterval_ = interval;
  if (!director_) {
    director_ = std::make_unique<core::StripDirector>(
        uuid_, config, [this](const core::DirectorAction& action) { onAction(action); },
        [this](core::EventPayload payload, core::Origin origin) { onEvent(std::move(payload), origin); },
        [this](core::PickKind kind, const std::string& tag) { return pick(kind, tag); });
  } else {
    director_->setConfig(config);
  }
  followLeader_ = settings_.boolean("follow_leader");
  Runtime::instance().setStripTiming(uuid_, config.quantize, followLeader_);
}

/// Next and Random (auto's too) pick from what the filter lets through; `tag`, when a command names one, takes the
/// filter's place for this pick. Previous goes back to what was there.
std::optional<std::string> VisualizerSource::pick(core::PickKind kind, const std::string& tag) {
  if (!playlist_ || playlist_->empty()) {
    return std::nullopt;
  }
  const bool active = filter_.active();
  std::size_t index = 0;
  if (kind != core::PickKind::Previous && (active || !tag.empty())) {
    if (!choice_ || (tag.empty() && choice_->ask < choiceAsk_)) {
      return std::nullopt; // not looked up yet: rather nothing than a preset that was filtered out
    }
    if (!tag.empty()) {
      std::vector<char> tagged(playlist_->size(), 0);
      for (const auto& one : core::PresetMetadata::parseTags(tag)) {
        if (const auto at = choice_->choice.tagged.find(one); at != choice_->choice.tagged.end()) {
          for (const std::size_t i : at->second) {
            tagged[i] = 1;
          }
        }
      }
      playlist_->setFilter(std::move(tagged));
    }
  }
  const auto restore = [&] {
    if (!tag.empty() && choice_) {
      playlist_->setFilter(active ? choice_->choice.matches : std::vector<char>{});
    }
  };
  if (kind != core::PickKind::Previous && !playlist_->canAdvance()) {
    restore();
    return std::nullopt;
  }
  switch (kind) {
  case core::PickKind::Next:
    index = playlist_->advanceNext(rng_);
    break;
  case core::PickKind::Previous:
    index = playlist_->advancePrevious();
    break;
  case core::PickKind::Random: {
    const core::PlaylistPolicy policy = playlist_->policy();
    playlist_->setPolicy(core::PlaylistPolicy::ShuffleNoRepeat);
    index = playlist_->advanceNext(rng_);
    playlist_->setPolicy(policy);
    break;
  }
  }
  restore();
  return playlist_->at(index).absolutePath;
}

void VisualizerSource::handleCommand(const core::AppliedCommand& command) {
  appliedOrder_ = command.order;
  if (command.verb == core::Verb::Hold || command.verb == core::Verb::Blackout || command.verb == core::Verb::Panic) {
    // The bus already counts it as done. Compare with that, so a command that is ignored below is corrected.
    reportedHold_ = command.verb == core::Verb::Blackout ? reportedHold_ : command.args.toggle != core::Toggle::Off;
    reportedBlackout_ = command.verb == core::Verb::Blackout ? command.args.toggle != core::Toggle::Off : reportedBlackout_;
  }
  if (command.verb == core::Verb::Tap) {
    analysis_->tap(static_cast<std::int64_t>(os_gettime_ns()));
    return;
  }
  if (command.verb == core::Verb::TempoScale) {
    const bool done = analysis_->scaleTempo(command.args.number);
    blog(LOG_INFO, "[milkdobs] %s: tempo x%g %s", name_.c_str(), command.args.number, done ? "applied" : "refused: at the limit");
    return;
  }
  if (!decksReady_ || !liveStarted_ || !director_) {
    reportShuffle_ = reportShuffle_ || command.verb == core::Verb::Shuffle;
    if (command.verb == core::Verb::Favourite) {
      reportedFavourite_.reset();
    }
    blog(LOG_INFO, "[milkdobs] %s: %s ignored: the source is not playing yet", name_.c_str(),
         std::string(core::verbName(command.verb)).c_str());
    return;
  }
  if (command.verb == core::Verb::Cue) {
    core::AppliedCommand resolved = command;
    resolved.args.text = resolvePresetId(command.args.text);
    director_->apply(resolved);
    return;
  }
  director_->apply(command);
}

void VisualizerSource::onAction(const core::DirectorAction& action) {
  using Kind = core::DirectorAction::Kind;
  switch (action.kind) {
  case Kind::PrepareCue:
    wantCue_ = action.preset;
    cueReported_ = false;
    blog(LOG_INFO, "[milkdobs] %s: cue %s", name_.c_str(), action.preset.c_str()); // a T20 trial's saved preset list
    break;
  case Kind::CancelCue:
    wantCue_.clear();
    cueReported_ = true;
    break;
  case Kind::Take:
  case Kind::Back:
    pending_ = PendingTake{};
    pending_.active = true;
    pending_.back = action.kind == Kind::Back;
    pending_.preset = action.preset;
    pending_.blendNs = action.blendNs;
    pending_.curve = action.curve;
    pending_.burn = action.burn;
    pending_.boundary = action.boundary;
    pending_.fireV = currentV_.load(std::memory_order_relaxed) + kLookaheadFrames * intervalNs_.load(std::memory_order_relaxed);
    if (!pending_.back) {
      wantCue_.clear(); // it is the pending take now; the Director may cue another at once
      cueReported_ = true;
    }
    break;
  case Kind::ApplySetting:
    // The filter counts at once: a Next right behind it must obey it, and the setting comes back by way of OBS.
    if (action.text == "filter_text" || action.text == "filter_show" || action.text == "tag_filter") {
      core::PresetFilter filter = filter_;
      if (action.text == "filter_text") {
        filter.text = action.value;
      } else if (action.text == "tag_filter") {
        filter.tag = action.value;
      } else {
        filter.show = core::parseLibraryTab(action.value).value_or(filter.show);
      }
      useFilter(std::move(filter), false);
    }
    queueSetting(action.text, action);
    break;
  case Kind::RateLive:
  case Kind::FavouriteLive:
  case Kind::TagLive: {
    std::string live;
    {
      const std::lock_guard lock(infoMutex_);
      live = liveId_;
    }
    if (action.kind == Kind::RateLive) {
      LibraryStore::instance().rate(resolvePresetId(live), static_cast<int>(action.number));
    } else if (action.kind == Kind::FavouriteLive) {
      LibraryStore::instance().favourite(resolvePresetId(live), action.flag ? core::Toggle::On : core::Toggle::Off);
      if (live.empty()) {
        reportedFavourite_.reset(); // nothing to mark, but the bus has noted it
      }
    } else {
      LibraryStore::instance().tag(resolvePresetId(live), action.text, action.flag);
    }
    break;
  }
  }
}

void VisualizerSource::onEvent(core::EventPayload payload, core::Origin origin) {
  if (const auto* status = std::get_if<core::StatusEvent>(&payload)) {
    blog(LOG_INFO, "[milkdobs] %s: director %s: %s", name_.c_str(), status->status.c_str(), status->text.c_str());
  } else if (const auto* changed = std::get_if<core::PresetChanged>(&payload)) {
    LibraryStore::instance().notePlayed(resolvePresetId(changed->preset));
  } else if (const auto* armed = std::get_if<core::TakeArmed>(&payload)) {
    blog(LOG_INFO, "[milkdobs] %s: armed %s at %lld (%s)", name_.c_str(),
         std::string(core::quantizeName(armed->boundary.quantize)).c_str(), static_cast<long long>(armed->boundary.videoNs),
         std::string(core::originName(origin)).c_str());
  }
  Runtime::instance().bus().report(std::move(payload), origin);
}

/// Writes one setting through the source, on OBS's UI thread (docs/07 `set`), so it is saved and every front end sees it.
void VisualizerSource::queueSetting(const std::string& key, const core::DirectorAction& action) {
  struct Task {
    obs_weak_source_t* source;
    std::string key;
    std::string value;
    double number;
    core::KeyInfo::Type type;
  };
  for (const auto& info : core::knownKeys()) {
    if (info.name != key) {
      continue;
    }
    auto* task = new Task{obs_source_get_weak_source(source_), key, action.value, action.number, info.type};
    obs_queue_task(
        OBS_TASK_UI,
        [](void* param) {
          const std::unique_ptr<Task> t(static_cast<Task*>(param));
          obs_source_t* source = obs_weak_source_get_source(t->source);
          obs_weak_source_release(t->source);
          if (source == nullptr) {
            return; // destroyed in the meantime
          }
          const double number = t->value.empty() ? t->number : std::strtod(t->value.c_str(), nullptr);
          obs_data_t* data = obs_data_create();
          switch (t->type) {
          case core::KeyInfo::Type::Bool:
            obs_data_set_bool(data, t->key.c_str(),
                              t->value.empty() ? t->number != 0.0 : t->value == "true" || t->value == "1" || t->value == "on");
            break;
          case core::KeyInfo::Type::Int:
            obs_data_set_int(data, t->key.c_str(), std::llround(number));
            break;
          case core::KeyInfo::Type::Float:
            obs_data_set_double(data, t->key.c_str(), number);
            break;
          default:
            obs_data_set_string(data, t->key.c_str(), t->value.c_str());
            break;
          }
          obs_source_update(source, data); // the schema validates it again
          obs_data_release(data);
          obs_source_release(source);
        },
        task, false);
    return;
  }
  blog(LOG_WARNING, "[milkdobs] %s: unknown setting '%s'", name_.c_str(), key.c_str());
}

// ---- once per video frame ----

void VisualizerSource::stepDirector(std::int64_t v, std::int64_t interval) {
  const std::int64_t previousOnset = analysis_->view().onset.lastOnsetNs;
  const core::StripAnalysis::Update heard = analysis_->pump(ring_, visualOffsetNs_.load(std::memory_order_relaxed), v);
  const core::MusicView& music = analysis_->view();
  music_.publish(music);
  const bool newOnset = music.onset.has && music.onset.lastOnsetNs != previousOnset;
  onsets_.fetch_add(newOnset ? 1 : 0, std::memory_order_relaxed);
  // Drift follows the same grid as takes do (docs/08 "Macro drift" rule 7).
  core::ClockView grid = music.clock;
  if (followLeader_) {
    const core::ClockView leader = Runtime::instance().leaderClock(v);
    grid = leader.valid ? leader : grid;
  }
  driftClock_.publish(grid);
  if (!director_ || !decksReady_ || !liveStarted_) {
    return;
  }
  if (cueToRestore_) {
    restoreCue(v); // before the first tick, so auto has not picked a cue of its own
  }
  if (interval != configuredInterval_ || showing_.load(std::memory_order_relaxed) != configuredShowing_) {
    configureDirector();
  }
  if (newOnset) {
    director_->onOnset(music.onset.lastOnsetNs);
  }
  core::DirectorFrame frame;
  frame.nextFrameNs = v + kLookaheadFrames * interval;
  frame.clock = grid; // the leader's grid, or this strip's own while nobody leads or the leader hears nothing (docs/08)
  if (heard.dropNs) {
    director_->onDrop(*heard.dropNs);
    frame.clock.nextDropNs = frame.nextFrameNs; // a take armed for the drop goes now: drops are heard, not predicted
  }
  director_->tick(frame);
  blackout_.store(director_->blackoutLevel(), std::memory_order_relaxed);
  blackoutOpaque_.store(director_->blackoutOpaque(), std::memory_order_relaxed);
}

void VisualizerSource::stepDecks(std::int64_t v, std::int64_t interval) {
  const bool showing = showing_.load(std::memory_order_relaxed);
  if (settleV_ != 0) {
    if (showing && v < settleV_) {
      return; // both decks are on screen: the next cue waits for the outgoing one
    }
    finishTake(interval);
  }
  const int cue = 1 - live_;
  Slot& slot = slots_[static_cast<std::size_t>(cue)];
  engine::Deck& incoming = *decks_[static_cast<std::size_t>(cue)];
  const std::string target = pending_.active ? pending_.preset : wantCue_;
  if (target.empty()) {
    stopPreroll(incoming);
    return;
  }
  if (slot.preset != target) {
    stopPreroll(incoming);
    if (!requestLoad(cue, target)) {
      cueFailed("could not read the preset file");
      return;
    }
  }
  if (slot.loading) {
    if (incoming.completedToken() != slot.token) {
      return;
    }
    slot.loading = false;
    if (incoming.state() != engine::DeckState::Ready) {
      if (retryPlain(cue)) {
        return;
      }
      const std::string message = incoming.lastLoad().message;
      cueFailed(message.empty() ? "preset failed to compile" : message);
      return;
    }
  }
  // READY. Close to its boundary the incoming deck starts rendering, so the take finds fresh frames waiting.
  const bool imminent = pending_.active || (director_->armed() && director_->armedBoundary().videoNs - v <= kPrerollFrames * interval);
  bool fresh = !showing; // hidden decks get no ticks, and nobody sees the switch
  if (showing && imminent) {
    fresh = stepPreroll(incoming, pending_.active ? pending_.burn : settings_.boolean("burn_continuity"));
  } else {
    stopPreroll(incoming);
  }
  if (!cueReported_ && !pending_.active && (fresh || !imminent) && !heldForTest(slot, v)) {
    // With a boundary this close, READY means "with frames in hand": otherwise the take slips one boundary (docs/04).
    cueReported_ = true;
    const engine::LoadRecord load = incoming.lastLoad();
    const float loadMs = static_cast<float>(static_cast<double>(load.endNs - load.startNs) / 1e6);
    LibraryStore::instance().notePrepared(slot.preset, loadMs);
    director_->onCueReady(loadMs);
  }
  if (pending_.active && fresh) {
    commitTake(v, interval);
  }
}

/// True while a test holds this load's READY back (testSlowCue); always false without the variable.
bool VisualizerSource::heldForTest(const Slot& slot, std::int64_t v) {
  const SlowCue& slow = testSlowCue();
  if (slow.ms == 0 || slot.preset.find(slow.preset) == std::string::npos) {
    return false;
  }
  if (heldToken_ != slot.token) {
    heldToken_ = slot.token;
    heldUntilV_ = v + slow.ms * 1'000'000;
    blog(LOG_INFO, "[milkdobs] %s: test: READY of %s held back %lld ms (MILKDOBS_TEST_SLOW_CUE)", name_.c_str(),
         slot.preset.c_str(), static_cast<long long>(slow.ms));
  }
  return v < heldUntilV_;
}

void VisualizerSource::cueFailed(const std::string& reason) {
  Slot& slot = slots_[static_cast<std::size_t>(1 - live_)];
  const std::string preset = pending_.active ? pending_.preset : wantCue_;
  ++cueFailures_;
  slot = {};
  blog(LOG_WARNING, "[milkdobs] %s: cue failed: %s (%s)", name_.c_str(), preset.c_str(), reason.c_str());
  if (pending_.active) {
    pending_ = {}; // LIVE is unaffected (docs/11 T63); the Director had already counted this preset as LIVE
    director_->setLivePreset(slots_[static_cast<std::size_t>(live_)].preset);
    return;
  }
  wantCue_.clear();
  cueReported_ = true;
  if (const auto index = playlistIndex(preset)) {
    playlist_->setSelectionInfo(*index, playlist_->at(*index).weight, false); // auto does not pick it again
  }
  director_->onCueFailed(reason);
}

/// Returns true once the incoming deck has delivered three frames of its own (M2 finding) and the slack reserve on top
/// (finding 6e), or has had a second to.
bool VisualizerSource::stepPreroll(engine::Deck& incoming, bool burn) {
  const auto cue = static_cast<std::size_t>(1 - live_);
  const auto startRendering = [&] {
    publishedBefore_ = incoming.mailbox().publishedCount();
    incoming.setThreadPriority(1);
    incoming.mailbox().requestReserve(); // filled now, while nobody sees this deck
    setRendering(cue, true);
    preroll_ = Preroll::Rendering;
  };
  engine::Deck& outgoing = *decks_[static_cast<std::size_t>(live_)];
  switch (preroll_) {
  case Preroll::None:
    prerollSince_ = Clock::now();
    // Continuity (docs/04 section 4): the new preset's feedback starts from LIVE's picture. A burn that has not run
    // yet still refers to the last snapshot, so no new one is asked for until it has.
    if (burn && !pending_.back && incoming.burnsDone() == burnsRequested_[cue]) {
      snapshotBefore_ = outgoing.snapshotSerial();
      outgoing.requestSnapshot();
      preroll_ = Preroll::Snapshot;
    } else {
      startRendering();
    }
    return false;
  case Preroll::Snapshot:
    if (outgoing.snapshotSerial() != snapshotBefore_) {
      ++burnsRequested_[cue];
      incoming.requestBurn(outgoing.snapshot());
      startRendering();
    } else if (Clock::now() - prerollSince_ > std::chrono::milliseconds(100)) {
      startRendering(); // LIVE is not rendering: go without
    }
    return false;
  case Preroll::Rendering:
    if (incoming.mailbox().publishedCount() >= publishedBefore_ + 3 + static_cast<std::uint64_t>(incoming.mailbox().slackFrames())) {
      return true;
    }
    if (Clock::now() - prerollSince_ > std::chrono::seconds(1)) {
      if (pending_.active) {
        ++cueSlowTakes_;
      }
      return true;
    }
    return false;
  }
  return false;
}

void VisualizerSource::setRendering(std::size_t slot, bool on) noexcept {
  deckFeeds_[slot].setRendering(on);
  decks_[slot]->setRendering(on);
}

void VisualizerSource::stopPreroll(engine::Deck& incoming) {
  if (preroll_ == Preroll::None) {
    return;
  }
  preroll_ = Preroll::None;
  setRendering(&incoming == decks_[0].get() ? 0 : 1, false);
  incoming.setThreadPriority(-1);
}

void VisualizerSource::commitTake(std::int64_t v, std::int64_t interval) {
  const bool showing = showing_.load(std::memory_order_relaxed);
  const std::int64_t fireV = std::max(pending_.fireV, v + interval);
  running_ = std::move(pending_);
  pending_ = {};
  running_.fireV = fireV;
  if (!showing) {
    setRendering(static_cast<std::size_t>(1 - live_), true);
    decks_[static_cast<std::size_t>(1 - live_)]->setThreadPriority(1);
    running_.blendNs = 0;
  }
  ComposeState cs;
  cs.live = static_cast<std::int8_t>(1 - live_);
  cs.from = showing ? static_cast<std::int8_t>(live_) : std::int8_t{-1};
  cs.blendStartNs = fireV - interval / 4; // a quarter frame of slack: V is compared with >=
  cs.blendDurationNs = running_.blendNs;
  cs.curve = running_.curve;
  cs.generation = ++composeGeneration_;
  firedV_.store(0, std::memory_order_release);
  compose_.publish(cs);
  settleV_ = fireV + running_.blendNs + 2 * interval;
  preroll_ = Preroll::None; // the incoming deck keeps rendering: it is LIVE now
  // LIVE has its new name from the first frame of the blend: a rating or a save meanwhile means the preset coming in.
  const std::string incoming = presetId(slots_[static_cast<std::size_t>(1 - live_)].preset);
  {
    const std::lock_guard lock(infoMutex_);
    liveId_ = incoming;
  }
  saveMacros();
}

void VisualizerSource::finishTake(std::int64_t interval) {
  const int next = 1 - live_;
  engine::Deck& outgoing = *decks_[static_cast<std::size_t>(live_)];
  setRendering(static_cast<std::size_t>(live_), false); // parked with its preset loaded: Back is instant
  outgoing.setThreadPriority(-1);
  ComposeState settled;
  settled.live = static_cast<std::int8_t>(next);
  settled.generation = ++composeGeneration_;
  compose_.publish(settled);
  settleV_ = 0;

  // The error against the boundary, from the frame the compositor really started on (docs/11 T14). A boundary belongs
  // to the frame whose interval contains it, so 0 means the first possible frame.
  const std::int64_t fired = firedV_.load(std::memory_order_acquire);
  const bool measured = fired != 0;
  std::int64_t late = 0;
  std::int64_t error = 0;
  if (measured && interval > 0) {
    late = std::llround(static_cast<double>(fired - running_.fireV) / static_cast<double>(interval));
    if (running_.boundary.valid()) {
      error = static_cast<std::int64_t>(std::floor(static_cast<double>(fired - running_.boundary.videoNs - 1000) / static_cast<double>(interval))) + 1;
    }
  }
  const std::string newLive = slots_[static_cast<std::size_t>(next)].preset;
  live_ = next;
  ++takes_;
  blog(LOG_INFO, "[milkdobs] %s: take %llu (%s) -> %s", name_.c_str(), static_cast<unsigned long long>(takes_.load()),
       running_.blendNs > 0 ? "blend" : "cut", newLive.c_str());
  blog(LOG_INFO, "[milkdobs] %s: take %llu timing: quantize=%s boundary_v=%lld fired_v=%lld error_frames=%lld late_frames=%lld%s",
       name_.c_str(), static_cast<unsigned long long>(takes_.load()),
       running_.back ? "back" : std::string(core::quantizeName(running_.boundary.quantize)).c_str(),
       static_cast<long long>(running_.boundary.videoNs), static_cast<long long>(fired), static_cast<long long>(error),
       static_cast<long long>(late), measured ? "" : " (hidden: not measured)");
  if (shownStatus_ == SourceStatus::PresetFailed) {
    setPlaying();
  }
}

void VisualizerSource::maintainTap() {
  lastTapCheck_ = Clock::now();
  if (!haveSettings_) {
    return;
  }
  const std::string desired = settings_.text("audio_source_uuid");
  const std::string fallbackName = settings_.text("audio_source_name");
  bool missing = false;
  if (desired == "none") {
    if (tap_.attached()) {
      tap_.detach();
    }
  } else if (desired.rfind("mix:", 0) == 0) {
    if (tap_.attachedKey() != desired) {
      const int mix = desired.size() == 5 ? desired[4] - '0' : 0;
      tap_.attachMix(mix);
    }
  } else if (tap_.attachedKey() != desired || !tap_.attachedAlive()) {
    // Re-bind by UUID first, then by name (a collection imported from another machine; docs/08 "Detaching").
    obs_source_t* source = desired.empty() ? nullptr : obs_get_source_by_uuid(desired.c_str());
    if (source == nullptr && !fallbackName.empty()) {
      source = obs_get_source_by_name(fallbackName.c_str());
    }
    if (source != nullptr && obs_source_removed(source)) {
      obs_source_release(source);
      source = nullptr;
    }
    if (source != nullptr) {
      // Found by name, its UUID never equals the saved one: keep a tap that is already on it (T11).
      if (tap_.attachedKey() != obs_source_get_uuid(source)) {
        tap_.attachSource(source);
        blog(LOG_INFO, "[milkdobs] %s: audio from '%s'", name_.c_str(), obs_source_get_name(source));
      }
      obs_source_release(source);
    } else {
      if (tap_.attached()) {
        tap_.detach();
      }
      missing = !desired.empty();
    }
  }
  if (missing) {
    setStatus(SourceStatus::AudioSourceMissing, "Audio input '" + (fallbackName.empty() ? desired : fallbackName) +
                                                    "' is missing; the visuals continue with silence");
  } else if (shownStatus_ == SourceStatus::AudioSourceMissing) {
    if (liveStarted_) {
      setPlaying();
    } else {
      setStatus(SourceStatus::Starting, {});
    }
  }
}

void VisualizerSource::workerMain() {
  setStatus(SourceStatus::Starting, "Loading projectM and OpenGL");
  Runtime::instance().ensureStarted();
  while (!stopping()) {
    const std::uint32_t seq = wakeSeq_.load(std::memory_order_acquire);
    if (auto s = pendingSettings_.exchange(nullptr)) {
      applySettings(*s);
    }
    if (!decksReady_) {
      tryBuildDecks();
    }
    if (decksReady_ && !liveStarted_ && playlist_ && !playlist_->empty()) {
      setStatus(SourceStatus::Starting, "Preparing the first preset");
      startInitial();
    }
    {
      const std::lock_guard lock(queueMutex_);
      std::move(queue_.begin(), queue_.end(), std::back_inserter(commands_));
      queue_.clear();
    }
    takeChoice();
    while (!commands_.empty() && !waitsForChoice(commands_.front())) {
      const core::AppliedCommand command = std::move(commands_.front());
      commands_.pop_front();
      handleCommand(command);
    }
    syncBus();
    const std::int64_t v = currentV_.load(std::memory_order_relaxed);
    const std::int64_t interval = intervalNs_.load(std::memory_order_relaxed);
    if (v != lastStepV_) {
      lastStepV_ = v;
      stepDirector(v, interval);
    }
    if (decksReady_) {
      updateDelivery();
    }
    if (decksReady_ && liveStarted_) {
      stepDecks(v, interval);
      noteCue();
    }
    if (Clock::now() - lastTapCheck_ > std::chrono::seconds(1)) {
      maintainTap();
      if (haveSettings_) {
        textureInput_.maintain(settings_.text("texture_source_uuid"));
      }
    }
    if (shownStatus_ == SourceStatus::Starting && liveStarted_ && framesShown_.load(std::memory_order_acquire) > 0) {
      setPlaying();
    }
    publishSnapshot(v);
    wakeSeq_.wait(seq); // video_tick, a command, new settings or shutdown
  }
  destroyDecks();
}

// ---------------------------------------------------------------------------------------------------------
// Diagnostics

std::string VisualizerSource::statsLine() const {
  std::string live;
  std::string detail;
  {
    const std::lock_guard lock(infoMutex_);
    live = liveId_;
    detail = statusDetail_;
  }
  const auto r = renderUs_.summarize();
  char buffer[1024];
  std::snprintf(buffer, sizeof(buffer),
                "uuid=%s status=%s ticks=%llu frames_shown=%llu repeats=%llu render_us p50=%u p99=%u max=%u n=%zu "
                "audio_packets=%llu audio_late=%llu audio_skipped_frames=%llu takes=%llu cue_failed=%llu "
                "takes_without_3_fresh=%llu live='%s'",
                uuid_.c_str(), std::string(statusName(status_.load())).c_str(),
                static_cast<unsigned long long>(ticks_.load()), static_cast<unsigned long long>(framesShown_.load()),
                static_cast<unsigned long long>(repeats_.load()), r.p50, r.p99, r.max, r.n,
                static_cast<unsigned long long>(tap_.packets()), static_cast<unsigned long long>(audioLate_.load()),
                static_cast<unsigned long long>(audioSkipped_.load()), static_cast<unsigned long long>(takes_.load()),
                static_cast<unsigned long long>(cueFailures_.load()), static_cast<unsigned long long>(cueSlowTakes_.load()),
                live.c_str());
  std::string out = buffer;
  { // What the picture gets (docs/11 T34): the strip's own Fade, and the crossfader's gain beside it.
    const double fade = fade_.load(std::memory_order_relaxed);
    const double gain = crossGain_.load(std::memory_order_relaxed);
    std::snprintf(buffer, sizeof(buffer), " fade=%.4f cross_gain=%.4f picture_level=%.4f picture_opacity=%.4f", fade,
                  gain, core::pictureLevel(fade, gain),
                  core::pictureOpacity(fade, gain, fadeToBlack_.load(std::memory_order_relaxed)));
    out += buffer;
  }
  std::snprintf(buffer, sizeof(buffer), " delivery=%s shared_busy=%llu",
                deliversShared_.load(std::memory_order_relaxed) ? "zero_copy" : "readback",
                static_cast<unsigned long long>(sharedBusy_.load(std::memory_order_relaxed)));
  out += buffer;
  std::snprintf(buffer, sizeof(buffer), " tex_in=%s tex_captures=%llu displays=%d display_frames=%llu cue_previews=%d",
                textureInput_.bound() ? "bound" : "none", static_cast<unsigned long long>(textureInput_.captures()),
                displayCounters.alive.load(std::memory_order_relaxed),
                static_cast<unsigned long long>(displayCounters.drawn.load(std::memory_order_relaxed)),
                displayCounters.cuePreviews.load(std::memory_order_relaxed));
  out += buffer;
  const auto lag = audioLateByUs_.summarize();
  std::snprintf(buffer, sizeof(buffer), " audio_late_by_us p50=%u p99=%u max=%u n=%zu audio_clock_rebases=%llu", lag.p50,
                lag.p99, lag.max, lag.n, static_cast<unsigned long long>(tap_.timingResets()));
  out += buffer;
  const core::MusicView music = music_.read();
  std::snprintf(buffer, sizeof(buffer), " level=%.4f onsets=%llu beat=%d bpm=%.1f audio_key=%s", static_cast<double>(music.level),
                static_cast<unsigned long long>(onsets_.load(std::memory_order_relaxed)), music.clock.valid ? 1 : 0,
                music.clock.bpm, tap_.attachedKey().c_str());
  out += buffer;
  { // The strongest frequency in the newest 8192 frames this strip captured (T10). Test and diagnostics threads only.
    constexpr std::size_t kFrames = 8192;
    const auto channels = static_cast<std::size_t>(ring_.numChannels());
    std::vector<float> pcm(kFrames * channels);
    ring_.copyLatest(pcm.data(), kFrames);
    std::vector<float> mono(kFrames);
    for (std::size_t f = 0; f < kFrames; ++f) {
      const double window = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * static_cast<double>(f) / (kFrames - 1));
      mono[f] = pcm[f * channels] * static_cast<float>(window);
    }
    const auto spectrum = core::fftReal(mono);
    std::size_t best = 0;
    float most = 1.0F; // below this there is no signal to speak of
    for (std::size_t k = 1; k < kFrames / 2; ++k) {
      if (std::abs(spectrum[k]) > most) {
        most = std::abs(spectrum[k]);
        best = k;
      }
    }
    std::snprintf(buffer, sizeof(buffer), " peak_hz=%.0f", static_cast<double>(best) * sampleRate_ / kFrames);
    out += buffer;
  }
  if (!detail.empty()) {
    out += " detail='" + detail + "'";
  }
  return out;
}

// ---------------------------------------------------------------------------------------------------------
// Properties (docs/05 "Properties dialog"; the M3 subset)

bool addAudioSource(void* param, obs_source_t* source) {
  auto* list = static_cast<obs_property_t*>(param);
  const std::uint32_t flags = obs_source_get_output_flags(source);
  const char* id = obs_source_get_unversioned_id(source);
  if ((flags & OBS_SOURCE_AUDIO) == 0 || (id != nullptr && std::strcmp(id, kSourceId) == 0)) {
    return true;
  }
  const char* name = obs_source_get_name(source);
  const char* type = obs_source_get_display_name(id);
  const std::string label = std::string(name != nullptr ? name : "?") + " [" + (type != nullptr ? type : "?") + "]";
  obs_property_list_add_string(list, label.c_str(), obs_source_get_uuid(source));
  return true;
}

struct TextureChoices {
  obs_property_t* list;
  const obs_source_t* self;
};

bool addVideoSource(void* param, obs_source_t* source) {
  const auto& choices = *static_cast<const TextureChoices*>(param);
  if ((obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO) == 0 || source == choices.self) {
    return true;
  }
  const char* name = obs_source_get_name(source);
  const char* type = obs_source_get_display_name(obs_source_get_unversioned_id(source));
  const std::string label = std::string(name != nullptr ? name : "?") + " [" + (type != nullptr ? type : "?") + "]";
  obs_property_list_add_string(choices.list, label.c_str(), obs_source_get_uuid(source));
  return true;
}

obs_properties_t* VisualizerSource::properties() {
  obs_properties_t* props = obs_properties_create();

  obs_property_t* audio = obs_properties_add_list(props, "audio_source_uuid", obs_module_text("MilkDOBS.AudioInput"),
                                                  OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(audio, obs_module_text("MilkDOBS.None"), "none");
  for (int mix = 1; mix <= 6; ++mix) {
    const std::string label = std::string(obs_module_text("MilkDOBS.MixTrack")) + " " + std::to_string(mix);
    obs_property_list_add_string(audio, label.c_str(), ("mix:" + std::to_string(mix)).c_str());
  }
  obs_enum_sources(&addAudioSource, audio);
  obs_properties_add_bool(props, "audio_ignore_mute", obs_module_text("MilkDOBS.IgnoreMute"));
  obs_properties_add_float_slider(props, "audio_gain_db", obs_module_text("MilkDOBS.Gain"), -24.0, 24.0, 0.5);
  obs_properties_add_int(props, "visual_offset_ms", obs_module_text("MilkDOBS.VisualOffset"), -200, 500, 1);

  obs_property_t* size = obs_properties_add_list(props, "size_mode", obs_module_text("MilkDOBS.Size"),
                                                 OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(size, obs_module_text("MilkDOBS.Size.Canvas"), "canvas");
  obs_property_list_add_string(size, obs_module_text("MilkDOBS.Size.Custom"), "custom");
  obs_properties_add_int(props, "width", obs_module_text("MilkDOBS.Width"), 16, 8192, 1);
  obs_properties_add_int(props, "height", obs_module_text("MilkDOBS.Height"), 16, 8192, 1);
  obs_properties_add_bool(props, "show_status", obs_module_text("MilkDOBS.ShowStatus"));
  obs_property_t* slack = obs_properties_add_list(props, "delivery_slack_frames", obs_module_text("MilkDOBS.DeliverySlack"),
                                                  OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
  for (int frames = 0; frames <= core::FrameMailbox::kMaxSlackFrames; ++frames) {
    obs_property_list_add_int(slack, obs_module_text(("MilkDOBS.DeliverySlack." + std::to_string(frames)).c_str()), frames);
  }
  obs_property_set_long_description(slack, obs_module_text("MilkDOBS.DeliverySlack.Help"));
  obs_property_t* delivery = obs_properties_add_list(props, "delivery_path", obs_module_text("MilkDOBS.DeliveryPath"),
                                                     OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(delivery, obs_module_text("MilkDOBS.DeliveryPath.readback"), "readback");
  obs_property_list_add_string(delivery, obs_module_text("MilkDOBS.DeliveryPath.zero_copy"), "zero_copy");
  obs_property_set_long_description(delivery, obs_module_text("MilkDOBS.DeliveryPath.Help"));

  obs_property_t* texture = obs_properties_add_list(props, "texture_source_uuid", obs_module_text("MilkDOBS.TextureInput"),
                                                    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(texture, obs_module_text("MilkDOBS.None"), "");
  TextureChoices choicesOfTexture{texture, source_};
  obs_enum_sources(&addVideoSource, &choicesOfTexture);
  obs_enum_scenes(&addVideoSource, &choicesOfTexture);
  obs_property_set_long_description(texture, obs_module_text("MilkDOBS.TextureInput.Help"));

  obs_properties_add_path(props, "preset_folder", obs_module_text("MilkDOBS.PresetFolder"), OBS_PATH_DIRECTORY,
                          nullptr, nullptr);
  std::string live;
  std::string detail;
  {
    const std::lock_guard lock(infoMutex_);
    live = liveId_;
    detail = statusDetail_;
  }
  const std::string current = std::string(obs_module_text("MilkDOBS.CurrentPreset")) + ": " + (live.empty() ? "-" : live);
  obs_properties_add_text(props, "preset_current_info", current.c_str(), OBS_TEXT_INFO);
  const auto button = [&](const char* key, const char* text, obs_property_clicked_t fn) {
    obs_properties_add_button2(props, key, obs_module_text(text), fn, holder_);
  };
  button("btn_prev", "MilkDOBS.Prev", [](obs_properties_t*, obs_property_t*, void* data) {
    auto& self = *static_cast<Holder*>(data)->self;
    self.submit(core::Verb::CuePrev, core::Origin::Dock);
    self.submit(core::Verb::Take, core::Origin::Dock);
    return false;
  });
  button("btn_next", "MilkDOBS.Next", [](obs_properties_t*, obs_property_t*, void* data) {
    auto& self = *static_cast<Holder*>(data)->self;
    self.submit(core::Verb::CueNext, core::Origin::Dock);
    self.submit(core::Verb::Take, core::Origin::Dock);
    return false;
  });
  button("btn_random", "MilkDOBS.Random", [](obs_properties_t*, obs_property_t*, void* data) {
    auto& self = *static_cast<Holder*>(data)->self;
    self.submit(core::Verb::CueRandom, core::Origin::Dock);
    self.submit(core::Verb::Take, core::Origin::Dock);
    return false;
  });
  button("btn_back", "MilkDOBS.Back", [](obs_properties_t*, obs_property_t*, void* data) {
    static_cast<Holder*>(data)->self->submit(core::Verb::Back, core::Origin::Dock);
    return false;
  });

  obs_property_t* style = obs_properties_add_list(props, "take_style", obs_module_text("MilkDOBS.TakeStyle"),
                                                  OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(style, obs_module_text("MilkDOBS.TakeStyle.Blend"), "blend");
  obs_property_list_add_string(style, obs_module_text("MilkDOBS.TakeStyle.Cut"), "cut");
  obs_properties_add_float(props, "blend_beats", obs_module_text("MilkDOBS.BlendBeats"), 0.25, 64.0, 0.25);
  obs_properties_add_float(props, "blend_seconds", obs_module_text("MilkDOBS.BlendSeconds"), 0.05, 60.0, 0.05);

  const auto choices = [&](const char* key, const char* text, std::initializer_list<const char*> values) {
    obs_property_t* list =
        obs_properties_add_list(props, key, obs_module_text(text), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    for (const char* value : values) {
      obs_property_list_add_string(list, obs_module_text((std::string(text) + "." + value).c_str()), value);
    }
  };
  const auto slider = [&](const char* key, const char* text, double min, double max) {
    obs_properties_add_float_slider(props, key, obs_module_text(text), min, max, 0.01);
  };
  choices("blend_curve", "MilkDOBS.Curve", {"crossfade", "bloom", "luma_wipe", "zoom_through", "rgb_split"});
  obs_properties_add_bool(props, "burn_continuity", obs_module_text("MilkDOBS.Continuity"));
  obs_properties_add_bool(props, "follow_leader", obs_module_text("MilkDOBS.FollowLeader"));
  choices("quantize", "MilkDOBS.Quantize", {"now", "beat", "bar", "2bars", "4bars", "8bars", "drop"});
  choices("auto_mode", "MilkDOBS.Auto", {"manual", "timed", "beat", "hybrid", "energy"});
  choices("selection", "MilkDOBS.Selection", {"sequential", "shuffle", "weighted"});
  obs_properties_add_int(props, "interval_bars", obs_module_text("MilkDOBS.IntervalBars"), 1, 64, 1);
  obs_properties_add_float(props, "interval_seconds", obs_module_text("MilkDOBS.IntervalSeconds"), 1.0, 3600.0, 1.0);
  obs_properties_add_int(props, "jitter_pct", obs_module_text("MilkDOBS.Jitter"), 0, 100, 1);

  for (int i = 1; i <= 8; ++i) {
    const std::string label = std::string(obs_module_text("MilkDOBS.Macro")) + " " + std::to_string(i);
    obs_properties_add_float_slider(props, ("macro_" + std::to_string(i)).c_str(), label.c_str(), 0.0, 1.0, 0.01);
  }
  slider("macro_drift", "MilkDOBS.Drift", 0.0, 1.0);
  choices("macro_drift_every", "MilkDOBS.DriftEvery", {"beat", "bar", "4bars"});
  slider("look_hue", "MilkDOBS.Look.Hue", -180.0, 180.0);
  slider("look_sat", "MilkDOBS.Look.Saturation", 0.0, 2.0);
  slider("look_bright", "MilkDOBS.Look.Brightness", 0.0, 2.0);
  slider("look_speed", "MilkDOBS.Look.Speed", 0.0, 4.0);
  slider("look_zoom", "MilkDOBS.Look.Zoom", -1.0, 1.0);
  slider("look_rotation", "MilkDOBS.Look.Rotation", -1.0, 1.0);
  slider("look_trails", "MilkDOBS.Look.Trails", 0.0, 1.0);
  slider("look_pixelate", "MilkDOBS.Look.Pixelate", 0.0, 1.0);
  slider("look_glow", "MilkDOBS.Look.Glow", 0.0, 1.0);
  slider("look_blur", "MilkDOBS.Look.Blur", 0.0, 1.0);
  slider("look_rgbsplit", "MilkDOBS.Look.RgbSplit", 0.0, 1.0);
  choices("look_mirror", "MilkDOBS.Look.Mirror", {"off", "left_right", "top_bottom", "quad"});
  obs_property_t* kaleido = obs_properties_add_list(props, "look_kaleido", obs_module_text("MilkDOBS.Look.Kaleidoscope"),
                                                    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
  obs_property_list_add_int(kaleido, obs_module_text("MilkDOBS.Look.Mirror.off"), 0);
  for (const int n : {3, 4, 5, 6, 8, 12}) {
    obs_property_list_add_int(kaleido, std::to_string(n).c_str(), n);
  }
  slider("fade", "MilkDOBS.Fade", 0.0, 1.0);
  choices("fade_mode", "MilkDOBS.FadeMode", {"alpha", "black"});

  Runtime& runtime = Runtime::instance();
  const std::string diagnostics =
      std::string("Status: ") + std::string(statusName(status_.load())) + (detail.empty() ? "" : " (" + detail + ")") +
      "\nprojectM: " + runtime.projectMVersion() + " " + runtime.projectMPath() + "\nGL: " + runtime.glRenderer() +
      "\nDelivery: " + (deliversShared_.load() ? "zero-copy (Path W)" : "readback (Path R)") + "\nRepeats: " + std::to_string(repeats_.load());
  obs_properties_add_text(props, "diagnostics_info", diagnostics.c_str(), OBS_TEXT_INFO);
  return props;
}

// ---------------------------------------------------------------------------------------------------------
// obs_source_info glue

VisualizerSource& self(void* data) { return *static_cast<Holder*>(data)->self; }

const char* getName(void*) { return obs_module_text("MilkDOBS.Visualizer"); }

void* create(obs_data_t* settings, obs_source_t* source) {
  keepPresetFolder(settings);
  auto* holder = new Holder{std::make_shared<VisualizerSource>(settings, source)};
  holder->self->start(holder);
  return holder;
}

void destroy(void* data) {
  auto* holder = static_cast<Holder*>(data);
  holder->self->shutdown();
  delete holder;
}

void getDefaults(obs_data_t* settings) { writeDefaults(settings); }

obs_properties_t* getProperties(void* data) {
  if (data == nullptr) {
    obs_properties_t* props = obs_properties_create();
    obs_properties_add_path(props, "preset_folder", obs_module_text("MilkDOBS.PresetFolder"), OBS_PATH_DIRECTORY,
                            nullptr, nullptr);
    return props;
  }
  return self(data).properties();
}

void update(void* data, obs_data_t* settings) { self(data).update(settings); }
void videoTick(void* data, float) { self(data).videoTick(); }
void videoRender(void* data, gs_effect_t*) { self(data).videoRender(); }
std::uint32_t getWidth(void* data) { return self(data).width(); }
std::uint32_t getHeight(void* data) { return self(data).height(); }
void save(void* data, obs_data_t* settings) { self(data).save(settings); }
void enumActive(void* data, obs_source_enum_proc_t callback, void* param) { self(data).enumActive(callback, param); }

} // namespace

std::shared_ptr<CuePicture> cuePictureOf(const std::string& stripUuid) {
  for (const auto& [uuid, endpoint] : Runtime::instance().strips()) {
    if (uuid == stripUuid) {
      return std::dynamic_pointer_cast<CuePicture>(endpoint);
    }
  }
  return nullptr;
}

void registerVisualizerSource() {
  static obs_source_info info{};
  info.id = kSourceId;
  info.type = OBS_SOURCE_TYPE_INPUT;
  info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
  info.icon_type = OBS_ICON_TYPE_MEDIA;
  info.version = 1; // registered as milkdobs_visualizer_v1; OBS keeps the unversioned ID (docs/05)
  info.get_name = getName;
  info.create = create;
  info.destroy = destroy;
  info.get_defaults = getDefaults;
  info.get_properties = getProperties;
  info.update = update;
  info.video_tick = videoTick;
  info.video_render = videoRender;
  info.get_width = getWidth;
  info.get_height = getHeight;
  info.save = save;
  info.enum_active_sources = enumActive;
  obs_register_source(&info);
  registerCuePreviewSource();
}

} // namespace milkdobs::obs
