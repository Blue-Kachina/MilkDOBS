// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/LibraryDock.Store.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace milkdobs::obs {

namespace {

namespace fs = std::filesystem;

fs::path fromUtf8(const std::string& s) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string toUtf8(const fs::path& p) {
  const std::u8string s = p.generic_u8string();
  return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::string lowerAscii(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return s;
}
/// The sources hold paths with either slash; the list's ids use '/'.
std::string idOf(std::string preset) {
  std::replace(preset.begin(), preset.end(), '\\', '/');
  return preset;
}

void scanRoot(const std::string& root,
              bool original,
              const std::atomic<bool>* stop,
              std::set<std::string>& seen,
              std::vector<core::LibraryPreset>& out) {
  if (root.empty()) {
    return;
  }
  std::error_code ec;
  const fs::path base = fs::absolute(fromUtf8(root), ec);
  if (ec || !fs::is_directory(base, ec)) {
    return;
  }
  std::set<std::string> milkdawpStems;
  std::vector<std::pair<std::string, std::string>> milk; // id, folder
  const std::string baseText = toUtf8(base);
  const auto folderOf = [&](const fs::path& file) {
    std::string parent = toUtf8(file.parent_path());
    if (parent.size() <= baseText.size()) {
      return std::string{};
    }
    parent.erase(0, baseText.size());
    if (!parent.empty() && parent.front() == '/') {
      parent.erase(0, 1);
    }
    return parent;
  };
  const auto add = [&](const std::string& id, std::string folder) {
    if (seen.insert(id).second) {
      // The root's own path counts too: a source often points straight at the innermost folder. Where the module keeps
      // its originals says nothing about them.
      const auto slash = id.find_last_of('/');
      std::string nearest = core::nearestFolders(
          original ? "MilkDOBS Originals/" + folder : id.substr(0, slash == std::string::npos ? 0 : slash));
      out.push_back(core::LibraryPreset{id, original, std::move(folder), std::move(nearest)});
    }
  };
  fs::recursive_directory_iterator it(base, fs::directory_options::skip_permission_denied, ec);
  for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (stop != nullptr && stop->load(std::memory_order_relaxed)) {
      return;
    }
    std::error_code notRegular;
    if (!it->is_regular_file(notRegular)) {
      continue;
    }
    const std::string extension = lowerAscii(toUtf8(it->path().extension()));
    if (extension == ".milkdawp") {
      milkdawpStems.insert(lowerAscii(toUtf8(fs::path(it->path()).replace_extension())));
      add(toUtf8(it->path()), folderOf(it->path()));
    } else if (extension == ".milk") {
      milk.emplace_back(toUtf8(it->path()), folderOf(it->path()));
    }
  }
  for (auto& [id, folder] : milk) {
    const std::string stem = lowerAscii(id.substr(0, id.size() - 5)); // ".milk"
    if (!milkdawpStems.contains(stem)) {
      add(id, std::move(folder));
    }
  }
}

} // namespace

std::vector<core::LibraryPreset> scanPresetFolders(const std::vector<std::string>& roots,
                                                   const std::string& originalsRoot,
                                                   const std::atomic<bool>* stop) {
  std::vector<core::LibraryPreset> out;
  std::set<std::string> seen; // one folder inside another lists each file once
  scanRoot(originalsRoot, true, stop, seen, out);
  for (const auto& root : roots) {
    scanRoot(root, false, stop, seen, out);
  }
  return out;
}

LibraryStore& LibraryStore::instance() {
  static LibraryStore store;
  return store;
}

void LibraryStore::open(const std::string& metadataFile, LogFn log, const std::string& viewFile) {
  close();
  {
    const std::lock_guard lock(mutex_);
    open_ = true;
    metadata_ = {};
    changes_ = {};
    jobs_.clear();
  }
  file_ = fromUtf8(metadataFile);
  log_ = std::move(log);
  dirty_ = false;
  keepFile_ = false;
  viewFile_ = fromUtf8(viewFile);
  view_ = {};
  viewDirty_ = false;
  keepViewFile_ = false;
  recent_.clear();
  prepareMs_.clear();
  stopScan_.store(false);
  scans_.store(0);
  post([this] {
    load();
    loadView();
  });
  thread_ = std::thread([this] { run(); });
}

void LibraryStore::close() {
  {
    const std::lock_guard lock(mutex_);
    open_ = false;
  }
  stopScan_.store(true);
  cv_.notify_all();
  if (thread_.joinable()) {
    thread_.join();
  }
}

void LibraryStore::post(std::function<void()> job) {
  {
    const std::lock_guard lock(mutex_);
    if (!open_) {
      return;
    }
    jobs_.push_back(std::move(job));
  }
  cv_.notify_all();
}

