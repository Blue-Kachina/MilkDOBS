// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine/src/GlFrameTarget.cpp.

#include "milkdobs/engine/FramePublisher.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#include "Platform.h"

namespace milkdobs::engine {

FrameTarget::FrameTarget(const GlApi& gl, int width, int height)
    : gl_(gl), width_(std::max(width, 1)), height_(std::max(height, 1)) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  texture_ = texture;
  glBindTexture(GL_TEXTURE_2D, texture_);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, glc::kClampToEdge);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, glc::kClampToEdge);
  glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(glc::kRgba8), width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE,
               nullptr);
  glBindTexture(GL_TEXTURE_2D, 0);

  GLuint framebuffer = 0;
  gl_.genFramebuffers(1, &framebuffer);
  framebuffer_ = framebuffer;
  gl_.bindFramebuffer(glc::kFramebuffer, framebuffer_);
  gl_.framebufferTexture2D(glc::kFramebuffer, glc::kColorAttachment0, GL_TEXTURE_2D, texture_, 0);
  valid_ = gl_.checkFramebufferStatus(glc::kFramebuffer) == glc::kFramebufferComplete;
  glClearColor(0.0F, 0.0F, 0.0F, 1.0F);
  glClear(GL_COLOR_BUFFER_BIT);
  gl_.bindFramebuffer(glc::kFramebuffer, 0);
}

FrameTarget::~FrameTarget() {
  GLuint framebuffer = framebuffer_;
  gl_.deleteFramebuffers(1, &framebuffer);
  GLuint texture = texture_;
  glDeleteTextures(1, &texture);
}

void FrameTarget::readPixelsBlocking(std::vector<std::uint8_t>& rgba) const {
  rgba.resize(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4);
  gl_.bindFramebuffer(glc::kReadFramebuffer, framebuffer_);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  gl_.bindFramebuffer(glc::kReadFramebuffer, 0);
}

FramePublisher::FramePublisher(const GlApi& gl, core::FrameMailbox& mailbox, int width, int height, bool gpuTimestamps)
    : gl_(gl), mailbox_(mailbox), target_(gl, width, height), timestamps_(gpuTimestamps) {
  const auto bytes = static_cast<GLsizeiptr_>(target_.width()) * target_.height() * 4;
  ok_ = target_.valid();
  for (auto& slot : slots_) {
    GLuint pbo = 0;
    gl_.genBuffers(1, &pbo);
    slot.pbo = pbo;
    if (timestamps_) {
      gl_.genQueries(2, slot.queries);
    }
    gl_.bindBuffer(glc::kPixelPackBuffer, pbo);
    gl_.bufferData(glc::kPixelPackBuffer, bytes, nullptr, glc::kStreamRead);
  }
  gl_.bindBuffer(glc::kPixelPackBuffer, 0);
}

FramePublisher::~FramePublisher() {
  for (auto& slot : slots_) {
    if (slot.sync != nullptr) {
      gl_.deleteSync(slot.sync);
    }
    GLuint pbo = slot.pbo;
    gl_.deleteBuffers(1, &pbo);
    if (timestamps_) {
      gl_.deleteQueries(2, slot.queries);
    }
  }
}

void FramePublisher::beginFrame() {
  // Reuse the oldest slot. If it was never published its frame is dropped: the deck never waits.
  Slot* slot = &slots_[0];
  for (auto& candidate : slots_) {
    if (candidate.order < slot->order) {
      slot = &candidate;
    }
  }
  if (slot->sync != nullptr) {
    gl_.deleteSync(slot->sync);
    slot->sync = nullptr;
    if (slot->order > publishedOrder_) {
      ++droppedInFlight_;
    }
  }
  if (timestamps_) {
    gl_.queryCounter(slot->queries[0], glc::kTimestamp);
  }
  pending_ = slot;
}

