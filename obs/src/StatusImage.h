// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace milkdobs::obs {

constexpr int kStatusWidth = 640;
constexpr int kStatusHeight = 360;

/// Draws the status card (docs/02 "Never show a black frame without a reason") into `bgra`, top row first,
/// kStatusWidth x kStatusHeight, opaque. Windows GDI (StatusImage.cpp) or Qt (StatusImage.Qt.cpp); runs on the source's
/// worker thread, never on OBS's graphics thread. Returns false if that failed (the vector is then left empty).
bool renderStatusImage(const std::string& title, const std::string& detail, std::vector<std::uint8_t>& bgra);

} // namespace milkdobs::obs
