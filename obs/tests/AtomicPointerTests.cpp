// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/AtomicPointer.h"

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace milkdobs;

namespace {

struct Counted {
  static inline std::atomic<int> alive{0};
  explicit Counted(int v) : a(v), b(v) { ++alive; }
  ~Counted() {
    a = -1;
    --alive;
  }
  int a;
  int b;
};

} // namespace

TEST_CASE("SpinPointer: store, exchange and load, also of a weak pointer", "[obs][atomic]") {
  obs::SpinPointer<std::shared_ptr<int>> strong;
  CHECK(strong.load() == nullptr);
  strong.store(std::make_shared<int>(1));
  CHECK(*strong.exchange(nullptr) == 1);
  CHECK(strong.load() == nullptr);

  obs::SpinPointer<std::weak_ptr<int>> weak;
  auto owner = std::make_shared<int>(2);
  weak.store(owner);
  CHECK(weak.load().lock() == owner);
  owner.reset();
  CHECK(weak.load().lock() == nullptr);
}

TEST_CASE("SpinPointer: writers and readers at once see whole objects and leak none", "[obs][atomic]") {
  {
    obs::SpinPointer<std::shared_ptr<const Counted>> pointer;
    pointer.store(std::make_shared<const Counted>(0));
    std::atomic<int> torn{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
      threads.emplace_back([&, t] {
        for (int i = 0; i < 20000; ++i) {
          if (t < 2) {
            pointer.store(std::make_shared<const Counted>(i));
          } else if (const auto seen = pointer.load(); seen == nullptr || seen->a != seen->b) {
            ++torn;
          }
        }
      });
    }
    for (auto& t : threads) {
      t.join();
    }
    CHECK(torn == 0);
    CHECK(Counted::alive == 1);
  }
  CHECK(Counted::alive == 0);
}
