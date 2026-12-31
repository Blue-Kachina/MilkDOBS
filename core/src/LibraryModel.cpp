// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/LibraryModel.h"

#include <algorithm>
#include <numeric>
#include <utility>

#include "milkdobs/core/RackModel.h"

namespace milkdobs::core {

namespace {

std::string lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    } else if (c == '\\') {
      c = '/';
    }
  }
  return out;
}

std::vector<std::string> wordsOf(std::string_view text) {
  std::vector<std::string> words;
  std::string word;
  for (const char c : lower(text)) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!word.empty()) {
        words.push_back(std::move(word));
        word.clear();
      }
    } else {
      word += c;
    }
  }
  if (!word.empty()) {
    words.push_back(std::move(word));
  }
  return words;
}

/// The folders of an id, without the "bundle:" that says where it comes from.
std::string folderOf(std::string_view id) {
  if (id.starts_with("bundle:")) {
    id.remove_prefix(7);
  }
  const auto slash = id.find_last_of("/\\");
  std::string folder(slash == std::string_view::npos ? std::string_view{} : id.substr(0, slash));
  std::replace(folder.begin(), folder.end(), '\\', '/');
  return folder;
}

std::string_view trimmed(std::string_view text) {
  const auto first = text.find_first_not_of(" \t");
  return first == std::string_view::npos ? std::string_view{}
                                         : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

/// "Particles/Blobby" -> "Particles", "Blobby".
std::vector<std::string> partsOf(std::string_view folder) {
  std::vector<std::string> parts;
  while (!folder.empty()) {
    const auto slash = folder.find('/');
    parts.emplace_back(folder.substr(0, slash));
    folder = slash == std::string_view::npos ? std::string_view{} : folder.substr(slash + 1);
  }
  return parts;
}

constexpr std::string_view kViewHeader = "milkdobs-library-view 1";

} // namespace

std::string nearestFolders(std::string_view folder) {
  std::vector<std::string_view> names;
  std::size_t start = 0;
  for (std::size_t i = 0; i <= folder.size(); ++i) {
    if (i == folder.size() || folder[i] == '/' || folder[i] == '\\') {
      const std::string_view name = folder.substr(start, i - start);
      if (!name.empty() && name.back() != ':') {
        names.push_back(name);
      }
      start = i + 1;
    }
  }
  std::string out;
  for (std::size_t i = names.size() > 2 ? names.size() - 2 : 0; i < names.size(); ++i) {
    out += (out.empty() ? "" : "/") + std::string(names[i]);
  }
  return out;
}

std::string folderPathOf(std::string_view id) {
  return folderOf(id);
}

std::vector<std::string> folderTagsIn(std::string_view nearest, const std::set<std::string>& off) {
  std::vector<std::string> tags;
  for (auto& name : partsOf(lower(nearest))) {
    if (!off.contains(name) && (tags.empty() || tags.front() != name)) {
      tags.push_back(std::move(name));
    }
  }
  return tags;
}

PresetName splitPresetName(std::string_view name) {
  constexpr std::string_view kDash = " - ";
  const auto at = name.find(kDash);
  if (at != std::string_view::npos) {
    const auto author = trimmed(name.substr(0, at));
    const auto title = trimmed(name.substr(at + kDash.size()));
    if (!author.empty() && !title.empty()) {
      return {std::string(author), std::string(title)};
    }
  }
  return {{}, std::string(name)};
}

bool inOriginalsFolder(std::string_view id) {
  auto parts = partsOf(lower(id));
  return parts.size() > 1 && std::find(parts.begin(), parts.end() - 1, "milkdobs originals") != parts.end() - 1;
}

std::string_view libraryTabName(LibraryTab tab) noexcept {
  switch (tab) {
    case LibraryTab::Favourites:
      return "favourites";
    case LibraryTab::Rated:
      return "rated";
    case LibraryTab::Recent:
      return "recent";
    case LibraryTab::Originals:
      return "originals";
    case LibraryTab::All:
      break;
  }
  return "all";
}

