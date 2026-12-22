// SPDX-FileCopyrightText: 2026 The MilkDAWp contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Ported from MilkDAWp2 core/include/milkdawp/core/Sha256.h@9941b15

#pragma once

#include <string>
#include <string_view>

namespace milkdobs::core {

/// SHA-256 of `data` (FIPS 180-4), as 64 lower-case hex digits. For
/// `mdw_source_sha256` (8.11): the `.milk` a `.milkdawp` was made from.
[[nodiscard]] std::string sha256Hex(std::string_view data);

} // namespace milkdobs::core
