// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T20 support (docs/11-verification.md): the deck-to-OBS frame mailbox. New in MilkDOBS.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/FrameMailbox.h"

using milkdobs::core::FrameMailbox;
using milkdobs::core::MailboxFrame;

namespace {

void fill(MailboxFrame& frame, std::uint64_t number) {
  frame.width = 8;
  frame.height = 2;
  frame.number = number;
  frame.videoTimeNs = static_cast<std::int64_t>(number) * 7;
  frame.rgba.assign(8 * 2 * 4, static_cast<std::uint8_t>(number & 0xff));
}

// A frame is consistent if every field belongs to the same frame number.
bool consistent(const MailboxFrame& frame) {
  if (frame.width != 8 || frame.height != 2 || frame.rgba.size() != 64 ||
      frame.videoTimeNs != static_cast<std::int64_t>(frame.number) * 7) {
    return false;
  }
  for (const auto byte : frame.rgba) {
    if (byte != static_cast<std::uint8_t>(frame.number & 0xff)) {
      return false;
    }
  }
  return true;
}

} // namespace

TEST_CASE("mailbox: nothing before the first commit", "[mailbox]") {
  FrameMailbox box;
  const auto first = box.acquire();
  CHECK(first.frame == nullptr);
  CHECK_FALSE(first.fresh);
  CHECK(box.publishedCount() == 0);
}

TEST_CASE("mailbox: the reader sees the newest frame, once, then repeats", "[mailbox]") {
  FrameMailbox box;
  fill(box.beginWrite(), 1);
  box.commit();
  fill(box.beginWrite(), 2);
  box.commit();
  fill(box.beginWrite(), 3);
  box.commit();

  auto got = box.acquire();
  REQUIRE(got.frame != nullptr);
  CHECK(got.fresh);
  CHECK(got.frame->number == 3); // 1 and 2 were overwritten, never shown

  got = box.acquire();
  REQUIRE(got.frame != nullptr);
  CHECK_FALSE(got.fresh); // nothing new: the same frame again (a repeat)
  CHECK(got.frame->number == 3);

  fill(box.beginWrite(), 4);
  box.commit();
  got = box.acquire();
  CHECK(got.fresh);
  CHECK(got.frame->number == 4);
  CHECK(box.publishedCount() == 4);
}

TEST_CASE("mailbox: the writer never touches the frame the reader holds", "[mailbox]") {
  FrameMailbox box;
  fill(box.beginWrite(), 10);
  box.commit();
  const auto held = box.acquire();
  REQUIRE(held.frame != nullptr);
  // The writer publishes many frames while the reader keeps its pointer.
  for (std::uint64_t n = 11; n < 40; ++n) {
    fill(box.beginWrite(), n);
    box.commit();
    CHECK(held.frame->number == 10);
    CHECK(consistent(*held.frame));
  }
}

TEST_CASE("mailbox: contention, a fast writer against a slow reader, never a torn frame", "[mailbox][race]") {
  FrameMailbox box;
  constexpr std::uint64_t kFrames = 300000;
  std::atomic<bool> done{false};
  std::atomic<std::uint64_t> torn{0};
  std::atomic<std::uint64_t> backwards{0};
  std::atomic<std::uint64_t> seen{0};

  std::thread writer([&] {
    for (std::uint64_t n = 1; n <= kFrames; ++n) {
      fill(box.beginWrite(), n);
      box.commit();
    }
    done.store(true, std::memory_order_release);
  });
  std::thread reader([&] {
    std::uint64_t last = 0;
    std::uint64_t spin = 0;
    for (;;) {
      const bool finished = done.load(std::memory_order_acquire);
      const auto got = box.acquire();
      if (got.frame != nullptr) {
        if (!consistent(*got.frame)) {
          torn.fetch_add(1);
        }
        if (got.frame->number < last) {
          backwards.fetch_add(1);
        }
        last = got.frame->number;
        if (got.fresh) {
          seen.fetch_add(1);
        }
        // Be slow now and then, so the writer laps the reader many times while it holds a frame.
        if ((++spin & 0x3f) == 0) {
          for (int i = 0; i < 2000; ++i) {
            if (!consistent(*got.frame)) {
              torn.fetch_add(1);
            }
          }
        }
      }
      if (finished) {
        break;
      }
    }
    // After the writer is done the newest frame must be the last one.
    const auto final = box.acquire();
    REQUIRE(final.frame != nullptr);
    CHECK(final.frame->number == kFrames);
  });
  writer.join();
  reader.join();
  CHECK(torn.load() == 0);
  CHECK(backwards.load() == 0);
  CHECK(seen.load() > 0);
  CHECK(box.publishedCount() == kFrames);
}