std::optional<LibraryTab> parseLibraryTab(std::string_view name) noexcept {
  for (const auto tab :
       {LibraryTab::All, LibraryTab::Favourites, LibraryTab::Rated, LibraryTab::Recent, LibraryTab::Originals}) {
    if (libraryTabName(tab) == name) {
      return tab;
    }
  }
  return std::nullopt;
}

bool PresetFilter::active() const {
  return show != LibraryTab::All || !wordsOf(text).empty() || !PresetMetadata::parseTags(tag).empty();
}

std::string_view libraryGroupName(LibraryGroup group) noexcept {
  switch (group) {
    case LibraryGroup::Folder:
      return "folder";
    case LibraryGroup::Author:
      return "author";
    case LibraryGroup::Tag:
      return "tag";
    case LibraryGroup::Rating:
      return "rating";
    case LibraryGroup::None:
      break;
  }
  return "none";
}

std::optional<LibraryGroup> parseLibraryGroup(std::string_view name) noexcept {
  for (const auto group :
       {LibraryGroup::None, LibraryGroup::Folder, LibraryGroup::Author, LibraryGroup::Tag, LibraryGroup::Rating}) {
    if (libraryGroupName(group) == name) {
      return group;
    }
  }
  return std::nullopt;
}

std::string LibraryView::serialize() const {
  std::string text(kViewHeader);
  text += "\ngroup\t" + std::string(libraryGroupName(group)) + "\n";
  for (const auto& name : foldersOff) {
    text += "folder-off\t" + name + "\n";
  }
  return text;
}

std::optional<LibraryView> LibraryView::parse(std::string_view text) {
  LibraryView view;
  bool first = true;
  while (!text.empty()) {
    const auto end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    if (line.ends_with('\r')) {
      line.remove_suffix(1);
    }
    if (std::exchange(first, false)) {
      if (line != kViewHeader) {
        return std::nullopt;
      }
      continue;
    }
    const auto tab = line.find('\t');
    if (tab == std::string_view::npos) {
      continue;
    }
    const auto key = line.substr(0, tab);
    const auto value = line.substr(tab + 1);
    if (key == "group") {
      view.group = parseLibraryGroup(value).value_or(view.group);
    } else if (key == "folder-off" && !value.empty()) {
      view.foldersOff.insert(lower(value));
    }
  }
  return view;
}

std::size_t LibraryBranch::count() const noexcept {
  std::size_t total = rows.size();
  for (const auto& branch : inside) {
    total += branch.count();
  }
  return total;
}

std::string_view librarySortName(LibrarySort sort) noexcept {
  switch (sort) {
    case LibrarySort::Rating:
      return "rating";
    case LibrarySort::PrepareTime:
      return "prepare";
    case LibrarySort::Name:
      break;
  }
  return "name";
}

std::optional<LibrarySort> parseLibrarySort(std::string_view name) noexcept {
  for (const auto sort : {LibrarySort::Name, LibrarySort::Rating, LibrarySort::PrepareTime}) {
    if (librarySortName(sort) == name) {
      return sort;
    }
  }
  return std::nullopt;
}

void LibraryModel::setPresets(std::vector<LibraryPreset> presets) {
  presets_.clear();
  byId_.clear();
  authors_.clear();
  presets_.reserve(presets.size());
  for (auto& preset : presets) {
    if (byId_.contains(preset.id)) {
      continue;
    }
    Entry entry;
    entry.name = presetTitle(preset.id);
    entry.folder = preset.folder ? *preset.folder : folderOf(preset.id);
    entry.nameKey = lower(entry.name);
    entry.path = entry.folder.empty() ? entry.nameKey : lower(entry.folder) + "/" + entry.nameKey;
    entry.nearest = nearestFolders(preset.nearest ? *preset.nearest : entry.folder);
    tagFromFolders(entry);
    if (const std::string author = splitPresetName(entry.name).author; !author.empty()) {
      entry.author = lower(author);
      ++authors_.try_emplace(entry.author, author, 0).first->second.second;
    }
    entry.info = metadata_.get(preset.id);
    if (const auto it = prepareMs_.find(preset.id); it != prepareMs_.end()) {
      entry.prepareMs = it->second;
    }
    byId_.emplace(preset.id, presets_.size());
    entry.preset = std::move(preset);
    presets_.push_back(std::move(entry));
  }
}

