// SPDX-FileCopyrightText: 2026 The MilkDAWp contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Ported from MilkDAWp2 core/tests/PlaylistTests.cpp@9941b15

#include <deque>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/Playlist.h"

using namespace milkdobs::core;

namespace {
class TempPresetFolder {
public:
  TempPresetFolder() {
    root_ = std::filesystem::temp_directory_path() /
            std::filesystem::path("milkdawp_playlist_test_" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root_ / "subdir");

    write(root_ / "b.milk");
    write(root_ / "a.milk");
    write(root_ / "subdir" / "c.milk");
    write(root_ / "not_a_preset.txt");
  }

  ~TempPresetFolder() { std::filesystem::remove_all(root_); }

  [[nodiscard]] std::string path() const { return root_.string(); }

private:
  static void write(const std::filesystem::path& p) { std::ofstream(p) << "dummy"; }
  std::filesystem::path root_;
};
} // namespace

TEST_CASE("Playlist::scanFolder finds only .milk files, recursively, in stable order",
          "[core][Playlist]") {
  TempPresetFolder folder;
  auto entries = Playlist::scanFolder(folder.path());

  REQUIRE(entries.size() == 3);
  CHECK(entries[0].relativePath == "a.milk");
  CHECK(entries[1].relativePath == "b.milk");
  CHECK(entries[2].relativePath == std::filesystem::path("subdir") / "c.milk");

  // Rescanning gives the exact same order.
  auto rescan = Playlist::scanFolder(folder.path());
  REQUIRE(rescan.size() == entries.size());
  for (std::size_t i = 0; i < entries.size(); ++i) {
    CHECK(rescan[i].relativePath == entries[i].relativePath);
  }
}

TEST_CASE("Playlist::scanFolder finds .milkdawp presets; the .milk one was made from isn't listed twice (8.10)",
          "[core][Playlist]") {
  const auto root = std::filesystem::temp_directory_path() /
                    std::filesystem::path("milkdawp_playlist_mdw_" + std::to_string(std::random_device{}()));
  std::filesystem::create_directories(root / "pack");
  for (const char* name : {"a.milk", "a.milkdawp", "b.milk", "C.MILKDAWP", "c.milk", "pack/a.milk", "d.milkdawp"}) {
    std::ofstream(root / name) << "zoom=1";
  }
  const auto entries = Playlist::scanFolder(root.string());
  std::filesystem::remove_all(root);

  std::vector<std::string> names;
  for (const auto& entry : entries) {
    names.push_back(std::filesystem::path(entry.relativePath).generic_string());
  }
  // a.milk and c.milk have their .milkdawp beside them; pack/a.milk doesn't.
  CHECK(names == std::vector<std::string>{"C.MILKDAWP", "a.milkdawp", "b.milk", "d.milkdawp", "pack/a.milk"});
}

TEST_CASE("Playlist::scanFolder lists .milkdobs before .milkdawp before .milk of the same name", "[core][Playlist]") {
  const auto root = std::filesystem::temp_directory_path() /
                    std::filesystem::path("milkdobs_playlist_" + std::to_string(std::random_device{}()));
  std::filesystem::create_directories(root / "pack");
  for (const char* name : {"a.milk", "a.milkdawp", "A.MilkDOBS", "b.milk", "b.milkdobs", "c.milkdawp", "pack/a.milk", "d.milk2",
                           ".milk"}) {
    std::ofstream(root / name) << "zoom=1";
  }
  const auto entries = Playlist::scanFolder(root.string());
  std::filesystem::remove_all(root);

  std::vector<std::string> names;
  for (const auto& entry : entries) {
    names.push_back(std::filesystem::path(entry.relativePath).generic_string());
  }
  CHECK(names == std::vector<std::string>{"A.MilkDOBS", "b.milkdobs", "c.milkdawp", "pack/a.milk"});
}

namespace {
// The bytes of a u8 literal, however the compiler reads this file.
std::string utf8(const char8_t* text) { return reinterpret_cast<const char*>(text); }

std::filesystem::path fromUtf8(const std::string& text) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}
} // namespace

