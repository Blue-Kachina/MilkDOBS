// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

class QWidget;

namespace milkdobs::obs {

/// A picture's property for a small image (QImage, 32-bit premultiplied) in its top left corner. The display draws it:
/// the picture is a native window, so no widget can be put over it.
inline constexpr const char* kTagProperty = "tag";
inline constexpr int kTagInset = 3; ///< From the picture's edges.

/// A live picture of the source with this UUID, at most `maxFps` frames a second; nullptr when it cannot be shown.
[[nodiscard]] QWidget* createSourceDisplay(QWidget* parent, const std::string& sourceUuid, int maxFps);

} // namespace milkdobs::obs
