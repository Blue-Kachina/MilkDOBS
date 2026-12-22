// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The one-time import of MilkDAWp2's ratings and tags (docs/03, T53). MilkDAWp2's file has the same
// format as PresetMetadata. It is opened for reading only: nothing here can write, move or lock it
// against its owner.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "milkdobs/core/PresetMetadata.h"

namespace milkdobs::core {

/// Far more than any real store (10 000 presets are under 1 MB): a wrong file is refused, not read
/// into memory.
inline constexpr std::uintmax_t kMaxMetadataBytes = 16U * 1024U * 1024U;

enum class ImportStatus : std::uint8_t {
  Imported,
  NotFound,
  Unreadable,
  NotAStore, ///< It does not start with MilkDAWp's version 1 header.
  TooLarge,
};

struct MetadataCounts {
  std::size_t presets = 0;
  std::size_t rated = 0;
  std::size_t tagged = 0;
  std::size_t favourites = 0;
  std::size_t neverAutoSelect = 0;
  bool operator==(const MetadataCounts&) const = default;
};
[[nodiscard]] MetadataCounts countMetadata(const PresetMetadata& metadata);

struct ImportResult {
  ImportStatus status = ImportStatus::NotFound;
  /// What to save: `current` with the store's merged in; `current` itself on failure.
  PresetMetadata metadata;
  MetadataCounts found;    ///< What the store holds.
  std::size_t added = 0;   ///< Presets `current` said nothing about.
  std::size_t updated = 0; ///< Presets that gained a rating, a flag or a tag.
  std::size_t unchanged = 0;
};

/// Nothing said here is lost: a rating already in `current` stays, tags and flags are joined.
/// Importing twice changes nothing the second time.
[[nodiscard]] ImportResult importMilkDawpMetadata(const std::filesystem::path& store,
                                                  const PresetMetadata& current);

/// Where MilkDAWp2 keeps its store under the user's data folder (%APPDATA% on Windows, ~/.config on
/// Linux, ~/Library/Application Support on macOS): the released app's first, then a development
/// build's.
[[nodiscard]] std::vector<std::filesystem::path>
milkDawpStoreCandidates(const std::filesystem::path& userData);

} // namespace milkdobs::core
