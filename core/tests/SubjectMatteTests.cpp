// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/SubjectMatte.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <vector>

using namespace milkdobs::core;

namespace {
constexpr int kSize = 512;
struct Rgba {
  int r = 0, g = 0, b = 0, a = 255;
};
using Picture = std::vector<std::uint8_t>;

Picture paint(const std::function<Rgba(int, int)>& at) {
  Picture out;
  out.reserve(static_cast<std::size_t>(kSize) * kSize * 4);
  for (int y = 0; y < kSize; ++y) {
    for (int x = 0; x < kSize; ++x) {
      const Rgba c = at(x, y);
      for (const int v : {c.r, c.g, c.b, c.a}) {
        out.push_back(static_cast<std::uint8_t>(v));
      }
    }
  }
  return out;
}
int alphaAt(const Picture& p, int x, int y) {
  return p[(static_cast<std::size_t>(y) * kSize + static_cast<std::size_t>(x)) * 4 + 3];
}
bool inBody(int x, int y) { // head and shoulders, cut by the bottom edge
  const int dx = x - 256;
  return dx * dx + (y - 170) * (y - 170) < 70 * 70 || (y > 240 && x > 130 && x < 382);
}
/// A wall lit from the left, with grain; the shirt has a stripe in the wall's own colour.
Rgba room(int x, int y) {
  const int grain = (x * 7919 + y * 104729) % 9 - 4;
  if (inBody(x, y)) {
    return y > 380 && y < 400 && x > 180 && x < 330 ? Rgba{150, 150, 145} : (y > 240 ? Rgba{40, 60, 120} : Rgba{205, 150, 120});
  }
  const int wall = 170 - x / 12 + grain;
  return {wall, wall, wall - 5};
}
} // namespace

TEST_CASE("Subject: a person before a wall is found, also where the shirt has the wall's colour", "[core][subject]") {
  SubjectMatte matte;
  Picture picture = paint(room);
  const Picture before = picture;
  REQUIRE(matte.apply(picture, kSize));
  CHECK(alphaAt(picture, 256, 170) > 240); // face
  CHECK(alphaAt(picture, 256, 300) > 240); // shirt
  CHECK(alphaAt(picture, 256, 390) > 240); // the stripe
  CHECK(alphaAt(picture, 256, 505) > 240); // down to the edge that cuts it
  CHECK(alphaAt(picture, 40, 40) < 15);
  CHECK(alphaAt(picture, 470, 200) < 15);
  CHECK(alphaAt(picture, 40, 500) < 15); // the bottom edge is not a seed, but the wall reaches it
  for (std::size_t i = 0; i < picture.size(); i += 4) {
    REQUIRE((picture[i] == before[i] && picture[i + 1] == before[i + 1] && picture[i + 2] == before[i + 2]));
  }
}

TEST_CASE("Subject: a picture with its own cut-out is left alone", "[core][subject]") {
  SubjectMatte matte;
  Picture picture = paint([](int x, int y) { return inBody(x, y) ? Rgba{200, 150, 120, 255} : Rgba{0, 0, 0, 0}; });
  const Picture before = picture;
  CHECK_FALSE(matte.apply(picture, kSize));
  CHECK(picture == before);
  // Black and see-through, as before there is a source: nobody there.
  Picture none(static_cast<std::size_t>(kSize) * kSize * 4, 0);
  CHECK_FALSE(matte.apply(none, kSize));
  CHECK(alphaAt(none, 256, 256) == 0);
}

TEST_CASE("Subject: an empty room has none", "[core][subject]") {
  SubjectMatte matte;
  Picture picture = paint([](int x, int y) {
    const int wall = 150 - x / 12 + (x * 7919 + y * 104729) % 9 - 4;
    return Rgba{wall, wall, wall};
  });
  REQUIRE(matte.apply(picture, kSize));
  int most = 0;
  for (std::size_t i = 3; i < picture.size(); i += 4) {
    most = std::max<int>(most, picture[i]);
  }
  CHECK(most < 30);
}

TEST_CASE("Subject: a picture on the wall is not part of it", "[core][subject]") {
  SubjectMatte matte;
  Picture picture = paint([](int x, int y) { return x > 420 && x < 480 && y > 60 && y < 150 ? Rgba{60, 90, 70} : room(x, y); });
  REQUIRE(matte.apply(picture, kSize));
  CHECK(alphaAt(picture, 450, 100) < 15);
  CHECK(alphaAt(picture, 256, 170) > 240);
}

TEST_CASE("Subject: it follows, and reset forgets", "[core][subject]") {
  SubjectMatte matte;
  const Picture left = paint([](int x, int y) { return room(x + 120, y); });
  const Picture right = paint([](int x, int y) { return room(x - 120, y); });
  Picture picture = left;
  REQUIRE(matte.apply(picture, kSize));
  CHECK(alphaAt(picture, 136, 170) > 240);
  picture = right;
  REQUIRE(matte.apply(picture, kSize));
  CHECK(alphaAt(picture, 136, 170) > 60); // half gone: blended
  for (int i = 0; i < 8; ++i) {
    picture = right;
    REQUIRE(matte.apply(picture, kSize));
  }
  CHECK(alphaAt(picture, 136, 170) < 15);
  CHECK(alphaAt(picture, 376, 170) > 240);
  matte.reset();
  picture = left;
  REQUIRE(matte.apply(picture, kSize));
  CHECK(alphaAt(picture, 376, 170) < 15);
}

TEST_CASE("Subject: a wrong size is refused", "[core][subject]") {
  SubjectMatte matte;
  Picture picture(100, 255);
  CHECK_FALSE(matte.apply(picture, kSize));
  CHECK_FALSE(matte.apply(picture, 5));
}

TEST_CASE("Subject: how long one picture takes", "[core][subject]") {
  SubjectMatte matte;
  const Picture source = paint(room);
  double best = 1e9;
  for (int i = 0; i < 20; ++i) {
    Picture picture = source;
    const auto start = std::chrono::steady_clock::now();
    REQUIRE(matte.apply(picture, kSize));
    best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
  }
  WARN("one picture: " << best << " ms");
  CHECK(best < 100.0); // a Debug build with sanitizers; the figure that matters is in docs/09
}

TEST_CASE("Subject: in another visualizer's picture it is what shines", "[core][subject]") {
  Picture p = paint([](int x, int y) {
    if (y < 100) {
      return Rgba{0, 0, 200}; // blue counts as much as green
    }
    return x < 256 ? Rgba{8, 8, 8} : Rgba{50, 20, 10, x < 384 ? 255 : 0};
  });
  const Picture before = p;
  SubjectMatte::fromLight(p);
  CHECK(alphaAt(p, 10, 10) == 255);
  CHECK(alphaAt(p, 10, 300) == 0);
  CHECK(alphaAt(p, 300, 300) == 127);
  CHECK(alphaAt(p, 400, 300) == 0); // cut out already
  CHECK(std::equal(p.begin() + 300 * kSize * 4, p.begin() + 300 * kSize * 4 + 3, before.begin() + 300 * kSize * 4));
}
