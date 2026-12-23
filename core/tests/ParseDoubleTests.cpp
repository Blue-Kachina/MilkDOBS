// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <string>

#include "../src/ParseDouble.h"

using milkdobs::core::detail::parseDouble;
using milkdobs::core::detail::parseDoubleByStream;

TEST_CASE("parseDouble reads a whole finite number and nothing else, on every OS", "[core][parse]") {
  for (const auto parse : {&parseDouble, &parseDoubleByStream}) {
    CAPTURE(parse == &parseDouble);
    CHECK(parse("0") == 0.0);
    CHECK(parse("-12") == -12.0);
    CHECK(parse("0.1") == 0.1);
    CHECK(parse(".5") == 0.5);
    CHECK(parse("1e3") == 1000.0);
    CHECK(parse("2.5E-3") == 0.0025);
    CHECK(parse("0.10000000149011612") == 0.10000000149011612);
    CHECK(parse("1.7976931348623157e308") == 1.7976931348623157e308);
    for (const char* bad : {"", " 1", "1 ", "+1", "1,5", "0x10", "inf", "nan", "1e", "1.2.3", "1e999", "-", "abc", "--1"}) {
      INFO(std::string("text: '") + bad + "'");
      CHECK_FALSE(parse(bad).has_value());
    }
  }
}
