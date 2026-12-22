// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <obs-module.h>

namespace milkdobs::obs {

/// Registers `milkdobs_visualizer` (docs/05 "Module identity"). Call once from obs_module_load.
void registerVisualizerSource();

} // namespace milkdobs::obs
