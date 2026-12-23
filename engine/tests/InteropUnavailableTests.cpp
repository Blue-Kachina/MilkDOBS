// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Where there is no zero-copy delivery (not Windows): asking for it gives a reason and frames by readback.

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "TestEnv.h"
#include "milkdobs/engine/Deck.h"
#include "milkdobs/engine/GlContext.h"

using namespace milkdobs::engine;

TEST_CASE("Interop is unavailable here, with a reason", "[engine][interop]") {
  std::string reason;
  CHECK(InteropPublisher::create(GlApi{}, InteropTarget{}, 64, 32, reason) == nullptr);
  CHECK(reason.find("Windows") != std::string::npos);
  CHECK(adapterLuidOf(nullptr) == 0);
}

TEST_CASE("A deck asked for interop starts, says why not, and reads its frames back", "[engine][gpu][deck][interop]") {
  const std::string library = envValue("MILKDOBS_TEST_PROJECTM_DLL");
  if (library.empty()) {
    SKIP("MILKDOBS_TEST_PROJECTM_DLL is not set");
  }
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context: " + error);
  }
  auto loaded = ProjectMLibrary::load(library);
  INFO(loaded.unavailableReason);
  REQUIRE(loaded.library);
  Deck::Config config;
  config.width = 64;
  config.height = 32;
  config.interop = InteropTarget{};
  Deck deck(std::move(loaded.library), *root, config);
  REQUIRE(deck.start(error));
  CHECK_FALSE(deck.deliversShared());
  CHECK(deck.interopFailure().find("Windows") != std::string::npos);
  deck.requestLoad(std::make_shared<const std::string>("[preset00]\nfDecay=1.0\n"), 1, true);
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (deck.mailbox().publishedCount() == 0 && std::chrono::steady_clock::now() < end) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  const auto got = deck.mailbox().acquire();
  REQUIRE(got.frame != nullptr);
  CHECK(got.frame->sharedSlot == -1);
  CHECK(got.frame->rgba.size() == 64U * 32U * 4U);
  deck.stop();
}
