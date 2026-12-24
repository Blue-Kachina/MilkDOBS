// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "milkdobs/engine/Deck.h"
#include "milkdobs/engine/GlContext.h"
#include "milkdobs/engine/ProjectM.h"

namespace bench {

using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

struct Options {
  std::string mode = "deck"; // baseline | deck | multi | solo | t22 | t23
  std::string projectmDll = "projectM-4.dll";
  fs::path presetsDir;
  fs::path texturesDir;
  fs::path wavPath;
  fs::path outDir = "bench-out";
  fs::path t23Preset; // a deterministic preset for t23
  fs::path soloPreset; // solo mode: one preset on one deck, frame by frame
  std::string input;   // shots: what the texture input shows: "" nothing | performer | cutout (Performer.cpp) | a film
  int frames = 240;    // shots: how many to draw
  int filmStep = 0;    // shots: also save every Nth frame, as film-NNNN.ppm
  int filmFrom = 0;    // shots: ... from this frame on
  int width = 1920;
  int height = 1080;
  int fps = 60;
  int switches = 500;
  int intervalMs = 500; // minimum time between switches
  int warmupTicks = 180; // ticks ignored for the repeat count (3 s)
  int compiles = 200;   // t22
  int iterations = 1000; // t23
  int threads = 8;       // t23
  std::uint32_t seed = 1;
  bool noInflightLimit = false; // diagnostic: let decks queue unlimited GPU frames
  bool parkEarly = false; // diagnostic: stop the outgoing deck the moment the take starts
  bool gpuTimestamps = true; // false (--no-gpu-timestamps): decks issue no GL_TIMESTAMP queries (diagnostic)
  int deliverySlack = 0;     // --delivery-slack N: frames of delivery slack (Deck::Config::deliverySlackFrames), 0 = off
  int sources = 3;           // multi: independent sources, each a LIVE/CUE deck pair with its own fake OBS consumer
  bool alignSwitches = false; // multi: every source switches at the same instant (else phases are spread evenly)
};

struct Corpus {
  std::vector<fs::path> files; // shuffled, deterministic from the seed
  std::size_t cursor = 0;
  fs::path next() { return files[cursor++ % files.size()]; }
};

[[nodiscard]] Corpus loadCorpus(const fs::path& dir, std::uint32_t seed);
[[nodiscard]] std::shared_ptr<const std::string> readText(const fs::path& file);

/// Looping stereo PCM from a WAV, indexed by OBS video time. One cursor per deck (deck thread only).
[[nodiscard]] milkdobs::engine::Deck::PcmProvider makePcmProvider(const fs::path& wav);

struct Stats {
  double p50 = 0, p95 = 0, p99 = 0, max = 0, mean = 0;
  std::size_t n = 0;
};
[[nodiscard]] Stats summarize(std::vector<double> values);

/// One 60 Hz "OBS graphics thread": ticks every deck, then takes the newest frame from the active
/// deck's mailbox exactly the way video_render will, and records whether it was fresh (else a repeat).
class FakeObs {
public:
  struct TickRecord {
    std::uint32_t tick = 0;
    std::int64_t wokeNs = 0;
    float latenessUs = 0;
    std::uint8_t fresh = 0;
    std::uint8_t deck = 0;
    std::uint64_t frameNumber = 0;
    float ageTicks = 0;
    std::uint8_t liveLoading = 0; // the director has a load pending on the visible deck
    std::uint8_t queued = 0;      // delivery slack: frames left in reserve after this tick's acquire (0 when off)
    std::uint8_t skipped = 0;     // delivery slack: queued frames passed over by this tick's acquire
  };

  FakeObs(std::vector<milkdobs::engine::Deck*> decks, int fps);
  ~FakeObs();
  void start();
  /// Starts with tick 0 due at `t0`: several consumers given the same t0 tick in phase, the way one OBS graphics
  /// thread ticks every source at the same instant.
  void start(Clock::time_point t0);
  void stop();

  std::atomic<int> activeDeck{0};
  std::atomic<bool> liveLoading{false};
  [[nodiscard]] const std::vector<TickRecord>& records() const noexcept { return records_; }
  [[nodiscard]] std::int64_t currentV() const noexcept { return v_.load(std::memory_order_acquire); }

private:
  void run();
  std::vector<milkdobs::engine::Deck*> decks_;
  std::int64_t intervalNs_;
  std::thread thread_;
  bool hasT0_ = false;
  Clock::time_point t0_{};
  std::atomic<bool> stop_{false};
  std::atomic<std::int64_t> v_{0};
  std::vector<TickRecord> records_;
};

struct ThroughputFacts {
  std::string glRenderer;
  std::string projectmVersion;
};

/// Sleeps `ms` with the high-resolution timer. For director and control code only.
void sleepMs(double ms);

std::string nowStamp();
bool writeFile(const fs::path& path, const std::string& text);

// Mode entry points. Each returns the process exit code and writes its own files into opt.outDir.
int runStorm(const Options& opt, bool deckMode, const std::shared_ptr<const milkdobs::engine::ProjectMLibrary>& lib,
             const milkdobs::engine::GlContext& root);
/// N sources (opt.sources), each with its own LIVE/CUE pair, fake OBS consumer and seeded switch storm (source i
/// uses seed opt.seed + i, so source 0 replays the single-source storm's preset order).
int runMulti(const Options& opt, const std::shared_ptr<const milkdobs::engine::ProjectMLibrary>& lib,
             const milkdobs::engine::GlContext& root);
int runSolo(const Options& opt, const std::shared_ptr<const milkdobs::engine::ProjectMLibrary>& lib,
            const milkdobs::engine::GlContext& root);
int runT22(const Options& opt, const std::shared_ptr<const milkdobs::engine::ProjectMLibrary>& lib,
           const milkdobs::engine::GlContext& root);
int runT23(const Options& opt, const std::shared_ptr<const milkdobs::engine::ProjectMLibrary>& lib,
           const milkdobs::engine::GlContext& root);
/// Reads one picture of a film for the texture input, over and over: a file of raw 512 x 512 RGBA8 pictures, top row first,
/// 30 a second. False when there is none.
bool readFilm(std::ifstream& film, std::vector<std::uint8_t>& rgba, int size);
/// A person dancing, for the texture input: size squared, RGBA8, top row first. In a room, or cut out on nothing.
void drawPerformer(std::vector<std::uint8_t>& rgba, int size, double seconds, bool cutOut);
/// Saves pictures of opt.soloPreset at fixed frames, to compare two projectM builds.
int runShots(const Options& opt, const std::shared_ptr<const milkdobs::engine::ProjectMLibrary>& lib,
             const milkdobs::engine::GlContext& root);

} // namespace bench