void LibraryStore::run() {
#ifdef _WIN32
  SetThreadPriority(GetCurrentThread(),
                    THREAD_PRIORITY_BELOW_NORMAL); // docs/02 "Thread priorities"
#endif
  std::unique_lock lock(mutex_);
  for (;;) {
    cv_.wait(lock, [this] { return !jobs_.empty() || !open_; });
    if (jobs_.empty()) {
      break; // closed, and everything queued is done
    }
    auto job = std::move(jobs_.front());
    jobs_.pop_front();
    busy_ = true;
    lock.unlock();
    try {
      job();
    } catch (const std::exception& e) { // a failed scan or a full disk must not end OBS
      if (log_) {
        log_(std::string("library: ") + e.what());
      }
    }
    lock.lock();
    if (jobs_.empty()) {
      lock.unlock();
      try {
        save(); // once per batch of edits
      } catch (const std::exception& e) {
        if (log_) {
          log_(std::string("library: ") + e.what());
        }
      }
      lock.lock();
    }
    busy_ = false;
    idle_.notify_all();
  }
  idle_.notify_all();
}

void LibraryStore::flush() {
  std::unique_lock lock(mutex_);
  idle_.wait(lock, [this] { return (jobs_.empty() && !busy_) || !open_; });
}

void LibraryStore::load() {
  std::error_code ec;
  if (file_.empty() || !fs::exists(file_, ec)) {
    keepFile_ = static_cast<bool>(ec);
    return;
  }
  std::ifstream in(file_, std::ios::binary);
  if (!in) {
    keepFile_ = true;
    if (log_) {
      log_("library: cannot read the ratings file; it is left as it is");
    }
    return;
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  auto parsed = core::PresetMetadata::parse(text);
  const std::lock_guard lock(mutex_);
  metadata_ = std::move(parsed);
}

void LibraryStore::loadView() {
  std::error_code ec;
  if (!viewFile_.empty() && fs::exists(viewFile_, ec)) {
    std::ifstream in(viewFile_, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto parsed = in.bad() || !in.is_open() ? std::nullopt : core::LibraryView::parse(text);
    keepViewFile_ = !parsed;
    if (!parsed && log_) {
      log_("library: cannot use the view file; it is left as it is");
    }
    view_ = std::move(parsed).value_or(core::LibraryView{});
  } else {
    keepViewFile_ = static_cast<bool>(ec);
  }
  const std::lock_guard lock(mutex_);
  changes_.view = view_;
}

void LibraryStore::save() {
  saveMetadata();
  saveView();
}

void LibraryStore::saveMetadata() {
  if (!dirty_ || keepFile_ || file_.empty()) {
    return;
  }
  dirty_ = false;
  replaceFile(file_, metadata_.serialize(), "ratings"); // only this thread writes metadata_
}

void LibraryStore::saveView() {
  if (!viewDirty_ || keepViewFile_ || viewFile_.empty()) {
    return;
  }
  viewDirty_ = false;
  replaceFile(viewFile_, view_.serialize(), "view");
}

bool LibraryStore::replaceFile(const fs::path& file, const std::string& text, const char* what) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  fs::path temp = file;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << text;
    if (!out.flush()) {
      if (log_) {
        log_(std::string("library: cannot write the ") + what + " file");
      }
      return false;
    }
  }
  fs::rename(temp, file, ec);
  if (ec && log_) {
    log_(std::string("library: cannot replace the ") + what + " file: " + ec.message());
  }
  return !ec;
}

void LibraryStore::setView(core::LibraryView view) {
  post([this, view = std::move(view)]() mutable {
    if (view != view_) {
      view_ = std::move(view);
      viewDirty_ = true;
    }
  });
}

void LibraryStore::publishLocked(LibraryUpdate update) {
  if (update.kind == LibraryUpdate::Kind::Metadata) { // only the newest matters
    std::erase_if(changes_.updates,
                  [](const LibraryUpdate& u) { return u.kind == LibraryUpdate::Kind::Metadata; });
  } else if (changes_.updates.size() >=
             1000) { // nobody is taking them (no dock): the next scan carries the state
    changes_.updates.erase(changes_.updates.begin());
  }
  changes_.updates.push_back(std::move(update));
}

void LibraryStore::scan(std::vector<std::string> roots, std::string originalsRoot) {
  {
    const std::lock_guard lock(mutex_);
    if (!open_) {
      return;
    }
  }
  scans_.fetch_add(1);
  post([this, roots = std::move(roots), originalsRoot = std::move(originalsRoot)] {
    struct Done {
      std::atomic<int>& scans;
      ~Done() { scans.fetch_sub(1, std::memory_order_release); }
    } done{scans_};
    const auto start = std::chrono::steady_clock::now();
    auto presets = scanPresetFolders(roots, originalsRoot, &stopScan_);
    if (stopScan_.load()) {
      return;
    }
    auto model = std::make_unique<core::LibraryModel>();
    model->setFoldersOff(view_.foldersOff);
    model->setMetadata(metadata_);
    model->setPresets(std::move(presets));
    for (const auto& [id, ms] : prepareMs_) {
      model->setPrepareTime(id, ms);
    }
    for (auto it = recent_.rbegin(); it != recent_.rend(); ++it) {
      model->notePlayed(*it);
    }
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (log_) {
      log_("library: scanned " + std::to_string(model->size()) + " presets in " +
           std::to_string(static_cast<int>(ms)) + " ms on the loader thread");
    }
    const std::lock_guard lock(mutex_);
    changes_.model = std::move(model);
    changes_.updates.clear(); // the model has them
    changes_.scanMs = ms;
    scanThread_ = std::this_thread::get_id();
  });
}

