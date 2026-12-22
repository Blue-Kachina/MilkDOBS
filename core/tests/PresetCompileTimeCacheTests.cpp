// SPDX-FileCopyrightText: 2026 The MilkDAWp contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// New tests for the port of MilkDAWp2's PresetCompileTimeCache (the original has no test file).

#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/PresetCompileTimeCache.h"

using namespace milkdobs::core;

TEST_CASE("an unmeasured preset has no estimate", "[core][cache]") {
  const PresetCompileTimeCache cache;
  CHECK_FALSE(cache.estimateMs("a").has_value());
  CHECK(cache.size() == 0);
}

TEST_CASE("record keeps the last measurement per id", "[core][cache]") {
  PresetCompileTimeCache cache;
  cache.record("a", 120.0f);
  cache.record("a", 80.0f);
  cache.record("b", 5.0f);
  CHECK(*cache.estimateMs("a") == 80.0f);
  CHECK(*cache.estimateMs("b") == 5.0f);
  CHECK(cache.size() == 2);
}

TEST_CASE("invalid measurements are ignored", "[core][cache]") {
  PresetCompileTimeCache cache;
  cache.record("", 10.0f);
  cache.record("a", -1.0f);
  cache.record("a", std::numeric_limits<float>::quiet_NaN());
  cache.recordAtLeast("", 10.0f);
  cache.recordAtLeast("b", std::numeric_limits<float>::quiet_NaN());
  CHECK(cache.size() == 0);
}

TEST_CASE("recordAtLeast only raises", "[core][cache]") {
  PresetCompileTimeCache cache;
  cache.record("a", 100.0f);
  cache.recordAtLeast("a", 50.0f);
  CHECK(*cache.estimateMs("a") == 100.0f);
  cache.recordAtLeast("a", 900.0f);
  CHECK(*cache.estimateMs("a") == 900.0f);
  cache.recordAtLeast("new", 30.0f);
  CHECK(*cache.estimateMs("new") == 30.0f);
}
