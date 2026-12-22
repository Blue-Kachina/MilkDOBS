// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace milkdobs::core {

/// One decoded frame as a deck publishes it (docs/02 "Data flow", readback path).
struct MailboxFrame {
  std::vector<std::uint8_t> rgba; // tightly packed RGBA8, bottom row first (glReadPixels order)
  int width = 0;
  int height = 0;
  std::uint64_t number = 0;       // the deck's own frame counter
  std::int64_t videoTimeNs = 0;   // OBS video time V the frame was rendered for
  int sharedSlot = -1;            // zero-copy (docs/09 Path W): the shared texture that holds the picture; -1: `rgba` does
};

/// The frame mailbox between exactly one writer (the deck thread) and exactly one reader (OBS's graphics thread).
///
/// Two delivery modes, chosen once at construction:
///
/// **Newest (slack 0, the default): a wait-free triple buffer.** The reader always gets the newest published frame;
/// intermediate frames are overwritten. There is no lock and no loop on either side.
///
/// **Slack (1 or 2 extra frames, opt-in): a short in-order queue.** The reader shows the oldest queued frame and keeps
/// up to `slackFrames` newer ones in reserve, so a frame that reaches the mailbox up to `slackFrames` ticks late is
/// absorbed instead of showing as a repeat (M2 finding 3e: single-tick delays around CUE loads). It costs exactly
/// `slackFrames` frames of latency (16.7 ms per frame at 60 fps). Rules:
/// - the reader takes one frame per acquire(); if more than slackFrames + 1 are queued it skips the oldest ones, so
///   the latency never grows past the slack (a frame skip, never a repeat);
/// - if the queue is empty it returns the frame it already holds, fresh == false (a repeat, as in newest mode);
/// - one frame in and one out per tick never builds a reserve, so without requestReserve() the first late frame still
///   repeats (finding 6e). Call it when a deck starts to render, before anybody sees it;
/// - the writer never waits: when the queue is full (the reader stopped reading) it drops the oldest queued frame.
/// Both sides change one 64-bit state word with compare-exchange. That is lock-free, not wait-free: a side retries
/// only when the other side changed the word in between, i.e. at most once per writer commit; there is no waiting,
/// no lock and no allocation on the reader side.
///
/// In both modes:
/// - the reader owns its frame until its next acquire(), so it can upload from it for as long as it likes; the
///   writer never touches a frame the reader holds, or one that is published and not yet passed over;
/// - nothing allocates except that the writer's own vector may grow when the frame size grows.
class FrameMailbox {
public:
  /// The most slack frames supported (2 means a 3-deep delivery queue).
  static constexpr int kMaxSlackFrames = 2;

  FrameMailbox() noexcept = default;
  /// `slackFrames` 0 is newest mode; 1..kMaxSlackFrames is slack mode. Out-of-range values are clamped.
  explicit FrameMailbox(int slackFrames) noexcept
      : slack_(slackFrames < 0 ? 0 : (slackFrames > kMaxSlackFrames ? kMaxSlackFrames : slackFrames)) {}
  FrameMailbox(const FrameMailbox&) = delete;
  FrameMailbox& operator=(const FrameMailbox&) = delete;

  /// 0 in newest mode. Constant for the mailbox's lifetime (any thread).
  [[nodiscard]] int slackFrames() const noexcept { return slack_; }

  /// Slack mode: the reader's next acquire() calls keep returning the frame it holds (fresh == false) until the full
  /// reserve is queued behind the next one. For a deck that is not visible yet. Any thread; nothing in newest mode.
  void requestReserve() noexcept { reserveWanted_.store(slack_ != 0, std::memory_order_release); }

  /// How many slots a mailbox with this much slack has. Zero-copy delivery gives each one a shared texture, so the rules
  /// above also say who may touch that texture.
  [[nodiscard]] static constexpr std::size_t slotCountFor(int slackFrames) noexcept {
    return slackFrames <= 0 ? 3 : static_cast<std::size_t>(slackFrames > kMaxSlackFrames ? kMaxSlackFrames : slackFrames) + 4;
  }

  // ---- writer thread only ----

  /// The index (below slotCountFor()) of the slot beginWrite() returns.
  [[nodiscard]] std::size_t writeSlot() const noexcept { return writeIndex_; }

  /// The slot to fill. Valid until commit(). Its previous contents are stale.
  [[nodiscard]] MailboxFrame& beginWrite() noexcept { return slots_[writeIndex_]; }

  /// Publishes what beginWrite() returned and takes a new private slot.
  void commit() noexcept {
    if (slack_ == 0) {
      const std::uint8_t previous = exchange_.exchange(static_cast<std::uint8_t>(writeIndex_ | kFresh),
                                                       std::memory_order_acq_rel);
      writeIndex_ = previous & kIndexMask;
    } else {
      commitQueued();
    }
    published_.fetch_add(1, std::memory_order_release);
  }

  // ---- reader thread only ----

  struct Acquired {
    const MailboxFrame* frame = nullptr; // null until the first frame has been published
    bool fresh = false;                  // true if this call moved to a newer frame
    std::uint8_t queued = 0;             // slack mode: frames left in reserve after this call (0 in newest mode)
    std::uint8_t skipped = 0;            // slack mode: queued frames this call passed over to bound the latency
  };

  /// Newest mode: the newest frame. Slack mode: the next frame in order (see the class comment). If there is
  /// nothing new, returns the same frame with fresh == false (the caller redraws it and counts a repeat).
  [[nodiscard]] Acquired acquire() noexcept {
    if (slack_ != 0) {
      return acquireQueued();
    }
    if ((exchange_.load(std::memory_order_acquire) & kFresh) != 0) {
      const std::uint8_t previous = exchange_.exchange(static_cast<std::uint8_t>(readIndex_),
                                                       std::memory_order_acq_rel);
      readIndex_ = previous & kIndexMask;
      haveFrame_ = true;
      return {&slots_[readIndex_], true, 0, 0};
    }
    return {haveFrame_ ? &slots_[readIndex_] : nullptr, false, 0, 0};
  }

