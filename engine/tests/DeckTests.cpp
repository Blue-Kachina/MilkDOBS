// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A whole Deck with the real, patched projectM (loaded at run time from MILKDOBS_TEST_PROJECTM_DLL; SKIPPED without it).

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "TestEnv.h"
#include "milkdobs/core/PresetFile.h"
#include "milkdobs/engine/Deck.h"
#include "milkdobs/engine/GlContext.h"
#include "milkdobs/engine/ProjectM.h"

using namespace milkdobs;
using namespace milkdobs::engine;

namespace {

constexpr std::int64_t kInterval = 16'666'667;

bool waitFor(const std::function<bool()>& done, int ms = 5000) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (!done()) {
    if (std::chrono::steady_clock::now() > end) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return true;
}

/// Ticks a rendering deck until it has rendered `count` frames, waiting for each. A tick may be throttled (two frames
/// unfinished on a slow GPU, or on llvmpipe): the deck then rightly renders nothing until the next one.
bool run(Deck& deck, std::int64_t& v, int count) {
  const std::uint64_t target = deck.framesRendered() + static_cast<std::uint64_t>(count);
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5) * count;
  while (deck.framesRendered() < target) {
    const std::uint64_t before = deck.framesRendered() + deck.gpuThrottledTicks();
    v += kInterval;
    deck.tick(v, kInterval);
    if (!waitFor([&] { return deck.framesRendered() + deck.gpuThrottledTicks() > before; }) ||
        std::chrono::steady_clock::now() > end) {
      return false;
    }
  }
  return true;
}

double brightness(Deck& deck) {
  const auto got = deck.mailbox().acquire();
  if (got.frame == nullptr || got.frame->rgba.empty()) {
    return -1.0;
  }
  double sum = 0.0;
  for (std::size_t i = 0; i < got.frame->rgba.size(); i += 4) {
    sum += got.frame->rgba[i] + got.frame->rgba[i + 1] + got.frame->rgba[i + 2];
  }
  return sum / static_cast<double>(got.frame->rgba.size() / 4 * 3);
}

// No waves; the feedback buffer is kept as it is (decay 1, no motion), so what is burned in stays visible.
constexpr const char* kKeep = "[preset00]\nfDecay=1.0\nfWaveAlpha=0.0\nzoom=1.0\nrot=0.0\nwarp=0.0\nfGammaAdj=1.0\n"
                              "fVideoEchoAlpha=0.0\nbDarkenCenter=0\n";
// The same with a full-screen white shape every frame.
constexpr const char* kWhite =
    "[preset00]\nfDecay=1.0\nfWaveAlpha=0.0\nzoom=1.0\nrot=0.0\nwarp=0.0\nfGammaAdj=1.0\nfVideoEchoAlpha=0.0\n"
    "shapecode_0_enabled=1\nshapecode_0_sides=4\nshapecode_0_additive=0\nshapecode_0_rad=4.0\nshapecode_0_x=0.5\n"
    "shapecode_0_y=0.5\nshapecode_0_r=1.0\nshapecode_0_g=1.0\nshapecode_0_b=1.0\nshapecode_0_a=1.0\n"
    "shapecode_0_r2=1.0\nshapecode_0_g2=1.0\nshapecode_0_b2=1.0\nshapecode_0_a2=1.0\nshapecode_0_border_a=0.0\n";

// Shows the input texture as it is, through the composite shader.
constexpr const char* kShowInput =
    "MILKDROP_PRESET_VERSION=201\nPSVERSION=2\nPSVERSION_WARP=2\nPSVERSION_COMP=2\n[preset00]\nfDecay=0.0\n"
    "fWaveAlpha=0.0\ncomp_1=`shader_body\ncomp_2=`{\ncomp_3=`ret = tex2D(sampler_fc_video, uv).xyz;\ncomp_4=`}\n";

/// Red in the picture's upper and lower quarter (the mailbox holds the bottom row first).
struct Halves {
  double top = -1.0;
  double bottom = -1.0;
};
Halves halves(Deck& deck) {
  const auto got = deck.mailbox().acquire();
  if (got.frame == nullptr || got.frame->rgba.empty()) {
    return {};
  }
  const auto mean = [&](int from, int to) {
    double sum = 0.0;
    for (int y = from; y < to; ++y) {
      for (int x = 0; x < got.frame->width; ++x) {
        sum += got.frame->rgba[static_cast<std::size_t>(y * got.frame->width + x) * 4];
      }
    }
    return sum / static_cast<double>((to - from) * got.frame->width);
  };
  const int h = got.frame->height;
  return {mean(h * 3 / 4, h), mean(0, h / 4)};
}

