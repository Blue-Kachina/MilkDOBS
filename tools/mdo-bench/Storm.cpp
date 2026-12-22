// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T20-bench: a switch storm in baseline mode (load on the render thread, as MilkDAWp2 does) or in deck
// mode (LIVE and CUE decks, compile on CUE, take when READY). Also T22 (compile contention).

#include <cstdio>
#include <sstream>
#include <thread>

#include "Common.h"

namespace bench {

using namespace milkdobs::engine;

namespace {

bool waitForToken(const Deck& deck, std::uint64_t token, double timeoutMs) {
  const auto start = Clock::now();
  while (deck.completedToken() != token) {
    if (std::chrono::duration<double, std::milli>(Clock::now() - start).count() > timeoutMs) {
      return false;
    }
    sleepMs(1.0);
  }
  return true;
}

struct RepeatReport {
  std::size_t ticks = 0;
  std::size_t repeats = 0;
  std::size_t repeatsHarnessOnTime = 0; // lateness <= 2 ms: the harness itself was not the cause
  std::size_t repeatsDuringLiveLoad = 0;
  std::size_t repeatsSlowRender = 0;    // the visible deck had a frame >= 0.9 x interval just before
  std::size_t repeatsSlowGpu = 0;       // no such frame, but one whose measured GPU span was that long
  std::size_t repeatsUnexplained = 0;   // harness on time, no load pending on the visible deck, no slow frame: a MilkDOBS defect
  std::size_t longestRun = 0;
  std::size_t lateTicks = 0;
  Stats latenessUs;
  Stats ageTicks;
};

enum class Slow { No, Cpu, Gpu };

// Was the visible deck slow to render (a frame >= 0.9 x interval, on the CPU or else on the GPU) in the 4 ticks before this
// one? (A preset that costs a whole frame interval repeats however the switching is done: the answer there is
// AdaptiveQuality. T20 excuses both kinds.) With --no-gpu-timestamps no GPU span is known, so none is excused.
Slow slowRenderBefore(const FakeObs::TickRecord& t, const std::vector<const Deck*>& decks, double intervalMs) {
  if (t.deck >= decks.size()) {
    return Slow::No;
  }
  Slow found = Slow::No;
  const Deck& d = *decks[t.deck];
  const double nowMs = static_cast<double>(t.tick) * intervalMs;
  for (std::size_t k = d.frameTraceCount(); k > 0; --k) {
    const FrameTrace& f = d.frameTraces()[k - 1];
    const double vMs = static_cast<double>(f.videoTimeNs) * 1e-6;
    if (vMs < nowMs - 4.5 * intervalMs) {
      break;
    }
    if (vMs <= nowMs && f.cpuHeavy(intervalMs)) {
      return Slow::Cpu;
    }
    if (vMs <= nowMs && f.gpuHeavy(intervalMs)) {
      found = Slow::Gpu;
    }
  }
  return found;
}

// The same rule analyse() uses for "unexplained".
bool unexplainedRepeat(const FakeObs::TickRecord& t, const std::vector<const Deck*>& decks, double intervalMs) {
  return t.fresh == 0 && t.liveLoading == 0 && t.latenessUs <= 2000.0F && slowRenderBefore(t, decks, intervalMs) == Slow::No;
}

// Unexplained repeats whose tick fell inside a load (any deck in `loads`) or up to `afterMs` after it ended: the
// shader compile on another context costing the visible deck a frame (M2 finding 3e).
std::size_t unexplainedNearLoads(const std::vector<FakeObs::TickRecord>& records, std::size_t from, std::size_t to,
                                 const std::vector<const Deck*>& decks, double intervalMs,
                                 const std::vector<LoadRecord>& loads, double afterMs) {
  std::size_t n = 0;
  const auto afterNs = static_cast<std::int64_t>(afterMs * 1e6);
  for (std::size_t i = from; i < std::min(to, records.size()); ++i) {
    const auto& t = records[i];
    if (!unexplainedRepeat(t, decks, intervalMs)) {
      continue;
    }
    for (const auto& l : loads) {
      if (t.wokeNs >= l.startNs && t.wokeNs <= l.endNs + afterNs) {
        ++n;
        break;
      }
    }
  }
  return n;
}

RepeatReport analyse(const std::vector<FakeObs::TickRecord>& records, std::size_t from, std::size_t to,
                     const std::vector<const Deck*>& decks, double intervalMs) {
  RepeatReport r;
  std::vector<double> lateness;
  std::vector<double> age;
  std::size_t run = 0;
  for (std::size_t i = from; i < std::min(to, records.size()); ++i) {
    const auto& t = records[i];
    ++r.ticks;
    lateness.push_back(t.latenessUs);
    if (t.ageTicks >= 0) {
      age.push_back(t.ageTicks);
    }
    if (t.latenessUs > 2000.0F) {
      ++r.lateTicks;
    }
    if (t.fresh == 0) {
      ++r.repeats;
      ++run;
      r.longestRun = std::max(r.longestRun, run);
      if (t.latenessUs <= 2000.0F) {
        ++r.repeatsHarnessOnTime;
      }
      if (t.liveLoading != 0) {
        ++r.repeatsDuringLiveLoad;
      }
      const Slow slow = slowRenderBefore(t, decks, intervalMs);
      if (t.liveLoading != 0) {
        // counted above
      } else if (slow == Slow::Cpu) {
        ++r.repeatsSlowRender;
      } else if (slow == Slow::Gpu) {
        ++r.repeatsSlowGpu;
      } else if (t.latenessUs <= 2000.0F && t.liveLoading == 0) {
        ++r.repeatsUnexplained;
      }
    } else {
      run = 0;
    }
  }
  r.latenessUs = summarize(lateness);
  r.ageTicks = summarize(age);
  return r;
}

std::string fmt(const char* key, double value, const char* unit = "") {
  char buffer[160];
  std::snprintf(buffer, sizeof(buffer), "%s: %.3f%s\n", key, value, unit);
  return buffer;
}

std::string fmtInt(const char* key, std::size_t value) { return std::string(key) + ": " + std::to_string(value) + "\n"; }

std::string statsLine(const char* key, const Stats& s, const char* unit) {
  char buffer[240];
  std::snprintf(buffer, sizeof(buffer), "%s: n=%zu p50=%.2f p95=%.2f p99=%.2f max=%.2f mean=%.2f %s\n", key, s.n, s.p50,
                s.p95, s.p99, s.max, s.mean, unit);
  return buffer;
}

void writeTicksCsv(const Options& opt, const char* name, const std::vector<FakeObs::TickRecord>& records) {
  std::ostringstream out;
  out << "tick,woke_ns,lateness_us,fresh,deck,frame_number,age_ticks,live_loading,queued,skipped\n";
  for (const auto& t : records) {
    out << t.tick << ',' << t.wokeNs << ',' << t.latenessUs << ',' << int(t.fresh) << ',' << int(t.deck) << ',' << t.frameNumber << ','
        << t.ageTicks << ',' << int(t.liveLoading) << ',' << int(t.queued) << ',' << int(t.skipped) << '\n';
  }
  writeFile(opt.outDir / name, out.str());
}

void writeFramesCsv(const Options& opt, const char* name, const Deck& deck) {
  std::ostringstream out;
  out << "start_ns,video_time_ms,render_ms,projectm_ms,poll_ms,published,gpu_ms,submit_to_publish_ms,skipped_ticks,slowest_gpu_ms\n";
  const auto count = deck.frameTraceCount();
  for (std::size_t i = 0; i < count; ++i) {
    const auto& f = deck.frameTraces()[i];
    out << f.startNs << ',' << static_cast<double>(f.videoTimeNs) * 1e-6 << ',' << f.renderMs << ',' << f.projectmMs << ',' << f.pollMs << ',' << int(f.published) << ',' << f.gpuMs << ',' << f.submitToPublishMs << ',' << f.skippedTicks << ',' << f.slowestGpuMs << '\n';
  }
  writeFile(opt.outDir / name, out.str());
}

void writeLoadsCsv(const Options& opt, const char* name, const std::vector<LoadRecord>& loads, const char* deckName) {
  std::ostringstream out;
  out << "deck,token,ok,start_ns,end_ns,load_ms,warm1_ms,warm2_ms,warm3_ms,gpu_wait_ms,message\n";
  for (const auto& l : loads) {
    out << deckName << ',' << l.token << ',' << (l.ok ? 1 : 0) << ',' << l.startNs << ',' << l.endNs << ',' << l.loadMs << ',' << l.warmupMs[0] << ','
        << l.warmupMs[1] << ',' << l.warmupMs[2] << ',' << l.gpuWaitMs << ",\"" << l.message << "\"\n";
  }
  writeFile(opt.outDir / name, out.str());
}

std::vector<double> frameTimes(const Deck& deck, std::size_t from, std::size_t to) {
  std::vector<double> out;
  to = std::min(to, deck.frameTraceCount());
  for (std::size_t i = from; i < to; ++i) {
    out.push_back(deck.frameTraces()[i].renderMs);
  }
  return out;
}

Deck::Config deckConfig(const Options& opt, const char* name, int warmup, int priority, const Deck::PcmProvider& pcm) {
  Deck::Config c;
  c.name = name;
  c.width = opt.width;
  c.height = opt.height;
  c.fps = opt.fps;
  c.warmupFrames = warmup;
  c.threadPriority = priority;
  if (!opt.texturesDir.empty()) {
    c.textureSearchPaths.push_back(opt.texturesDir.string());
  }
  c.pcm = pcm;
  c.maxFramesInFlight = opt.noInflightLimit ? 0 : 2;
  c.gpuTimestamps = opt.gpuTimestamps;
  c.deliverySlackFrames = opt.deliverySlack;
  return c;
}

std::string diagnosticsLine(const Options& opt) {
  return std::string("gpu_timestamps: ") + (opt.gpuTimestamps ? "on" : "off") +
         "\ninflight_limit: " + (opt.noInflightLimit ? "off" : "2") + "\npark_early: " + (opt.parkEarly ? "on" : "off") +
         "\ninterval_ms: " + std::to_string(opt.intervalMs) + "\ndelivery_slack_frames: " +
         std::to_string(opt.deliverySlack) + "\n";
}

// Delivery slack figures:
// - draws: fresh ticks that left fewer frames in reserve than the slack while the tick before had the full reserve
//   (a late frame absorbed instead of repeated);
// - depleted ticks: ticks that ended with less than the full reserve (the next late frame would repeat);
// - skips: ticks that passed over queued frames to keep the latency bounded.
std::string slackLines(const Options& opt, const std::vector<FakeObs::TickRecord>& records, std::size_t from,
                       std::size_t to) {
  std::size_t draws = 0;
  std::size_t depleted = 0;
  std::size_t skipTicks = 0;
  std::size_t skippedFrames = 0;
  for (std::size_t i = from; i < std::min(to, records.size()); ++i) {
    const auto& t = records[i];
    if (t.queued < opt.deliverySlack) {
      ++depleted;
      if (t.fresh != 0 && i > from && records[i - 1].queued >= opt.deliverySlack && records[i - 1].deck == t.deck) {
        ++draws;
      }
    }
    if (t.skipped != 0) {
      ++skipTicks;
      skippedFrames += t.skipped;
    }
  }
  return fmtInt("slack_reserve_draws", draws) + fmtInt("slack_reserve_depleted_ticks", depleted) +
         fmtInt("slack_ticks_with_skips", skipTicks) + fmtInt("slack_frames_skipped", skippedFrames);
}

} // namespace

int runStorm(const Options& opt, bool deckMode, const std::shared_ptr<const ProjectMLibrary>& lib, const GlContext& root) {
  Corpus corpus = loadCorpus(opt.presetsDir, opt.seed);
  if (corpus.files.empty()) {
    std::fprintf(stderr, "no .milk presets under %s\n", opt.presetsDir.string().c_str());
    return 2;
  }
  const char* modeName = deckMode ? "deck" : "baseline";
  std::printf("mode: %s, %zu presets, %d switches, interval %d ms\n", modeName, corpus.files.size(), opt.switches,
              opt.intervalMs);

  Deck deckA(lib, root, deckConfig(opt, "A", deckMode ? 3 : 0, 1, makePcmProvider(opt.wavPath)));
  Deck deckB(lib, root, deckConfig(opt, "B", 3, -1, makePcmProvider(opt.wavPath)));
  std::string error;
  if (!deckA.start(error) || (deckMode && !deckB.start(error))) {
    std::fprintf(stderr, "deck start failed: %s\n", error.c_str());
    return 2;
  }
  Deck* decks[2] = {&deckA, &deckB};

  std::vector<Deck*> tickDecks = {&deckA};
  if (deckMode) {
    tickDecks.push_back(&deckB);
  }
  FakeObs obs(tickDecks, opt.fps);

  // Initial preset on LIVE (the compile happens before anyone watches).
  std::uint64_t token = 0;
  {
    // The deck needs a tick for its warm-up V; a single tick is enough.
    deckA.tick(0, 1'000'000'000LL / opt.fps);
    deckA.requestLoad(readText(corpus.next()), ++token, true);
    if (!waitForToken(deckA, token, 120000)) {
      std::fprintf(stderr, "first preset did not load in time\n");
      return 2;
    }
    deckA.setRendering(true);
  }
  obs.start();
  sleepMs(opt.warmupTicks * 1000.0 / opt.fps);

  int live = 0;
  std::size_t successes = 0;
  std::size_t failures = 0;
  std::size_t slips = 0;
  std::size_t lateCues = 0;
  std::vector<double> cueReadyMs;
  std::vector<double> takeReadyMs; // setRendering(true) until 3 fresh frames are published: ideal is 3 ticks = 50 ms
  std::ostringstream tokenPaths;
  std::ostringstream takesCsv;
  takesCsv << "token,deck,take_start_ns,ready_ms,published_before,published_after,frames_rendered_before,frames_rendered_after\n";
  tokenPaths << "token,preset\n";
  const auto stormStart = Clock::now();
  const std::size_t firstTick = obs.records().size();

  for (int k = 1; k <= opt.switches; ++k) {
    const auto due = stormStart + std::chrono::milliseconds(static_cast<std::int64_t>(k) * opt.intervalMs);
    const auto wait = std::chrono::duration<double, std::milli>(due - Clock::now()).count();
    if (wait > 0) {
      sleepMs(wait);
    }
    const fs::path chosen = corpus.next();
    const auto text = readText(chosen); // director: disk I/O, never on a deck or OBS thread
    ++token;
    tokenPaths << token << ",\"" << chosen.string() << "\"\n";
    if (!deckMode) {
      obs.liveLoading.store(true, std::memory_order_release);
      deckA.requestLoad(text, token, true);
      (void)waitForToken(deckA, token, 120000);
      obs.liveLoading.store(false, std::memory_order_release);
      (deckA.state() == DeckState::Ready ? successes : failures) += 1;
      continue;
    }
    Deck& cue = *decks[1 - live];
    Deck& current = *decks[live];
    const auto cueStart = Clock::now();
    cue.requestLoad(text, token, true);
    (void)waitForToken(cue, token, 120000);
    const double readyMs = std::chrono::duration<double, std::milli>(Clock::now() - cueStart).count();
    cueReadyMs.push_back(readyMs);
    if (readyMs > opt.intervalMs) {
      ++lateCues; // CUE was not READY at the intended boundary: the take slips to the next one
      slips += static_cast<std::size_t>(readyMs / opt.intervalMs);
    }
    if (cue.state() != DeckState::Ready) {
      ++failures;
      continue;
    }
    // TAKE (a cut): both decks render, the fake compositor switches once the new deck has published fresh frames.
    // The compositor only shows the new deck once it has delivered fresh frames of its own: rendered is not enough.
    const auto publishedBefore = cue.mailbox().publishedCount();
    const auto renderedBefore = cue.framesRendered();
    cue.mailbox().requestReserve();
    cue.setRendering(true);
    if (opt.parkEarly) {
      current.setRendering(false);
    }
    const auto takeStart = Clock::now();
    while (cue.mailbox().publishedCount() < publishedBefore + 3 + static_cast<std::uint64_t>(cue.mailbox().slackFrames()) &&
           std::chrono::duration<double, std::milli>(Clock::now() - takeStart).count() < 3000.0) {
      sleepMs(1.0);
    }
    takeReadyMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - takeStart).count());
    takesCsv << token << ',' << (1 - live) << ',' << std::chrono::duration_cast<std::chrono::nanoseconds>(takeStart.time_since_epoch()).count() << ',' << takeReadyMs.back() << ',' << publishedBefore << ',' << cue.mailbox().publishedCount() << ',' << renderedBefore << ',' << cue.framesRendered() << '\n';
    obs.activeDeck.store(1 - live, std::memory_order_release);
    sleepMs(2.0 * 1000.0 / opt.fps);
    current.setRendering(false);
    current.setThreadPriority(-1); // becomes the CUE slot
    cue.setThreadPriority(1);
    live = 1 - live;
    ++successes;
  }