TEST_CASE("Playlist::scanFolder takes and gives UTF-8, also outside the ANSI code page", "[core][Playlist]") {
  // Latin-1, a symbol and Japanese: no single Windows code page holds all three.
  const std::u8string folderName = u8"milkdobs_Gr\u00fcn_\u2728_\u65e5\u672c_" +
                                   std::u8string(reinterpret_cast<const char8_t*>(
                                       std::to_string(std::random_device{}()).c_str()));
  const auto root = std::filesystem::temp_directory_path() / std::filesystem::path(folderName);
  std::filesystem::create_directories(root / std::filesystem::path(u8"\u65e5\u672c"));
  for (const char8_t* name : {u8"Gl\u00fchen.milk", u8"Gl\u00fchen.milkdawp", u8"\u65e5\u672c/\u6ce2.milk", u8"plain.milk"}) {
    std::ofstream(root / std::filesystem::path(name)) << "zoom=1";
  }
  const std::u8string rootU8 = root.u8string();
  const std::string rootUtf8(reinterpret_cast<const char*>(rootU8.data()), rootU8.size());

  const auto entries = Playlist::scanFolder(rootUtf8);
  std::vector<std::string> names;
  for (const auto& entry : entries) {
    names.push_back(entry.relativePath);
    CHECK(entry.absolutePath.find(rootUtf8) == 0);
    CHECK(std::filesystem::is_regular_file(fromUtf8(entry.absolutePath))); // what a caller opens it with
  }
  const std::string separator(1, static_cast<char>(std::filesystem::path::preferred_separator));
  CHECK(names == std::vector<std::string>{utf8(u8"Gl\u00fchen.milkdawp"), "plain.milk",
                                          utf8(u8"\u65e5\u672c") + separator + utf8(u8"\u6ce2.milk")});
  std::filesystem::remove_all(root);
}

TEST_CASE("Playlist::scanFolder gives ASCII paths byte for byte as path::string() did", "[core][Playlist]") {
  // Preset ids built from these are saved in scene collections: the separators must stay the platform's own.
  TempPresetFolder folder;
  const auto entries = Playlist::scanFolder(folder.path());
  REQUIRE(entries.size() == 3);
  const std::filesystem::path root(folder.path());
  CHECK(entries[2].relativePath == (std::filesystem::path("subdir") / "c.milk").string());
  CHECK(entries[2].absolutePath == std::filesystem::absolute(root / "subdir" / "c.milk").string());
}

#ifdef _WIN32
TEST_CASE("Playlist::scanFolder leaves out a name that is not valid Unicode and lists the rest", "[core][Playlist]") {
  TempPresetFolder folder;
  const std::filesystem::path root(folder.path());
  std::ofstream(root / std::filesystem::path(L"lone\xD800.milk")) << "zoom=1"; // half a surrogate pair: NTFS takes it
  std::vector<PlaylistEntry> entries;
  REQUIRE_NOTHROW(entries = Playlist::scanFolder(folder.path()));
  CHECK(entries.size() == 3);
}
#endif

TEST_CASE("Playlist::scanFolder on a nonexistent folder returns empty", "[core][Playlist]") {
  CHECK(Playlist::scanFolder("Z:/definitely/does/not/exist/milkdawp").empty());
}

namespace {
std::vector<PlaylistEntry> makeEntries(std::size_t n) {
  std::vector<PlaylistEntry> entries;
  for (std::size_t i = 0; i < n; ++i) {
    PlaylistEntry entry;
    entry.absolutePath = "/presets/" + std::to_string(i) + ".milk";
    entry.relativePath = std::to_string(i) + ".milk";
    entries.push_back(entry);
  }
  return entries;
}
} // namespace

TEST_CASE("Playlist sequential policy wraps in both directions", "[core][Playlist]") {
  Playlist playlist(makeEntries(3));
  playlist.setPolicy(PlaylistPolicy::Sequential);
  std::mt19937 rng(1);

  CHECK(playlist.currentIndex() == 0);
  CHECK(playlist.advanceNext(rng) == 1);
  CHECK(playlist.advanceNext(rng) == 2);
  CHECK(playlist.advanceNext(rng) == 0); // wraps forward
  CHECK(playlist.advancePrevious() == 2); // history-based: back to where we came from
  CHECK(playlist.advancePrevious() == 1);
}

TEST_CASE("Playlist lock prevents both advanceNext and advancePrevious", "[core][Playlist]") {
  Playlist playlist(makeEntries(4));
  playlist.setLocked(true);
  std::mt19937 rng(1);

  CHECK(playlist.advanceNext(rng) == 0);
  playlist.setCurrentIndex(2); // explicit selection still works while locked
  CHECK(playlist.advanceNext(rng) == 2);
  CHECK(playlist.advancePrevious() == 2);
}