// ---- slack mode (optional delivery slack, off by default: M2 finding 3e) ----

namespace {

void publish(FrameMailbox& box, std::uint64_t number) {
  fill(box.beginWrite(), number);
  box.commit();
}

} // namespace

TEST_CASE("mailbox: slack is off by default and clamped to the supported range", "[mailbox][slack]") {
  CHECK(FrameMailbox{}.slackFrames() == 0);
  CHECK(FrameMailbox{0}.slackFrames() == 0);
  CHECK(FrameMailbox{1}.slackFrames() == 1);
  CHECK(FrameMailbox{2}.slackFrames() == 2);
  CHECK(FrameMailbox{7}.slackFrames() == FrameMailbox::kMaxSlackFrames);
  CHECK(FrameMailbox{-3}.slackFrames() == 0);
}

TEST_CASE("mailbox: writeSlot() names one of slotCountFor() slots, never the one the reader holds", "[mailbox][slack]") {
  for (const int slack : {0, 1, 2}) {
    CAPTURE(slack);
    FrameMailbox box(slack);
    std::vector<bool> used(FrameMailbox::slotCountFor(slack), false);
    int held = -1;
    for (int n = 1; n <= 50; ++n) {
      const auto slot = box.writeSlot();
      REQUIRE(slot < used.size());
      REQUIRE(static_cast<int>(slot) != held);
      used[slot] = true;
      box.beginWrite().sharedSlot = static_cast<int>(slot);
      box.commit();
      if (n % 5 != 0) { // now and then the reader misses a tick, or two frames arrive at once
        const auto got = box.acquire();
        held = got.frame != nullptr ? got.frame->sharedSlot : held;
      }
    }
    CHECK(std::count(used.begin(), used.end(), true) >= 3);
  }
}

TEST_CASE("mailbox slack 1: nothing before the first commit", "[mailbox][slack]") {
  FrameMailbox box(1);
  const auto first = box.acquire();
  CHECK(first.frame == nullptr);
  CHECK_FALSE(first.fresh);
  CHECK(first.queued == 0);
}

TEST_CASE("mailbox slack 1: frames come out in order with one in reserve", "[mailbox][slack]") {
  FrameMailbox box(1);
  publish(box, 1);
  publish(box, 2);
  auto got = box.acquire();
  REQUIRE(got.frame != nullptr);
  CHECK(got.fresh);
  CHECK(got.frame->number == 1); // one frame behind the newest: that is the slack
  CHECK(got.queued == 1);
  CHECK(got.skipped == 0);

  publish(box, 3);
  got = box.acquire();
  CHECK(got.fresh);
  CHECK(got.frame->number == 2);
  CHECK(got.queued == 1);

  // The writer is late this tick: the reserve is shown instead of a repeat.
  got = box.acquire();
  CHECK(got.fresh);
  CHECK(got.frame->number == 3);
  CHECK(got.queued == 0);

  // Late again with nothing left: a repeat, exactly as in newest mode.
  got = box.acquire();
  REQUIRE(got.frame != nullptr);
  CHECK_FALSE(got.fresh);
  CHECK(got.frame->number == 3);
}

