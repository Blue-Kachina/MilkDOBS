// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's list without Qt (docs/06): search, tabs, tags, sort and what a cue from it
// sends. The behaviour follows MilkDAWp2's preset browser; the code is new.

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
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
  /// Its two nearest folders, "Particles/Blobby": what it is grouped by and tagged with. Unset: those of the folder
  /// above. The dock sets it from the whole path, because a source often points straight at the innermost folder.
  std::optional<std::string> nearest = std::nullopt;
};

/// The last two names of `folder` (either slash), joined with '/'. A drive or a leading slash is not a name.
[[nodiscard]] std::string nearestFolders(std::string_view folder);

/// The folders of an id or path: all before the last slash of either kind, with "/".
[[nodiscard]] std::string folderPathOf(std::string_view id);
/// The names in `nearest` ("Particles/Blobby") that are used as tags: lower case, the outer folder first, without `off`.
[[nodiscard]] std::vector<std::string> folderTagsIn(std::string_view nearest, const std::set<std::string>& off);

/// A preset's name taken apart at its first " - ", as MilkDrop packs write it. Without one there is no author.
struct PresetName {
  std::string author;
  std::string title;
};
[[nodiscard]] PresetName splitPresetName(std::string_view name);

/// True for a preset in a folder called "MilkDOBS Originals", wherever that is.
[[nodiscard]] bool inOriginalsFolder(std::string_view id);

enum class LibraryTab : std::uint8_t { All, Favourites, Rated, Recent, Originals };
/// "all", "favourites", "rated", "recent" or "originals": persisted as `filter_show`.
[[nodiscard]] std::string_view libraryTabName(LibraryTab tab) noexcept;
[[nodiscard]] std::optional<LibraryTab> parseLibraryTab(std::string_view name) noexcept;

/// Which presets a source picks from by itself: Next, Random and auto (docs/06 "Filters"). What somebody chooses by hand
/// is never held against it.
struct PresetFilter {
  std::string text{};                ///< As LibraryQuery::text.
  LibraryTab show = LibraryTab::All;
  std::string tag{};                 ///< Any of these, separated by commas; empty: no filter.
  bool operator==(const PresetFilter&) const = default;

  /// False when it lets everything through.
  [[nodiscard]] bool active() const;
};

/// What a filter lets through of the model's presets, by their index.
struct PresetChoice {
  std::vector<char> matches;  ///< 1 for a preset that may be picked.
  std::vector<float> weights; ///< For a weighted pick, from the ratings.
  std::size_t count = 0;      ///< How many match.
  std::map<std::string, std::vector<std::size_t>> tagged; ///< Every tag in use, folder tags too, and who has it.
};
enum class LibrarySort : std::uint8_t {
  Name,
  Rating,      ///< Most stars first.
  PrepareTime, ///< Quickest first, never prepared last.
};
/// "name", "rating" or "prepare".
[[nodiscard]] std::string_view librarySortName(LibrarySort sort) noexcept;
[[nodiscard]] std::optional<LibrarySort> parseLibrarySort(std::string_view name) noexcept;

enum class LibraryGroup : std::uint8_t { None, Folder, Author, Tag, Rating };
/// "none", "folder", "author", "tag" or "rating".
[[nodiscard]] std::string_view libraryGroupName(LibraryGroup group) noexcept;
[[nodiscard]] std::optional<LibraryGroup> parseLibraryGroup(std::string_view name) noexcept;

/// How the library is looked at. Kept on disk, so a value once written must keep decoding.
struct LibraryView {
  LibraryGroup group = LibraryGroup::Folder;
  std::set<std::string> foldersOff; ///< Lower case: folder names that are not used as tags.
  bool operator==(const LibraryView&) const = default;

  [[nodiscard]] std::string serialize() const;
  /// Unknown lines and values are skipped. Nothing for a file of a newer version, which must not be written over.
  [[nodiscard]] static std::optional<LibraryView> parse(std::string_view text);
};

/// A heading of the grouped list. Indices are those of row().
struct LibraryBranch {
  enum class Kind : std::uint8_t { Named, Stars, NotRated, NoAuthor, OtherAuthors, NoTags, NoFolder };
  Kind kind = Kind::Named;
  std::string key;  ///< Stays the same from query to query: remembers whether the group is open.
  std::string name; ///< Kind::Named: as shown. Kind::Stars: the number.
  std::vector<LibraryBranch> inside; ///< Folders only: the inner folders.
  std::vector<std::size_t> rows;     ///< In the query's order.
  bool operator==(const LibraryBranch&) const = default;

  [[nodiscard]] std::size_t count() const noexcept;
};

struct LibraryQuery {
  std::string text; ///< Every word must appear in the folder, name or tags (folder tags too), in any order.
  LibraryTab tab = LibraryTab::All;
  std::vector<std::string> tags = {}; ///< Any of these; empty: no filter.
  LibrarySort sort = LibrarySort::Name;
  bool reversed = false; ///< The other way round. Presets without a rating or a time stay last.
};

struct LibraryRow {
  std::string id;
  std::string name;
  std::string folder;
  std::string nearest;                 ///< "Particles/Blobby".
  std::vector<std::string> folderTags; ///< Those in use, lower case, the outer folder first. They are never stored with the preset.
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
  /// Lower-case folder names that are not used as tags.
  void setFoldersOff(std::set<std::string> names);

  [[nodiscard]] std::size_t size() const noexcept { return presets_.size(); }
  /// Indices for row(), in display order. Recent keeps its own order whatever `sort` says.
  [[nodiscard]] std::vector<std::size_t> query(const LibraryQuery& query) const;
  [[nodiscard]] PresetChoice choose(const PresetFilter& filter) const;
  [[nodiscard]] LibraryRow row(std::size_t index) const;
  /// Without the copies that row() makes: for going through all of them.
  [[nodiscard]] const std::string& idAt(std::size_t index) const { return presets_.at(index).preset.id; }
  [[nodiscard]] const std::string& nameAt(std::size_t index) const { return presets_.at(index).name; }
  /// The user's tags and the folder tags in use, sorted.
  [[nodiscard]] std::vector<std::string> allTags() const;
  /// `shown` (a query's result) under headings; empty for LibraryGroup::None. A preset is under each of its tags.
  /// The groups without a name come last, and an author with one preset in the library is among the other authors.
  [[nodiscard]] std::vector<LibraryBranch> group(const std::vector<std::size_t>& shown, LibraryGroup by) const;
  /// Every folder of the library, for choosing the names that are used as tags.
  [[nodiscard]] std::vector<LibraryBranch> folders() const;

private:
  struct Entry {
    LibraryPreset preset;
    std::string name;
    std::string folder;
    std::string nameKey; // lower case
    std::string path;    // lower case "folder/name"
    std::string nearest;
    std::string author; // lower case, "" without one
    std::vector<std::string> folderTags; // those in use, the outer folder first
    PresetInfo info;
    std::optional<float> prepareMs;
  };
  void tagFromFolders(Entry& entry) const;
  [[nodiscard]] bool matches(const Entry& entry,
                             const std::vector<std::string>& words,
                             const std::vector<std::string>& tags) const;

  std::vector<Entry> presets_;
  std::map<std::string, std::size_t> byId_;
  std::map<std::string, float> prepareMs_; // kept over a rescan
  std::vector<std::string> recent_;
  std::map<std::string, std::pair<std::string, std::size_t>> authors_; // lower case: as first written, and how many
  std::set<std::string> foldersOff_;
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