TEST_CASE("Playlist setCurrentIndex clamps out-of-range values", "[core][Playlist]") {
  Playlist playlist(makeEntries(3));
  playlist.setCurrentIndex(999);
  CHECK(playlist.currentIndex() == 2);
}

TEST_CASE("Playlist ShuffleNoRepeat never repeats within the history window",
          "[core][Playlist]") {
  Playlist playlist(makeEntries(10));
  playlist.setPolicy(PlaylistPolicy::ShuffleNoRepeat);
  playlist.setHistoryWindowSize(5);
  std::mt19937 rng(42);

  std::deque<std::size_t> recent;
  for (int i = 0; i < 200; ++i) {
    auto next = playlist.advanceNext(rng);
    // The newly-picked index must not equal any of the last 5 picks.
    for (auto r : recent) {
      CHECK(next != r);
    }
    recent.push_back(next);
    if (recent.size() > 5) {
      recent.pop_front();
    }
  }
}

TEST_CASE("Playlist ShuffleNoRepeat visits every entry given enough advances",
          "[core][Playlist]") {
  Playlist playlist(makeEntries(5));
  playlist.setPolicy(PlaylistPolicy::ShuffleNoRepeat);
  playlist.setHistoryWindowSize(2);
  std::mt19937 rng(7);

  std::set<std::size_t> visited;
  for (int i = 0; i < 100; ++i) {
    visited.insert(playlist.advanceNext(rng));
  }
  CHECK(visited.size() == 5);
}

TEST_CASE("Playlist Weighted policy strongly favors a much higher weight",
          "[core][Playlist]") {
  auto entries = makeEntries(3);
  entries[0].weight = 1000.0f;
  entries[1].weight = 1.0f;
  entries[2].weight = 1.0f;
  Playlist playlist(std::move(entries));
  playlist.setPolicy(PlaylistPolicy::Weighted);
  playlist.setHistoryWindowSize(0); // allow immediate repeats so weighting alone is measured
  std::mt19937 rng(123);

  std::size_t heavyPicks = 0;
  constexpr int trials = 500;
  for (int i = 0; i < trials; ++i) {
    if (playlist.advanceNext(rng) == 0) {
      ++heavyPicks;
    }
  }

  CHECK(heavyPicks > trials * 0.9);
}

TEST_CASE("Playlist advancePrevious retraces actual play history, not just index-1",
          "[core][Playlist]") {
  Playlist playlist(makeEntries(5));
  playlist.setPolicy(PlaylistPolicy::ShuffleNoRepeat);
  std::mt19937 rng(99);

  std::vector<std::size_t> path{playlist.currentIndex()};
  for (int i = 0; i < 5; ++i) {
    path.push_back(playlist.advanceNext(rng));
  }

  // path.back() is where we are now; walk backward through path[size-2..0].
  for (std::size_t stepsBack = 1; stepsBack < path.size(); ++stepsBack) {
    const std::size_t expected = path[path.size() - 1 - stepsBack];
    CHECK(playlist.advancePrevious() == expected);
  }
}

TEST_CASE("Sequential skips presets that aren't auto-selectable", "[core][Playlist]") {
  Playlist playlist(makeEntries(5));
  playlist.setSelectionInfo(1, 1.0f, false);
  playlist.setSelectionInfo(2, 1.0f, false);
  std::mt19937 rng(1);
  CHECK(playlist.advanceNext(rng) == 3);
  CHECK(playlist.advanceNext(rng) == 4);
  CHECK(playlist.advanceNext(rng) == 0);
  CHECK(playlist.advanceNext(rng) == 3);
}

TEST_CASE("Shuffle and Weighted never auto-select an excluded preset", "[core][Playlist]") {
  for (const auto policy : {PlaylistPolicy::ShuffleNoRepeat, PlaylistPolicy::Weighted}) {
    Playlist playlist(makeEntries(6));
    playlist.setPolicy(policy);
    playlist.setHistoryWindowSize(2);
    playlist.setSelectionInfo(2, 1.0f, false);
    playlist.setSelectionInfo(4, 100.0f, false); // a heavy weight doesn't override it
    std::mt19937 rng(7);
    for (int i = 0; i < 300; ++i) {
      const auto index = playlist.advanceNext(rng);
      CHECK(index != 2);
      CHECK(index != 4);
    }
  }
}

TEST_CASE("A pick by hand still plays an excluded preset", "[core][Playlist]") {
  Playlist playlist(makeEntries(3));
  playlist.setSelectionInfo(1, 1.0f, false);
  playlist.setCurrentIndex(1);
  CHECK(playlist.currentIndex() == 1);
}