void LibraryStore::editMetadata(const std::string& preset,
                                const std::function<void(core::PresetInfo&)>& edit) {
  core::PresetInfo info = metadata_.get(preset);
  const core::PresetInfo before = info;
  edit(info);
  if (info == before) {
    return;
  }
  const std::lock_guard lock(mutex_);
  metadata_.set(preset, std::move(info));
  dirty_ = true;
  publishLocked(LibraryUpdate{LibraryUpdate::Kind::Metadata, preset, 0.0F, metadata_});
}

void LibraryStore::rate(std::string preset, int rating) {
  if (preset.empty()) {
    return;
  }
  post([this, preset = idOf(std::move(preset)), rating] {
    editMetadata(preset,
                 [rating](core::PresetInfo& info) { info.rating = std::clamp(rating, 0, 5); });
  });
}

void LibraryStore::tag(std::string preset, std::string tag, bool add) {
  if (preset.empty()) {
    return;
  }
  post([this, preset = idOf(std::move(preset)), tag = std::move(tag), add] {
    editMetadata(preset, [&](core::PresetInfo& info) {
      for (const auto& one : core::PresetMetadata::parseTags(tag)) {
        std::erase(info.tags, one);
        if (add) {
          info.tags.push_back(one);
        }
      }
      std::sort(info.tags.begin(), info.tags.end());
    });
  });
}

void LibraryStore::favourite(std::string preset, core::Toggle state) {
  if (preset.empty()) {
    return;
  }
  post([this, preset = idOf(std::move(preset)), state] {
    editMetadata(preset, [state](core::PresetInfo& info) {
      info.favourite =
          state == core::Toggle::Toggle ? !info.favourite : state == core::Toggle::On;
    });
  });
}

void LibraryStore::edit(core::Verb verb, const core::Args& args) {
  const std::string& preset = core::namedPreset(verb, args);
  if (verb == core::Verb::Rate) {
    rate(preset, static_cast<int>(args.number));
  } else if (verb == core::Verb::Tag) {
    tag(preset, args.text, args.toggle.value_or(core::Toggle::On) != core::Toggle::Off);
  } else if (verb == core::Verb::Favourite) {
    favourite(preset, args.toggle.value_or(core::Toggle::Toggle));
  }
}

void LibraryStore::notePlayed(std::string preset) {
  if (preset.empty()) {
    return;
  }
  post([this, id = idOf(std::move(preset))] {
    std::erase(recent_, id);
    recent_.insert(recent_.begin(), id);
    if (recent_.size() > core::LibraryModel::kRecentLimit) {
      recent_.resize(core::LibraryModel::kRecentLimit);
    }
    const std::lock_guard lock(mutex_);
    publishLocked(LibraryUpdate{LibraryUpdate::Kind::Played, id, 0.0F, {}});
  });
}

void LibraryStore::notePrepared(std::string preset, float ms) {
  if (preset.empty()) {
    return;
  }
  post([this, id = idOf(std::move(preset)), ms] {
    const std::lock_guard lock(mutex_);
    prepareMs_[id] = ms;
    publishLocked(LibraryUpdate{LibraryUpdate::Kind::Prepared, id, ms, {}});
  });
}

core::PresetInfo LibraryStore::infoOf(const std::string& preset) const {
  const std::lock_guard lock(mutex_);
  return metadata_.get(preset);
}

void LibraryStore::describe(const std::string& preset, core::PresetEntry& entry) const {
  const std::string id = idOf(preset);
  const std::lock_guard lock(mutex_); // once for each preset: the sources' workers wait for no whole list
  core::PresetInfo info = metadata_.get(id);
  entry.rating = info.rating;
  entry.tags = std::move(info.tags);
  const auto it = prepareMs_.find(id);
  entry.lastPrepareMs = it == prepareMs_.end() ? 0.0 : static_cast<double>(it->second);
}

LibraryChanges LibraryStore::take() {
  const std::lock_guard lock(mutex_);
  return std::exchange(changes_, {});
}

std::thread::id LibraryStore::scanThread() const {
  const std::lock_guard lock(mutex_);
  return scanThread_;
}

} // namespace milkdobs::obs
