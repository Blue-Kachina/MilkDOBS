// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine GlFrameTarget (render target) and its readback path; the PBO ring and
// fences are new: MilkDAWp2 called glFinish every frame (docs/04 section 6).

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "milkdobs/core/FrameMailbox.h"
#include "milkdobs/engine/GlApi.h"
#include "milkdobs/engine/InteropPublisher.h"

namespace milkdobs::engine {

/// A colour texture plus FBO. Deck GL thread only (FBOs are never shared across contexts, docs/02).
class FrameTarget {
public:
  FrameTarget(const GlApi& gl, int width, int height);
  ~FrameTarget();
  FrameTarget(const FrameTarget&) = delete;
  FrameTarget& operator=(const FrameTarget&) = delete;

  [[nodiscard]] bool valid() const noexcept { return valid_; }
  [[nodiscard]] std::uint32_t framebuffer() const noexcept { return framebuffer_; }
  [[nodiscard]] std::uint32_t texture() const noexcept { return texture_; }
  [[nodiscard]] int width() const noexcept { return width_; }
  [[nodiscard]] int height() const noexcept { return height_; }

  /// Blocking readback for tests and golden images: never used in the steady-state frame.
  void readPixelsBlocking(std::vector<std::uint8_t>& rgba) const;

private:
  const GlApi& gl_;
  std::uint32_t texture_ = 0;
  std::uint32_t framebuffer_ = 0;
  int width_ = 0;
  int height_ = 0;
  bool valid_ = false;
};

/// Readback with a PBO ring and fences, no glFinish (docs/04 section 6). Deck GL thread only.
///
/// submit() starts an asynchronous copy of the target into the next PBO and fences it. poll() maps every
/// PBO whose fence has already signalled (timeout 0, so it never waits) and publishes the newest into the
/// mailbox. A frame therefore reaches OBS one frame later, and if the deck falls behind, older frames are
/// dropped instead of the deck blocking. If the mailbox is in slack mode (FrameMailbox::slackFrames() > 0), poll()
/// instead publishes every signalled frame, oldest first, so a late frame still reaches the reader's queue.
class FramePublisher {
public:
  /// `gpuTimestamps` false issues no GL_TIMESTAMP queries at all (diagnostics: isolates their cost); lastGpuMs()
  /// then stays negative. Default on, as before.
  FramePublisher(const GlApi& gl, core::FrameMailbox& mailbox, int width, int height, bool gpuTimestamps = true);
  ~FramePublisher();
  FramePublisher(const FramePublisher&) = delete;
  FramePublisher& operator=(const FramePublisher&) = delete;

  [[nodiscard]] bool valid() const noexcept { return target_.valid() && ok_; }
  [[nodiscard]] FrameTarget& target() noexcept { return target_; }
  [[nodiscard]] bool gpuTimestamps() const noexcept { return timestamps_; }

  /// Zero-copy delivery (docs/09 Path W): from now on frames go to OBS through `interop`'s shared textures, with the
  /// same timing as by readback. `interop` needs one shared texture for each slot of the mailbox. If it fails later,
  /// this publisher goes back to readback by itself; the frames in flight at that moment are lost.
  void useInterop(std::unique_ptr<InteropPublisher> interop) noexcept {
    interop_ = std::move(interop);
    shared_ = interop_ != nullptr;
  }
  [[nodiscard]] bool shared() const noexcept { return shared_; }
  /// Goes back to readback for good. Does nothing if frames are read back already.
  void abandonInterop(const std::string& reason);
  /// Why frames are read back after useInterop(); "" if they are not.
  [[nodiscard]] const std::string& interopFailure() const noexcept { return interopFailure_; }
  /// Frames dropped because somebody held the shared texture's mutex. Never happens in normal use.
  [[nodiscard]] std::uint64_t sharedBusy() const noexcept { return sharedBusy_; }
  /// This many of those in a row, and the publisher goes back to readback.
  static constexpr int kMaxBusyInARow = 8;

  /// Call just before projectM renders: picks the slot for this frame and stamps the GPU timeline.
  void beginFrame();
  void submit(std::uint64_t frameNumber, std::int64_t videoTimeNs);
  /// Returns how many frames were published by this call (newest mode: 0 or 1, older ready ones are dropped; slack
  /// mode: every ready frame, so up to the number in flight).
  /// `waitNs` bounds how long to wait, on this deck thread only, for the newest frame's fence: with a few
  /// milliseconds the frame reaches OBS one tick earlier. 0 never waits.
  /// `holdNewest` (newest mode only; slack mode ignores it) leaves the frame submitted last out of this call: it
  /// can only go out in a LATER poll. The deck passes it from its render iteration so that every frame is published
  /// one iteration after its own, however short that iteration was. Without it, an iteration that ran long (a few ms
  /// of CPU) found its own frame already signalled and published it at once; the next iteration then had nothing
  /// new, and OBS showed one frame twice (finding 4f, 21 Dec 2026). Parked and throttled decks call without it.
  int poll(std::uint64_t waitNs = 0, bool holdNewest = false);

