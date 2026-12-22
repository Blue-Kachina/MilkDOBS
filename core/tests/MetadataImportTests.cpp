// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T53: importing MilkDAWp2's ratings and tags from a copy of its store, which is never written. The
// store here is written by the test in MilkDAWp2's format; no file of the user's is touched.

#include <chrono>
#include <fstream>
#include <iterator>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/MetadataImport.h"
#include "milkdobs/core/Sha256.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

using namespace milkdobs::core;
namespace fs = std::filesystem;

namespace {

/// Six presets: four rated, three tagged, two favourites, two never to be auto-selected.
constexpr const char* kStore = "# MilkDAWp preset metadata v1\n"
                               "5\t\tcalm,dark\tone.milk\n"
                               "0\tn\t\ttwo.milk\n"
                               "3\tf\ttechno\tthree, with comma.milk\n"
                               "4\tnf\t\tfour.milk\n"
                               "1\t\t\tfive.milk\n"
                               "0\t\tslow\tsix.milk\n";
constexpr MetadataCounts kStoreCounts{6, 4, 3, 2, 2};

/// A folder of the test's own, gone afterwards.
struct Folder {
  fs::path path;
  Folder()
      : path(fs::temp_directory_path() /
             ("milkdobs-import-" +
              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
    fs::create_directories(path);
  }
  Folder(const Folder&) = delete;
  Folder& operator=(const Folder&) = delete;
  ~Folder() {
    std::error_code error;
    for (const auto& entry : fs::recursive_directory_iterator(path, error)) {
      fs::permissions(entry.path(), fs::perms::owner_write, fs::perm_options::add, error);
    }
    fs::remove_all(path, error);
  }
  fs::path write(const std::string& name, const std::string& text) const {
    const fs::path file = path / name;
    std::ofstream(file, std::ios::binary) << text;
    return file;
  }
  [[nodiscard]] std::size_t entries() const {
    return static_cast<std::size_t>(
        std::distance(fs::directory_iterator(path), fs::directory_iterator{}));
  }
};

std::string read(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CASE("T53: the import's counts match and the store is only ever read", "[import][t53]") {
  const Folder folder;
  const fs::path store = folder.write("preset-metadata.txt", kStore);
  fs::last_write_time(store,
                      fs::last_write_time(store) - std::chrono::hours(48)); // any write would show
  fs::permissions(store,
                  fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                  fs::perm_options::remove);
  const auto hashBefore = sha256Hex(read(store));
  const auto timeBefore = fs::last_write_time(store);

  ImportResult result;
  {
#ifdef _WIN32
    // While this handle is open, opening the store with any write or delete access fails with a
    // sharing violation.
    const HANDLE owner = CreateFileW(store.c_str(),
                                     GENERIC_READ,
                                     FILE_SHARE_READ,
                                     nullptr,
                                     OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL,
                                     nullptr);
    REQUIRE(owner != INVALID_HANDLE_VALUE);
    CHECK_FALSE(std::ofstream(store, std::ios::app).is_open()); // the guard does bite
#endif
    result = importMilkDawpMetadata(store, {});
#ifdef _WIN32
    CloseHandle(owner);
#endif
  }

  REQUIRE(result.status == ImportStatus::Imported);
  CHECK(result.found == kStoreCounts);
  CHECK(countMetadata(result.metadata) == kStoreCounts);
  CHECK(result.added == 6);
  CHECK(result.updated == 0);
  CHECK(result.unchanged == 0);
  CHECK(result.metadata.get("C:/elsewhere/ONE.milk") == PresetInfo{5, false, {"calm", "dark"}});
  CHECK(result.metadata.get("four.milk") == PresetInfo{4, true, {}, true});

  CHECK(sha256Hex(read(store)) == hashBefore);
  CHECK(fs::last_write_time(store) == timeBefore);
  CHECK(folder.entries() == 1); // no backup, lock or temporary file beside it
}

TEST_CASE("the import keeps what MilkDOBS already knows, and twice is the same as once",
          "[import][t53]") {
  const Folder folder;
  const fs::path store = folder.write("preset-metadata.txt", kStore);
  PresetMetadata mine;
  mine.set("one.milk", {2, false, {"mine"}});       // my rating stays, tags join
  mine.set("five.milk", {1, false, {}});            // the same: unchanged
  mine.set("only-mine.milk", {4, false, {"keep"}}); // not in the store
  mine.set("six.milk", {5, true, {}});              // gains a tag

  const ImportResult first = importMilkDawpMetadata(store, mine);
  REQUIRE(first.status == ImportStatus::Imported);
  CHECK(first.added == 3);
  CHECK(first.updated == 2);
  CHECK(first.unchanged == 1);
  CHECK(first.metadata.size() == 7);
  CHECK(first.metadata.get("one.milk") == PresetInfo{2, false, {"calm", "dark", "mine"}});
  CHECK(first.metadata.get("six.milk") == PresetInfo{5, true, {"slow"}});
  CHECK(first.metadata.get("only-mine.milk") == PresetInfo{4, false, {"keep"}});

  const ImportResult second = importMilkDawpMetadata(store, first.metadata);
  CHECK(second.metadata == first.metadata);
  CHECK(second.added == 0);
  CHECK(second.updated == 0);
  CHECK(second.unchanged == 6);
}

TEST_CASE("a missing or wrong file imports nothing", "[import]") {
  const Folder folder;
  PresetMetadata mine;
  mine.set("a.milk", {3, false, {}});
  const auto refused = [&](const fs::path& file, ImportStatus status) {
    const ImportResult result = importMilkDawpMetadata(file, mine);
    CHECK(result.status == status);
    CHECK(result.metadata == mine);
    CHECK(result.found == MetadataCounts{});
  };
  refused(folder.path / "none.txt", ImportStatus::NotFound);
  refused(folder.path, ImportStatus::Unreadable);
  refused(folder.write("empty.txt", ""), ImportStatus::NotAStore);
  refused(folder.write("other.txt", "5\t\tcalm\tone.milk\n"), ImportStatus::NotAStore);
  refused(folder.write("v2.txt", "# MilkDAWp preset metadata v12\n5\t\t\tone.milk\n"),
          ImportStatus::NotAStore);
  const fs::path big = folder.write("big.txt", kStore);
  fs::resize_file(big, kMaxMetadataBytes + 1);
  refused(big, ImportStatus::TooLarge);

  // Windows line ends and a byte order mark, as an editor might leave them.
  const ImportResult edited = importMilkDawpMetadata(
      folder.write("edited.txt", "\xEF\xBB\xBF# MilkDAWp preset metadata v1\r\n4\t\tx\tb.milk\r\n"),
      {});
  CHECK(edited.status == ImportStatus::Imported);
  CHECK(edited.metadata.get("b.milk") == PresetInfo{4, false, {"x"}});
}

TEST_CASE("the store is looked for where MilkDAWp2 writes it", "[import]") {
  const auto candidates = milkDawpStoreCandidates("data");
  REQUIRE(candidates.size() == 2);
  CHECK(candidates[0] == fs::path("data") / "MilkDAWp" / "preset-metadata.txt");
  CHECK(candidates[1] == fs::path("data") / "MilkDAWp2 Dev" / "preset-metadata.txt");
}
