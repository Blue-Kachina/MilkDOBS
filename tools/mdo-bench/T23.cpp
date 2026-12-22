// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T23 (docs/11): projectM global safety. N decks create instances and load presets at the same moment on N
// threads, many times; frame 10 of a deterministic preset must hash like a single-threaded reference.

#include <barrier>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#include "Common.h"
#include "milkdobs/engine/FramePublisher.h"

namespace bench {

using namespace milkdobs::engine;

namespace {

std::uint64_t fnv1a(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t h = 1469598103934665603ULL;
  for (const auto b : bytes) {
    h = (h ^ b) * 1099511628211ULL;
  }
  return h;
}

// Renders frame 10 of `preset` on a fresh instance and returns the hash of its pixels; 0 on failure.
std::uint64_t renderFrame10(const std::shared_ptr<const ProjectMLibrary>& lib, const GlContext& context,
                            const std::string& preset, int width, int height, std::string& error) {
  FrameTarget target(context.api(), width, height);
  if (!target.valid()) {
    error = "target incomplete";
    return 0;
  }
  ProjectMInstance::Settings settings;
  settings.width = width;
  settings.height = height;
  auto instance = ProjectMInstance::create(lib, settings, error);
  if (!instance) {
    return 0;
  }
  std::string failure;
  instance->setPresetSwitchFailedCallback(
      [](const char*, const char* message, void* user) { *static_cast<std::string*>(user) = message != nullptr ? message : "failed"; },
      &failure);
  instance->loadPresetData(preset.c_str(), false);
  if (!failure.empty()) {
    error = "preset failed: " + failure;
    return 0;
  }
  std::vector<float> pcm(512 * 2);
  for (int frame = 0; frame < 10; ++frame) {
    for (int i = 0; i < 512; ++i) {
      const float phase = static_cast<float>(frame * 512 + i);
      pcm[static_cast<std::size_t>(i) * 2] = 0.5F * std::sin(phase * 0.05F);
      pcm[static_cast<std::size_t>(i) * 2 + 1] = 0.5F * std::sin(phase * 0.031F);
    }
    instance->addPcm(pcm.data(), 512, 2);
    instance->setFrameTime(static_cast<double>(frame + 1) / 60.0);
    instance->renderTo(target.framebuffer());
  }
  std::vector<std::uint8_t> pixels;
  target.readPixelsBlocking(pixels);
  return fnv1a(pixels);
}

} // namespace

int runT23(const Options& opt, const std::shared_ptr<const ProjectMLibrary>& lib, const GlContext& root) {
  if (opt.t23Preset.empty()) {
    std::fprintf(stderr, "T23 needs --t23-preset <a deterministic .milk file>\n");
    return 2;
  }
  const std::string preset = *readText(opt.t23Preset);
  const int width = 320;
  const int height = 180;
  std::string error;

  // Single-thread reference, three times: it must be reproducible, or hashes prove nothing.
  std::set<std::uint64_t> reference;
  {
    auto context = GlContext::createShared(root, error);
    if (!context || !context->makeCurrent()) {
      std::fprintf(stderr, "reference context failed: %s\n", error.c_str());
      return 2;
    }
    for (int i = 0; i < 3; ++i) {
      const auto h = renderFrame10(lib, *context, preset, width, height, error);
      if (h == 0) {
        std::fprintf(stderr, "reference render failed: %s\n", error.c_str());
        return 2;
      }
      reference.insert(h);
    }
    context->doneCurrent();
  }
  std::ostringstream summary;
  summary << "mdo-bench T23 " << nowStamp() << "\ngl_renderer: " << root.renderer()
          << "\nprojectm_version: " << lib->version() << "\npreset: " << opt.t23Preset.string() << "\n";
  if (reference.size() != 1) {
    summary << "reference_hashes_distinct: " << reference.size() << "\nT23: NOT EVALUATED (the single-thread reference is not reproducible)\n";
    writeFile(opt.outDir / "summary-t23.txt", summary.str());
    std::fputs(summary.str().c_str(), stdout);
    return 4;
  }
  const std::uint64_t expected = *reference.begin();
  std::printf("T23: reference hash %016llx (reproducible x3)\n", static_cast<unsigned long long>(expected));

  const int threads = opt.threads;
  std::barrier sync(threads);
  std::atomic<int> mismatches{0};
  std::atomic<int> errors{0};
  std::atomic<int> completed{0};
  std::mutex messageMutex;
  std::string firstError;
  std::vector<std::thread> pool;
  const auto start = Clock::now();
  for (int t = 0; t < threads; ++t) {
    pool.emplace_back([&, t] {
      std::string localError;
      auto context = GlContext::createShared(root, localError);
      const bool current = context && context->makeCurrent();
      for (int i = 0; i < opt.iterations; ++i) {
        sync.arrive_and_wait(); // all threads create and load at the same moment
        if (!current) {
          errors.fetch_add(1);
          continue;
        }
        std::string iterationError;
        const auto h = renderFrame10(lib, *context, preset, width, height, iterationError);
        if (h == 0) {
          errors.fetch_add(1);
          const std::lock_guard lock(messageMutex);
          if (firstError.empty()) {
            firstError = iterationError;
          }
        } else if (h != expected) {
          mismatches.fetch_add(1);
        }
        completed.fetch_add(1);
      }
      if (context) {
        context->doneCurrent();
      }
      (void)t;
    });
  }
  for (auto& thread : pool) {
    thread.join();
  }
  const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
  const bool pass = mismatches.load() == 0 && errors.load() == 0 && completed.load() == threads * opt.iterations;
  summary << "threads: " << threads << "\niterations_per_thread: " << opt.iterations << "\ncompleted: " << completed.load()
          << "\nhash_mismatches: " << mismatches.load() << "\nerrors: " << errors.load() << "\nfirst_error: " << firstError
          << "\nseconds: " << seconds << "\nT23: " << (pass ? "PASS" : "FAIL") << "\n";
  writeFile(opt.outDir / "summary-t23.txt", summary.str());
  std::fputs(summary.str().c_str(), stdout);
  return pass ? 0 : 3;
}

} // namespace bench