  /// Frames published so far (any thread; for statistics).
  [[nodiscard]] std::uint64_t publishedCount() const noexcept { return published_.load(std::memory_order_acquire); }
  /// Slack mode: queued frames the writer dropped because the queue was full (any thread; for statistics).
  [[nodiscard]] std::uint64_t droppedCount() const noexcept { return dropped_.load(std::memory_order_relaxed); }

private:
  // ---- newest mode (triple buffer): slots 0..2 ----
  static constexpr std::uint8_t kFresh = 0x80;
  static constexpr std::uint8_t kIndexMask = 0x03;

  // ---- slack mode: state word = count (bits 0-3) | held slot (bits 4-7) | queued slots, oldest first (4 bits each,
  // from bit 8). The queue holds at most slack + 2 frames; slack + 4 slots leave the writer a free one after a push.
  static constexpr std::size_t kSlots = static_cast<std::size_t>(kMaxSlackFrames) + 4;
  static constexpr std::uint64_t kNone = 0xF;

  static constexpr unsigned countOf(std::uint64_t s) noexcept { return static_cast<unsigned>(s & 0xF); }
  static constexpr std::uint64_t heldOf(std::uint64_t s) noexcept { return (s >> 4) & 0xF; }
  static constexpr std::uint64_t entryOf(std::uint64_t s, unsigned i) noexcept { return (s >> (8 + 4 * i)) & 0xF; }
  static constexpr std::uint64_t make(unsigned count, std::uint64_t held, std::uint64_t entries) noexcept {
    return static_cast<std::uint64_t>(count) | (held << 4) | (entries << 8);
  }
  [[nodiscard]] unsigned capacity() const noexcept { return static_cast<unsigned>(slack_) + 2; }
  [[nodiscard]] std::size_t slotCount() const noexcept { return static_cast<std::size_t>(slack_) + 4; }

  void commitQueued() noexcept {
    std::uint64_t s = state_.load(std::memory_order_acquire);
    for (;;) {
      const unsigned count = countOf(s);
      std::uint64_t entries = (s >> 8) | (static_cast<std::uint64_t>(writeIndex_) << (4 * count));
      unsigned newCount = count + 1;
      std::size_t next = 0;
      bool drop = false;
      if (newCount > capacity()) {
        // Queue full (the reader is not reading): drop the oldest queued frame and reuse its slot.
        next = static_cast<std::size_t>(entries & 0xF);
        entries >>= 4;
        newCount -= 1;
        drop = true;
      } else {
        // A free slot: not held by the reader, not queued, not the one just pushed. One always exists.
        std::uint32_t used = 1U << writeIndex_;
        if (heldOf(s) != kNone) {
          used |= 1U << heldOf(s);
        }
        for (unsigned i = 0; i < count; ++i) {
          used |= 1U << entryOf(s, i);
        }
        while (next < slotCount() && (used & (1U << next)) != 0) {
          ++next;
        }
      }
      const std::uint64_t desired = make(newCount, heldOf(s), entries);
      if (state_.compare_exchange_weak(s, desired, std::memory_order_acq_rel, std::memory_order_acquire)) {
        writeIndex_ = next;
        if (drop) {
          dropped_.fetch_add(1, std::memory_order_relaxed);
        }
        return;
      }
    }
  }

  [[nodiscard]] Acquired acquireQueued() noexcept {
    std::uint64_t s = state_.load(std::memory_order_acquire);
    for (;;) {
      const unsigned count = countOf(s);
      if (count == 0) {
        const std::uint64_t held = heldOf(s);
        return {held != kNone ? &slots_[held] : nullptr, false, 0, 0};
      }
      const auto slack = static_cast<unsigned>(slack_);
      if (reserveWanted_.load(std::memory_order_acquire)) {
        if (count <= slack) {
          const std::uint64_t held = heldOf(s);
          return {held != kNone ? &slots_[held] : nullptr, false, static_cast<std::uint8_t>(count), 0};
        }
        reserveWanted_.store(false, std::memory_order_relaxed);
      }
      // Take one frame; if more than slack + 1 are queued, pass over the oldest so slack frames stay in reserve.
      const unsigned take = count > slack + 1 ? count - slack : 1;
      const std::uint64_t held = entryOf(s, take - 1);
      const std::uint64_t desired = make(count - take, held, (s >> 8) >> (4 * take));
      if (state_.compare_exchange_weak(s, desired, std::memory_order_acq_rel, std::memory_order_acquire)) {
        return {&slots_[held], true, static_cast<std::uint8_t>(count - take), static_cast<std::uint8_t>(take - 1)};
      }
    }
  }

  int slack_ = 0;
  std::array<MailboxFrame, kSlots> slots_;
  std::atomic<std::uint8_t> exchange_{1};  // newest mode: middle slot index | kFresh flag
  std::atomic<std::uint64_t> state_{make(0, kNone, 0)}; // slack mode
  std::atomic<std::uint64_t> published_{0};
  std::atomic<bool> reserveWanted_{false};
  std::atomic<std::uint64_t> dropped_{0};
  std::size_t writeIndex_ = 0;  // writer's private slot
  std::size_t readIndex_ = 2;   // newest mode: reader's private slot
  bool haveFrame_ = false;      // newest mode, reader-only
};

} // namespace milkdobs::core
