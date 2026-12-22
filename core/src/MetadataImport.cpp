// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/MetadataImport.h"

#include <algorithm>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace milkdobs::core {

namespace {

constexpr std::string_view kStoreHeader = "# MilkDAWp preset metadata v1";

bool isStore(std::string_view text) noexcept {
  if (text.starts_with("\xEF\xBB\xBF")) { // an editor may have added a byte order mark
    text.remove_prefix(3);
  }
  if (!text.starts_with(kStoreHeader)) {
    return false;
  }
  text.remove_prefix(kStoreHeader.size());
  return text.empty() || text.front() == '\n' || text.front() == '\r';
}

} // namespace

MetadataCounts countMetadata(const PresetMetadata& metadata) {
  MetadataCounts counts;
  for (const auto& [name, info] : metadata.entries()) {
    ++counts.presets;
    counts.rated += info.rating > 0 ? 1 : 0;
    counts.tagged += info.tags.empty() ? 0 : 1;
    counts.favourites += info.favourite ? 1 : 0;
    counts.neverAutoSelect += info.neverAutoSelect ? 1 : 0;
  }
  return counts;
}

ImportResult importMilkDawpMetadata(const std::filesystem::path& store,
                                    const PresetMetadata& current) {
  ImportResult result;
  result.metadata = current;

  std::error_code error;
  const auto status = std::filesystem::status(store, error);
  if (status.type() == std::filesystem::file_type::not_found) {
    return result;
  }
  result.status = ImportStatus::Unreadable;
  if (error || !std::filesystem::is_regular_file(status)) {
    return result;
  }
  const auto size = std::filesystem::file_size(store, error);
  if (error) {
    return result;
  }
  if (size > kMaxMetadataBytes) {
    result.status = ImportStatus::TooLarge;
    return result;
  }
  std::string text(static_cast<std::size_t>(size), '\0');
  {
    // An input stream: read access and nothing else.
    std::ifstream in(store, std::ios::in | std::ios::binary);
    if (!in || !in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
      return result;
    }
  }
  if (!isStore(text)) {
    result.status = ImportStatus::NotAStore;
    return result;
  }
  if (text.starts_with("\xEF\xBB\xBF")) {
    text.erase(0, 3);
  }
  const PresetMetadata imported = PresetMetadata::parse(text);
  result.found = countMetadata(imported);
  for (const auto& [name, info] : imported.entries()) {
    const PresetInfo mine = current.get(name);
    PresetInfo merged = mine;
    merged.rating = mine.rating != 0 ? mine.rating : info.rating;
    merged.neverAutoSelect = mine.neverAutoSelect || info.neverAutoSelect;
    merged.favourite = mine.favourite || info.favourite;
    merged.tags.insert(merged.tags.end(), info.tags.begin(), info.tags.end());
    merged.tags =
        PresetMetadata::parseTags(PresetMetadata::joinTags(merged.tags)); // sorted and unique
    if (merged == mine) {
      ++result.unchanged;
      continue;
    }
    ++(mine.isDefault() ? result.added : result.updated);
    result.metadata.set(name, std::move(merged));
  }
  result.status = ImportStatus::Imported;
  return result;
}

std::vector<std::filesystem::path> milkDawpStoreCandidates(const std::filesystem::path& userData) {
  return {userData / "MilkDAWp" / "preset-metadata.txt",
          userData / "MilkDAWp2 Dev" / "preset-metadata.txt"};
}

} // namespace milkdobs::core
