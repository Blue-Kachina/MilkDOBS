// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from MilkDAWp2 engine Director::run()'s analysis pipeline@9941b15.

#include "milkdobs/core/StripAnalysis.h"

#include <algorithm>
#include <cmath>

#include "milkdobs/core/Analyzer.h"
#include "milkdobs/core/BeatClock.h"
#include "milkdobs/core/OnsetDetector.h"
#include "milkdobs/core/SectionDetector.h"
#include "milkdobs/core/TempoTracker.h"

namespace milkdobs::core {

namespace {
constexpr float kSilenceRms = 1.0e-4f; // -80 dBFS
}

ClockView scaleClock(const ClockView& clock, double factor, std::int64_t nowNs) noexcept {
  if (!clock.valid || clock.bpm <= 0.0 || clock.beatsPerBar == 0 || factor <= 0.0 || factor == 1.0) {
    return clock;
  }
  const double periodNs = 60.0e9 / clock.bpm;
  const double next = static_cast<double>(clock.nextBarIndex) * clock.beatsPerBar + clock.nextBeatInBar; // beats from 0
  const double now = next - static_cast<double>(clock.nextBeatNs - nowNs) / periodNs;
  const double scaledNext = std::max(std::ceil(now * factor - 1.0e-6), 0.0);
  const auto beat = static_cast<std::uint64_t>(scaledNext);
  ClockView out = clock;
  out.bpm = clock.bpm * factor;
  out.nextBeatNs = clock.nextBeatNs + static_cast<std::int64_t>(std::llround((scaledNext / factor - next) * periodNs));
  out.nextBeatInBar = static_cast<std::uint32_t>(beat % clock.beatsPerBar);
  out.nextBarIndex = beat / clock.beatsPerBar;
  return out;
}

bool StripAnalysis::scaleTempo(double factor) noexcept {
  if (tap_.valid()) {
    tap_.scale(factor);
    return true;
  }
  const double next = tempoScale_ * factor;
  if (!(next >= 0.25 && next <= 4.0)) {
    return false;
  }
  tempoScale_ = next;
  return true;
}

void StripAnalysis::tap(std::int64_t atNs) noexcept {
  tap_.tap(atNs);
  soundSinceTap_ = false;
}

struct StripAnalysis::Pipeline {
  explicit Pipeline(double rate)
      : analyzer(rate), bassOnsets(rate), onsets(rate), tempo(rate), beatClock(rate), sections(rate) {}
  Analyzer analyzer;
  OnsetDetector bassOnsets;
  OnsetDetector onsets; // broadband: what presets read as mdw_onset
  TempoTracker tempo;
  BeatClock beatClock;
  SectionDetector sections;
};

StripAnalysis::StripAnalysis(double sampleRate)
    : pipeline_(std::make_unique<Pipeline>(sampleRate)), sampleRate_(sampleRate), mono_(Analyzer::hopSize) {}

StripAnalysis::~StripAnalysis() = default;

StripAnalysis::Update StripAnalysis::pump(AudioRing& ring, std::int64_t offsetNs, std::int64_t nowNs,
                                          std::size_t maxHops) {
  constexpr std::size_t hop = Analyzer::hopSize;
  const auto channels = static_cast<std::size_t>(ring.numChannels());
  interleaved_.resize(hop * channels); // allocates on the first call only
  Update update;
  while (update.hops < maxHops && ring.consumeHop(interleaved_.data(), hop)) {
    ++update.hops;
    const std::uint64_t hopEnd = ring.readPosition();
    const std::uint64_t hopStart = hopEnd - hop;
    for (std::size_t i = 0; i < hop; ++i) {
      float sum = 0.0f;
      for (std::size_t c = 0; c < channels; ++c) {
        sum += interleaved_[i * channels + c];
      }
      mono_[i] = sum / static_cast<float>(channels);
    }
    const AnalysisFrame frame = pipeline_->analyzer.processHop(mono_.data());
    const auto bassOnset = pipeline_->bassOnsets.processHop(frame.bassOnsetStrength);
    const TempoEstimate tempo = pipeline_->tempo.processHop(frame.onsetStrength);
    const BeatClockState beat = pipeline_->beatClock.processHop(hopStart, tempo, bassOnset);
    const bool onset = pipeline_->onsets.processHop(frame.onsetStrength).has_value();
    const SectionFrame section = pipeline_->sections.processHop(frame.bassEnergy, bassOnset.has_value());

    view_.level = frame.broadbandRms;
    if (frame.broadbandRms > kSilenceRms) {
      heard_ = true;
      soundSinceTap_ = true;
      lastSoundNs_ = nowNs;
    }

    // Everything below needs the hop's place on the OBS clock.
    std::int64_t endNs = 0;
    if (!ring.timeAtFrame(hopEnd - 1, endNs)) {
      continue;
    }
    const auto videoTimeOf = [&](std::uint64_t sample) {
      const double frames = static_cast<double>(sample) - static_cast<double>(hopEnd - 1);
      return endNs + offsetNs + static_cast<std::int64_t>(std::llround(frames / sampleRate_ * 1.0e9));
    };
    if (onset) {
      view_.onset = OnsetView{true, videoTimeOf(hopStart >= hop ? hopStart - hop : 0)}; // confirmed one hop late
    }
    if (section.drop) {
      update.dropNs = videoTimeOf(hopStart);
    }
    ClockView clock;
    clock.valid = beat.bpm > 0.0f && beat.confidence > 0.0f && beat.beatsPerBar > 0;
    if (clock.valid) {
      clock.bpm = static_cast<double>(beat.bpm);
      clock.beatsPerBar = beat.beatsPerBar;
      clock.nextBeatNs = videoTimeOf(beat.nextBeatSample);
      clock.nextBeatInBar = (beat.beatInBar + 1) % beat.beatsPerBar;
      clock.nextBarIndex = static_cast<std::uint64_t>(beat.barIndex) + (clock.nextBeatInBar == 0 ? 1U : 0U);
    }
    view_.clock = scaleClock(clock, tempoScale_, endNs + offsetNs);
  }
  if (!heard_ || nowNs - lastSoundNs_ > kStaleNs) {
    view_.clock = ClockView{}; // no beat; the beat tracker keeps its state for when sound returns
    view_.level = update.hops == 0 ? 0.0f : view_.level;
    if (soundSinceTap_) {
      tap_.reset(); // the song that was tapped has ended
    }
  }
  if (tap_.valid()) {
    view_.clock = tap_.clockAt(nowNs);
  }
  return update;
}

} // namespace milkdobs::core
