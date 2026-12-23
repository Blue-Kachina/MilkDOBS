// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The library dock's data side (docs/06, docs/02 "Runtime loader"): one low-priority loader thread
// that scans the preset folders, keeps ratings and tags on disk, and remembers what was played and
// how long it took to prepare. No Qt, no OBS.
//
// Every public function is short: it queues work for the loader and returns, or copies under a lock
// held only for that. The sources' workers call it; nothing calls it from OBS's render or tick.

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "milkdobs/core/LibraryModel.h"
#include "milkdobs/core/RemoteJson.h"

namespace milkdobs::obs {

/// Every .milk and .milkdawp under `roots` (a .milk with a .milkdawp beside it is left out, as in
/// Playlist), with absolute UTF-8 ids ('/' separators), the folder relative to its root, and the names of
/// the two nearest folders whatever the root is (for the originals: from "MilkDOBS Originals" on). A root
/// that is missing or unreadable adds nothing. `stop` ends the scan early.
[[nodiscard]] std::vector<core::LibraryPreset>
scanPresetFolders(const std::vector<std::string>& roots,
                  const std::string& originalsRoot,
                  const std::atomic<bool>* stop = nullptr);

/// Something that happened after the newest model was built.
struct LibraryUpdate {
  enum class Kind : std::uint8_t { Played, Prepared, Metadata };
  Kind kind = Kind::Played;
  std::string id;
  float ms = 0.0F;
  core::PresetMetadata metadata; ///< Kind::Metadata only.
};

struct LibraryChanges {
  std::unique_ptr<core::LibraryModel> model; ///< A finished scan, or null. Apply before `updates`.
  std::vector<LibraryUpdate> updates;
  std::optional<core::LibraryView> view; ///< Read from disk: once, soon after open().
  double scanMs = 0.0; ///< With a model: how long its scan took.
};

class LibraryStore {
public:
  using LogFn = std::function<void(const std::string&)>;

  LibraryStore() = default;
  ~LibraryStore() { close(); }
  LibraryStore(const LibraryStore&) = delete;
  LibraryStore& operator=(const LibraryStore&) = delete;

  /// The module's one store. It must be closed before the module unloads.
  static LibraryStore& instance();

  /// Starts the loader, which reads `metadataFile` and `viewFile` first (UTF-8 paths; empty: nothing is kept on
  /// disk).
  void open(const std::string& metadataFile, LogFn log = {}, const std::string& viewFile = {});
  /// Saves and joins. Calls after this are ignored.
  void close();

  void scan(std::vector<std::string> roots, std::string originalsRoot);
  void rate(std::string preset, int rating);
  void tag(std::string preset, std::string tag, bool add);
  /// A toggle is resolved on the loader thread, after the edits queued before it.
  void favourite(std::string preset, core::Toggle state);
  /// A `rate`, `tag` or `favourite` that names its preset (docs/07); anything else is ignored.
  void edit(core::Verb verb, const core::Args& args);
  /// Keeps how the library is looked at.
  void setView(core::LibraryView view);
  void notePlayed(std::string preset);
  void notePrepared(std::string preset, float ms);
  [[nodiscard]] core::PresetInfo infoOf(const std::string& preset) const;
  [[nodiscard]] int ratingOf(const std::string& preset) const { return infoOf(preset).rating; }

  /// Fills what ListPresets says about a preset besides its name (docs/07): the rating and the stored tags, and how
  /// long it last took to prepare since OBS started (0: not yet). From memory only, so a websocket request thread may
  /// call it: it never reads the disk and never waits for the loader's work.
  void describe(const std::string& preset, core::PresetEntry& entry) const;

  /// What the loader has finished since the last call. The list's owner calls it.
  [[nodiscard]] LibraryChanges take();
  [[nodiscard]] bool scanning() const noexcept {
    return scans_.load(std::memory_order_acquire) > 0;
  }

  /// Tests: waits until the loader has done everything queued so far.
  void flush();
  /// Tests: the thread the newest scan ran on.
  [[nodiscard]] std::thread::id scanThread() const;

private:
  void post(std::function<void()> job);
  void run();
  void load();
  void loadView();
  void save();
  void saveMetadata();
  void saveView();
  /// Writes beside the file first, then takes its place. False, and a line in the log, when that failed.
  bool replaceFile(const std::filesystem::path& file, const std::string& text, const char* what);
  void publishLocked(LibraryUpdate update);
  void editMetadata(const std::string& preset, const std::function<void(core::PresetInfo&)>& edit);

  mutable std::mutex mutex_;
  std::condition_variable cv_;
  std::condition_variable idle_;
  std::deque<std::function<void()>> jobs_; // guarded by mutex_
  bool open_ = false;                      // guarded by mutex_
  bool busy_ = false;                      // guarded by mutex_
  core::PresetMetadata metadata_;          // written by the loader under mutex_
  LibraryChanges changes_;                 // guarded by mutex_
  std::thread::id scanThread_;             // guarded by mutex_
  std::atomic<bool> stopScan_{false};
  std::atomic<int> scans_{0};
  std::thread thread_;

  // The loader's own.
  std::filesystem::path file_;
  LogFn log_;
  bool dirty_ = false;
  bool keepFile_ = false; ///< The file is there but could not be read: never write over it.
  std::filesystem::path viewFile_;
  core::LibraryView view_;
  bool viewDirty_ = false;
  bool keepViewFile_ = false; ///< The same for the view, or it is of a newer version.
  std::vector<std::string> recent_; // newest first
  std::map<std::string, float> prepareMs_; // written by the loader under mutex_
};

} // namespace milkdobs::obs