TEST_CASE("mailbox slack 1: a single late frame is absorbed and the reserve refills", "[mailbox][slack]") {
  // One frame per tick, with the writer missing tick 5 and catching up (two frames) at tick 6: the pattern of the
  // single-tick delays around CUE loads. Newest mode repeats once there; slack 1 must not.
  FrameMailbox newest;
  FrameMailbox slack(1);
  std::uint64_t next = 1;
  publish(newest, next);
  publish(slack, next);
  ++next;
  int repeatsNewest = 0;
  int repeatsSlack = 0;
  std::uint64_t lastSlack = 0;
  for (int tick = 1; tick <= 12; ++tick) {
    const int frames = tick == 5 ? 0 : (tick == 6 ? 2 : 1);
    for (int i = 0; i < frames; ++i) {
      publish(newest, next);
      publish(slack, next);
      ++next;
    }
    repeatsNewest += newest.acquire().fresh ? 0 : 1;
    const auto got = slack.acquire();
    repeatsSlack += got.fresh ? 0 : 1;
    REQUIRE(got.frame != nullptr);
    CHECK(got.frame->number == lastSlack + 1); // every frame shown, in order: no skip, no repeat
    lastSlack = got.frame->number;
  }
  CHECK(repeatsNewest == 1);
  CHECK(repeatsSlack == 0);
  // The catch-up rebuilt the reserve: one more frame is queued (13), then the queue is empty.
  const auto reserve = slack.acquire();
  CHECK(reserve.fresh);
  CHECK(reserve.frame->number == 13);
  CHECK(reserve.queued == 0);
  CHECK_FALSE(slack.acquire().fresh);
}

TEST_CASE("mailbox slack: one frame per tick builds no reserve unless it is requested", "[mailbox][slack]") {
  // Finding 6e: T20 in OBS had an empty reserve at 8 of 9 repeats. A deck's first frames arrive one per tick and leave
  // one per tick, so the first late frame repeated exactly as without slack.
  const auto repeatsWithLateFrameAt10 = [](int slack, bool request) {
    FrameMailbox box(slack);
    if (request) {
      box.requestReserve();
    }
    std::uint64_t next = 1;
    std::uint64_t last = 0;
    int repeats = 0;
    for (int tick = 1; tick <= 20; ++tick) {
      for (int i = 0; i < (tick == 10 ? 0 : (tick == 11 ? 2 : 1)); ++i) {
        publish(box, next++);
      }
      const auto got = box.acquire();
      if (tick > 5) { // visible from here
        repeats += got.fresh ? 0 : 1;
      }
      if (got.fresh) {
        if (slack > 0) { // newest mode replaces frame 10 with 11 by design
          CHECK(got.frame->number == last + 1); // nothing is skipped to build the reserve
        }
        last = got.frame->number;
      }
    }
    return repeats;
  };
  CHECK(repeatsWithLateFrameAt10(1, false) == 1); // the defect
  CHECK(repeatsWithLateFrameAt10(1, true) == 0);
  CHECK(repeatsWithLateFrameAt10(2, true) == 0);
  CHECK(repeatsWithLateFrameAt10(0, true) == 1); // newest mode ignores the request
}

TEST_CASE("mailbox slack: a reserve request keeps the held frame and ends by itself", "[mailbox][slack]") {
  FrameMailbox box(2);
  publish(box, 1);
  REQUIRE(box.acquire().frame->number == 1);
  box.requestReserve();
  for (std::uint64_t n = 2; n <= 3; ++n) {
    publish(box, n);
    const auto got = box.acquire();
    CHECK_FALSE(got.fresh);
    CHECK(got.frame->number == 1);
    CHECK(got.queued == n - 1);
  }
  publish(box, 4);
  const auto got = box.acquire();
  CHECK(got.fresh);
  CHECK(got.frame->number == 2);
  CHECK(got.queued == 2);
  // Satisfied: from now on the reserve may be used up.
  CHECK(box.acquire().fresh);
  CHECK(box.acquire().fresh);
  CHECK_FALSE(box.acquire().fresh);
}

