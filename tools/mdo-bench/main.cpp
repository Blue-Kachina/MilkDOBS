// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// mdo-bench (docs/10 M2): proves, off OBS, whether preset switching stalls frame delivery.
//   --mode baseline   one deck loads on its own render thread (what MilkDAWp2 does): shows the stutter
//   --mode deck       LIVE and CUE decks, compile on CUE, take when READY: must show 0 repeats
//   --mode multi      N sources (--sources 3), each a LIVE/CUE pair with its own consumer and seeded storm;
//                     --align-switches makes every source switch at the same instant
//   --mode t22        compile contention (LIVE heavy preset while CUE compiles N presets)
//   --mode solo       one preset on one deck, frame by frame (--solo-preset)
//   --mode shots      pictures of one preset (--solo-preset) at fixed frames, to compare projectM builds
//   --mode t23        projectM global safety (N threads create instances and load presets together)
// Paced by a fake 60 Hz "OBS" thread that consumes the mailbox the way video_render will.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "Common.h"

namespace {

void usage() {
  std::puts(
      "mdo-bench --mode baseline|deck|multi|solo|shots|t22|t23 --projectm <projectM-4.dll> --presets <dir> --wav <file>\n"
      "          [--textures <dir>] [--out <dir>] [--size 1920x1080] [--fps 60] [--seed N]\n"
      "          [--switches 500] [--interval-ms 500] [--compiles 200]\n"
      "          [--no-gpu-timestamps] [--no-inflight-limit] [--park-early] [--delivery-slack 0|1|2]\n"
      "          [--sources 3] [--align-switches]   (multi)\n"
      "          [--t23-preset <file>] [--iterations 1000] [--threads 8]\n"
      "          shots: [--input performer|cutout|film.rgba|light:film.rgba] [--film-step N [--film-from N]] [--frames 240]\n");
}

} // namespace

int main(int argc, char** argv) {
  bench::Options opt;
  for (int i = 1; i < argc; ++i) {
    const auto is = [&](const char* name) { return std::strcmp(argv[i], name) == 0 && i + 1 < argc; };
    if (is("--mode")) {
      opt.mode = argv[++i];
    } else if (is("--projectm")) {
      opt.projectmDll = argv[++i];
    } else if (is("--presets")) {
      opt.presetsDir = argv[++i];
    } else if (is("--textures")) {
      opt.texturesDir = argv[++i];
    } else if (is("--wav")) {
      opt.wavPath = argv[++i];
    } else if (is("--out")) {
      opt.outDir = argv[++i];
    } else if (is("--input")) {
      opt.input = argv[++i];
    } else if (is("--frames")) {
      opt.frames = std::atoi(argv[++i]);
    } else if (is("--film-step")) {
      opt.filmStep = std::atoi(argv[++i]);
    } else if (is("--film-from")) {
      opt.filmFrom = std::atoi(argv[++i]);
    } else if (is("--t23-preset")) {
      opt.t23Preset = argv[++i];
    } else if (is("--solo-preset")) {
      opt.soloPreset = argv[++i];
    } else if (std::strcmp(argv[i], "--no-inflight-limit") == 0) {
      opt.noInflightLimit = true;
    } else if (std::strcmp(argv[i], "--park-early") == 0) {
      opt.parkEarly = true;
    } else if (std::strcmp(argv[i], "--no-gpu-timestamps") == 0) {
      opt.gpuTimestamps = false;
    } else if (is("--delivery-slack")) {
      opt.deliverySlack = std::atoi(argv[++i]);
      if (opt.deliverySlack < 0 || opt.deliverySlack > milkdobs::core::FrameMailbox::kMaxSlackFrames) {
        std::fprintf(stderr, "--delivery-slack must be 0..%d\n", milkdobs::core::FrameMailbox::kMaxSlackFrames);
        return 2;
      }
    } else if (std::strcmp(argv[i], "--align-switches") == 0) {
      opt.alignSwitches = true;
    } else if (is("--sources")) {
      opt.sources = std::atoi(argv[++i]);
    } else if (is("--size")) {
      sscanf_s(argv[++i], "%dx%d", &opt.width, &opt.height);
    } else if (is("--fps")) {
      opt.fps = std::atoi(argv[++i]);
    } else if (is("--seed")) {
      opt.seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
    } else if (is("--switches")) {
      opt.switches = std::atoi(argv[++i]);
    } else if (is("--interval-ms")) {
      opt.intervalMs = std::atoi(argv[++i]);
    } else if (is("--compiles")) {
      opt.compiles = std::atoi(argv[++i]);
    } else if (is("--iterations")) {
      opt.iterations = std::atoi(argv[++i]);
    } else if (is("--threads")) {
      opt.threads = std::atoi(argv[++i]);
    } else {
      usage();
      return std::strcmp(argv[i], "--help") == 0 ? 0 : 2;
    }
  }

  const auto loaded = milkdobs::engine::ProjectMLibrary::load(opt.projectmDll);
  if (!loaded.library) {
    std::fprintf(stderr, "NoProjectM: %s\n", loaded.unavailableReason.c_str());
    return 2;
  }
  std::string error;
  auto root = milkdobs::engine::GlContext::createRoot(error);
  if (!root) {
    std::fprintf(stderr, "GLUnavailable: %s\n", error.c_str());
    return 2;
  }
  std::printf("gl_renderer: %s\nprojectm_version: %s\n", root->renderer().c_str(), loaded.library->version().c_str());

  if (opt.mode == "t23") {
    return bench::runT23(opt, loaded.library, *root);
  }
  if (opt.presetsDir.empty() || opt.wavPath.empty()) {
    usage();
    return 2;
  }
  if (opt.mode == "baseline") {
    return bench::runStorm(opt, false, loaded.library, *root);
  }
  if (opt.mode == "deck") {
    return bench::runStorm(opt, true, loaded.library, *root);
  }
  if (opt.mode == "multi") {
    if (opt.sources < 1 || opt.sources > 8) {
      std::fprintf(stderr, "--sources must be 1..8\n");
      return 2;
    }
    return bench::runMulti(opt, loaded.library, *root);
  }
  if (opt.mode == "shots") {
    return bench::runShots(opt, loaded.library, *root);
  }
  if (opt.mode == "solo") {
    return bench::runSolo(opt, loaded.library, *root);
  }
  if (opt.mode == "t22") {
    return bench::runT22(opt, loaded.library, *root);
  }
  usage();
  return 2;
}
