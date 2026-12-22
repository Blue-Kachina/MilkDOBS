// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/core/LibraryModel.h"

#include <algorithm>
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

} // namespace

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

bool LibraryModel::matches(const Entry& entry,
                           const std::vector<std::string>& words,
                           const std::vector<std::string>& tags) const {
  if (!PresetMetadata::matchesFilter(entry.info, tags)) {
    return false;
  }
  return std::all_of(words.begin(), words.end(), [&](const std::string& word) {
    return entry.path.find(word) != std::string::npos ||
           std::any_of(entry.info.tags.begin(), entry.info.tags.end(), [&](const std::string& tag) {
             return tag.find(word) != std::string::npos;
           });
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
      return x.info.rating > y.info.rating;
    }
    if (query.sort == LibrarySort::PrepareTime && x.prepareMs != y.prepareMs) {
      return x.prepareMs && (!y.prepareMs || *x.prepareMs < *y.prepareMs);
    }
    return x.nameKey != y.nameKey ? x.nameKey < y.nameKey : x.preset.id < y.preset.id;
  });
  return out;
}

LibraryRow LibraryModel::row(std::size_t index) const {
  const Entry& entry = presets_.at(index);
  return LibraryRow{entry.preset.id,
                    entry.name,
                    entry.folder,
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