void FramePublisher::submit(std::uint64_t frameNumber, std::int64_t videoTimeNs) {
  Slot* slot = pending_;
  slot->shared = shared_;
  if (shared_) {
    std::string reason;
    if (!interop_->capture(target_, indexOf(*slot), reason)) {
      abandonInterop(reason);
      slot->shared = false; // this frame can still be read back
    }
  }
  if (!slot->shared) {
    gl_.bindFramebuffer(glc::kReadFramebuffer, target_.framebuffer());
    gl_.bindBuffer(glc::kPixelPackBuffer, slot->pbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, target_.width(), target_.height(), GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gl_.bindBuffer(glc::kPixelPackBuffer, 0);
    gl_.bindFramebuffer(glc::kReadFramebuffer, 0);
  }
  if (timestamps_) {
    gl_.queryCounter(slot->queries[1], glc::kTimestamp);
  }
  slot->submitNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  slot->sync = gl_.fenceSync(glc::kSyncGpuCommandsComplete, 0);
  slot->frameNumber = frameNumber;
  slot->videoTimeNs = videoTimeNs;
  slot->order = ++submitted_;
}

bool FramePublisher::waitForNewest(std::uint64_t timeoutNs) {
  Slot* newest = nullptr;
  for (auto& slot : slots_) {
    if (slot.sync != nullptr && (newest == nullptr || slot.order > newest->order)) {
      newest = &slot;
    }
  }
  if (newest == nullptr) {
    return true; // nothing in flight
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeoutNs);
  bool done = false;
  while (!done) {
    // Short timed waits, so a driver that sleeps its whole timeout costs at most 20 ms of overshoot.
    const GLenum result = gl_.clientWaitSync(newest->sync, glc::kSyncFlushCommandsBit, 20'000'000);
    done = result == glc::kAlreadySignaled || result == glc::kConditionSatisfied;
    if (!done && (result == glc::kWaitFailed || std::chrono::steady_clock::now() >= deadline)) {
      break;
    }
  }
  if (done) {
    (void)poll(0);
  }
  return done;
}

bool FramePublisher::signalled(const Slot& slot, std::uint64_t waitNs) {
  // Timeout 0 only: a timed glClientWaitSync can sleep for its whole timeout in the driver even when the
  // GPU finished at once (measured, docs/04 M2 notes). The newest frame is spun on instead, bounded by waitNs.
  GLenum result = gl_.clientWaitSync(slot.sync, glc::kSyncFlushCommandsBit, 0);
  if (slot.order == submitted_ && waitNs > 0 && result == glc::kTimeoutExpired) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(waitNs);
    do {
      spinPause();
      result = gl_.clientWaitSync(slot.sync, 0, 0);
    } while (result == glc::kTimeoutExpired && std::chrono::steady_clock::now() < deadline);
  }
  return result == glc::kAlreadySignaled || result == glc::kConditionSatisfied;
}

int FramePublisher::poll(std::uint64_t waitNs, bool holdNewest) {
  if (mailbox_.slackFrames() > 0) {
    // Slack mode: publish every finished frame, oldest first. A frame that finished late then still reaches the
    // reader's queue next to the following one, which is what refills the reserve after a late tick.
    // The fences are all checked BEFORE any copy, as in newest mode. Re-checking after each 8 MB copy let the frame
    // submitted a moment ago finish during the copy and go out in the same call (measured: publishes alternated
    // 2,0,2,0 per iteration), which made the frame age flip between 1 and 2 ticks and halved the usable reserve.
    // One context's fences signal in submit order, so the first unsignalled one ends the scan.
    std::array<Slot*, kSlots> pending{};
    std::size_t count = 0;
    for (auto& slot : slots_) {
      if (slot.sync == nullptr || slot.order <= publishedOrder_) {
        continue;
      }
      std::size_t at = count++; // kept in submit order; GCC 13 calls std::sort on so few an array-bounds error
      for (; at > 0 && pending[at - 1]->order > slot.order; --at) {
        pending[at] = pending[at - 1];
      }
      pending[at] = &slot;
    }
    std::size_t ready = 0;
    while (ready < count && signalled(*pending[ready], waitNs)) {
      ++ready;
    }
    int published = 0;
    for (std::size_t i = 0; i < ready; ++i) {
      published += publish(*pending[i]);
    }
    return published;
  }
  // Newest mode: find the newest slot whose fence has signalled; older signalled ones are dropped (never shown anyway).
  Slot* best = nullptr;
  for (auto& slot : slots_) {
    if (slot.sync == nullptr || slot.order <= publishedOrder_) {
      continue;
    }
    if (holdNewest && slot.order == submitted_) {
      continue; // this iteration's own frame goes out in the next one (deterministic age 2)
    }
    if (signalled(slot, waitNs)) {
      if (best == nullptr || slot.order > best->order) {
        best = &slot;
      }
    }
  }
  if (best == nullptr) {
    return 0;
  }
  return publish(*best);
}

