// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The parts that differ on each OS, through their common headers: contexts, GL loading and loading a library.

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "milkdobs/engine/FramePublisher.h"
#include "milkdobs/engine/GlContext.h"
#include "milkdobs/engine/ProjectM.h"

using namespace milkdobs::engine;

TEST_CASE("GlContext: a 3.3 core context with every function the engine calls", "[engine][gpu][context]") {
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context on this machine: " << error);
  }
  CHECK_FALSE(root->renderer().empty());
  CHECK(root->api().fenceSync != nullptr);
  CHECK(root->api().getQueryObjectui64v != nullptr);

  const auto deck = GlContext::createShared(*root, error);
  INFO(error);
  REQUIRE(deck);
  CHECK(&deck->api() == &root->api()); // loaded once
  CHECK(deck->renderer() == root->renderer());
  REQUIRE(deck->makeCurrent());
  GLint major = 0;
  GLint minor = 0;
  glGetIntegerv(0x821B, &major); // GL_MAJOR_VERSION: not in the GL 1.1 header of Windows
  glGetIntegerv(0x821C, &minor);
  INFO("GL " << major << "." << minor << " on " << root->renderer());
  CHECK(major * 10 + minor >= 33);
  CHECK(glGetError() == GL_NO_ERROR);
  deck->doneCurrent();
}

TEST_CASE("GlContext: two deck threads see each other's textures, behind a fence", "[engine][gpu][context]") {
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context on this machine: " << error);
  }
  constexpr int kSize = 64;
  std::unique_ptr<FrameTarget> drawn;
  GLsync_ ready = nullptr;
  std::atomic<int> step{0};
  std::string writerError;
  std::string readerError;
  std::vector<std::uint8_t> seen;

  std::thread writer([&] {
    const auto context = GlContext::createShared(*root, writerError);
    if (context && context->makeCurrent()) {
      const GlApi& gl = context->api();
      drawn = std::make_unique<FrameTarget>(gl, kSize, kSize);
      gl.bindFramebuffer(glc::kFramebuffer, drawn->framebuffer());
      glClearColor(1.0F, 0.0F, 1.0F, 1.0F);
      glClear(GL_COLOR_BUFFER_BIT);
      gl.bindFramebuffer(glc::kFramebuffer, 0);
      ready = gl.fenceSync(glc::kSyncGpuCommandsComplete, 0);
      glFlush();
    }
    step.store(1);
    step.notify_all();
    step.wait(1); // the reader is done
    if (context) {
      if (ready != nullptr) {
        context->api().deleteSync(ready);
      }
      drawn.reset();
      context->doneCurrent();
    }
  });
  std::thread reader([&] {
    const auto context = GlContext::createShared(*root, readerError);
    step.wait(0);
    if (context && context->makeCurrent() && drawn && ready != nullptr) {
      const GlApi& gl = context->api();
      gl.waitSync(ready, 0, ~0ULL);
      GLuint framebuffer = 0; // a framebuffer is never shared, only its texture
      gl.genFramebuffers(1, &framebuffer);
      gl.bindFramebuffer(glc::kFramebuffer, framebuffer);
      gl.framebufferTexture2D(glc::kFramebuffer, glc::kColorAttachment0, GL_TEXTURE_2D, drawn->texture(), 0);
      seen.resize(static_cast<std::size_t>(kSize) * kSize * 4);
      glReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE, seen.data());
      gl.bindFramebuffer(glc::kFramebuffer, 0);
      gl.deleteFramebuffers(1, &framebuffer);
      if (glGetError() != GL_NO_ERROR) {
        readerError = "a GL error while reading";
      }
    }
    if (context) {
      context->doneCurrent();
    }
    step.store(2);
    step.notify_all();
  });
  writer.join();
  reader.join();
  CHECK(writerError.empty());
  CHECK(readerError.empty());
  REQUIRE(seen.size() == static_cast<std::size_t>(kSize) * kSize * 4);
  std::size_t wrong = 0;
  for (std::size_t i = 0; i < seen.size(); i += 4) {
    wrong += seen[i] == 255 && seen[i + 1] == 0 && seen[i + 2] == 255 && seen[i + 3] == 255 ? 0U : 1U;
  }
  CHECK(wrong == 0);
}

TEST_CASE("GlContext: decks come and go on their own threads while others stay", "[engine][gpu][context][race]") {
  std::string error;
  const auto root = GlContext::createRoot(error);
  if (!root) {
    SKIP("no GL 3.3 context on this machine: " << error);
  }
  std::atomic<int> failures{0};
  std::mutex reasonMutex;
  std::string reasons;
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&] {
      for (int i = 0; i < 8; ++i) {
        std::string why;
        const auto context = GlContext::createShared(*root, why);
        if (!context || !context->makeCurrent()) {
          ++failures;
          const std::lock_guard lock(reasonMutex);
          reasons += (context ? "not made current; " : "not created: " + why + "; ");
          continue;
        }
        {
          const FrameTarget target(context->api(), 32, 32);
          std::vector<std::uint8_t> pixels;
          target.readPixelsBlocking(pixels);
          const GLenum gl = glGetError();
          if (!target.valid() || gl != GL_NO_ERROR) {
            ++failures;
            const std::lock_guard lock(reasonMutex);
            reasons += (target.valid() ? "GL error " : "no frame target, GL error ") + std::to_string(gl) + "; ";
          }
        }
        if (i % 2 == 0) {
          context->doneCurrent(); // the destructor copes with a context that is still current
        }
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  INFO(reasons);
  CHECK(failures.load() == 0);
}

TEST_CASE("projectM that is not there is a reason, not a crash", "[engine]") {
  const auto result = ProjectMLibrary::load("/no/such/folder/projectM-4");
  CHECK(result.library == nullptr);
  CHECK(result.unavailableReason.find("/no/such/folder/projectM-4") != std::string::npos);
}
