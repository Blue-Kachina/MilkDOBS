// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The music variables on the video clock (docs/08 "Analysis and the Director").
// presetAudioInputs() in PresetInputs.h works in audio samples; the Director
// publishes a ClockView in video time, so both decks derive the same values for
// the same frame time V. A preset warming on CUE therefore sees exactly what
// LIVE sees.

#pragma once

#include <cstdint>

#include "milkdobs/core/Boundary.h"
#include "milkdobs/core/PresetInputs.h"

namespace milkdobs::core {

/// The latest broadband onset on the video clock.
struct OnsetView {
  bool has = false;
  std::int64_t lastOnsetNs = 0;
};

/// `mdw_beat_phase`, `mdw_bar_phase`, `mdw_bpm`, `mdw_onset` at video time `frameNs`.
/// The phases run on past the predicted beat (across beats and bars) at the
/// clock's tempo, so they stay smooth between Director updates. With no beat
/// (invalid clock) everything but `onset` is 0.
[[nodiscard]] PresetAudioInputs musicVariablesAt(const ClockView& clock, const OnsetView& onset,
                                                 std::int64_t frameNs) noexcept;

} // namespace milkdobs::core
