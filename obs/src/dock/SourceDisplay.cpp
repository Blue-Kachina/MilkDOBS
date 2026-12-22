// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Stub until the obs_display thumbnails exist.
#include "SourceDisplay.h"

namespace milkdobs::obs {

QWidget* createSourceDisplay(QWidget* /*parent*/, const std::string& /*sourceUuid*/, int /*maxFps*/) {
  return nullptr;
}

} // namespace milkdobs::obs
