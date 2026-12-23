// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <thread>
#include <vector>

#include "logic/AdapterLogic.h"

using namespace milkdobs;
using milkdobs::obs::PcmCounters;
using milkdobs::obs::PcmCursor;

namespace {

constexpr std::int64_t kPacketNs = 10'000'000; // 480 frames at 48 kHz
constexpr std::size_t kPacket = 480;

/// Writes `packets` packets whose samples are their absolute frame index (both channels).
void writePackets(core::AudioRing& ring, std::size_t first, std::size_t packets, std::int64_t t0) {
  std::vector<float> data(kPacket * 2);
  for (std::size_t p = first; p < first + packets; ++p) {
    for (std::size_t i = 0; i < kPacket; ++i) {
      data[i * 2] = static_cast<float>(p * kPacket + i);
      data[i * 2 + 1] = static_cast<float>(p * kPacket + i);
    }
    ring.writeStamped(data.data(), kPacket, t0 + static_cast<std::int64_t>(p) * kPacketNs);
  }
}

} // namespace

TEST_CASE("Only a test run keeps frame traces, enough for a 2-hour soak", "[obs]") {
  CHECK(obs::deckTraceCapacity(false) == 0);      // a normal user pays nothing
  CHECK(obs::deckTraceCapacity(true) >= 230'000); // what T80 needs a deck (2 h at 60 fps over two decks, and blends)
}

TEST_CASE("pullPcm feeds nothing before any audio and resets the cursor", "[obs][pcm]") {
  core::AudioRing ring(65536, 2);
  PcmCursor cursor;
  cursor.nextFrame = 123;
  PcmCounters counters;
  std::vector<float> out(4096 * 2);
  REQUIRE(obs::pullPcm(ring, cursor, 1'000'000'000, out.data(), 4096, 735, counters) == 0);
  CHECK(counters.noData == 1);
  CHECK(cursor.nextFrame == -1);
}

TEST_CASE("pullPcm feeds exactly the frames up to V, contiguously, frame for frame", "[obs][pcm]") {
  core::AudioRing ring(65536, 2);
  const std::int64_t t0 = 5'000'000'000;
  writePackets(ring, 0, 20, t0);
  PcmCursor cursor;
  PcmCounters counters;
  std::vector<float> out(4096 * 2);

  // 3 packets + 5 ms in: frame 3 * 480 + 240.
  const std::int64_t v1 = t0 + 3 * kPacketNs + 5'000'000;
  const std::size_t n1 = obs::pullPcm(ring, cursor, v1, out.data(), 4096, 128, counters);
  REQUIRE(n1 == 128);
  const std::int64_t end1 = 3 * 480 + 240;
  CHECK(out[0] == static_cast<float>(end1 - 128));
  CHECK(out[(n1 - 1) * 2 + 1] == static_cast<float>(end1 - 1));
  CHECK(cursor.nextFrame == end1);

  // One video frame later (16.67 ms = 800 frames): continues exactly where it stopped.
  const std::int64_t v2 = v1 + 16'666'667;
  const std::size_t n2 = obs::pullPcm(ring, cursor, v2, out.data(), 4096, 128, counters);
  REQUIRE(n2 >= 799);
  REQUIRE(n2 <= 801);
  CHECK(out[0] == static_cast<float>(end1));
  for (std::size_t i = 1; i < n2; ++i) {
    REQUIRE(out[i * 2] == out[(i - 1) * 2] + 1.0F); // no gap, no repeat
  }
  CHECK(counters.late == 0);
  CHECK(counters.skippedFrames == 0);

  // Asking for the same V again feeds nothing.
  CHECK(obs::pullPcm(ring, cursor, v2, out.data(), 4096, 128, counters) == 0);
}

TEST_CASE("pullPcm keeps the newest frames when more than maxFrames are pending", "[obs][pcm]") {
  core::AudioRing ring(65536, 2);
  const std::int64_t t0 = 1'000'000'000;
  writePackets(ring, 0, 40, t0);
  PcmCursor cursor;
  PcmCounters counters;
  std::vector<float> out(512 * 2);
  REQUIRE(obs::pullPcm(ring, cursor, t0 + 1 * kPacketNs, out.data(), 512, 100, counters) == 100);
  // 30 packets later: 14,400 frames pending, only 512 fit.
  const std::size_t n = obs::pullPcm(ring, cursor, t0 + 31 * kPacketNs, out.data(), 512, 100, counters);
  REQUIRE(n == 512);
  CHECK(counters.skippedFrames == 31 * 480 - 480 - 512);
  CHECK(out[(n - 1) * 2] == static_cast<float>(31 * 480 - 1));
}

TEST_CASE("pullPcm does not count what a parked deck passes over as skipped audio", "[obs][pcm]") {
  core::AudioRing ring(65536, 2);
  const std::int64_t t0 = 1'000'000'000;
  writePackets(ring, 0, 130, t0);
  PcmCursor cursor;
  PcmCounters counters;
  obs::DeckFeed feed;
  std::vector<float> out(4096 * 2);
  const auto pull = [&](std::int64_t packets) {
    return obs::pullPcm(ring, cursor, t0 + packets * kPacketNs, out.data(), 4096, 800, counters, feed.state());
  };
  feed.setRendering(true);
  REQUIRE(pull(1) == 480);

  // Parked. A preset warming up on it pulls once, long after: the newest frames, and nothing lost.
  feed.setRendering(false);
  REQUIRE(pull(30) == 4096);
  CHECK(out[(4096 - 1) * 2] == static_cast<float>(30 * 480 - 1));
  CHECK(counters.skippedFrames == 0);

  // It takes over seconds later: the same for its first frame.
  feed.setRendering(true);
  REQUIRE(pull(60) == 4096);
  CHECK(out[(4096 - 1) * 2] == static_cast<float>(60 * 480 - 1));
  CHECK(counters.skippedFrames == 0);

  // Parked and back between two of its frames (it never pulled while parked): still not a loss.
  feed.setRendering(false);
  feed.setRendering(true);
  REQUIRE(pull(75) == 4096);
  CHECK(counters.skippedFrames == 0);

  // A strip OBS did not show for a while.
  feed.resumed();
  CHECK((feed.state() & obs::DeckFeed::kRendering) != 0);
  REQUIRE(pull(90) == 4096);
  CHECK(counters.skippedFrames == 0);

  // Rendering all along and 20 packets late: that audio is lost, and counted.
  REQUIRE(pull(110) == 4096);
  CHECK(counters.skippedFrames == 20 * 480 - 4096);
}

TEST_CASE("DeckFeed keeps bit 0 and counts every change while two threads write it", "[obs][pcm][threads]") {
  obs::DeckFeed feed;
  constexpr int kEach = 20000;
  std::thread worker([&] {
    for (int i = 0; i < kEach; ++i) {
      feed.setRendering(i % 2 == 0);
    }
  });
  std::thread graphics([&] {
    for (int i = 0; i < kEach; ++i) {
      feed.resumed();
    }
  });
  worker.join();
  graphics.join();
  CHECK(feed.state() == 4U * kEach); // 2 for each change, none lost; the last setRendering was "off"
}

TEST_CASE("pullPcm counts audio_late and uses the newest audio when V is ahead of it", "[obs][pcm]") {
  core::AudioRing ring(65536, 2);
  const std::int64_t t0 = 1'000'000'000;
  writePackets(ring, 0, 4, t0);
  PcmCursor cursor;
  PcmCounters counters;
  std::vector<float> out(4096 * 2);
  const std::size_t n = obs::pullPcm(ring, cursor, t0 + 50 * kPacketNs, out.data(), 4096, 256, counters);
  CHECK(counters.late == 1);
  // The newest frame (index 4 * 480 - 1) was stamped t0 + 4 packets - 1 frame; V is 50 packets in.
  CHECK(counters.lateByNs >= 46 * kPacketNs);
  CHECK(counters.lateByNs <= 46 * kPacketNs + 30'000);
  REQUIRE(n == 256);
  CHECK(out[(n - 1) * 2] == static_cast<float>(4 * 480 - 1));
  CHECK(cursor.nextFrame == 4 * 480);
}

TEST_CASE("pullPcm under a concurrent writer never feeds a frame twice or out of order", "[obs][pcm][threads]") {
  core::AudioRing ring(65536, 2);
  const std::int64_t t0 = 1'000'000'000;
  std::atomic<bool> done{false};
  std::thread writer([&] {
    for (std::size_t p = 0; p < 3000; ++p) {
      writePackets(ring, p, 1, t0);
    }
    done.store(true);
  });
  PcmCursor cursor;
  PcmCounters counters;
  std::vector<float> out(4096 * 2);
  float last = -1.0F;
  std::int64_t v = t0;
  bool ordered = true;
  while (!done.load()) {
    v += 1'000'000;
    const std::size_t n = obs::pullPcm(ring, cursor, v, out.data(), 4096, 64, counters);
    for (std::size_t i = 0; i < n; ++i) {
      // Values are frame indices; a value can be 0 only for a frame the ring has overwritten.
      if (out[i * 2] != 0.0F && out[i * 2] <= last) {
        ordered = false;
      }
      if (out[i * 2] != 0.0F) {
        last = out[i * 2];
      }
    }
    if (v > t0 + 3000 * kPacketNs) {
      v = t0 + 3000 * kPacketNs;
    }
  }
  writer.join();
  CHECK(ordered);
}

TEST_CASE("liveWeight and blending follow the blend window", "[obs][compose]") {
  obs::ComposeState cut;
  cut.live = 1;
  CHECK(obs::liveWeight(cut, 0) == 1.0F);
  CHECK_FALSE(obs::blending(cut, 0));

  obs::ComposeState blend;
  blend.live = 1;
  blend.from = 0;
  blend.blendStartNs = 1'000;
  blend.blendDurationNs = 1'000;
  CHECK(obs::liveWeight(blend, 500) == 0.0F);
  CHECK(obs::liveWeight(blend, 1'500) == 0.5F);
  CHECK(obs::liveWeight(blend, 2'000) == 1.0F);
  CHECK(obs::liveWeight(blend, 9'000) == 1.0F);
  CHECK(obs::blending(blend, 1'999));
  CHECK_FALSE(obs::blending(blend, 2'000));

  obs::ComposeState zero = blend;
  zero.blendDurationNs = 0; // a cut expressed with a "from" deck
  CHECK(obs::liveWeight(zero, 1'000) == 1.0F);
  CHECK_FALSE(obs::blending(zero, 1'000));
}

TEST_CASE("a take published ahead of time shows the outgoing deck until its frame", "[obs][compose]") {
  obs::ComposeState s;
  s.live = 1;
  s.from = 0;
  s.blendStartNs = 1'000;
  for (const std::int64_t duration : {0LL, 500LL}) {
    s.blendDurationNs = duration;
    CHECK(obs::blending(s, 999)); // the outgoing deck is still needed
    CHECK_FALSE(obs::takeStarted(s, 999));
    CHECK(obs::liveWeight(s, 999) == 0.0F);
    CHECK(obs::takeStarted(s, 1'000));
    CHECK_FALSE(obs::blending(s, 1'000 + duration));
    CHECK(obs::liveWeight(s, 1'000 + duration) == 1.0F);
  }
  s.from = -1;
  CHECK(obs::takeStarted(s, 0));
}

TEST_CASE("settings reach the Director and the look", "[obs][settings]") {
  core::Settings s = core::defaultSettings();
  const core::DirectorConfig d = obs::directorConfigFrom(s, 20'000'000, 7);
  CHECK(d.mode == core::AutoMode::Hybrid);
  CHECK(d.quantize == core::Quantize::Bar);
  CHECK(d.takeBlend);
  CHECK(d.planner.frameNs == 20'000'000);
  CHECK(d.seed == 7);
  CHECK(core::postEffectsNeutral(obs::visualControlsFrom(s)));

  s.values["auto_mode"] = std::string("energy");
  s.values["quantize"] = std::string("4bars");
  s.values["take_style"] = std::string("cut");
  s.values["blend_curve"] = std::string("luma_wipe");
  s.values["look_mirror"] = std::string("quad");
  s.values["look_kaleido"] = std::int64_t{6};
  s.values["look_speed"] = 2.0;
  const core::DirectorConfig e = obs::directorConfigFrom(s, 0, 1);
  CHECK(e.mode == core::AutoMode::Energy);
  CHECK(e.quantize == core::Quantize::Bars4);
  CHECK_FALSE(e.takeBlend);
  CHECK(e.curve == core::TransitionKind::LumaWipe);
  CHECK(e.planner.frameNs > 0); // no interval yet: keep a usable one
  const core::VisualControls v = obs::visualControlsFrom(s);
  CHECK(v.mirror == core::MirrorMode::Quad);
  CHECK(v.kaleidoscopeSegments == 6);
  CHECK(v.speed == 2.0F);
}

TEST_CASE("LookState turns while Rotation is on and comes back upright", "[obs][look]") {
  obs::LookState look;
  core::VisualControls target;
  CHECK_FALSE(look.advance(target, 0.016F));
  target.rotation = 1.0F;
  for (int i = 0; i < 30; ++i) {
    look.advance(target, 1.0F / 60.0F);
  }
  CHECK(look.active());
  CHECK(look.angle() != 0.0F);
  target.rotation = 0.0F;
  for (int i = 0; i < 600; ++i) {
    look.advance(target, 1.0F / 60.0F);
  }
  CHECK(look.angle() == 0.0F);
  CHECK_FALSE(look.active()); // neutral again: the compositor goes back to one pass
}

TEST_CASE("the look's targets are asked for before any frame that draws into them", "[obs][look]") {
  core::VisualControls neutral;
  obs::LookTargets have = obs::lookTargetsFor(neutral, {});
  CHECK(have == obs::LookTargets{}); // a neutral look costs no memory
  neutral.speed = 2.0F;              // not a post effect
  CHECK(obs::lookTargetsFor(neutral, {}) == obs::LookTargets{});

  // Turn effects on and off as a user would; on every frame, what the compositor draws must be covered.
  std::vector<core::VisualControls> steps(6);
  steps[1].glow = 0.7F;
  steps[2].rotation = -1.0F;
  steps[3].trails = 0.8F;
  steps[4].mirror = core::MirrorMode::Quad;
  obs::LookState look;
  int glowing = 0;
  for (const auto& target : steps) {
    have = obs::lookTargetsFor(target, have);
    for (int i = 0; i < 20; ++i) {
      const bool active = look.advance(target, 1.0F / 60.0F);
      CHECK((!active || have.base));
      CHECK((look.controls().glow <= 0.0F || have.glow));
      CHECK((look.controls().trails <= 0.0F || have.trails));
      glowing += target.glow == 0.0F && look.controls().glow > 0.0F ? 1 : 0;
    }
  }
  CHECK(glowing > 0); // the glide after "off" did happen, so keeping the group matters
}

TEST_CASE("projectMCandidates: the override is exclusive, otherwise the subfolder comes first", "[obs][staging]") {
  CHECK(obs::projectMCandidates("C:/obs/obs-plugins/64bit", "D:/nope/projectM-4.dll") ==
        std::vector<std::string>{"D:/nope/projectM-4.dll"});
#if defined(_WIN32)
  CHECK(obs::projectMCandidates("C:/obs/obs-plugins/64bit\\", "") ==
        std::vector<std::string>{"C:/obs/obs-plugins/64bit/milkdobs/projectM-4.dll",
                                 "C:/obs/obs-plugins/64bit/projectM-4.dll"});
#elif defined(__APPLE__)
  CHECK(obs::projectMCandidates("/p/milkdobs.plugin/Contents/MacOS/", "") ==
        std::vector<std::string>{"/p/milkdobs.plugin/Contents/MacOS/../Frameworks/libprojectM-4.dylib",
                                 "/p/milkdobs.plugin/Contents/MacOS/milkdobs/libprojectM-4.dylib",
                                 "/p/milkdobs.plugin/Contents/MacOS/libprojectM-4.dylib"});
#else
  CHECK(obs::projectMCandidates("/app/plugins/lib/obs-plugins/", "") ==
        std::vector<std::string>{"/app/plugins/lib/obs-plugins/milkdobs/libprojectM-4.so",
                                 "/app/plugins/lib/obs-plugins/libprojectM-4.so"});
#endif
  CHECK(obs::projectMCandidates("", "").empty());
}

TEST_CASE("SampleRing summarises and wraps without allocating per sample", "[obs][stats]") {
  obs::SampleRing ring;
  CHECK(ring.summarize().n == 0);
  for (std::uint32_t i = 1; i <= 100; ++i) {
    ring.add(i);
  }
  const auto s = ring.summarize();
  CHECK(s.n == 100);
  CHECK(s.p50 == 51); // nearest rank on 1..100
  CHECK(s.p99 == 99);
  CHECK(s.max == 100);
  for (std::uint32_t i = 0; i < 2 * obs::SampleRing::kCapacity; ++i) {
    ring.add(7);
  }
  const auto wrapped = ring.summarize();
  CHECK(wrapped.n == obs::SampleRing::kCapacity);
  CHECK(wrapped.max == 7);
}

TEST_CASE("parseScript reads every command and reports bad lines without stopping", "[obs][script]") {
  const auto parsed = obs::parseScript("# comment\r\n"
                                       "wait 500\n"
                                       "\n"
                                       "wait_live 20000\n"
                                       "cmd cue_random\n"
                                       "cmd cue Some Folder/My preset.milk\n"
                                       "storm 10 2000 cut\n"
                                       "storm 3 500\n"
                                       "stats\n"
                                       "screenshot\n"
                                       "wait -1\n"
                                       "storm 0 100\n"
                                       "storm 1 100 sideways\n"
                                       "dance\n"
                                       "stats now\n"
                                       "quit\n"
                                       "churn 200 150\n"
                                       "churn 5");
  REQUIRE(parsed.steps.size() == 10);
  CHECK(parsed.steps[9].kind == obs::ScriptStep::Kind::Churn);
  CHECK(parsed.steps[9].a == 200);
  CHECK(parsed.steps[9].b == 150);
  using K = obs::ScriptStep::Kind;
  CHECK(parsed.steps[0].kind == K::Wait);
  CHECK(parsed.steps[0].a == 500);
  CHECK(parsed.steps[1].kind == K::WaitLive);
  CHECK(parsed.steps[2].verb == "cue_random");
  CHECK(parsed.steps[2].text.empty());
  CHECK(parsed.steps[3].verb == "cue");
  CHECK(parsed.steps[3].text == "Some Folder/My preset.milk");
  CHECK(parsed.steps[4].kind == K::Storm);
  CHECK(parsed.steps[4].a == 10);
  CHECK(parsed.steps[4].b == 2000);
  CHECK(parsed.steps[4].text == "cut");
  CHECK(parsed.steps[5].text.empty());
  CHECK(parsed.steps[6].kind == K::Stats);
  CHECK(parsed.steps[7].kind == K::Screenshot);
  CHECK(parsed.steps[8].kind == K::Quit);
  CHECK(parsed.steps[8].line == 16);
  REQUIRE(parsed.errors.size() == 6);
  CHECK(parsed.errors[0].rfind("line 11:", 0) == 0);
}

TEST_CASE("parseScript reads a screenshot of the sources or of the program", "[obs][script]") {
  const auto parsed = obs::parseScript("screenshot\nscreenshot program\nscreenshot all");
  REQUIRE(parsed.steps.size() == 2);
  CHECK(parsed.steps[0].text.empty());
  CHECK(parsed.steps[1].kind == obs::ScriptStep::Kind::Screenshot);
  CHECK(parsed.steps[1].text == "program");
  CHECK(parsed.errors.size() == 1);
}

TEST_CASE("parseScript reads the dock steps", "[obs][script]") {
  const auto parsed = obs::parseScript("dock show\n"
                                       "dock press strip1.next\n"
                                       "dock set master.crossfade 0.25\n"
                                       "dock press\n"
                                       "dock dance now\n");
  REQUIRE(parsed.steps.size() == 3);
  CHECK(parsed.errors.size() == 2);
  CHECK(parsed.steps[0].kind == obs::ScriptStep::Kind::Dock);
  CHECK(parsed.steps[1].text == "strip1.next");
  CHECK(parsed.steps[2].verb == "set");
  CHECK(parsed.steps[2].text == "master.crossfade 0.25");
}

TEST_CASE("parseScript reads the M3 exit steps: mute, resources, collection", "[obs][script]") {
  const auto parsed = obs::parseScript("audio mute My music|on\n"
                                       "resources after churn\n"
                                       "collection M3 b\n"
                                       "collection\n");
  using K = obs::ScriptStep::Kind;
  REQUIRE(parsed.steps.size() == 3);
  CHECK(parsed.errors.size() == 1);
  CHECK(parsed.steps[0].verb == "mute");
  CHECK(parsed.steps[0].text == "My music|on");
  CHECK(parsed.steps[1].kind == K::Resources);
  CHECK(parsed.steps[1].text == "after churn");
  CHECK(parsed.steps[2].kind == K::Collection);
  CHECK(parsed.steps[2].text == "M3 b");
}

TEST_CASE("parseScript reads the T10 and T11 steps", "[obs][script]") {
  const auto parsed = obs::parseScript("cmdat 2 set audio_source_uuid mix:1\n"
                                       "audio remove Music\n"
                                       "audio rename Music|My music\n"
                                       "audio create Music|D:/a b/c.wav\n"
                                       "cmdat take\n"
                                       "audio rename Music\n"
                                       "audio mute Music\n"
                                       "audio mute Music|maybe\n"
                                       "audio remove\n"
                                       "hotkey milkdobs.global.hold_all\n"
                                       "hotkey milkdobs.nope\n");
  using K = obs::ScriptStep::Kind;
  REQUIRE(parsed.steps.size() == 5);
  CHECK(parsed.errors.size() == 6);
  CHECK(parsed.steps[4].kind == K::Hotkey);
  CHECK(parsed.steps[4].text == "milkdobs.global.hold_all");
  CHECK(parsed.steps[0].kind == K::Command);
  CHECK(parsed.steps[0].b == 2);
  CHECK(parsed.steps[0].verb == "set");
  CHECK(parsed.steps[0].text == "audio_source_uuid mix:1");
  CHECK(parsed.steps[1].kind == K::Audio);
  CHECK(parsed.steps[1].text == "Music");
  CHECK(parsed.steps[2].verb == "rename");
  CHECK(parsed.steps[3].text == "Music|D:/a b/c.wav");
}

TEST_CASE("parseScript reads the T20 steps: alternate storms, OBS counters and the recording", "[obs][script]") {
  const auto parsed = obs::parseScript("storm 500 2000 alternate\n"
                                       "obsstats after warm-up\n"
                                       "obsstats\n"
                                       "record start\n"
                                       "record stop\n"
                                       "record pause\n"
                                       "record\n"
                                       "record start now\n");
  using K = obs::ScriptStep::Kind;
  REQUIRE(parsed.steps.size() == 5);
  CHECK(parsed.steps[0].kind == K::Storm);
  CHECK(parsed.steps[0].text == "alternate");
  CHECK(parsed.steps[1].kind == K::ObsStats);
  CHECK(parsed.steps[1].text == "after warm-up");
  CHECK(parsed.steps[2].text.empty());
  CHECK(parsed.steps[3].kind == K::Record);
  CHECK(parsed.steps[3].text == "start");
  CHECK(parsed.steps[4].text == "stop");
  CHECK(parsed.errors.size() == 3);
}

TEST_CASE("status names are the documented ones, and only start-up and fatal states hide the picture", "[obs][status]") {
  using S = obs::SourceStatus;
  CHECK(obs::statusName(S::GlUnavailable) == "GLUnavailable");
  CHECK(obs::statusName(S::NoProjectM) == "NoProjectM");
  CHECK(obs::statusBlocksPicture(S::NoProjectM));
  CHECK_FALSE(obs::statusBlocksPicture(S::PresetFailed));
  CHECK_FALSE(obs::statusBlocksPicture(S::AudioSourceMissing));
  CHECK(obs::statusName(S::InteropFallback) == "InteropFallback");
  CHECK_FALSE(obs::statusBlocksPicture(S::InteropFallback));
}

TEST_CASE("only a new size, delivery slack or delivery path needs new decks", "[obs][settings]") {
  const core::Settings before = core::defaultSettings();
  CHECK_FALSE(obs::needsNewDecks(before, before));
  const auto with = [&](const char* key, core::SettingValue value) {
    core::Settings after = before;
    after.values[key] = std::move(value);
    return after;
  };
  CHECK(obs::needsNewDecks(before, with("delivery_slack_frames", std::int64_t{0})));
  CHECK(obs::needsNewDecks(with("delivery_slack_frames", std::int64_t{0}), before));
  CHECK(obs::needsNewDecks(before, with("delivery_path", std::string("zero_copy"))));
  CHECK(obs::needsNewDecks(before, with("width", std::int64_t{1280})));
  CHECK(obs::needsNewDecks(before, with("size_mode", std::string("custom"))));
  CHECK_FALSE(obs::needsNewDecks(before, with("fade", 0.5)));
  CHECK_FALSE(obs::needsNewDecks(before, with("macro_1", 0.5)));
}

TEST_CASE("parseScript reads the T50-T52 steps: settings and duplicate", "[obs][script]") {
  const auto parsed = obs::parseScript("settings after copy\n"
                                          "duplicate 1 copy\n"
                                          "duplicate 2 ref\n"
                                          "duplicate 1\n"
                                          "duplicate 0 ref\n"
                                          "duplicate 1 clone\n");
  using K = obs::ScriptStep::Kind;
  REQUIRE(parsed.steps.size() == 3);
  CHECK(parsed.errors.size() == 3);
  CHECK(parsed.steps[0].kind == K::Settings);
  CHECK(parsed.steps[0].text == "after copy");
  CHECK(parsed.steps[1].kind == K::Duplicate);
  CHECK(parsed.steps[1].a == 1);
  CHECK(parsed.steps[1].text == "copy");
  CHECK(parsed.steps[2].a == 2);
  CHECK(parsed.steps[2].text == "ref");
}

TEST_CASE("parseScript reads the T30, T31 and T35 steps: scenes, Studio mode and the dock's state", "[obs][script]") {
  const auto parsed = obs::parseScript("scene new Other\n"
                                       "scene add Nest|MilkDOBS2\n"
                                       "scene remove M3|MilkDOBS2\n"
                                       "scene hide M3|MilkDOBS\n"
                                       "scene show M3|MilkDOBS\n"
                                       "scene source M3|Added one\n"
                                       "scene group M3|MilkDOBS3|Grp\n"
                                       "scene program M3\n"
                                       "scene preview Nest\n"
                                       "scene studio on\n"
                                       "dock hide\n"
                                       "dock rows after the switch\n"
                                       "dock watch on\n"
                                       "dock watch off\n");
  CHECK(parsed.errors.empty());
  REQUIRE(parsed.steps.size() == 14);
  CHECK(parsed.steps[0].kind == obs::ScriptStep::Kind::Scene);
  CHECK(parsed.steps[0].verb == "new");
  CHECK(parsed.steps[0].text == "Other");
  CHECK(parsed.steps[5].text == "M3|Added one");
  CHECK(parsed.steps[6].verb == "group");
  CHECK(parsed.steps[10].kind == obs::ScriptStep::Kind::Dock);
  CHECK(parsed.steps[10].verb == "hide");
  CHECK(parsed.steps[11].text == "after the switch");

  const auto bad = obs::parseScript("scene new\n"
                                    "scene new a|b\n"
                                    "scene add M3\n"
                                    "scene add M3|\n"
                                    "scene group M3|x\n"
                                    "scene studio maybe\n"
                                    "scene delete M3\n"
                                    "dock hide now\n"
                                    "dock rows\n"
                                    "dock watch\n"
                                    "dock watch 1\n");
  CHECK(bad.steps.empty());
  CHECK(bad.errors.size() == 11);
}

TEST_CASE("The installer's note about the presets folder: one line, whoever wrote it", "[obs][settings]") {
  CHECK(obs::presetsFolderFrom("\xEF\xBB\xBF" "C:\\ProgramData\\MilkDOBS\\Presets\r\n") == "C:/ProgramData/MilkDOBS/Presets");
  CHECK(obs::presetsFolderFrom("D:\\Shows \xC3\xA9\\Mine  \nmore") == "D:/Shows \xC3\xA9/Mine");
  CHECK(obs::presetsFolderFrom("/srv/presets") == "/srv/presets");
  CHECK(obs::presetsFolderFrom("").empty());
  CHECK(obs::presetsFolderFrom("\r\n").empty());
}

TEST_CASE("parseSlowCue reads MILKDOBS_TEST_SLOW_CUE", "[obs][script]") {
  CHECK(obs::parseSlowCue("grey:2500").preset == "grey");
  CHECK(obs::parseSlowCue("grey:2500").ms == 2500);
  CHECK(obs::parseSlowCue("D:\\p\\grey.milk:10").preset == "D:\\p\\grey.milk");
  for (const char* bad : {"", "grey", "grey:", ":5", "grey:0", "grey:x", "grey:999999"}) {
    CAPTURE(bad);
    CHECK(obs::parseSlowCue(bad).ms == 0);
  }
}