TEST_CASE("When nothing is auto-selectable, everything is", "[core][Playlist]") {
  // A tag filter no preset matches: ignored rather than stopping playback.
  Playlist playlist(makeEntries(3));
  for (std::size_t i = 0; i < 3; ++i) {
    playlist.setSelectionInfo(i, 1.0f, false);
  }
  std::mt19937 rng(1);
  CHECK(playlist.advanceNext(rng) == 1);
  CHECK(playlist.advancePrevious() == 0);
}

TEST_CASE("Previous without history skips excluded presets", "[core][Playlist]") {
  Playlist playlist(makeEntries(4));
  playlist.setSelectionInfo(3, 1.0f, false);
  CHECK(playlist.advancePrevious() == 2); // from 0, wrapping past 3
}

TEST_CASE("Only one auto-selectable preset: shuffle stays on it", "[core][Playlist]") {
  Playlist playlist(makeEntries(4));
  playlist.setPolicy(PlaylistPolicy::ShuffleNoRepeat);
  for (const std::size_t i : {0U, 1U, 3U}) {
    playlist.setSelectionInfo(i, 1.0f, false);
  }
  playlist.setCurrentIndex(2);
  std::mt19937 rng(3);
  CHECK(playlist.advanceNext(rng) == 2);
}

TEST_CASE("a filter holds for every way forward, and never for Previous", "[core][Playlist][filter]") {
  std::mt19937 rng(7);
  for (const auto policy : {PlaylistPolicy::Sequential, PlaylistPolicy::ShuffleNoRepeat, PlaylistPolicy::Weighted}) {
    Playlist playlist(makeEntries(20));
    playlist.setPolicy(policy);
    std::vector<char> only(20, 0);
    only[3] = only[7] = only[12] = 1;
    playlist.setFilter(only);
    playlist.setCurrentIndex(5); // chosen by hand: outside the filter, and it plays
    CHECK(playlist.currentIndex() == 5);
    CHECK(playlist.canAdvance());
    for (int i = 0; i < 50; ++i) {
      const auto at = playlist.advanceNext(rng);
      CHECK((at == 3 || at == 7 || at == 12));
    }
  }
  Playlist back(makeEntries(20));
  back.setCurrentIndex(5);
  std::vector<char> only(20, 0);
  only[7] = 1;
  back.setFilter(only);
  CHECK(back.advanceNext(rng) == 7);
  CHECK(back.advancePrevious() == 5);
}

TEST_CASE("a filter that leaves nothing changes nothing, also when all it leaves has failed", "[core][Playlist][filter]") {
  std::mt19937 rng(7);
  Playlist playlist(makeEntries(4));
  playlist.setCurrentIndex(2);
  playlist.setFilter(std::vector<char>(4, 0));
  CHECK_FALSE(playlist.canAdvance());
  CHECK(playlist.advanceNext(rng) == 2);

  playlist.setFilter({0, 1, 0, 0});
  CHECK(playlist.canAdvance());
  playlist.setSelectionInfo(1, 1.0F, false); // it would not compile
  CHECK_FALSE(playlist.canAdvance());
  CHECK(playlist.advanceNext(rng) == 2);

  playlist.setFilter({}); // no filter: the others again
  CHECK(playlist.canAdvance());
  CHECK(playlist.advanceNext(rng) == 3);
}

TEST_CASE("A new source opens on the pack's preset that shows something, whatever folder holds the pack", "[playlist]") {
  const auto opening = [](std::vector<std::string> paths) {
    std::vector<PlaylistEntry> entries;
    for (auto& path : paths) {
      entries.push_back({"C:/p/" + path, path});
    }
    return Playlist(std::move(entries)).openingIndex();
  };
  CHECK(opening({"! Transition/black.milk", "Geometric/Wire Circles/Geiss - Many Colors 1.milk"}) == 1);
  CHECK(opening({"a.milk", "Cream of the CrOBS\\Geometric\\Wire Circles\\Geiss - Many Colors 1.milkdobs"}) == 1);
  CHECK(opening({"a.milk", "Geometric/Wire Circles/Geiss - Many Colors 10.milk", "XGeometric/Wire Circles/Geiss - Many Colors 1.milk"}) == 0);
  CHECK(opening({"b.milk", "c.milk"}) == 0);
  CHECK(opening({}) == 0);
}
