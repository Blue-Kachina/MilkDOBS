// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's list without Qt (docs/06): search, tabs, tags, sort and what a cue from it
// sends. The behaviour follows MilkDAWp2's preset browser; the code is new.

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/PresetMetadata.h"

namespace milkdobs::core {

struct LibraryPreset {
  std::string id;        ///< What `cue` takes: a bundle-relative id or an absolute path.
  bool original = false; ///< One of the MilkDOBS Originals.
  /// What the list shows and searches as the folder. Unset: the folders of `id`. The dock sets it for absolute ids,
  /// so that a search does not match the drive or the user's folders.
  std::optional<std::string> folder = std::nullopt;
};

enum class LibraryTab : std::uint8_t { All, Favourites, Rated, Recent, Originals };
enum class LibrarySort : std::uint8_t {
  Name,
  Rating,      ///< Most stars first.
  PrepareTime, ///< Quickest first, never prepared last.
};
/// "name", "rating" or "prepare".
[[nodiscard]] std::string_view librarySortName(LibrarySort sort) noexcept;
[[nodiscard]] std::optional<LibrarySort> parseLibrarySort(std::string_view name) noexcept;

struct LibraryQuery {
  std::string text; ///< Every word must appear in the folder, name or tags, in any order.
  LibraryTab tab = LibraryTab::All;
  std::vector<std::string> tags; ///< Any of these; empty: no filter.
  LibrarySort sort = LibrarySort::Name;
};

struct LibraryRow {
  std::string id;
  std::string name;
  std::string folder;
  PresetInfo info;
  bool original = false;
  std::optional<float> lastPrepareMs;
};

/// The whole library, about 10 000 presets: each one's search text is made once, so a keystroke is
/// one pass over plain strings. Letters outside ASCII are matched as typed (the core has no Unicode
/// case tables). One thread.
class LibraryModel {
public:
  static constexpr std::size_t kRecentLimit = 100;

  void setPresets(std::vector<LibraryPreset> presets);
  void setMetadata(PresetMetadata metadata);
  [[nodiscard]] const PresetMetadata& metadata() const noexcept { return metadata_; }
  /// A preset went live: it heads the Recent tab.
  void notePlayed(const std::string& id);
  /// Newest first.
  [[nodiscard]] const std::vector<std::string>& recent() const noexcept { return recent_; }
  void setPrepareTime(const std::string& id, float ms);

  [[nodiscard]] std::size_t size() const noexcept { return presets_.size(); }
  /// Indices for row(), in display order. Recent keeps its own order whatever `sort` says.
  [[nodiscard]] std::vector<std::size_t> query(const LibraryQuery& query) const;
  [[nodiscard]] LibraryRow row(std::size_t index) const;
  [[nodiscard]] std::vector<std::string> allTags() const { return metadata_.allTags(); }

private:
  struct Entry {
    LibraryPreset preset;
    std::string name;
    std::string folder;
    std::string nameKey; // lower case
    std::string path;    // lower case "folder/name"
    PresetInfo info;
    std::optional<float> prepareMs;
  };
  [[nodiscard]] bool matches(const Entry& entry,
                             const std::vector<std::string>& words,
                             const std::vector<std::string>& tags) const;

  std::vector<Entry> presets_;
  std::map<std::string, std::size_t> byId_;
  std::map<std::string, float> prepareMs_; // kept over a rescan
  std::vector<std::string> recent_;
  PresetMetadata metadata_;
};

/// Enter, double-click or a drag: cue `presetId` into these strips. The dock passes the selection,
/// or the one strip under the cursor. Nothing without a preset or a strip.
[[nodiscard]] std::optional<Command> libraryCue(const std::string& presetId,
                                                const std::vector<StripId>& strips);
/// The heart: make `presetId` a favourite, or no longer. It needs no strip. Nothing without a preset.
[[nodiscard]] std::optional<Command> libraryFavourite(const std::string& presetId, bool on);
/// The stars, 0-5, in the same way.
[[nodiscard]] std::optional<Command> libraryRate(const std::string& presetId, int rating);
/// The tag box: what turns the tags `before` into the text `after` ("ambient, slow"). At most two commands, one that
/// removes and one that adds, so that a tag somebody else has added meanwhile is kept. None when nothing changed.
[[nodiscard]] std::vector<Command> libraryTags(const std::string& presetId,
                                               const std::vector<std::string>& before,
                                               const std::string& after);

} // namespace milkdobs::core