  /// Blocks this (deck) thread until the newest submitted frame's fence has signalled, or `timeoutNs` passed,
  /// then publishes it. For PREPARING only: it makes "READY" mean the GPU has run the warm-up frames, i.e. the
  /// driver's deferred shader compile is done. Never call it from a deck that is visible.
  [[nodiscard]] bool waitForNewest(std::uint64_t timeoutNs);

  /// Of the frame most recently published by poll(): its GPU span (first stamp to after the readback copy) and the
  /// wall time from submit to publish. Both negative until a frame has been published; the GPU span is always
  /// negative when the publisher was made without GPU timestamps, or the driver has no GPU clock (macOS).
  [[nodiscard]] double lastGpuMs() const noexcept { return lastGpuMs_; }
  [[nodiscard]] double lastSubmitToPublishMs() const noexcept { return lastSubmitToPublishMs_; }

  /// The largest GPU span among ALL frames retired since the last call, with when that frame was submitted and seen
  /// finished (steady clock). lastGpuMs() only knows the frame published last: a late frame that was replaced by the
  /// next one, or that finished on a throttled tick, went unrecorded (finding 6e). ms < 0: none, or no timestamps.
  struct GpuSpan {
    double ms = -1.0;
    std::int64_t submitNs = 0;
    std::int64_t retiredNs = 0;
  };
  [[nodiscard]] GpuSpan takeSlowestRetired() noexcept {
    const GpuSpan span = slowest_;
    slowest_ = {};
    return span;
  }

  /// Frames submitted whose fence has not been seen signalled. A deck must not queue more GPU work than it has
  /// retired: with a preset that needs more GPU time than a tick, the backlog grows without bound and delays every
  /// other context on the GPU (M2 finding).
  [[nodiscard]] int inFlight() const noexcept {
    int n = 0;
    for (const auto& slot : slots_) {
      n += slot.sync != nullptr ? 1 : 0;
    }
    return n;
  }

  /// Whether the deck may submit another frame with at most `maxInFlight` unfinished ones (0: no limit). At the limit it
  /// polls first, because inFlight() counts frames nobody has looked at since they finished: without that, a frame that
  /// was one tick late cost the deck the next video time too, and with it the delivery reserve (T80, 22 Dec 2026).
  [[nodiscard]] bool hasRoom(int maxInFlight);

  [[nodiscard]] std::uint64_t droppedInFlight() const noexcept { return droppedInFlight_; }

private:
  struct Slot {
    std::uint32_t pbo = 0;
    GLsync_ sync = nullptr;
    std::uint64_t frameNumber = 0;
    std::int64_t videoTimeNs = 0;
    std::uint64_t order = 0; // submit order; 0 = empty
    std::uint32_t queries[2] = {0, 0}; // GL_TIMESTAMP before the render and after the readback copy
    std::int64_t submitNs = 0;         // steady clock when submitted
    bool shared = false;               // captured by interop_, not in the PBO
  };
  static constexpr std::size_t kSlots = 3;
  static_assert(kSlots == InteropPublisher::kCaptures);

  /// The GPU span of a slot whose fence has signalled (its queries are then ready, so reading them does not wait).
  [[nodiscard]] double gpuSpanMs(const Slot& slot) const;
  [[nodiscard]] bool signalled(const Slot& slot, std::uint64_t waitNs);
  /// Puts the slot's picture in the mailbox and retires every slot up to it. Returns 1, or 0 if that failed.
  int publish(Slot& chosen);
  [[nodiscard]] int publishReadback(const Slot& slot);
  [[nodiscard]] int publishShared(const Slot& slot);
  [[nodiscard]] std::size_t indexOf(const Slot& slot) const noexcept { return static_cast<std::size_t>(&slot - slots_.data()); }

  const GlApi& gl_;
  core::FrameMailbox& mailbox_;
  FrameTarget target_;
  std::array<Slot, kSlots> slots_{};
  std::uint64_t submitted_ = 0;
  std::uint64_t publishedOrder_ = 0;
  std::uint64_t droppedInFlight_ = 0;
  bool ok_ = false;
  bool timestamps_ = true;
  Slot* pending_ = nullptr;
  double lastGpuMs_ = -1.0;
  GpuSpan slowest_;
  double lastSubmitToPublishMs_ = -1.0;
  std::unique_ptr<InteropPublisher> interop_; // kept after a failure: freeing it could stall the visible deck
  bool shared_ = false;
  int busyInARow_ = 0;
  std::uint64_t sharedBusy_ = 0;
  std::string interopFailure_;
};

} // namespace milkdobs::engine