bool FramePublisher::hasRoom(int maxInFlight) {
  if (maxInFlight <= 0 || inFlight() < maxInFlight) {
    return true;
  }
  (void)poll();
  return inFlight() < maxInFlight;
}

double FramePublisher::gpuSpanMs(const Slot& slot) const {
  if (!timestamps_) {
    return -1.0;
  }
  std::uint64_t begin = 0;
  std::uint64_t end = 0;
  gl_.getQueryObjectui64v(slot.queries[0], glc::kQueryResult, &begin);
  gl_.getQueryObjectui64v(slot.queries[1], glc::kQueryResult, &end);
  if (begin == 0 && end == 0) {
    return -1.0; // no GPU clock: Apple's OpenGL accepts the queries and answers 0. "Not measured", never "took no time".
  }
  return end >= begin ? static_cast<double>(end - begin) * 1e-6 : -1.0;
}

int FramePublisher::publish(Slot& chosen) {
  Slot* best = &chosen;
  const auto nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  lastGpuMs_ = gpuSpanMs(*best);
  lastSubmitToPublishMs_ = static_cast<double>(nowNs - best->submitNs) * 1e-6;
  // Fences of one context signal in submit order, so every older slot is finished too, published or not.
  for (const auto& slot : slots_) {
    if (slot.sync != nullptr && slot.order <= best->order) {
      const double ms = &slot == best ? lastGpuMs_ : gpuSpanMs(slot);
      if (ms > slowest_.ms) {
        slowest_ = GpuSpan{ms, slot.submitNs, nowNs};
      }
    }
  }
  const int published = best->shared ? publishShared(*best) : publishReadback(*best);
  publishedOrder_ = best->order;
  for (auto& slot : slots_) {
    if (slot.sync != nullptr && slot.order <= publishedOrder_) {
      gl_.deleteSync(slot.sync);
      slot.sync = nullptr;
    }
  }
  return published;
}

int FramePublisher::publishReadback(const Slot& slot) {
  const auto bytes = static_cast<GLsizeiptr_>(target_.width()) * target_.height() * 4;
  gl_.bindBuffer(glc::kPixelPackBuffer, slot.pbo);
  const void* mapped = gl_.mapBufferRange(glc::kPixelPackBuffer, 0, bytes, glc::kMapReadBit);
  int published = 0;
  if (mapped != nullptr) {
    core::MailboxFrame& frame = mailbox_.beginWrite();
    frame.rgba.resize(static_cast<std::size_t>(bytes));
    std::memcpy(frame.rgba.data(), mapped, static_cast<std::size_t>(bytes));
    frame.width = target_.width();
    frame.height = target_.height();
    frame.number = slot.frameNumber;
    frame.videoTimeNs = slot.videoTimeNs;
    frame.sharedSlot = -1;
    mailbox_.commit();
    published = 1;
    gl_.unmapBuffer(glc::kPixelPackBuffer);
  }
  gl_.bindBuffer(glc::kPixelPackBuffer, 0);
  return published;
}

int FramePublisher::publishShared(const Slot& slot) {
  if (!shared_) {
    return 0; // captured before the fallback: the picture is not in the PBO
  }
  // The mailbox gives this thread a slot that OBS neither holds nor will read before commit().
  core::MailboxFrame& frame = mailbox_.beginWrite();
  const std::size_t to = mailbox_.writeSlot();
  std::string reason;
  switch (interop_->publish(indexOf(slot), to, reason)) {
  case InteropPublisher::Result::Published:
    break;
  case InteropPublisher::Result::Busy:
    ++sharedBusy_;
    if (++busyInARow_ >= kMaxBusyInARow) {
      abandonInterop("the shared texture stayed locked");
    }
    return 0;
  case InteropPublisher::Result::Failed:
    abandonInterop(reason);
    return 0;
  }
  busyInARow_ = 0;
  frame.width = target_.width();
  frame.height = target_.height();
  frame.number = slot.frameNumber;
  frame.videoTimeNs = slot.videoTimeNs;
  frame.sharedSlot = static_cast<int>(to);
  mailbox_.commit();
  return 1;
}

void FramePublisher::abandonInterop(const std::string& reason) {
  if (shared_) {
    shared_ = false;
    interopFailure_ = reason;
  }
}

} // namespace milkdobs::engine
