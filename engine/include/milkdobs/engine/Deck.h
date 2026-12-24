// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "milkdobs/core/FrameMailbox.h"
#include "milkdobs/core/PresetInputs.h"
#include "milkdobs/engine/GlContext.h"
#include "milkdobs/engine/InteropPublisher.h"
#include "milkdobs/engine/ProjectM.h"

namespace milkdobs::engine {

/// Edge of the square texture a preset sees as `sampler_camera`, `sampler_video` and `sampler_subject`
/// (docs/09 "OBS sources as preset textures").
inline constexpr int kInputTextureSize = 512;

/// Whether a preset (.milk text) samples that texture, under any of its names, in any case and with any wrap/filter prefix.
/// The text is what counts: projectM asks for a texture only when it does not hold it from an earlier preset.
[[nodiscard]] bool samplesInputTexture(std::string_view presetText) noexcept;
/// Whether it samples it as `sampler_subject`: the deck then sees to it that the alpha is the subject (core::SubjectMatte).
[[nodiscard]] bool samplesSubject(std::string_view presetText) noexcept;

enum class DeckState : std::uint8_t { Empty, Preparing, Ready, Failed };

/// Result of one preset load on a deck (docs/02 deck state machine, PREPARING).
struct LoadRecord {
  std::uint64_t token = 0;
  bool ok = false;
  std::int64_t startNs = 0; // steady_clock since epoch, for correlating with other decks and OBS ticks
  std::int64_t endNs = 0;   // including the warm-up frames
  double gpuWaitMs = 0.0;   // waiting for the warm-up frames' fences: the driver's deferred compile lands here
  double loadMs = 0.0;      // projectm_load_preset_data: parse + transpile + driver compile + eval compile, in total
  double warmupMs[3] = {0.0, 0.0, 0.0}; // the first rendered frames (first-use costs)
  std::string message;      // projectM's failure text, if any
};

/// One rendered frame, for the p99 figures (docs/04 "Budgets").
struct FrameTrace {
  std::int64_t videoTimeNs = 0;
  std::int64_t startNs = 0;     // steady_clock since epoch when the deck began this frame
  float renderMs = 0.0F;        // pcm feed + projectM render + readback issue + poll/publish
  float projectmMs = 0.0F;      // projectm render call only (CPU side)
  float pollMs = 0.0F;          // the fence wait + map + copy + publish
  std::uint8_t published = 0;   // this call published a frame to the mailbox
  float gpuMs = -1.0F;          // GPU span of the frame published in this call (timestamps), -1 if none
  float submitToPublishMs = -1.0F; // wall time from that frame's submit to its publish
  std::uint32_t skippedTicks = 0; // OBS ticks this deck did not render before this frame

  // The slowest frame retired since the previous trace, published or replaced (finding 6e); -1 if none.
  float slowestGpuMs = -1.0F;
  std::int64_t slowestSubmitNs = 0;  // steady clock
  std::int64_t slowestRetiredNs = 0; // when the deck saw it finished

  /// T20's "too heavy for the tick" (docs/11): 0.9 x the interval or more, measured on the CPU or on the GPU. A skipped
  /// tick is not proof of either: a late deck skips ticks too, and that is a MilkDOBS defect.
  [[nodiscard]] bool cpuHeavy(double intervalMs) const noexcept { return renderMs >= 0.9 * intervalMs; }
  [[nodiscard]] bool gpuHeavy(double intervalMs) const noexcept { return gpuMs >= 0.9 * intervalMs || slowestGpuMs >= 0.9 * intervalMs; }
};

/// What a preset reads for one frame, besides audio (docs/08 "The music variables"). Both decks get the same
/// values for the same video time, so a preset warming on CUE sees the musical state LIVE sees.
struct FrameInputs {
  core::PresetAudioInputs music;
  std::array<double, 8> macros{}; ///< mdw_m1..mdw_m8, 0..1
  float speed = 1.0F;             ///< look_speed: how fast the preset's clock runs against video time
};

/// A picture of a deck's newest frame, for burning into another deck of the same share group (docs/04 section 4).
struct Snapshot {
  std::uint32_t texture = 0;
  GLsync_ ready = nullptr; ///< Signals when the copy is done; the reader waits for it on the GPU, not the CPU.
};

/// One projectM instance on its own thread and GL context. All projectM and GL calls run on that thread
/// (CLAUDE.md "projectM state belongs to one thread"). The OBS-facing calls (tick, mailbox) never block.
class Deck {
public:
  /// Provides PCM for the frame at video time V: fills up to `maxFrames` stereo interleaved frames and
  /// returns how many. Called on the deck thread only.
  using PcmProvider = std::function<std::size_t(std::int64_t videoTimeNs, float* interleaved, std::size_t maxFrames)>;

  /// The preset variables and clock speed for the frame at `videoTimeNs`. Deck thread only: no locks, no waiting.
  using InputsProvider = std::function<FrameInputs(std::int64_t videoTimeNs)>;

