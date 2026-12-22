// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A whole Deck with the real, patched projectM (loaded at run time from MILKDOBS_TEST_PROJECTM_DLL; SKIPPED without it).

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "milkdobs/engine/Deck.h"
#include "milkdobs/engine/GlContext.h"
#include "milkdobs/engine/ProjectM.h"

using namespace milkdobs;
using namespace milkdobs::engine;

namespace {

constexpr std::int64_t kInterval = 16'666'667;

std::string envValue(const char* name) {
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
    return {};
  }
  std::string out(value);
  std::free(value);
  return out;
}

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

/// Ticks a rendering deck `count` times, waiting for each frame.
bool run(Deck& deck, std::int64_t& v, int count) {
  for (int i = 0; i < count; ++i) {
    const std::uint64_t before = deck.framesRendered();
    v += kInterval;
    deck.tick(v, kInterval);
    if (!waitFor([&] { return deck.framesRendered() > before; })) {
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

} // namespace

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
