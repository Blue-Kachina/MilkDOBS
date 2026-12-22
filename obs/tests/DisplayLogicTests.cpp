// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/DisplayLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace milkdobs::obs;

TEST_CASE("cropToFill keeps the middle of the picture in the frame's shape") {
  const PictureRect same = cropToFill(1920, 1080, 1280, 720);
  CHECK(same.x == Catch::Approx(0.0));
  CHECK(same.width == Catch::Approx(1920.0));
  CHECK(same.height == Catch::Approx(1080.0));
  const PictureRect wide = cropToFill(2000, 500, 1000, 1000);
  CHECK(wide.x == Catch::Approx(750.0));
  CHECK(wide.y == Catch::Approx(0.0));
  CHECK(wide.width == Catch::Approx(500.0));
  CHECK(wide.height == Catch::Approx(500.0));
  const PictureRect tall = cropToFill(1080, 1920, 1920, 1080);
  CHECK(tall.width == Catch::Approx(1080.0));
  CHECK(tall.height == Catch::Approx(607.5));
  CHECK(tall.y == Catch::Approx(656.25));
  CHECK(cropToFill(0, 1080, 1920, 1080).width == 0.0F); // a source with no size yet
  CHECK(cropToFill(1920, 1080, 0, 0).width == 0.0F);
}

TEST_CASE("fitInside shows the whole picture, centred, and never outside the window") {
  CHECK(fitInside(1920, 1080, 320, 180) == PixelRect{0, 0, 320, 180});
  CHECK(fitInside(1920, 1080, 320, 200) == PixelRect{0, 10, 320, 180});
  CHECK(fitInside(1080, 1920, 320, 180) == PixelRect{109, 0, 101, 180});
  CHECK(fitInside(0, 0, 320, 180) == PixelRect{});
  CHECK(fitInside(1920, 1080, 0, 5) == PixelRect{});
  CHECK(fitInside(8192, 16, 20, 20) == PixelRect{0, 9, 20, 1}); // at least one pixel
}

TEST_CASE("FrameCap: 15 a second at 60 and 30 fps, never faster at other rates") {
  const auto count = [](double fps, int seconds) {
    FrameCap cap(15);
    int passed = 0;
    for (int i = 0; i < static_cast<int>(fps * seconds); ++i) {
      passed += cap.due(static_cast<std::int64_t>(i * 1e9 / fps)) ? 1 : 0;
    }
    return passed;
  };
  CHECK(count(60.0, 10) == 150);
  CHECK(count(30.0, 10) == 150);
  CHECK(count(144.0, 10) <= 150);
  CHECK(count(10.0, 10) == 100);
  FrameCap cap(15);
  CHECK(cap.due(5'000'000'000));
  CHECK_FALSE(cap.due(5'010'000'000));
  CHECK(cap.due(1'000'000'000)); // OBS video time may start over: no long wait
}

TEST_CASE("clampDisplayFps") {
  CHECK(clampDisplayFps(0) == 5);
  CHECK(clampDisplayFps(15) == 15);
  CHECK(clampDisplayFps(240) == 30);
}