  sleepMs(500);
  obs.stop();
  const std::size_t lastTick = obs.records().size();
  deckA.stop();
  if (deckMode) {
    deckB.stop();
  }

  const double intervalMs = 1000.0 / opt.fps;
  std::vector<const Deck*> traceDecks = {&deckA, &deckB};
  const RepeatReport r = analyse(obs.records(), firstTick, lastTick, traceDecks, intervalMs);
  std::vector<LoadRecord> loads = deckA.loadRecords();
  if (deckMode) {
    const auto b = deckB.loadRecords();
    loads.insert(loads.end(), b.begin(), b.end());
  }
  std::vector<double> loadMs;
  std::vector<double> warm1;
  std::vector<double> gpuWait;
  for (const auto& l : loads) {
    if (l.ok) {
      loadMs.push_back(l.loadMs);
      warm1.push_back(l.warmupMs[0]);
      gpuWait.push_back(l.gpuWaitMs);
    }
  }
  std::vector<double> frames = frameTimes(deckA, 0, deckA.frameTraceCount());
  if (deckMode) {
    const auto b = frameTimes(deckB, 0, deckB.frameTraceCount());
    frames.insert(frames.end(), b.begin(), b.end());
  }

  std::ostringstream summary;
  summary << "mdo-bench " << modeName << " " << nowStamp() << "\n";
  summary << "gl_renderer: " << root.renderer() << "\nprojectm_version: " << lib->version() << "\n";
  summary << "size: " << opt.width << "x" << opt.height << "@" << opt.fps << " seed=" << opt.seed << " presets=" << corpus.files.size() << "\n";
  summary << diagnosticsLine(opt);
  summary << fmtInt("switch_attempts", static_cast<std::size_t>(opt.switches)) << fmtInt("switch_ok", successes)
          << fmtInt("switch_failed_presets", failures) << fmtInt("gpu_throttled_ticks_A", deckA.gpuThrottledTicks()) << fmtInt("gpu_throttled_ticks_B", deckB.gpuThrottledTicks());
  if (deckMode) {
    summary << fmtInt("cue_not_ready_at_interval(slips)", lateCues) << fmtInt("slip_boundaries", slips)
            << statsLine("cue_ready_ms", summarize(cueReadyMs), "ms")
            << statsLine("take_ready_ms(ideal~50)", summarize(takeReadyMs), "ms");
  }
  summary << fmtInt("ticks_measured", r.ticks) << fmtInt("repeats", r.repeats)
          << fmtInt("repeats_with_harness_on_time", r.repeatsHarnessOnTime)
          << fmtInt("repeats_while_live_deck_loading", r.repeatsDuringLiveLoad)
          << fmtInt("repeats_explained_by_slow_render", r.repeatsSlowRender)
          << fmtInt("repeats_explained_by_slow_gpu", r.repeatsSlowGpu)
          << fmtInt("repeats_UNEXPLAINED", r.repeatsUnexplained)
          << fmtInt("repeats_unexplained_within_500ms_of_a_load",
                    unexplainedNearLoads(obs.records(), firstTick, lastTick, traceDecks, intervalMs, loads, 500.0))
          << fmtInt("longest_repeat_run_ticks", r.longestRun) << fmtInt("harness_late_ticks(>2ms)", r.lateTicks)
          << statsLine("harness_lateness_us", r.latenessUs, "us") << statsLine("frame_age_ticks", r.ageTicks, "ticks")
          << statsLine("deck_frame_ms", summarize(frames), "ms")
          << statsLine("preset_load_ms", summarize(loadMs), "ms") << statsLine("first_warmup_frame_ms", summarize(warm1), "ms")
          << statsLine("gpu_wait_for_warmup_ms", summarize(gpuWait), "ms")
          << slackLines(opt, obs.records(), firstTick, lastTick)
          << fmtInt("mailbox_dropped_A", deckA.mailbox().droppedCount())
          << fmtInt("mailbox_dropped_B", deckB.mailbox().droppedCount());
  writeFile(opt.outDir / (std::string("summary-") + modeName + ".txt"), summary.str());
  writeFile(opt.outDir / "takes.csv", takesCsv.str());
  writeFile(opt.outDir / (std::string("presets-") + modeName + ".csv"), tokenPaths.str());
  writeTicksCsv(opt, (std::string("ticks-") + modeName + ".csv").c_str(), obs.records());
  writeFramesCsv(opt, (std::string("frames-") + modeName + "-A.csv").c_str(), deckA);
  writeLoadsCsv(opt, (std::string("loads-") + modeName + "-A.csv").c_str(), deckA.loadRecords(), "A");
  if (deckMode) {
    writeFramesCsv(opt, "frames-deck-B.csv", deckB);
    writeLoadsCsv(opt, "loads-deck-B.csv", deckB.loadRecords(), "B");
  }
  std::fputs(summary.str().c_str(), stdout);
  return 0;
}