void LibraryModel::setMetadata(PresetMetadata metadata) {
  metadata_ = std::move(metadata);
  for (auto& entry : presets_) {
    entry.info = metadata_.get(entry.preset.id);
  }
}

void LibraryModel::notePlayed(const std::string& id) {
  if (id.empty()) {
    return;
  }
  std::erase(recent_, id);
  recent_.insert(recent_.begin(), id);
  if (recent_.size() > kRecentLimit) {
    recent_.resize(kRecentLimit);
  }
}

void LibraryModel::setPrepareTime(const std::string& id, float ms) {
  prepareMs_[id] = ms;
  if (const auto it = byId_.find(id); it != byId_.end()) {
    presets_[it->second].prepareMs = ms;
  }
}

void LibraryModel::setFoldersOff(std::set<std::string> names) {
  if (names == foldersOff_) {
    return;
  }
  foldersOff_ = std::move(names);
  for (auto& entry : presets_) {
    tagFromFolders(entry);
  }
}

void LibraryModel::tagFromFolders(Entry& entry) const {
  entry.folderTags = folderTagsIn(entry.nearest, foldersOff_);
}

std::vector<std::string> LibraryModel::allTags() const {
  const auto own = metadata_.allTags();
  std::set<std::string> tags(own.begin(), own.end());
  for (const auto& entry : presets_) {
    tags.insert(entry.folderTags.begin(), entry.folderTags.end());
  }
  return {tags.begin(), tags.end()};
}

std::vector<LibraryBranch> LibraryModel::group(const std::vector<std::size_t>& shown, LibraryGroup by) const {
  using Kind = LibraryBranch::Kind;
  std::vector<LibraryBranch> out;
  if (by == LibraryGroup::None) {
    return out;
  }
  std::map<std::string, std::size_t> at; // by key: where in `out`
  const auto branch = [&](Kind kind, std::string key, const std::string& name) -> LibraryBranch& {
    const auto [it, added] = at.try_emplace(std::move(key), out.size());
    if (added) {
      out.push_back(LibraryBranch{kind, it->first, name, {}, {}});
    }
    return out[it->second];
  };
  std::map<std::string, std::size_t> inner; // by key: where in its parent's `inside`
  for (const std::size_t index : shown) {
    const Entry& entry = presets_.at(index);
    switch (by) {
      case LibraryGroup::Folder: {
        const auto parts = partsOf(entry.nearest);
        if (parts.empty()) {
          branch(Kind::NoFolder, "folder?", {}).rows.push_back(index);
          break;
        }
        LibraryBranch& outer = branch(Kind::Named, "folder:" + lower(parts.front()), parts.front());
        if (parts.size() == 1) {
          outer.rows.push_back(index);
          break;
        }
        const auto [it, added] = inner.try_emplace("folder:" + lower(entry.nearest), outer.inside.size());
        if (added) {
          outer.inside.push_back(LibraryBranch{Kind::Named, it->first, parts.back(), {}, {}});
        }
        outer.inside[it->second].rows.push_back(index);
        break;
      }
      case LibraryGroup::Author: {
        const auto author = authors_.find(entry.author);
        if (author == authors_.end()) {
          branch(Kind::NoAuthor, "author?", {}).rows.push_back(index);
        } else if (author->second.second == 1) {
          branch(Kind::OtherAuthors, "author+", {}).rows.push_back(index);
        } else {
          branch(Kind::Named, "author:" + entry.author, author->second.first).rows.push_back(index);
        }
        break;
      }
      case LibraryGroup::Tag: {
        std::set<std::string> tags(entry.info.tags.begin(), entry.info.tags.end());
        tags.insert(entry.folderTags.begin(), entry.folderTags.end());
        for (const auto& tag : tags) {
          branch(Kind::Named, "tag:" + tag, tag).rows.push_back(index);
        }
        if (tags.empty()) {
          branch(Kind::NoTags, "tag?", {}).rows.push_back(index);
        }
        break;
      }
      case LibraryGroup::Rating:
        if (entry.info.rating > 0) {
          const std::string stars = std::to_string(entry.info.rating);
          branch(Kind::Stars, "rating:" + stars, stars).rows.push_back(index);
        } else {
          branch(Kind::NotRated, "rating?", {}).rows.push_back(index);
        }
        break;
      case LibraryGroup::None:
        break;
    }
  }
  const auto rank = [](const LibraryBranch& b) {
    return b.kind == Kind::Named || b.kind == Kind::Stars ? 0 : b.kind == Kind::OtherAuthors ? 1 : 2;
  };
  const auto before = [&](const LibraryBranch& a, const LibraryBranch& b) {
    if (rank(a) != rank(b)) {
      return rank(a) < rank(b);
    }
    return by == LibraryGroup::Rating ? a.key > b.key : a.key < b.key; // most stars first
  };
  std::sort(out.begin(), out.end(), before);
  for (auto& outer : out) {
    std::sort(outer.inside.begin(), outer.inside.end(), before);
  }
  return out;
}

