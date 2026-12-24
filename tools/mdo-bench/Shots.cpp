// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Pictures of one preset at fixed frames, for comparing two projectM builds (D9a). Time and audio are fixed. projectM's
// own random seeds are not: compare builds whose seeds are pinned (tools/projectm-compare/README.md), one process per
// preset, because the expression library's rand() keeps its state for the life of the process.
//
// Also for looking at our own presets: --input gives them somebody before the camera, a `.milkdobs` gets its macros at
// their defaults, and a beat runs at 124 BPM.

#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "Common.h"
#include "milkdobs/core/MilkdawpPreset.h"
#include "milkdobs/core/PresetFile.h"
#include "milkdobs/core/SubjectMatte.h"
#include "milkdobs/engine/FramePublisher.h"
#include "milkdobs/engine/GlApi.h"

namespace bench {

using namespace milkdobs::engine;

bool readFilm(std::ifstream& film, std::vector<std::uint8_t>& rgba, int size) {
  rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
  const auto bytes = static_cast<std::streamsize>(rgba.size());
  if (!film.read(reinterpret_cast<char*>(rgba.data()), bytes)) {
    film.clear();
    film.seekg(0);
    film.read(reinterpret_cast<char*>(rgba.data()), bytes);
  }
  return film.good();
}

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
    std::string text = *readText(opt.soloPreset);
    std::array<double, 8> macros{};
    const bool ours = milkdobs::core::presetFileKind(opt.soloPreset.string()) == milkdobs::core::PresetFileKind::Milkdobs;
    if (ours) {
      milkdobs::core::LoadablePreset preset = milkdobs::core::loadablePreset(std::move(text));
      text = std::move(preset.text);
      for (std::size_t i = 0; i < macros.size(); ++i) {
        macros[i] = static_cast<double>(preset.macros.defaults[i].value_or(0.0F));
      }
    }
    for (std::size_t i = 0; i < macros.size(); ++i) {
      instance->setPresetVariable(milkdobs::core::kMacroVariables[i], macros[i]);
    }
    unsigned int inputTexture = 0;
    if (!opt.input.empty()) {
      glGenTextures(1, &inputTexture);
      glBindTexture(GL_TEXTURE_2D, inputTexture);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kInputTextureSize, kInputTextureSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glBindTexture(GL_TEXTURE_2D, 0);
      instance->setTextureLoadCallback(
          [](const char* name, ProjectMTextureLoadData* data, void* user) {
            if (samplesInputTexture(std::string("sampler_") + name)) {
              data->textureId = *static_cast<const unsigned int*>(user);
              data->width = data->height = kInputTextureSize;
              data->channels = 4;
            }
          },
          &inputTexture);
    }
    milkdobs::core::SubjectMatte matte;
    std::vector<std::uint8_t> input;
    const bool drawn = opt.input == "performer" || opt.input == "cutout";
    const bool light = opt.input.starts_with("light:"); // the picture of another MilkDOBS
    std::ifstream reel;
    if (!opt.input.empty() && !drawn) {
      reel.open(light ? opt.input.substr(6) : opt.input, std::ios::binary);
    }
    instance->loadPresetData(text.c_str(), false);
    if (!failure.empty()) {
      std::printf("preset_failed: %s\n", failure.c_str());
      return 5;
    }
    const auto pcm = makePcmProvider(opt.wavPath);
    std::vector<float> samples(4096 * 2);
    std::vector<std::uint8_t> pixels;
    std::vector<double> renderMs;
    for (int frame = 1; frame <= opt.frames; ++frame) {
      const std::int64_t v = static_cast<std::int64_t>(frame) * 1'000'000'000 / opt.fps;
      if (const std::size_t n = pcm(v, samples.data(), samples.size() / 2); n > 0) {
        instance->addPcm(samples.data(), n, 2);
      }
      const double seconds = static_cast<double>(v) * 1e-9;
      instance->setFrameTime(seconds);
      if (ours) {
        const double beats = seconds * 124.0 / 60.0;
        const double phase = beats - std::floor(beats);
        instance->setPresetVariable(milkdobs::core::kDtVariable, 1.0 / opt.fps);
        instance->setPresetVariable(milkdobs::core::kBpmVariable, 124.0);
        instance->setPresetVariable(milkdobs::core::kBeatPhaseVariable, phase);
        instance->setPresetVariable(milkdobs::core::kBarPhaseVariable, beats / 4.0 - std::floor(beats / 4.0));
        instance->setPresetVariable(milkdobs::core::kOnsetVariable, std::exp(-phase * 60.0 / 124.0 / 0.1));
        instance->setPresetVariable(milkdobs::core::kWarpVariable, 1.0);
      }
      if (inputTexture != 0) {
        if (frame % 2 == 1) { // a camera gives 30 pictures a second
          if (drawn) {
            drawPerformer(input, kInputTextureSize, seconds, opt.input == "cutout");
          } else if (!readFilm(reel, input, kInputTextureSize)) {
            std::fprintf(stderr, "no film: %s\n", opt.input.c_str());
            return 2;
          }
          if (light) {
            milkdobs::core::SubjectMatte::fromLight(input);
          } else {
            (void)matte.apply(input, kInputTextureSize);
          }
        }
        glBindTexture(GL_TEXTURE_2D, inputTexture);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kInputTextureSize, kInputTextureSize, GL_RGBA, GL_UNSIGNED_BYTE, input.data());
        glBindTexture(GL_TEXTURE_2D, 0);
      }
      glFinish();
      const auto start = Clock::now();
      instance->renderTo(target.framebuffer());
      glFinish();
      if (frame > 10) { // the first ones pay for the driver's compiling
        renderMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
      }
      const bool film = opt.filmStep > 0 && frame % opt.filmStep == 0 && frame >= opt.filmFrom;
      if (film || frame == 1 || frame == 10 || frame == 60 || frame == 240) {
        target.readPixelsBlocking(pixels);
        std::string ppm = "P6\n" + std::to_string(opt.width) + " " + std::to_string(opt.height) + "\n255\n";
        for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) {
          ppm.append(reinterpret_cast<const char*>(&pixels[i]), 3);
        }
        char name[32];
        std::snprintf(name, sizeof(name), film ? "film-%04d.ppm" : "f%d.ppm", film ? frame / opt.filmStep : frame);
        if (!writeFile(opt.outDir / name, ppm)) {
          code = 2;
        }
      }
    }
    const Stats stats = summarize(renderMs);
    std::printf("render_ms: p50 %.2f p99 %.2f\n", stats.p50, stats.p99);
  }
  context->doneCurrent();
  return code;
}

} // namespace bench