TEST_CASE("mailbox slack: a burst is trimmed so the latency never exceeds the slack", "[mailbox][slack]") {
  for (int s = 1; s <= FrameMailbox::kMaxSlackFrames; ++s) {
    FrameMailbox box(s);
    // A full queue (slack + 2 frames) arrives at once, e.g. after the reader missed a tick.
    const auto frames = static_cast<std::uint64_t>(s) + 2;
    for (std::uint64_t n = 1; n <= frames; ++n) {
      publish(box, n);
    }
    const auto got = box.acquire();
    REQUIRE(got.frame != nullptr);
    CHECK(got.fresh);
    CHECK(got.frame->number == frames - static_cast<std::uint64_t>(s)); // `s` newer frames stay in reserve
    CHECK(got.queued == s);
    CHECK(got.skipped == 1);
    CHECK(box.droppedCount() == 0);
    for (int i = 0; i < s; ++i) {
      const auto next = box.acquire();
      CHECK(next.fresh);
      CHECK(next.frame->number == frames - static_cast<std::uint64_t>(s) + static_cast<std::uint64_t>(i) + 1);
    }
    CHECK_FALSE(box.acquire().fresh);
  }
}

TEST_CASE("mailbox slack: a reader that stops reading never blocks the writer", "[mailbox][slack]") {
  FrameMailbox box(1);
  publish(box, 1);
  const auto held = box.acquire();
  REQUIRE(held.frame != nullptr);
  CHECK(held.frame->number == 1);
  // The writer publishes far more than the queue holds while the reader keeps its frame.
  for (std::uint64_t n = 2; n <= 100; ++n) {
    publish(box, n);
    CHECK(held.frame->number == 1); // never overwritten while held
    CHECK(consistent(*held.frame));
  }
  CHECK(box.droppedCount() == 99 - 3); // the queue keeps the newest slack + 2 = 3
  const auto got = box.acquire();
  REQUIRE(got.frame != nullptr);
  CHECK(got.frame->number == 99); // newest minus the slack
  CHECK(got.queued == 1);
  CHECK(got.skipped == 1);
  CHECK(box.acquire().frame->number == 100);
  CHECK(box.publishedCount() == 100);
}

TEST_CASE("mailbox slack: contention, a fast writer against a slow reader, never a torn or reordered frame",
          "[mailbox][slack][race]") {
  for (int s = 1; s <= FrameMailbox::kMaxSlackFrames; ++s) {
    FrameMailbox box(s);
    constexpr std::uint64_t kFrames = 200000;
    std::atomic<bool> done{false};
    std::atomic<std::uint64_t> torn{0};
    std::atomic<std::uint64_t> backwards{0};
    std::atomic<std::uint64_t> seen{0};
    std::atomic<std::uint64_t> finalNumber{0};

    std::thread writer([&] {
      for (std::uint64_t n = 1; n <= kFrames; ++n) {
        fill(box.beginWrite(), n);
        box.commit();
      }
      done.store(true, std::memory_order_release);
    });
    std::thread reader([&] {
      std::uint64_t last = 0;
      std::uint64_t spin = 0;
      for (;;) {
        const bool finished = done.load(std::memory_order_acquire);
        const auto got = box.acquire();
        if (got.frame != nullptr) {
          if (!consistent(*got.frame)) {
            torn.fetch_add(1);
          }
          if (got.fresh ? got.frame->number <= last : got.frame->number != last) {
            backwards.fetch_add(1);
          }
          last = got.frame->number;
          if (got.fresh) {
            seen.fetch_add(1);
          }
          if ((++spin & 0x3f) == 0) {
            for (int i = 0; i < 2000; ++i) {
              if (!consistent(*got.frame)) {
                torn.fetch_add(1);
              }
            }
          }
        }
        if (finished) {
          break;
        }
      }
      // After the writer is done the queue drains, in order, to the last frame.
      for (int i = 0; i < 8; ++i) {
        const auto got = box.acquire();
        if (got.frame == nullptr) {
          backwards.fetch_add(1); // cannot happen after 200,000 commits; counted rather than asserted off the main thread
          break;
        }
        if (got.fresh && got.frame->number <= last) {
          backwards.fetch_add(1);
        }
        last = got.frame->number;
      }
      finalNumber.store(last);
    });
    writer.join();
    reader.join();
    CHECK(torn.load() == 0);
    CHECK(backwards.load() == 0);
    CHECK(seen.load() > 0);
    CHECK(finalNumber.load() == kFrames);
    CHECK(box.publishedCount() == kFrames);
  }
}

