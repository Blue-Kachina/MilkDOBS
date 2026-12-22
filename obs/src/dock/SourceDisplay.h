// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

class QWidget;

namespace milkdobs::obs {

/// A live picture of the source with this UUID, at most `maxFps` frames a second; nullptr when it cannot be shown.
[[nodiscard]] QWidget* createSourceDisplay(QWidget* parent, const std::string& sourceUuid, int maxFps);

} // namespace milkdobs::obs
