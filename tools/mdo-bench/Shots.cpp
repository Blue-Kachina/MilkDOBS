// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Pictures of one preset at fixed frames, for comparing two projectM builds (D9a). Time and audio are fixed. projectM's
// own random seeds are not: compare builds whose seeds are pinned (tools/projectm-compare/README.md), one process per
// preset, because the expression library's rand() keeps its state for the life of the process.

#include <cstdio>

#include "Common.h"
#include "milkdobs/core/MilkdawpPreset.h"
#include "milkdobs/engine/FramePublisher.h"

namespace bench {

using namespace milkdobs::engine;

int runShots(const Options& opt, const std::shared_ptr<const ProjectMLibrary>& lib, const GlContext& root) {
  std::string error;
  auto context = GlContext::createShared(root, error);
  if (!context || !context->makeCurrent()) {
    std::fprintf(stderr, "context failed: %s\n", error.c_str());
    return 2;
  }
  int code = 0;
  {
    FrameTarget target(context->api(), opt.width, opt.height);
    ProjectMInstance::Settings settings;
    settings.width = opt.width;
    settings.height = opt.height;
    settings.fps = opt.fps;
    if (!opt.texturesDir.empty()) {
      settings.textureSearchPaths.push_back(opt.texturesDir.string());
    }
    // projectM reports a shader that does not compile only here: it then draws the preset with a stock shader.
    lib->functions().setLogLevel(4, false); // warnings and errors
    lib->functions().setLogCallback(
        [](const char* message, int level, void*) { std::printf("log %d: %s\n", level, message != nullptr ? message : ""); },
        false, nullptr);
    auto instance = target.valid() ? ProjectMInstance::create(lib, settings, error) : nullptr;
    if (!instance) {
      std::fprintf(stderr, "instance failed: %s\n", error.c_str());
      return 2;
    }
    std::string failure;
    instance->setPresetSwitchFailedCallback(
        [](const char*, const char* message, void* user) {
          *static_cast<std::string*>(user) = message != nullptr ? message : "failed";
        },
        &failure);
    for (const char* name : milkdobs::core::kMacroVariables) {
      instance->setPresetVariable(name, 0.0);
    }
    instance->loadPresetData(readText(opt.soloPreset)->c_str(), false);
    if (!failure.empty()) {
      std::printf("preset_failed: %s\n", failure.c_str());
      return 5;
    }
    const auto pcm = makePcmProvider(opt.wavPath);
    std::vector<float> samples(4096 * 2);
    std::vector<std::uint8_t> pixels;
    for (int frame = 1; frame <= 240; ++frame) {
      const std::int64_t v = static_cast<std::int64_t>(frame) * 1'000'000'000 / opt.fps;
      if (const std::size_t n = pcm(v, samples.data(), samples.size() / 2); n > 0) {
        instance->addPcm(samples.data(), n, 2);
      }
      instance->setFrameTime(static_cast<double>(v) * 1e-9);
      instance->renderTo(target.framebuffer());
      if (frame == 1 || frame == 10 || frame == 60 || frame == 240) {
        target.readPixelsBlocking(pixels);
        std::string ppm = "P6\n" + std::to_string(opt.width) + " " + std::to_string(opt.height) + "\n255\n";
        for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) {
          ppm.append(reinterpret_cast<const char*>(&pixels[i]), 3);
        }
        if (!writeFile(opt.outDir / ("f" + std::to_string(frame) + ".ppm"), ppm)) {
          code = 2;
        }
      }
    }
  }
  context->doneCurrent();
  return code;
}

} // namespace bench
