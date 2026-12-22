// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <obs.h>

#include "milkdobs/core/SettingsSchema.h"

namespace milkdobs::obs {

/// obs_data -> SettingsMap for every key milkdobs_core knows (values or their registered defaults).
[[nodiscard]] core::SettingsMap readSettings(obs_data_t* data);
/// Registers the schema's default for every key (docs/05 get_defaults). Never probes GL or projectM.
void writeDefaults(obs_data_t* data);

} // namespace milkdobs::obs