std::vector<LibraryBranch> LibraryModel::folders() const {
  std::vector<std::size_t> all(presets_.size());
  std::iota(all.begin(), all.end(), std::size_t{0});
  return group(all, LibraryGroup::Folder);
}

bool LibraryModel::matches(const Entry& entry,
                           const std::vector<std::string>& words,
                           const std::vector<std::string>& tags) const {
  const auto has = [](const std::vector<std::string>& list, const std::string& tag) {
    return std::find(list.begin(), list.end(), tag) != list.end();
  };
  if (!PresetMetadata::matchesFilter(entry.info, tags) &&
      std::none_of(tags.begin(), tags.end(), [&](const std::string& tag) { return has(entry.folderTags, tag); })) {
    return false;
  }
  const auto within = [](const std::vector<std::string>& list, const std::string& word) {
    return std::any_of(
        list.begin(), list.end(), [&](const std::string& tag) { return tag.find(word) != std::string::npos; });
  };
  return std::all_of(words.begin(), words.end(), [&](const std::string& word) {
    return entry.path.find(word) != std::string::npos || within(entry.info.tags, word) ||
           within(entry.folderTags, word);
  });
}

std::vector<std::size_t> LibraryModel::query(const LibraryQuery& query) const {
  const std::vector<std::string> words = wordsOf(query.text);
  std::vector<std::string> tags;
  for (const auto& tag : query.tags) {
    for (auto& normalised : PresetMetadata::parseTags(tag)) {
      tags.push_back(std::move(normalised));
    }
  }
  std::vector<std::size_t> out;
  if (query.tab == LibraryTab::Recent) {
    for (const auto& id : recent_) {
      const auto it = byId_.find(id);
      if (it != byId_.end() && matches(presets_[it->second], words, tags)) {
        out.push_back(it->second);
      }
    }
    return out;
  }
  for (std::size_t i = 0; i < presets_.size(); ++i) {
    const Entry& entry = presets_[i];
    const bool inTab = query.tab == LibraryTab::All ||
                       (query.tab == LibraryTab::Favourites && entry.info.favourite) ||
                       (query.tab == LibraryTab::Rated && entry.info.rating > 0) ||
                       (query.tab == LibraryTab::Originals && entry.preset.original);
    if (inTab && matches(entry, words, tags)) {
      out.push_back(i);
    }
  }
  std::sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) {
    const Entry& x = presets_[a];
    const Entry& y = presets_[b];
    if (query.sort == LibrarySort::Rating && x.info.rating != y.info.rating) {
      if (x.info.rating == 0 || y.info.rating == 0) {
        return y.info.rating == 0;
      }
      return query.reversed ? x.info.rating < y.info.rating : x.info.rating > y.info.rating;
    }
    if (query.sort == LibrarySort::PrepareTime && x.prepareMs != y.prepareMs) {
      if (!x.prepareMs || !y.prepareMs) {
        return x.prepareMs.has_value();
      }
      return query.reversed ? *x.prepareMs > *y.prepareMs : *x.prepareMs < *y.prepareMs;
    }
    if (query.sort == LibrarySort::Name && query.reversed && x.nameKey != y.nameKey) {
      return x.nameKey > y.nameKey;
    }
    return x.nameKey != y.nameKey ? x.nameKey < y.nameKey : x.preset.id < y.preset.id;
  });
  return out;
}