  struct Config {
    std::string name = "deck";
    int width = 1920;
    int height = 1080;
    int fps = 60;
    int meshWidth = 32;
    int meshHeight = 24;
    int warmupFrames = 3;
    int maxFramesInFlight = 2;         // GPU frames a deck may have unfinished; 0 disables the limit (diagnostics)
    // Per-frame GL_TIMESTAMP queries for FrameTrace::gpuMs. On by default; off (diagnostics) issues no query at all,
    // to isolate whether the queries themselves cost the visible deck frames (M2 finding 3c/3d).
    bool gpuTimestamps = true;
    double warmupGpuTimeoutMs = 3000.0; // how long PREPARING waits for the GPU to finish the warm-up frames
    // Bounded wait for the frame's own fence on the deck thread. 0 (default) publishes a frame one iteration
    // later: a constant 2-tick age with no jitter. A non-zero cap near the frame's GPU time (about 4 ms at 1080p
    // here) makes the age flip between 1 and 2 ticks, which shows up as repeats (M2 trace, 20 Dec 2026).
    double readbackWaitMs = 0.0;
    // Optional delivery slack (core::FrameMailbox slack mode): the reader keeps this many frames in reserve, so a frame
    // up to that many ticks late is absorbed instead of repeated, at the cost of that many frames of latency (16.7 ms
    // each at 60 fps). 0 (default) delivers the newest frame, as before. Clamped to FrameMailbox::kMaxSlackFrames.
    int deliverySlackFrames = 0;
    // Zero-copy delivery (docs/09 Path W). Unset: readback. If it cannot be set up, or fails later, the deck reads back
    // and interopFailure() says why; start() does not fail for it.
    std::optional<InteropTarget> interop;
    int threadPriority = 0;           // Win32 SetThreadPriority value: 1 above normal, -1 below normal
    std::size_t traceCapacity = 120000;
    std::vector<std::string> textureSearchPaths;
    PcmProvider pcm;
    InputsProvider inputs; // empty: neutral values
  };

  Deck(std::shared_ptr<const ProjectMLibrary> library, const GlContext& root, Config config);
  ~Deck();
  Deck(const Deck&) = delete;
  Deck& operator=(const Deck&) = delete;

  /// Starts the thread and waits (not on any OBS thread) until its context and projectM instance exist.
  [[nodiscard]] bool start(std::string& error);
  /// Stops and joins. Safe to call twice. Never call with an OBS lock held.
  void stop();

  // ---- OBS graphics thread: lock-free ----

  /// Publishes video time V for this frame and wakes the deck. Never blocks.
  void tick(std::int64_t videoTimeNs, std::int64_t frameIntervalNs) noexcept;
  [[nodiscard]] core::FrameMailbox& mailbox() noexcept { return mailbox_; }

  /// Whether the loaded preset samples the input texture. While false nobody needs to write inputMailbox(), and nobody may:
  /// its frames get their memory just before this turns true for the first time.
  [[nodiscard]] bool samplesInput() const noexcept { return samplesInput_.load(std::memory_order_acquire); }
  /// Pictures for the input texture, written by one thread: kInputTextureSize squared, RGBA8, TOP row first (unlike
  /// mailbox()). The deck uploads the newest one before it renders its next frame.
  [[nodiscard]] core::FrameMailbox& inputMailbox() noexcept { return input_; }
  /// Whether those pictures come from another visualizer: `sampler_subject` then takes what shines in them for the subject
  /// (core::SubjectMatte::fromLight) instead of looking for a person.
  void setInputIsLight(bool light) noexcept { inputIsLight_.store(light, std::memory_order_relaxed); }

  /// Renders one frame at the next tick although the deck is parked (the cue preview). Nothing while it renders anyway.
  void requestFrame() noexcept { oneFrame_.store(true, std::memory_order_release); }

  // ---- control threads ----

  /// Queues a preset (text already read from disk by the Director) for the deck thread. `hardCut` is
  /// projectM's smoothTransition == false. Completion is reported through completedToken().
  void requestLoad(std::shared_ptr<const std::string> presetText, std::uint64_t token, bool hardCut);
  /// Whether the deck renders every tick (LIVE, or CUE during a blend) or stays parked.
  void setRendering(bool rendering) noexcept;
  [[nodiscard]] bool rendering() const noexcept { return rendering_.load(std::memory_order_acquire); }

  /// Asks this deck to copy its next frame into its snapshot texture. The request is done once snapshotSerial()
  /// has gone past the value it had before. Make only one request at a time, and none while another deck may still
  /// have a burn of the previous snapshot pending.
  void requestSnapshot() noexcept;
  [[nodiscard]] std::uint32_t snapshotSerial() const noexcept { return snapshotSerial_.load(std::memory_order_acquire); }
  /// The newest snapshot; read it after snapshotSerial() has moved.
  [[nodiscard]] Snapshot snapshot() const;
  /// Burns `snapshot` into this deck's preset before its next frame, so its feedback continues from that picture.
  void requestBurn(const Snapshot& snapshot);
  [[nodiscard]] std::uint64_t burnsDone() const noexcept { return burnsDone_.load(std::memory_order_acquire); }