/// Upper half white, lower half black, top row first.
void writeInput(Deck& deck) {
  core::MailboxFrame& frame = deck.inputMailbox().beginWrite();
  const std::size_t half = static_cast<std::size_t>(kInputTextureSize) * kInputTextureSize * 2;
  REQUIRE(frame.rgba.size() == half * 2); // given its memory by the deck: the graphics thread must not allocate
  std::fill(frame.rgba.begin(), frame.rgba.begin() + static_cast<std::ptrdiff_t>(half), std::uint8_t{255});
  std::fill(frame.rgba.begin() + static_cast<std::ptrdiff_t>(half), frame.rgba.end(), std::uint8_t{0});
  frame.width = kInputTextureSize;
  frame.height = kInputTextureSize;
  deck.inputMailbox().commit();
}

bool load(Deck& deck, const char* preset, std::uint64_t token) {
  deck.requestLoad(std::make_shared<const std::string>(preset), token, true);
  return waitFor([&] { return deck.completedToken() == token; }, 20000) && deck.state() == DeckState::Ready;
}

} // namespace

TEST_CASE("Texture input: which presets sample it", "[engine][texture-input]") {
  CHECK(samplesInputTexture("comp_3=`ret = tex2D(sampler_video, uv).xyz;"));
  CHECK(samplesInputTexture("[preset00]\nwarp_1=`sampler sampler_fc_camera;\n"));
  CHECK(samplesInputTexture("warp_1=`x = tex2D(sampler_PW_Camera,uv);"));
  CHECK(samplesInputTexture("// note\r\ncomp_1=`tex2D(sampler_video,uv)\r\n"));
  CHECK_FALSE(samplesInputTexture(""));
  CHECK_FALSE(samplesInputTexture("sampler_"));
  CHECK_FALSE(samplesInputTexture("comp_1=`tex2D(sampler_main, uv) + video + camera;"));
  CHECK_FALSE(samplesInputTexture("comp_1=`tex2D(sampler_video2, uv);"));
  CHECK_FALSE(samplesInputTexture("comp_1=`tex2D(mysampler_video, uv);"));
  CHECK_FALSE(samplesInputTexture("comp_1=`ret = 0; // tex2D(sampler_video, uv)"));
}

TEST_CASE("Macros: a plain .milk obeys them, and looks like the original at its defaults", "[engine][gpu][deck][macros]") {
  const std::string dll = envValue("MILKDOBS_TEST_PROJECTM_DLL");
  if (dll.empty()) {
    SKIP("MILKDOBS_TEST_PROJECTM_DLL is not set");
  }
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context: " + error);
  }
  auto loaded = ProjectMLibrary::load(dll);
  INFO(loaded.unavailableReason);
  REQUIRE(loaded.library);
  const std::shared_ptr<const ProjectMLibrary> library = std::move(loaded.library);
  // Black with a white border, which its own code writes each frame. A final shader of its own: without one MilkDrop tints
  // the corners, from a random start at each load, and no two loads are equally bright.
  const std::string border = "MILKDROP_PRESET_VERSION=201\nPSVERSION=2\nPSVERSION_WARP=2\nPSVERSION_COMP=2\n[preset00]\n"
                             "comp_1=`shader_body\ncomp_2=`{\ncomp_3=`ret = tex2D(sampler_main, uv).xyz;\ncomp_4=`}\n"
                             "fDecay=0.0\nfWaveAlpha=0.0\nzoom=1.0\nrot=0.0\nwarp=0.0\nfGammaAdj=1.0\n"
                             "fVideoEchoAlpha=0.0\nbDarkenCenter=0\nob_size=0.2\nob_r=1.0\nob_g=1.0\nob_b=1.0\nob_a=0.5\n"
                             "per_frame_1=ob_a=0.5;\n";
  const core::LoadablePreset preset = core::loadablePreset(border);
  const auto at = std::find(preset.macros.names.begin(), preset.macros.names.end(), "Outer Border") - preset.macros.names.begin();
  REQUIRE(at < 8);

  std::array<std::atomic<double>, 8> macros{};
  Deck::Config config;
  config.width = 320;
  config.height = 180;
  config.inputs = [&](std::int64_t) {
    FrameInputs inputs;
    for (std::size_t i = 0; i < macros.size(); ++i) {
      inputs.macros[i] = macros[i].load();
    }
    return inputs;
  };
  Deck deck(library, *root, config);
  REQUIRE(deck.start(error));
  std::int64_t v = 1'000'000'000;
  REQUIRE(load(deck, border.c_str(), 1));
  deck.setRendering(true);
  REQUIRE(run(deck, v, 8));
  const double original = brightness(deck);
  CHECK(original > 10.0);

  for (std::size_t i = 0; i < macros.size(); ++i) {
    macros[i] = static_cast<double>(preset.macros.defaults[i].value_or(0.0F));
  }
  REQUIRE(load(deck, preset.text.c_str(), 2));
  REQUIRE(run(deck, v, 8));
  CHECK(std::abs(brightness(deck) - original) < 0.5);

  macros[static_cast<std::size_t>(at)] = 0.0;
  REQUIRE(run(deck, v, 8));
  CHECK(brightness(deck) < 1.0);
  macros[static_cast<std::size_t>(at)] = 1.0;
  REQUIRE(run(deck, v, 8));
  CHECK(brightness(deck) > original * 1.5);
  deck.stop();
}

