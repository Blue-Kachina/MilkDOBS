// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The hidden source `milkdobs_cue_preview` (docs/06 "CUE state and thumbnail"): what is up next on one strip, for the
// rack's open row. OBS_SOURCE_CAP_DISABLED keeps it out of Add Source; the dock makes it as a private source with the
// setting `strip_uuid` and shows it with createSourceDisplay(). It draws only while the strip's cue is ready.

#pragma once

#include <obs-module.h>

#include <string>

namespace milkdobs::obs {

inline constexpr const char* kCuePreviewId = "milkdobs_cue_preview";

/// Once, from obs_module_load.
void registerCuePreviewSource();

/// A private cue preview of the strip with this source UUID. Release it when the row closes. At most one draws: the
/// newest one takes over from any other.
[[nodiscard]] obs_source_t* createCuePreview(const std::string& stripUuid);

} // namespace milkdobs::obs