namespace {

// One source of the multi-source storm: a LIVE/CUE deck pair, its own fake OBS consumer and its own director.
struct Source {
  int index = 0;
  std::uint32_t seed = 0;
  Corpus corpus;
  std::unique_ptr<Deck> decks[2];
  std::unique_ptr<FakeObs> obs;
  int live = 0;
  std::uint64_t token = 0;
  std::size_t successes = 0;
  std::size_t failures = 0;
  std::size_t lateCues = 0;
  std::size_t slips = 0;
  std::vector<double> cueReadyMs;
  std::vector<double> takeReadyMs;
  std::ostringstream takesCsv;
  std::ostringstream presetsCsv;
  std::size_t firstTick = 0;
  std::size_t lastTick = 0;
};

// One deck-mode switch, the same steps as runStorm's deck path: load on CUE, wait for READY, take, and let the fake
// compositor show the new deck once it has published 3 fresh frames. Runs on the source's director thread.
void deckSwitch(const Options& opt, Source& s) {
  const fs::path chosen = s.corpus.next();
  const auto text = readText(chosen); // director: disk I/O, never on a deck or OBS thread
  const std::uint64_t token = ++s.token;
  s.presetsCsv << token << ",\"" << chosen.string() << "\"\n";
  Deck& cue = *s.decks[1 - s.live];
  Deck& current = *s.decks[s.live];
  const auto cueStart = Clock::now();
  cue.requestLoad(text, token, true);
  (void)waitForToken(cue, token, 120000);
  const double readyMs = std::chrono::duration<double, std::milli>(Clock::now() - cueStart).count();
  s.cueReadyMs.push_back(readyMs);
  if (readyMs > opt.intervalMs) {
    ++s.lateCues;
    s.slips += static_cast<std::size_t>(readyMs / opt.intervalMs);
  }
  if (cue.state() != DeckState::Ready) {
    ++s.failures;
    return;
  }
  const auto publishedBefore = cue.mailbox().publishedCount();
  const auto renderedBefore = cue.framesRendered();
  cue.mailbox().requestReserve();
  cue.setRendering(true);
  if (opt.parkEarly) {
    current.setRendering(false);
  }
  const auto takeStart = Clock::now();
  while (cue.mailbox().publishedCount() < publishedBefore + 3 + static_cast<std::uint64_t>(cue.mailbox().slackFrames()) &&
         std::chrono::duration<double, std::milli>(Clock::now() - takeStart).count() < 3000.0) {
    sleepMs(1.0);
  }
  s.takeReadyMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - takeStart).count());
  s.takesCsv << token << ',' << (1 - s.live) << ','
             << std::chrono::duration_cast<std::chrono::nanoseconds>(takeStart.time_since_epoch()).count() << ','
             << s.takeReadyMs.back() << ',' << publishedBefore << ',' << cue.mailbox().publishedCount() << ','
             << renderedBefore << ',' << cue.framesRendered() << '\n';
  s.obs->activeDeck.store(1 - s.live, std::memory_order_release);
  sleepMs(2.0 * 1000.0 / opt.fps);
  current.setRendering(false);
  current.setThreadPriority(-1); // becomes the CUE slot
  cue.setThreadPriority(1);
  s.live = 1 - s.live;
  ++s.successes;
}