TEST_CASE("Texture input: a picture reaches a preset the right way up, and only one that samples it",
          "[engine][gpu][deck][texture-input]") {
  const std::string dll = envValue("MILKDOBS_TEST_PROJECTM_DLL");
  if (dll.empty()) {
    SKIP("MILKDOBS_TEST_PROJECTM_DLL is not set");
  }
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context: " + error);
  }
  auto loaded = ProjectMLibrary::load(dll);
  INFO(loaded.unavailableReason);
  REQUIRE(loaded.library);
  const std::shared_ptr<const ProjectMLibrary> library = std::move(loaded.library);
  Deck::Config config;
  config.width = 320;
  config.height = 180;
  Deck deck(library, *root, config);
  REQUIRE(deck.start(error));
  CHECK_FALSE(deck.samplesInput());

  std::int64_t v = 1'000'000'000;
  REQUIRE(load(deck, kShowInput, 1));
  REQUIRE(deck.samplesInput());
  deck.setRendering(true);
  REQUIRE(run(deck, v, 6));
  Halves seen = halves(deck);
  CHECK(seen.top < 5.0); // black until there is a picture
  CHECK(seen.bottom < 5.0);

  writeInput(deck);
  REQUIRE(run(deck, v, 6));
  seen = halves(deck);
  CHECK(seen.top > 200.0);
  CHECK(seen.bottom < 5.0);

  // projectM keeps the texture under its name, so it does not ask again for the third preset: the text decides.
  REQUIRE(load(deck, kKeep, 2));
  CHECK_FALSE(deck.samplesInput());
  REQUIRE(load(deck, kShowInput, 3));
  CHECK(deck.samplesInput());
  REQUIRE(run(deck, v, 6));
  CHECK(halves(deck).top < 5.0); // not the picture of minutes ago
  writeInput(deck);
  REQUIRE(run(deck, v, 6));
  seen = halves(deck);
  CHECK(seen.top > 200.0);
  CHECK(seen.bottom < 5.0);
  deck.stop();
}

TEST_CASE("Texture input: a writer at full speed never tears a picture or stops the deck",
          "[engine][gpu][deck][texture-input]") {
  const std::string dll = envValue("MILKDOBS_TEST_PROJECTM_DLL");
  if (dll.empty()) {
    SKIP("MILKDOBS_TEST_PROJECTM_DLL is not set");
  }
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context: " + error);
  }
  auto loaded = ProjectMLibrary::load(dll);
  REQUIRE(loaded.library);
  const std::shared_ptr<const ProjectMLibrary> library = std::move(loaded.library);
  Deck::Config config;
  config.width = 64;
  config.height = 64;
  Deck deck(library, *root, config);
  REQUIRE(deck.start(error));
  REQUIRE(load(deck, kShowInput, 1));
  deck.setRendering(true);

  std::atomic<bool> stop{false};
  std::thread writer([&] { // every picture is one flat colour, so a torn one shows two
    for (std::uint8_t shade = 0; !stop.load(); shade = static_cast<std::uint8_t>(shade + 50)) {
      if (!deck.samplesInput()) {
        continue;
      }
      core::MailboxFrame& frame = deck.inputMailbox().beginWrite();
      std::fill(frame.rgba.begin(), frame.rgba.end(), shade);
      frame.width = kInputTextureSize;
      frame.height = kInputTextureSize;
      deck.inputMailbox().commit();
    }
  });
  std::int64_t v = 1'000'000'000;
  int torn = 0;
  bool ran = true;
  for (int i = 0; i < 200 && ran; ++i) {
    ran = run(deck, v, 1);
    if (i % 50 == 49) { // presets come and go while the writer runs
      ran = ran && load(deck, i % 100 == 49 ? kKeep : kShowInput, static_cast<std::uint64_t>(i + 2));
    }
    const auto got = deck.mailbox().acquire();
    if (deck.samplesInput() && got.fresh && !got.frame->rgba.empty()) {
      const auto& p = got.frame->rgba;
      torn += std::abs(static_cast<int>(p[0]) - static_cast<int>(p[p.size() - 4])) > 4 ? 1 : 0;
    }
  }
  stop.store(true);
  writer.join();
  CHECK(ran);
  CHECK(torn == 0);
  deck.stop();
}