TEST_CASE("mailbox slack: lock-step writer and reader lose nothing (paced reproducer)", "[mailbox][slack][race]") {
  // Writer and reader on two threads, one frame per "tick" with the writer sometimes a tick late, handed over with a
  // spin flag so the test is deterministic. Every frame must be shown exactly once, in order.
  FrameMailbox box(1);
  constexpr int kTicks = 20000;
  std::atomic<int> tickDone{-1};
  std::atomic<int> written{-1}; // the last tick the writer has finished publishing for
  std::uint64_t repeats = 0;
  std::uint64_t outOfOrder = 0;
  std::thread writer([&] {
    std::uint64_t n = 0;
    fill(box.beginWrite(), ++n);
    box.commit();
    for (int tick = 0; tick < kTicks; ++tick) {
      // Every 50th tick the writer is late (publishes nothing), and makes it up on the next tick.
      const int frames = (tick % 50) == 10 ? 0 : ((tick % 50) == 11 ? 2 : 1);
      for (int i = 0; i < frames; ++i) {
        fill(box.beginWrite(), ++n);
        box.commit();
      }
      written.store(tick, std::memory_order_release);
      while (tickDone.load(std::memory_order_acquire) < tick) {
        std::this_thread::yield();
      }
    }
  });
  std::uint64_t last = 0;
  for (int tick = 0; tick < kTicks; ++tick) {
    while (written.load(std::memory_order_acquire) < tick) {
      std::this_thread::yield();
    }
    const auto got = box.acquire();
    if (!got.fresh) {
      ++repeats;
    } else if (got.frame->number != last + 1) {
      ++outOfOrder;
    }
    if (got.frame != nullptr) {
      last = got.frame->number;
    }
    tickDone.store(tick, std::memory_order_release);
  }
  writer.join();
  CHECK(repeats == 0);
  CHECK(outOfOrder == 0);
}

namespace {
/// One deck and one reader on a simulated clock (ms), 60 fps. The deck publishes the previous frame `publishAt` after
/// each tick (FramePublisher's holdNewest pipeline); the reader looks `readAt(tick)` after it. Returns the repeats.
template <typename ReadAt>
int simulatedRepeats(double publishAt, ReadAt&& readAt) {
  FrameMailbox box;
  int repeats = 0;
  std::uint64_t n = 0;
  for (int tick = 0; tick < 1000; ++tick) {
    const double read = readAt(tick);
    const auto publish = [&] {
      fill(box.beginWrite(), ++n);
      box.commit();
    };
    if (publishAt <= read) {
      publish();
    }
    const auto got = box.acquire();
    if (tick > 1 && !got.fresh) {
      ++repeats;
    }
    if (publishAt > read) {
      publish();
    }
  }
  return repeats;
}
} // namespace

TEST_CASE("reading the mailbox in video_render races the publish; reading it before the tick does not",
          "[mailbox][race]") {
  // Finding 5a: the deck publishes about 1 ms after its tick, and video_render reaches the mailbox 0.1 to 1.5 ms after
  // it, depending on what else OBS drew first. Each late read costs a repeat on the following tick.
  const auto inRender = [](int tick) { return tick % 100 == 50 ? 1.5 : 0.1; };
  CHECK(simulatedRepeats(1.0, inRender) == 10);
  // Taken before the decks are woken, the read is always ahead of the publish, whatever the publish time does.
  const auto beforeTick = [](int) { return 0.0; };
  for (const double publishAt : {0.2, 1.0, 8.0, 15.0}) {
    CHECK(simulatedRepeats(publishAt, beforeTick) == 0);
  }
}
