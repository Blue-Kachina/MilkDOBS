// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// FramePublisher with and without the per-frame GPU timestamp queries (M2 diagnostic switch, mdo-bench
// --no-gpu-timestamps). Needs a GL 3.3 context; no projectM.

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <string>

#include "milkdobs/core/FrameMailbox.h"
#include "milkdobs/engine/Deck.h"
#include "milkdobs/engine/FramePublisher.h"
#include "milkdobs/engine/GlContext.h"

using namespace milkdobs;
using namespace milkdobs::engine;

namespace {

struct GlFixture {
  std::unique_ptr<GlContext> root;
  std::unique_ptr<GlContext> context;
  std::string error;

  GlFixture() {
    root = GlContext::createRoot(error);
    if (root) {
      context = GlContext::createShared(*root, error);
    }
    if (context && !context->makeCurrent()) {
      error = "shared context could not be made current";
      context.reset();
    }
  }
  ~GlFixture() {
    if (context) {
      context->doneCurrent();
    }
  }
  GlFixture(const GlFixture&) = delete;
  GlFixture& operator=(const GlFixture&) = delete;
};

void drainGlErrors() {
  for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {
  }
}

// Renders `frames` cleared frames through the publisher and waits for the newest one on this thread.
bool renderFrames(const GlApi& gl, FramePublisher& publisher, int frames) {
  for (int i = 1; i <= frames; ++i) {
    publisher.beginFrame();
    gl.bindFramebuffer(glc::kFramebuffer, publisher.target().framebuffer());
    glClearColor(static_cast<float>(i) / static_cast<float>(frames), 0.25F, 0.5F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);
    gl.bindFramebuffer(glc::kFramebuffer, 0);
    publisher.submit(static_cast<std::uint64_t>(i), static_cast<std::int64_t>(i) * 16'666'667);
    (void)publisher.poll(0);
  }
  return publisher.waitForNewest(5'000'000'000ULL);
}

} // namespace

TEST_CASE("Deck config keeps the GPU timestamp queries on by default", "[engine][deck]") {
  const Deck::Config config;
  CHECK(config.gpuTimestamps);
  CHECK(config.maxFramesInFlight == 2);
  CHECK(config.deliverySlackFrames == 0); // delivery slack is opt-in: no added latency by default
}

namespace {

// Submits `count` cleared frames numbered from `first` without polling, then waits for the GPU (test only).
void submitFrames(const GlApi& gl, FramePublisher& publisher, std::uint64_t first, int count) {
  for (int i = 0; i < count; ++i) {
    publisher.beginFrame();
    gl.bindFramebuffer(glc::kFramebuffer, publisher.target().framebuffer());
    glClearColor(0.1F * static_cast<float>(i), 0.25F, 0.5F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);
    gl.bindFramebuffer(glc::kFramebuffer, 0);
    const std::uint64_t number = first + static_cast<std::uint64_t>(i);
    publisher.submit(number, static_cast<std::int64_t>(number) * 16'666'667);
  }
  glFinish();
}

} // namespace

TEST_CASE("FramePublisher publishes only the newest finished frame in newest mode (default unchanged)",
          "[engine][gpu][slack]") {
  GlFixture gl;
  if (!gl.context) {
    SKIP("no GL 3.3 context on this machine: " << gl.error);
  }
  core::FrameMailbox mailbox;
  drainGlErrors();
  {
    FramePublisher publisher(gl.context->api(), mailbox, 64, 32, false);
    REQUIRE(publisher.valid());
    submitFrames(gl.context->api(), publisher, 1, 2);
    CHECK(publisher.poll(0) == 1); // frame 1 finished too, but only the newest is published
    CHECK(mailbox.publishedCount() == 1);
    const auto got = mailbox.acquire();
    REQUIRE(got.frame != nullptr);
    CHECK(got.frame->number == 2);
    CHECK(publisher.inFlight() == 0);
  }
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("FramePublisher with holdNewest never publishes the frame just submitted", "[engine][gpu]") {
  GlFixture gl;
  if (!gl.context) {
    SKIP("no GL 3.3 context on this machine: " << gl.error);
  }
  core::FrameMailbox mailbox;
  drainGlErrors();
  {
    FramePublisher publisher(gl.context->api(), mailbox, 64, 32, false);
    REQUIRE(publisher.valid());
    // The GPU has finished both frames before the poll (a long iteration). Frame 2 is this iteration's own.
    submitFrames(gl.context->api(), publisher, 1, 2);
    CHECK(publisher.poll(0, true) == 1);
    auto got = mailbox.acquire();
    REQUIRE(got.frame != nullptr);
    CHECK(got.frame->number == 1); // the previous iteration's frame, not frame 2
    CHECK(publisher.inFlight() == 1); // frame 2 is still held back
    // Nothing new until a later poll: the next iteration submits frame 3 and publishes frame 2.
    submitFrames(gl.context->api(), publisher, 3, 1);
    CHECK(publisher.poll(0, true) == 1);
    got = mailbox.acquire();
    CHECK(got.fresh);
    CHECK(got.frame->number == 2);
    // A parked deck (no new submit) polls without the hold and releases the last frame.
    CHECK(publisher.poll(0) == 1);
    got = mailbox.acquire();
    CHECK(got.frame->number == 3);
    CHECK(publisher.inFlight() == 0);
  }
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("FramePublisher in slack mode publishes every finished frame, oldest first", "[engine][gpu][slack]") {
  GlFixture gl;
  if (!gl.context) {
    SKIP("no GL 3.3 context on this machine: " << gl.error);
  }
  core::FrameMailbox mailbox(1);
  drainGlErrors();
  {
    FramePublisher publisher(gl.context->api(), mailbox, 64, 32, false);
    REQUIRE(publisher.valid());
    // A late tick: two frames finish before the deck polls. Both must reach the queue.
    submitFrames(gl.context->api(), publisher, 1, 2);
    CHECK(publisher.poll(0) == 2);
    CHECK(mailbox.publishedCount() == 2);
    CHECK(publisher.inFlight() == 0);
    auto got = mailbox.acquire();
    REQUIRE(got.frame != nullptr);
    CHECK(got.fresh);
    CHECK(got.frame->number == 1);
    CHECK(got.queued == 1);
    CHECK(got.frame->width == 64);
    got = mailbox.acquire();
    CHECK(got.fresh);
    CHECK(got.frame->number == 2);

    // Steady state through the normal path: every frame is published once and shown in order.
    REQUIRE(renderFrames(gl.context->api(), publisher, 6)); // numbers 1..6 again; the deck counter is the caller's
    CHECK(mailbox.publishedCount() + publisher.droppedInFlight() == 2 + 6);
    std::uint64_t last = 0;
    for (int i = 0; i < 8; ++i) {
      const auto next = mailbox.acquire();
      if (!next.fresh) {
        break;
      }
      CHECK(next.frame->number > last);
      last = next.frame->number;
    }
    CHECK(last == 6);
  }
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("FramePublisher without GPU timestamps still publishes and issues no query", "[engine][gpu]") {
  GlFixture gl;
  if (!gl.context) {
    SKIP("no GL 3.3 context on this machine: " << gl.error);
  }
  core::FrameMailbox mailbox;
  drainGlErrors();
  {
    FramePublisher publisher(gl.context->api(), mailbox, 64, 32, false);
    REQUIRE(publisher.valid());
    CHECK_FALSE(publisher.gpuTimestamps());
    REQUIRE(renderFrames(gl.context->api(), publisher, 4));
    CHECK(mailbox.publishedCount() >= 1);
    const auto got = mailbox.acquire();
    REQUIRE(got.frame != nullptr);
    CHECK(got.frame->number == 4);
    CHECK(got.frame->width == 64);
    CHECK(got.frame->height == 32);
    // No timestamps: the GPU span is never reported, the wall-clock submit-to-publish span still is.
    CHECK(publisher.lastGpuMs() < 0.0);
    CHECK(publisher.lastSubmitToPublishMs() >= 0.0);
    CHECK(publisher.inFlight() == 0);
  }
  // A query call on an unallocated query object would leave GL_INVALID_OPERATION behind.
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("FramePublisher with GPU timestamps reports a GPU span (default behaviour unchanged)", "[engine][gpu]") {
  GlFixture gl;
  if (!gl.context) {
    SKIP("no GL 3.3 context on this machine: " << gl.error);
  }
  core::FrameMailbox mailbox;
  drainGlErrors();
  {
    FramePublisher publisher(gl.context->api(), mailbox, 64, 32);
    REQUIRE(publisher.valid());
    CHECK(publisher.gpuTimestamps());
    REQUIRE(renderFrames(gl.context->api(), publisher, 4));
    const auto got = mailbox.acquire();
    REQUIRE(got.frame != nullptr);
    CHECK(got.frame->number == 4);
    CHECK(publisher.lastGpuMs() >= 0.0);
    CHECK(publisher.lastSubmitToPublishMs() >= 0.0);
  }
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("FramePublisher reports the slowest retired frame even when a newer one replaced it", "[engine][gpu]") {
  GlFixture gl;
  if (!gl.context) {
    SKIP("no GL 3.3 context on this machine: " << gl.error);
  }
  drainGlErrors();
  for (const int slack : {0, 1}) {
    CAPTURE(slack);
    core::FrameMailbox mailbox(slack);
    const GlApi& api = gl.context->api();
    FramePublisher publisher(api, mailbox, 1024, 1024);
    REQUIRE(publisher.valid());
    const auto submitOne = [&](std::uint64_t number, int clears) {
      publisher.beginFrame();
      api.bindFramebuffer(glc::kFramebuffer, publisher.target().framebuffer());
      for (int i = 0; i < clears; ++i) {
        glClearColor(static_cast<float>(i % 7) / 7.0F, 0.25F, 0.5F, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT);
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 1024, 1024, 0); // work the driver cannot fold away
      }
      api.bindFramebuffer(glc::kFramebuffer, 0);
      publisher.submit(number, static_cast<std::int64_t>(number));
    };
    GLuint scratch = 0;
    glGenTextures(1, &scratch);
    glBindTexture(GL_TEXTURE_2D, scratch);
    submitOne(1, 200); // slow; replaced by frame 2 in newest mode
    submitOne(2, 1);
    glFinish();
    REQUIRE(publisher.poll(0) == (slack == 0 ? 1 : 2));
    const auto span = publisher.takeSlowestRetired();
    CHECK(publisher.lastGpuMs() >= 0.0);
    CHECK(span.ms > publisher.lastGpuMs()); // frame 1's span, which lastGpuMs() does not show
    CHECK(span.submitNs > 0);
    CHECK(span.retiredNs >= span.submitNs);
    CHECK(publisher.takeSlowestRetired().ms < 0.0); // taken once
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteTextures(1, &scratch);
  }
  CHECK(glGetError() == GL_NO_ERROR);
}

TEST_CASE("a replaced frame's GPU time makes the trace GPU-heavy", "[engine]") {
  engine::FrameTrace frame;
  frame.gpuMs = 3.0F;
  frame.slowestGpuMs = 8.9F;
  CHECK_FALSE(frame.gpuHeavy(10.0));
  frame.slowestGpuMs = 9.1F;
  CHECK(frame.gpuHeavy(10.0));
}

TEST_CASE("a frame is heavy at 0.9 x the interval, by CPU or GPU time, never for a skipped tick alone", "[engine]") {
  engine::FrameTrace frame;
  frame.renderMs = 2.0F;
  frame.skippedTicks = 3;
  CHECK_FALSE(frame.cpuHeavy(10.0));
  CHECK_FALSE(frame.gpuHeavy(10.0)); // gpuMs is -1: not measured
  frame.gpuMs = 8.9F;
  CHECK_FALSE(frame.gpuHeavy(10.0));
  frame.gpuMs = 9.1F;
  CHECK(frame.gpuHeavy(10.0));
  CHECK_FALSE(frame.cpuHeavy(10.0));
  frame.renderMs = 9.1F;
  CHECK(frame.cpuHeavy(10.0));
}