std::size_t firstTickAtOrAfter(const std::vector<FakeObs::TickRecord>& records, std::int64_t ns) {
  std::size_t i = 0;
  while (i < records.size() && records[i].wokeNs < ns) {
    ++i;
  }
  return i;
}

} // namespace

int runMulti(const Options& opt, const std::shared_ptr<const ProjectMLibrary>& lib, const GlContext& root) {
  const int n = opt.sources;
  const auto interval = 1'000'000'000LL / opt.fps;
  const double tickMs = 1000.0 / opt.fps;
  std::vector<std::unique_ptr<Source>> sources;
  std::string error;
  for (int i = 0; i < n; ++i) {
    auto s = std::make_unique<Source>();
    s->index = i;
    s->seed = opt.seed + static_cast<std::uint32_t>(i);
    s->corpus = loadCorpus(opt.presetsDir, s->seed);
    if (s->corpus.files.empty()) {
      std::fprintf(stderr, "no .milk presets under %s\n", opt.presetsDir.string().c_str());
      return 2;
    }
    const std::string nameA = "S" + std::to_string(i) + "A";
    const std::string nameB = "S" + std::to_string(i) + "B";
    s->decks[0] = std::make_unique<Deck>(lib, root, deckConfig(opt, nameA.c_str(), 3, 1, makePcmProvider(opt.wavPath)));
    s->decks[1] = std::make_unique<Deck>(lib, root, deckConfig(opt, nameB.c_str(), 3, -1, makePcmProvider(opt.wavPath)));
    if (!s->decks[0]->start(error) || !s->decks[1]->start(error)) {
      std::fprintf(stderr, "source %d: deck start failed: %s\n", i, error.c_str());
      return 2;
    }
    s->presetsCsv << "token,preset\n";
    s->takesCsv << "token,deck,take_start_ns,ready_ms,published_before,published_after,frames_rendered_before,frames_rendered_after\n";
    sources.push_back(std::move(s));
  }
  std::printf("mode: multi, %d sources, %zu presets, %d switches each, interval %d ms, switches %s\n", n,
              sources[0]->corpus.files.size(), opt.switches, opt.intervalMs, opt.alignSwitches ? "aligned" : "staggered");

  // Initial preset on each LIVE deck, one source at a time (the compile happens before anyone watches).
  for (auto& s : sources) {
    Deck& a = *s->decks[0];
    a.tick(0, interval);
    a.requestLoad(readText(s->corpus.next()), ++s->token, true);
    if (!waitForToken(a, s->token, 120000)) {
      std::fprintf(stderr, "source %d: first preset did not load in time\n", s->index);
      return 2;
    }
    a.setRendering(true);
    s->obs = std::make_unique<FakeObs>(std::vector<Deck*>{s->decks[0].get(), s->decks[1].get()}, opt.fps);
  }
  // Every consumer ticks in phase, as one OBS graphics thread renders every source in the same frame.
  const auto t0 = Clock::now() + std::chrono::milliseconds(50);
  for (auto& s : sources) {
    s->obs->start(t0);
  }
  sleepMs(opt.warmupTicks * 1000.0 / opt.fps);

  const auto stormStart = Clock::now();
  const std::int64_t stormStartNs = std::chrono::duration_cast<std::chrono::nanoseconds>(stormStart.time_since_epoch()).count();
  std::vector<std::thread> directors;
  for (auto& sp : sources) {
    Source* s = sp.get();
    // Aligned: switch k of every source is due at the same instant. Staggered: phases spread evenly over an interval.
    const double offsetMs = opt.alignSwitches ? 0.0 : static_cast<double>(s->index) * opt.intervalMs / n;
    directors.emplace_back([&opt, s, stormStart, offsetMs] {
      for (int k = 1; k <= opt.switches; ++k) {
        const auto due = stormStart + std::chrono::microseconds(static_cast<std::int64_t>(
                                          (static_cast<double>(k) * opt.intervalMs + offsetMs) * 1000.0));
        const auto wait = std::chrono::duration<double, std::milli>(due - Clock::now()).count();
        if (wait > 0) {
          sleepMs(wait);
        }
        deckSwitch(opt, *s);
      }
    });
  }
  for (auto& d : directors) {
    d.join();
  }
  sleepMs(500);
  for (auto& s : sources) {
    s->obs->stop();
  }
  for (auto& s : sources) {
    s->decks[0]->stop();
    s->decks[1]->stop();
  }

  // ---- analysis (all threads stopped) ----
  std::vector<LoadRecord> allLoads;
  for (auto& s : sources) {
    for (const auto& d : s->decks) {
      const auto l = d->loadRecords();
      allLoads.insert(allLoads.end(), l.begin(), l.end());
    }
  }
  RepeatReport total;
  std::size_t totalNearOwn = 0;
  std::size_t totalNearAny = 0;
  std::size_t successes = 0;
  std::size_t failures = 0;
  std::size_t lateCues = 0;
  std::size_t throttled = 0;
  std::vector<double> cueReady;
  std::vector<double> takeReady;
  std::vector<double> ages;
  std::vector<double> frames;
  std::vector<double> loadMs;
  std::ostringstream perSource;
  std::vector<std::vector<std::uint8_t>> repeatByTick(sources.size());
  for (auto& s : sources) {
    const auto& records = s->obs->records();
    s->firstTick = firstTickAtOrAfter(records, stormStartNs);
    s->lastTick = records.size();
    const std::vector<const Deck*> traceDecks = {s->decks[0].get(), s->decks[1].get()};
    const RepeatReport r = analyse(records, s->firstTick, s->lastTick, traceDecks, tickMs);
    std::vector<LoadRecord> own = s->decks[0]->loadRecords();
    const auto ownB = s->decks[1]->loadRecords();
    own.insert(own.end(), ownB.begin(), ownB.end());
    const std::size_t nearOwn = unexplainedNearLoads(records, s->firstTick, s->lastTick, traceDecks, tickMs, own, 500.0);
    const std::size_t nearAny = unexplainedNearLoads(records, s->firstTick, s->lastTick, traceDecks, tickMs, allLoads, 500.0);
    auto& marks = repeatByTick[static_cast<std::size_t>(s->index)];
    for (std::size_t i = s->firstTick; i < s->lastTick; ++i) {
      if (records[i].ageTicks >= 0) {
        ages.push_back(records[i].ageTicks);
      }
      const std::uint32_t tick = records[i].tick;
      if (marks.size() <= tick) {
        marks.resize(tick + 1, 0);
      }
      marks[tick] = records[i].fresh == 0 ? 1 : 0;
    }
    total.ticks += r.ticks;
    total.repeats += r.repeats;
    total.repeatsHarnessOnTime += r.repeatsHarnessOnTime;
    total.repeatsDuringLiveLoad += r.repeatsDuringLiveLoad;
    total.repeatsSlowRender += r.repeatsSlowRender;
    total.repeatsUnexplained += r.repeatsUnexplained;
    total.longestRun = std::max(total.longestRun, r.longestRun);
    total.lateTicks += r.lateTicks;
    totalNearOwn += nearOwn;
    totalNearAny += nearAny;
    successes += s->successes;
    failures += s->failures;
    lateCues += s->lateCues;
    throttled += s->decks[0]->gpuThrottledTicks() + s->decks[1]->gpuThrottledTicks();
    cueReady.insert(cueReady.end(), s->cueReadyMs.begin(), s->cueReadyMs.end());
    takeReady.insert(takeReady.end(), s->takeReadyMs.begin(), s->takeReadyMs.end());
    std::vector<double> sourceFrames;
    for (const auto& d : s->decks) {
      const auto f = frameTimes(*d, 0, d->frameTraceCount());
      sourceFrames.insert(sourceFrames.end(), f.begin(), f.end());
    }
    frames.insert(frames.end(), sourceFrames.begin(), sourceFrames.end());
    for (const auto& l : own) {
      if (l.ok) {
        loadMs.push_back(l.loadMs);
      }
    }

    const std::string p = "source" + std::to_string(s->index) + ".";
    perSource << p << "seed: " << s->seed << "\n"
              << fmtInt((p + "switch_ok").c_str(), s->successes) << fmtInt((p + "switch_failed_presets").c_str(), s->failures)
              << fmtInt((p + "cue_not_ready_at_interval(slips)").c_str(), s->lateCues)
              << statsLine((p + "take_ready_ms(ideal~50)").c_str(), summarize(s->takeReadyMs), "ms")
              << fmtInt((p + "ticks_measured").c_str(), r.ticks) << fmtInt((p + "repeats").c_str(), r.repeats)
              << fmtInt((p + "repeats_while_live_deck_loading").c_str(), r.repeatsDuringLiveLoad)
              << fmtInt((p + "repeats_explained_by_slow_render").c_str(), r.repeatsSlowRender)
              << fmtInt((p + "repeats_explained_by_slow_gpu").c_str(), r.repeatsSlowGpu)
              << fmtInt((p + "repeats_UNEXPLAINED").c_str(), r.repeatsUnexplained)
              << fmtInt((p + "repeats_unexplained_within_500ms_of_own_load").c_str(), nearOwn)
              << fmtInt((p + "repeats_unexplained_within_500ms_of_any_load").c_str(), nearAny)
              << fmtInt((p + "longest_repeat_run_ticks").c_str(), r.longestRun)
              << statsLine((p + "frame_age_ticks").c_str(), r.ageTicks, "ticks")
              << statsLine((p + "deck_frame_ms").c_str(), summarize(sourceFrames), "ms");

    const std::string m = "multi-s" + std::to_string(s->index);
    writeTicksCsv(opt, ("ticks-" + m + ".csv").c_str(), records);
    writeFramesCsv(opt, ("frames-" + m + "-A.csv").c_str(), *s->decks[0]);
    writeFramesCsv(opt, ("frames-" + m + "-B.csv").c_str(), *s->decks[1]);
    writeLoadsCsv(opt, ("loads-" + m + "-A.csv").c_str(), s->decks[0]->loadRecords(), (m + "-A").c_str());
    writeLoadsCsv(opt, ("loads-" + m + "-B.csv").c_str(), s->decks[1]->loadRecords(), (m + "-B").c_str());
    writeFile(opt.outDir / ("takes-" + m + ".csv"), s->takesCsv.str());
    writeFile(opt.outDir / ("presets-" + m + ".csv"), s->presetsCsv.str());
  }
  // Ticks (same index = same instant, the consumers share t0) on which two or more sources repeated together.
  std::size_t coincident = 0;
  std::size_t maxTick = 0;
  for (const auto& marks : repeatByTick) {
    maxTick = std::max(maxTick, marks.size());
  }
  for (std::size_t t = 0; t < maxTick; ++t) {
    int count = 0;
    for (const auto& marks : repeatByTick) {
      count += t < marks.size() && marks[t] != 0 ? 1 : 0;
    }
    coincident += count >= 2 ? 1 : 0;
  }

  std::ostringstream summary;
  summary << "mdo-bench multi " << nowStamp() << "\n";
  summary << "gl_renderer: " << root.renderer() << "\nprojectm_version: " << lib->version() << "\n";
  summary << "size: " << opt.width << "x" << opt.height << "@" << opt.fps << " seed=" << opt.seed
          << " presets=" << sources[0]->corpus.files.size() << "\n";
  summary << diagnosticsLine(opt) << "sources: " << n << "\nswitches_aligned: " << (opt.alignSwitches ? "yes" : "no") << "\n";
  summary << fmtInt("switch_attempts", static_cast<std::size_t>(opt.switches) * static_cast<std::size_t>(n))
          << fmtInt("switch_ok", successes) << fmtInt("switch_failed_presets", failures)
          << fmtInt("gpu_throttled_ticks_all", throttled) << fmtInt("cue_not_ready_at_interval(slips)", lateCues)
          << statsLine("cue_ready_ms", summarize(cueReady), "ms")
          << statsLine("take_ready_ms(ideal~50)", summarize(takeReady), "ms")
          << fmtInt("ticks_measured", total.ticks) << fmtInt("repeats", total.repeats)
          << fmtInt("repeats_with_harness_on_time", total.repeatsHarnessOnTime)
          << fmtInt("repeats_while_live_deck_loading", total.repeatsDuringLiveLoad)
          << fmtInt("repeats_explained_by_slow_render", total.repeatsSlowRender)
          << fmtInt("repeats_explained_by_slow_gpu", total.repeatsSlowGpu)
          << fmtInt("repeats_UNEXPLAINED", total.repeatsUnexplained)
          << fmtInt("repeats_unexplained_within_500ms_of_a_load", totalNearOwn)
          << fmtInt("repeats_unexplained_within_500ms_of_any_source_load", totalNearAny)
          << fmtInt("ticks_with_repeats_on_2plus_sources", coincident)
          << fmtInt("longest_repeat_run_ticks", total.longestRun) << fmtInt("harness_late_ticks(>2ms)", total.lateTicks)
          << statsLine("frame_age_ticks", summarize(ages), "ticks") << statsLine("deck_frame_ms", summarize(frames), "ms")
          << statsLine("preset_load_ms", summarize(loadMs), "ms") << perSource.str();
  writeFile(opt.outDir / "summary-multi.txt", summary.str());
  std::fputs(summary.str().c_str(), stdout);
  return 0;
}

