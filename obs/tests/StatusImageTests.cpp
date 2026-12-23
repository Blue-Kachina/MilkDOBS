// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The Qt status card of Linux and macOS. It is drawn on the source's worker thread, so the tests do that too.

#include "StatusImage.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace milkdobs;

namespace {

struct Card {
  bool ok = false;
  std::vector<std::uint8_t> bgra;
};

Card draw(const std::string& title, const std::string& detail) {
  Card card;
  std::thread([&] { card.ok = obs::renderStatusImage(title, detail, card.bgra); }).join();
  return card;
}

/// Pixels in these rows that are not the background.
int inkIn(const Card& card, int top, int bottom) {
  int ink = 0;
  for (int y = top; y < bottom; ++y) {
    for (int x = 0; x < obs::kStatusWidth; ++x) {
      const std::uint8_t* p = card.bgra.data() + (static_cast<std::size_t>(y) * obs::kStatusWidth + x) * 4;
      ink += p[0] != 32 || p[1] != 20 || p[2] != 24 ? 1 : 0;
    }
  }
  return ink;
}

} // namespace

TEST_CASE("status card: opaque BGRA with the title above the detail", "[status]") {
  const Card card = draw("No projectM", "libprojectM-4.so was not found next to milkdobs.so");
  REQUIRE(card.ok);
  REQUIRE(card.bgra.size() == static_cast<std::size_t>(obs::kStatusWidth) * obs::kStatusHeight * 4);
  bool opaque = true;
  for (std::size_t i = 3; i < card.bgra.size(); i += 4) {
    opaque = opaque && card.bgra[i] == 255;
  }
  CHECK(opaque);
  CHECK(inkIn(card, 0, 40) == 0);
  CHECK(inkIn(card, 40, 140) > 500);
  CHECK(inkIn(card, 150, obs::kStatusHeight - 24) > 200);
  CHECK(inkIn(card, obs::kStatusHeight - 24, obs::kStatusHeight) == 0);
}

TEST_CASE("status card: a long path without spaces stays inside its margins", "[status]") {
  const Card card = draw("X", "/home/" + std::string(400, 'w') + "/libprojectM-4.so");
  REQUIRE(card.ok);
  int outside = 0;
  for (int y = 0; y < obs::kStatusHeight; ++y) {
    for (int x = 0; x < 24; ++x) {
      const std::size_t row = static_cast<std::size_t>(y) * obs::kStatusWidth;
      const std::uint8_t* left = card.bgra.data() + (row + x) * 4;
      const std::uint8_t* right = card.bgra.data() + (row + obs::kStatusWidth - 1 - x) * 4;
      outside += (left[0] != 32 ? 1 : 0) + (right[0] != 32 ? 1 : 0);
    }
  }
  CHECK(outside == 0);
  CHECK(inkIn(card, 180, 220) > 200); // it wrapped onto a second line
}