  /// Whether frames go out as shared textures (MailboxFrame::sharedSlot). Any thread.
  [[nodiscard]] bool deliversShared() const noexcept { return deliversShared_.load(std::memory_order_acquire); }
  /// Why a deck that was given Config::interop reads back; "" while it does not. Control threads.
  [[nodiscard]] std::string interopFailure() const;
  /// The reader cannot use the shared textures: the deck goes back to readback before its next frame.
  void requestReadback(const std::string& reason);

  /// Win32 thread priority (1 above normal for LIVE, -1 below normal for CUE; docs/02). Any thread.
  void setThreadPriority(int priority) noexcept;

  [[nodiscard]] DeckState state() const noexcept { return state_.load(std::memory_order_acquire); }
  [[nodiscard]] std::uint64_t completedToken() const noexcept { return completedToken_.load(std::memory_order_acquire); }
  [[nodiscard]] std::uint64_t framesRendered() const noexcept { return frames_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::uint64_t gpuThrottledTicks() const noexcept { return throttled_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::uint64_t ticksSkipped() const noexcept { return skipped_.load(std::memory_order_relaxed); }

  /// Valid after stop().
  [[nodiscard]] const std::vector<FrameTrace>& frameTraces() const noexcept { return traces_; }
  [[nodiscard]] std::size_t frameTraceCount() const noexcept { return traceCount_.load(std::memory_order_acquire); }
  [[nodiscard]] std::vector<LoadRecord> loadRecords() const;
  [[nodiscard]] LoadRecord lastLoad() const; ///< Default-constructed before the first load.

private:
  struct Command {
    std::shared_ptr<const std::string> text;
    std::uint64_t token = 0;
    bool hardCut = true;
  };

  void threadMain();
  void wake() noexcept;
  /// `warmupStepNs` > 0 marks a warm-up frame: the preset clock steps by that much while video time stands still.
  void renderFrame(std::int64_t videoTimeNs, bool recordTrace, std::uint32_t skipped, std::int64_t warmupStepNs = 0);
  void takeSnapshot();
  /// Applies requestReadback() and publishes a fallback once. Without one it only reads atomics.
  void updateDelivery();
  void burnIfRequested();
  void executeLoad(const Command& command);
  void prepareInput(bool sampled, bool subject);
  void uploadInput();

  std::shared_ptr<const ProjectMLibrary> library_;
  const GlContext& root_;
  Config config_;
  core::FrameMailbox mailbox_;
  core::FrameMailbox input_; // graphics thread -> this deck's thread

  std::thread thread_;
  std::atomic<int> startState_{0}; // 0 starting, 1 ok, 2 failed
  std::string startError_;
  std::atomic<bool> stopping_{false};

  std::atomic<std::int64_t> latestV_{0};
  std::atomic<std::int64_t> intervalNs_{16'666'667};
  std::atomic<std::uint64_t> tickCount_{0};
  std::atomic<std::uint32_t> wakeSeq_{0};
  std::atomic<bool> rendering_{false};
  std::atomic<bool> oneFrame_{false};
  std::atomic<bool> samplesInput_{false};
  std::atomic<bool> inputIsLight_{false};
  std::atomic<DeckState> state_{DeckState::Empty};
  std::atomic<std::uint64_t> completedToken_{0};
  std::atomic<std::uint64_t> frames_{0};
  std::atomic<std::uint64_t> skipped_{0};
  std::atomic<std::uint64_t> throttled_{0};

  mutable std::mutex commandMutex_; // control side only; never taken by the OBS graphics thread
  std::deque<Command> commands_;
  Snapshot snapshot_;    // under commandMutex_: written by this deck's thread, read by the control side
  Snapshot burnRequest_; // under commandMutex_
  std::string interopFailure_;  // under commandMutex_
  std::string readbackReason_;  // under commandMutex_
  std::atomic<bool> readbackPending_{false};
  std::atomic<bool> deliversShared_{false};
  // Set after the state above changes, so the visible deck's loop takes commandMutex_ only when there is work.
  std::atomic<bool> haveCommands_{false};
  std::atomic<bool> burnPending_{false};
  std::atomic<bool> snapshotPending_{false};
  std::atomic<std::uint32_t> snapshotSerial_{0};
  std::atomic<std::uint64_t> burnsDone_{0};
  std::vector<LoadRecord> loads_;

  std::vector<FrameTrace> traces_;
  std::atomic<std::size_t> traceCount_{0};

  // Deck-thread-only state (set up in threadMain).
  struct ThreadState;
  ThreadState* ts_ = nullptr;
};

} // namespace milkdobs::engine
