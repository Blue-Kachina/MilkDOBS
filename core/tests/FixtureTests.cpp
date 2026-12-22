// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The offline pipeline follows MilkDAWp2 tools/mdw-analyze/src/main.cpp analyzeWav()@9941b15.

// T12: the tempo and beat fixtures give the same results as MilkDAWp2, and the live path (StripAnalysis, fed through the
// stamped ring in OBS-sized packets) agrees with them.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "milkdobs/core/Analyzer.h"
#include "milkdobs/core/BeatClock.h"
#include "milkdobs/core/OnsetDetector.h"
#include "milkdobs/core/Scoring.h"
#include "milkdobs/core/StripAnalysis.h"
#include "milkdobs/core/TempoTracker.h"
#include "milkdobs/core/Wav.h"

using namespace milkdobs::core;
using Catch::Matchers::WithinAbs;

namespace {

/// `mdw-analyze <wav> --reference beats.txt` from MilkDAWp2, run 21 Dec 2026. fMeasure < 0: no reference beats.
struct Expected {
  const char* name;
  double bpm;
  std::size_t onsets;
  std::size_t beats;
  double fMeasure;
};
constexpr Expected kExpected[] = {
    {"four_on_the_floor", 127.8, 16, 13, 0.690}, {"syncopated", 119.7, 18, 11, 0.615},
    {"tempo_change", 127.2, 19, 14, 0.313},      {"sparse_acoustic", 120.4, 14, 14, 0.364},
    {"breakdown_drop", 127.8, 22, 17, 0.703},    {"silence", 0.0, 0, 0, -1.0},
    {"noise", 148.0, 3, 7, -1.0},
};

std::vector<double> readNumbers(const std::filesystem::path& path) {
  std::ifstream in(path);
  std::vector<double> out;
  for (double x = 0.0; in >> x;) {
    out.push_back(x);
  }
  return out;
}

} // namespace

TEST_CASE("T12: fixtures give MilkDAWp2's tempo, onsets and beats", "[t12][analysis]") {
  const Expected want = GENERATE(from_range(std::begin(kExpected), std::end(kExpected)));
  INFO(want.name);
  const std::filesystem::path dir = std::filesystem::path(MILKDOBS_FIXTURES_DIR) / want.name;
  const WavAudio audio = readWavFile((dir / "audio.wav").string());
  REQUIRE(audio.sampleRate == 48000.0);
  REQUIRE(audio.numChannels == 1);
  constexpr std::size_t hop = Analyzer::hopSize;
  std::vector<float> samples = audio.interleavedSamples;
  samples.resize((samples.size() + hop - 1) / hop * hop, 0.0F);

  Analyzer analyzer(48000.0);
  OnsetDetector broadband(48000.0);
  OnsetDetector bass(48000.0);
  TempoTracker tempoTracker(48000.0);
  BeatClock beatClock(48000.0);
  std::size_t onsets = 0;
  std::vector<double> beats;
  std::uint64_t lastBeat = 0;
  float bpm = 0.0F;
  for (std::size_t at = 0; at < samples.size(); at += hop) {
    const AnalysisFrame frame = analyzer.processHop(&samples[at]);
    onsets += broadband.processHop(frame.onsetStrength) ? 1U : 0U;
    const auto bassOnset = bass.processHop(frame.bassOnsetStrength);
    const TempoEstimate tempo = tempoTracker.processHop(frame.onsetStrength);
    const BeatClockState beat = beatClock.processHop(at, tempo, bassOnset);
    if (at > 0 && beat.beatIndex > lastBeat) {
      beats.push_back(static_cast<double>(at) / 48000.0);
    }
    lastBeat = beat.beatIndex;
    bpm = tempo.bpm;
  }
  CHECK_THAT(bpm, WithinAbs(want.bpm, 0.06)); // the tool prints one decimal
  CHECK(onsets == want.onsets);
  CHECK(beats.size() == want.beats);
  if (want.fMeasure >= 0.0) {
    CHECK_THAT(computeBeatFMeasure(beats, readNumbers(dir / "beats.txt")).fMeasure, WithinAbs(want.fMeasure, 0.0006));
  }

  // The live path, in 10 ms packets with OBS-like stamps.
  constexpr std::int64_t t0 = 5'000'000'000'000;
  AudioRing ring(65536, 1, 48000);
  StripAnalysis strip(48000.0);
  std::vector<double> drops;
  for (std::size_t at = 0; at < samples.size(); at += 480) {
    const std::size_t n = std::min<std::size_t>(480, samples.size() - at);
    const std::int64_t stamp = t0 + static_cast<std::int64_t>(at) * 1'000'000'000 / 48000;
    ring.writeStamped(&samples[at], n, stamp);
    const auto heard = strip.pump(ring, 0, stamp + 10'000'000);
    if (heard.dropNs) {
      drops.push_back(static_cast<double>(*heard.dropNs - t0) * 1.0e-9);
    }
  }
  if (strip.view().clock.valid) {
    CHECK_THAT(strip.view().clock.bpm, WithinAbs(want.bpm, 0.06));
  }
  CHECK(strip.view().clock.valid == (std::string(want.name) != "silence"));
  const std::vector<double> wantDrops = readNumbers(dir / "drops.txt"); // no file: none expected
  REQUIRE(drops.size() == wantDrops.size());
  for (std::size_t i = 0; i < drops.size(); ++i) {
    CHECK_THAT(drops[i], WithinAbs(wantDrops[i], 0.150));
  }
}
