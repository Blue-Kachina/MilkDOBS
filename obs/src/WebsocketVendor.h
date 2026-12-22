// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace milkdobs::obs {

/// The obs-websocket vendor `milkdobs` (docs/07). The mapping is core/RemoteJson; this hands it
/// obs-websocket's requests and sends bus events out. Call from obs_module_post_load only; without
/// obs-websocket it logs that once and does nothing more.
void startWebsocketVendor();
/// From obs_module_unload. The frontend's EXIT event has normally stopped everything already, while
/// obs-websocket was still there: nothing here calls into it afterwards.
void stopWebsocketVendor();

} // namespace milkdobs::obs