PresetChoice LibraryModel::choose(const PresetFilter& filter) const {
  PresetChoice out;
  out.matches.assign(presets_.size(), 0);
  out.weights.reserve(presets_.size());
  LibraryQuery asked;
  asked.text = filter.text;
  asked.tab = filter.show;
  asked.tags = {filter.tag};
  const auto shown = query(asked);
  out.count = shown.size();
  for (const std::size_t index : shown) {
    out.matches[index] = 1;
  }
  for (std::size_t i = 0; i < presets_.size(); ++i) {
    const Entry& entry = presets_[i];
    out.weights.push_back(PresetMetadata::weightFor(entry.info));
    std::set<std::string> tags(entry.info.tags.begin(), entry.info.tags.end());
    tags.insert(entry.folderTags.begin(), entry.folderTags.end());
    for (const auto& tag : tags) {
      out.tagged[tag].push_back(i);
    }
  }
  return out;
}

LibraryRow LibraryModel::row(std::size_t index) const {
  const Entry& entry = presets_.at(index);
  return LibraryRow{entry.preset.id,
                    entry.name,
                    entry.folder,
                    entry.nearest,
                    entry.folderTags,
                    entry.info,
                    entry.preset.original,
                    entry.prepareMs};
}

std::optional<Command> libraryCue(const std::string& presetId, const std::vector<StripId>& strips) {
  if (presetId.empty() || strips.empty()) {
    return std::nullopt;
  }
  Command command;
  command.verb = Verb::Cue;
  command.args.text = presetId;
  command.origin = Origin::Dock;
  command.target = TargetStrips{strips};
  return command;
}

namespace {

Command presetCommand(Verb verb) {
  Command command;
  command.verb = verb;
  command.origin = Origin::Dock;
  return command;
}

} // namespace

std::optional<Command> libraryFavourite(const std::string& presetId, bool on) {
  if (presetId.empty()) {
    return std::nullopt;
  }
  Command command = presetCommand(Verb::Favourite);
  command.args.text = presetId;
  command.args.toggle = on ? Toggle::On : Toggle::Off;
  return command;
}

std::optional<Command> libraryRate(const std::string& presetId, int rating) {
  if (presetId.empty()) {
    return std::nullopt;
  }
  Command command = presetCommand(Verb::Rate);
  command.args.text = presetId;
  command.args.number = std::clamp(rating, 0, 5);
  return command;
}

std::vector<Command> libraryTags(const std::string& presetId,
                                 const std::vector<std::string>& before,
                                 const std::string& after) {
  std::vector<Command> out;
  if (presetId.empty()) {
    return out;
  }
  const auto wanted = PresetMetadata::parseTags(after);
  const auto send = [&](const std::vector<std::string>& from, const std::vector<std::string>& without, Toggle state) {
    std::vector<std::string> tags;
    for (const auto& tag : from) {
      if (std::find(without.begin(), without.end(), tag) == without.end()) {
        tags.push_back(tag);
      }
    }
    if (!tags.empty()) {
      Command command = presetCommand(Verb::Tag);
      command.args.text = PresetMetadata::joinTags(tags);
      command.args.value = presetId;
      command.args.toggle = state;
      out.push_back(std::move(command));
    }
  };
  send(before, wanted, Toggle::Off);
  send(wanted, before, Toggle::On);
  return out;
}

} // namespace milkdobs::core