TEST_CASE("Cue preview: a parked deck renders one frame for each request, at a tick", "[engine][gpu][deck]") {
  const std::string dll = envValue("MILKDOBS_TEST_PROJECTM_DLL");
  if (dll.empty()) {
    SKIP("MILKDOBS_TEST_PROJECTM_DLL is not set");
  }
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context: " + error);
  }
  auto loaded = ProjectMLibrary::load(dll);
  REQUIRE(loaded.library);
  const std::shared_ptr<const ProjectMLibrary> library = std::move(loaded.library);
  Deck::Config config;
  config.width = 64;
  config.height = 64;
  Deck deck(library, *root, config);
  REQUIRE(deck.start(error));
  REQUIRE(load(deck, kWhite, 1));
  std::int64_t v = 1'000'000'000;
  const std::uint64_t parked = deck.framesRendered();
  const auto tick = [&] {
    v += kInterval;
    deck.tick(v, kInterval);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  };
  tick();
  CHECK(deck.framesRendered() == parked);
  for (std::uint64_t i = 1; i <= 3; ++i) {
    deck.requestFrame();
    tick();
    REQUIRE(waitFor([&] { return deck.framesRendered() == parked + i; }));
    tick(); // no request: stays parked
    CHECK(deck.framesRendered() == parked + i);
  }
  CHECK(deck.frameTraceCount() == 0); // the preview is not part of the smoothness figures
  CHECK(deck.ticksSkipped() == 0);
  deck.stop();
}

TEST_CASE("Continuity: a snapshot of one deck, burned into the other, shows in its picture", "[engine][gpu][deck]") {
  const std::string dll = envValue("MILKDOBS_TEST_PROJECTM_DLL");
  if (dll.empty()) {
    SKIP("MILKDOBS_TEST_PROJECTM_DLL is not set");
  }
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context: " + error);
  }
  auto loaded = ProjectMLibrary::load(dll);
  INFO(loaded.unavailableReason);
  REQUIRE(loaded.library);
  const std::shared_ptr<const ProjectMLibrary> library = std::move(loaded.library);

  Deck::Config config;
  config.width = 320;
  config.height = 180;
  Deck live(library, *root, config);
  Deck cue(library, *root, config);
  REQUIRE(live.start(error));
  REQUIRE(cue.start(error));
  live.requestLoad(std::make_shared<const std::string>(kWhite), 1, true);
  cue.requestLoad(std::make_shared<const std::string>(kKeep), 1, true);
  REQUIRE(waitFor([&] { return live.completedToken() == 1 && cue.completedToken() == 1; }, 20000));
  REQUIRE(live.state() == DeckState::Ready);
  REQUIRE(cue.state() == DeckState::Ready);
  CHECK(live.lastLoad().endNs > live.lastLoad().startNs);

  std::int64_t v = 1'000'000'000;
  live.setRendering(true);
  cue.setRendering(true);
  REQUIRE(run(live, v, 6));
  REQUIRE(run(cue, v, 6));
  const double liveBrightness = brightness(live);
  const double before = brightness(cue);
  REQUIRE(liveBrightness > 100.0);
  REQUIRE(before < liveBrightness / 2.0);

  const std::uint32_t serial = live.snapshotSerial();
  live.requestSnapshot();
  REQUIRE(run(live, v, 1));
  REQUIRE(waitFor([&] { return live.snapshotSerial() != serial; }));
  REQUIRE(live.snapshot().texture != 0);
  cue.requestBurn(live.snapshot());
  REQUIRE(run(cue, v, 6));
  CHECK(cue.burnsDone() == 1);
  CHECK(brightness(cue) > before + 50.0);

  cue.requestBurn({}); // an empty request is only counted: the host sends one before it frees the other deck
  REQUIRE(run(cue, v, 1));
  CHECK(cue.burnsDone() == 2);
  cue.stop();
  live.stop();
}