int runSolo(const Options& opt, const std::shared_ptr<const ProjectMLibrary>& lib, const GlContext& root) {
  if (opt.soloPreset.empty()) {
    std::fprintf(stderr, "solo needs --solo-preset <file>\n");
    return 2;
  }
  std::string error;
  Deck deck(lib, root, deckConfig(opt, "solo", 3, 1, makePcmProvider(opt.wavPath)));
  if (!deck.start(error)) {
    std::fprintf(stderr, "deck start failed: %s\n", error.c_str());
    return 2;
  }
  FakeObs obs({&deck}, opt.fps);
  deck.tick(0, 1'000'000'000LL / opt.fps);
  deck.requestLoad(readText(opt.soloPreset), 1, true);
  (void)waitForToken(deck, 1, 120000);
  deck.setRendering(true);
  obs.start();
  sleepMs(4000);
  obs.stop();
  deck.stop();
  const RepeatReport r = analyse(obs.records(), 60, obs.records().size(), {&deck}, 1000.0 / opt.fps);
  std::ostringstream summary;
  const auto loads = deck.loadRecords();
  summary << "mdo-bench solo " << opt.soloPreset.string() << "\n";
  if (!loads.empty()) {
    summary << fmt("load_ms", loads[0].loadMs) << fmt("gpu_wait_ms", loads[0].gpuWaitMs) << "ok: " << loads[0].ok << " " << loads[0].message << "\n";
  }
  summary << fmtInt("ticks", r.ticks) << fmtInt("repeats", r.repeats) << statsLine("deck_frame_ms", summarize(frameTimes(deck, 0, deck.frameTraceCount())), "ms");
  writeFile(opt.outDir / "summary-solo.txt", summary.str());
  writeTicksCsv(opt, "ticks-solo.csv", obs.records());
  writeFramesCsv(opt, "frames-solo-A.csv", deck);
  std::fputs(summary.str().c_str(), stdout);
  return 0;
}

int runT22(const Options& opt, const std::shared_ptr<const ProjectMLibrary>& lib, const GlContext& root) {
  Corpus corpus = loadCorpus(opt.presetsDir, opt.seed);
  if (corpus.files.size() < 30) {
    std::fprintf(stderr, "T22 needs a pack of at least 30 presets\n");
    return 2;
  }
  const auto interval = 1'000'000'000LL / opt.fps;
  std::string error;

  // Pick a heavy preset: render 24 candidates on a scratch deck and keep the one with the highest median frame time.
  std::printf("T22: choosing a heavy preset from 24 candidates...\n");
  fs::path heavy;
  double heavyMs = -1;
  {
    Deck probe(lib, root, deckConfig(opt, "probe", 1, 0, makePcmProvider(opt.wavPath)));
    if (!probe.start(error)) {
      std::fprintf(stderr, "deck start failed: %s\n", error.c_str());
      return 2;
    }
    std::uint64_t token = 0;
    probe.setRendering(true);
    for (int c = 0; c < 24; ++c) {
      const fs::path candidate = corpus.next();
      probe.tick(0, interval);
      probe.requestLoad(readText(candidate), ++token, true);
      (void)waitForToken(probe, token, 60000);
      if (probe.state() != DeckState::Ready) {
        continue;
      }
      const auto from = probe.frameTraceCount();
      for (int t = 1; t <= 90; ++t) {
        probe.tick(static_cast<std::int64_t>(t) * interval, interval);
        sleepMs(1000.0 / opt.fps);
      }
      const Stats s = summarize(frameTimes(probe, from, probe.frameTraceCount()));
      if (s.n > 30 && s.p50 > heavyMs) {
        heavyMs = s.p50;
        heavy = candidate;
      }
    }
  }
  if (heavy.empty()) {
    std::fprintf(stderr, "no candidate rendered\n");
    return 2;
  }
  std::printf("T22: heavy preset: %s (median %.2f ms)\n", heavy.string().c_str(), heavyMs);

  Deck live(lib, root, deckConfig(opt, "LIVE", 3, 1, makePcmProvider(opt.wavPath)));
  Deck cue(lib, root, deckConfig(opt, "CUE", 3, -1, makePcmProvider(opt.wavPath)));
  if (!live.start(error) || !cue.start(error)) {
    std::fprintf(stderr, "deck start failed: %s\n", error.c_str());
    return 2;
  }
  std::uint64_t token = 0;
  live.tick(0, interval);
  live.requestLoad(readText(heavy), ++token, true);
  (void)waitForToken(live, token, 120000);
  live.setRendering(true);

  FakeObs obs({&live, &cue}, opt.fps);
  obs.start();
  sleepMs(3000); // warm-up

  // Phase 1: LIVE alone (the noise floor).
  const auto p1Tick = obs.records().size();
  const auto p1Frame = live.frameTraceCount();
  sleepMs(20000);
  const auto p1TickEnd = obs.records().size();
  const auto p1FrameEnd = live.frameTraceCount();

  // Phase 2: CUE compiles `compiles` presets back to back.
  const auto p2Tick = obs.records().size();
  const auto p2Frame = live.frameTraceCount();
  std::size_t compiled = 0;
  std::size_t failed = 0;
  const auto p2Start = Clock::now();
  for (int i = 0; i < opt.compiles; ++i) {
    cue.requestLoad(readText(corpus.next()), ++token, true);
    (void)waitForToken(cue, token, 120000);
    (cue.state() == DeckState::Ready ? compiled : failed) += 1;
  }
  const double p2Seconds = std::chrono::duration<double>(Clock::now() - p2Start).count();
  const auto p2TickEnd = obs.records().size();
  const auto p2FrameEnd = live.frameTraceCount();
  obs.stop();
  live.stop();
  cue.stop();

  const double budgetMs = 0.75 * 1000.0 / opt.fps;
  const Stats alone = summarize(frameTimes(live, p1Frame, p1FrameEnd));
  const Stats busy = summarize(frameTimes(live, p2Frame, p2FrameEnd));
  const std::vector<const Deck*> traceDecks = {&live, &cue};
  const RepeatReport r1 = analyse(obs.records(), p1Tick, p1TickEnd, traceDecks, 1000.0 / opt.fps);
  const RepeatReport r2 = analyse(obs.records(), p2Tick, p2TickEnd, traceDecks, 1000.0 / opt.fps);
  const bool passP99 = busy.p99 <= budgetMs;
  const bool passRepeats = r2.repeatsHarnessOnTime <= r1.repeatsHarnessOnTime;

  std::ostringstream summary;
  summary << "mdo-bench T22 " << nowStamp() << "\n"
          << "gl_renderer: " << root.renderer() << "\nprojectm_version: " << lib->version() << "\n"
          << "heavy_preset: " << heavy.string() << " (median " << heavyMs << " ms on the scratch deck)\n"
          << fmtInt("cue_compiled_ok", compiled) << fmtInt("cue_failed_presets", failed) << fmt("phase2_seconds", p2Seconds)
          << statsLine("live_frame_ms_alone", alone, "ms") << statsLine("live_frame_ms_while_cue_compiles", busy, "ms")
          << fmt("budget_p99_ms(0.75*interval)", budgetMs) << fmtInt("repeats_alone", r1.repeats)
          << fmtInt("repeats_while_cue_compiles", r2.repeats)
          << fmtInt("repeats_while_cue_compiles_harness_on_time", r2.repeatsHarnessOnTime)
          << fmtInt("repeats_while_cue_compiles_explained_by_slow_render", r2.repeatsSlowRender)
          << fmtInt("repeats_while_cue_compiles_explained_by_slow_gpu", r2.repeatsSlowGpu)
          << fmtInt("repeats_while_cue_compiles_UNEXPLAINED", r2.repeatsUnexplained)
          << fmtInt("longest_repeat_run_ticks_while_cue_compiles", r2.longestRun)
          << statsLine("harness_lateness_us_while_cue_compiles", r2.latenessUs, "us")
          << "T22_p99_within_budget: " << (passP99 ? "PASS" : "FAIL") << "\n"
          << "T22_repeats_not_above_alone: " << (passRepeats ? "PASS" : "FAIL") << "\n";
  writeFile(opt.outDir / "summary-t22.txt", summary.str());
  writeTicksCsv(opt, "ticks-t22.csv", obs.records());
  writeFramesCsv(opt, "frames-t22-live.csv", live);
  writeLoadsCsv(opt, "loads-t22-cue.csv", cue.loadRecords(), "CUE");
  std::fputs(summary.str().c_str(), stdout);
  return passP99 && passRepeats ? 0 : 3;
}

} // namespace bench
