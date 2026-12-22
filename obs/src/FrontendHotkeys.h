// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace milkdobs::obs {

/// The hotkeys that belong to no source (docs/07 "Hotkeys"): `milkdobs.global.*` and `milkdobs.strip<N>.*`.
/// Registered at module load, before OBS loads the scene collection that holds the user's key bindings.
/// Without a frontend (headless libobs) the save callback is never called and the hotkeys stay unbound.
void registerFrontendHotkeys();
void unregisterFrontendHotkeys();

} // namespace milkdobs::obs
