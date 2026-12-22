// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Maths follows MilkDAWp2 core/src/PresetInputs.cpp@9941b15 (samples there, nanoseconds here).

#include "milkdobs/core/MusicVariables.h"

#include <cmath>

namespace milkdobs::core {

PresetAudioInputs musicVariablesAt(const ClockView& clock, const OnsetView& onset, std::int64_t frameNs) noexcept {
  PresetAudioInputs out;
  if (onset.has) {
    const double age = frameNs > onset.lastOnsetNs ? static_cast<double>(frameNs - onset.lastOnsetNs) * 1.0e-9 : 0.0;
    out.onset = std::exp(-age / kOnsetDecaySeconds);
  }
  const std::int64_t period = clock.beatPeriodNs();
  if (!clock.valid || period <= 0) {
    return out;
  }
  out.bpm = clock.bpm;
  // Beats since the beat before `nextBeatNs`: in [0, 1) up to the predicted beat,
  // more after it, negative if the frame is before that earlier beat.
  const double sinceBeat =
      1.0 - static_cast<double>(clock.nextBeatNs - frameNs) / static_cast<double>(period);
  const double whole = std::floor(sinceBeat);
  out.beatPhase = sinceBeat - whole;
  const auto perBar = static_cast<long long>(clock.beatsPerBar > 0 ? clock.beatsPerBar : 4);
  // The beat before the next one is one earlier in the bar.
  const long long previousInBar = (static_cast<long long>(clock.nextBeatInBar) + perBar - 1) % perBar;
  long long beatInBar = (previousInBar + static_cast<long long>(whole)) % perBar;
  if (beatInBar < 0) {
    beatInBar += perBar;
  }
  out.barPhase = (static_cast<double>(beatInBar) + out.beatPhase) / static_cast<double>(perBar);
  return out;
}

} // namespace milkdobs::core
