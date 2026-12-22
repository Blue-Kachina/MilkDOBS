// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dock/LibraryDock.Store.h"

using namespace milkdobs;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    path = fs::temp_directory_path() / ("mdo-library-" + std::to_string(std::random_device{}()));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  [[nodiscard]] std::string utf8() const {
    const auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
  }
  void file(const fs::path& relative) const {
    fs::create_directories((path / relative).parent_path());
    std::ofstream(path / relative) << "[preset00]\n";
  }
};

std::vector<std::string> names(const core::LibraryModel& model, const core::LibraryQuery& query) {
  std::vector<std::string> out;
  for (const auto i : model.query(query)) {
    out.push_back(model.row(i).name);
  }
  return out;
}

} // namespace

TEST_CASE("The library scan gives absolute ids and folders relative to the root", "[library]") {
  TempDir dir;
  dir.file("Fractal/Sea.milk");
  dir.file("Fractal/Lotus.milk");
  dir.file("Fractal/Lotus.milkdawp");
  dir.file("Top.MILK");
  dir.file("notes.txt");
  dir.file(fs::path(u8"Dancer/Glühen.milk"));

  const auto presets = obs::scanPresetFolders(
      {dir.utf8(), dir.utf8() + "/Fractal", dir.utf8() + "/nowhere", ""}, "");
  REQUIRE(presets.size() ==
          4); // Lotus.milk hides behind its .milkdawp; the nested root adds nothing twice
  for (const auto& preset : presets) {
    CHECK(preset.id.rfind(dir.utf8(), 0) == 0);
    CHECK(preset.id.find('\\') == std::string::npos);
    CHECK_FALSE(preset.original);
  }
  core::LibraryModel model;
  model.setPresets(presets);
  core::LibraryQuery query;
  query.text = "fractal";
  CHECK(names(model, query) == std::vector<std::string>{"Lotus", "Sea"});
  query.text = "mdo-library"; // the root is not part of the folder
  CHECK(names(model, query).empty());

  const auto originals = obs::scanPresetFolders({}, dir.utf8() + "/Fractal");
  REQUIRE(originals.size() == 2);
  CHECK(originals.front().original);
}

TEST_CASE("Scans and saves run on the loader thread; ratings survive a reopen", "[library]") {
  TempDir dir;
  dir.file("presets/Sea.milk");
  dir.file("presets/Lotus.milk");
  const std::string store = dir.utf8() + "/config/preset-metadata.txt";
  const std::string sea = dir.utf8() + "/presets/Sea.milk";
  std::string backslashed = sea;
  std::replace(backslashed.begin(), backslashed.end(), '/', '\\');

  {
    obs::LibraryStore library;
    library.open(store);
    library.rate(backslashed, 4);
    library.tag(sea, "Calm, slow", true);
    library.notePlayed(backslashed);
    library.notePrepared(backslashed, 88.0F);
    library.scan({dir.utf8() + "/presets"}, "");
    library.flush();
    CHECK(library.scanThread() != std::this_thread::get_id());
    CHECK_FALSE(library.scanning());
    CHECK(library.ratingOf(sea) == 4);

    auto changes = library.take();
    REQUIRE(changes.model);
    CHECK(changes.updates.empty()); // all of them are in the model
    core::LibraryQuery recent;
    recent.tab = core::LibraryTab::Recent;
    REQUIRE(changes.model->query(recent).size() == 1);
    const auto row = changes.model->row(changes.model->query(recent).front());
    CHECK(row.id == sea);
    CHECK(row.info.rating == 4);
    CHECK(row.info.tags == std::vector<std::string>{"calm", "slow"});
    CHECK(row.lastPrepareMs == 88.0F);

    library.rate(sea, 2);
    library.flush();
    changes = library.take();
    CHECK_FALSE(changes.model);
    REQUIRE(changes.updates.size() == 1);
    CHECK(changes.updates.front().metadata.get(sea).rating == 2);
  }
  obs::LibraryStore again;
  again.open(store);
  again.flush();
  CHECK(again.ratingOf(sea) == 2);
  again.close();
  again.rate(sea, 5); // ignored once closed
  CHECK(again.ratingOf(sea) == 2);
}

TEST_CASE("Favourites are kept beside ratings and survive a reopen", "[library]") {
  TempDir dir;
  dir.file("presets/Sea.milk");
  dir.file("presets/Lotus.milk");
  const std::string store = dir.utf8() + "/preset-metadata.txt";
  const std::string sea = dir.utf8() + "/presets/Sea.milk";
  obs::LibraryStore library;
  library.open(store);
  library.rate(sea, 3);
  library.favourite(sea, core::Toggle::Toggle);
  library.favourite("Lotus.milk", core::Toggle::On); // as a strip names it: the file name decides
  library.favourite("Lotus.milk", core::Toggle::On);
  library.close();

  library.open(store);
  library.scan({dir.utf8() + "/presets"}, "");
  library.flush();
  CHECK(library.infoOf(sea).favourite);
  CHECK(library.infoOf(sea).rating == 3);
  auto changes = library.take();
  REQUIRE(changes.model);
  core::LibraryQuery favourites;
  favourites.tab = core::LibraryTab::Favourites;
  CHECK(names(*changes.model, favourites) == std::vector<std::string>{"Lotus", "Sea"});

  library.favourite(sea, core::Toggle::Toggle); // two toggles in a row are both done, in order
  library.favourite(sea, core::Toggle::Toggle);
  library.favourite(sea, core::Toggle::Toggle);
  library.flush();
  CHECK_FALSE(library.infoOf(sea).favourite);
  CHECK(library.infoOf(sea).rating == 3);
}

TEST_CASE("Edits queued before close are saved", "[library]") {
  TempDir dir;
  const std::string store = dir.utf8() + "/preset-metadata.txt";
  obs::LibraryStore library;
  library.open(store);
  library.rate("C:/p/one.milk", 3);
  library.close();
  library.open(store);
  library.flush();
  CHECK(library.ratingOf("one.milk") == 3);
}

TEST_CASE("Workers, scans and the list use the store at the same time", "[library][contention]") {
  TempDir dir;
  for (int i = 0; i < 200; ++i) {
    dir.file("p/preset" + std::to_string(i) + ".milk");
  }
  obs::LibraryStore library;
  library.open(dir.utf8() + "/preset-metadata.txt");
  std::vector<std::thread> workers;
  for (int t = 0; t < 4; ++t) {
    workers.emplace_back([&, t] {
      for (int i = 0; i < 200; ++i) {
        const std::string id = dir.utf8() + "/p/preset" + std::to_string(i) + ".milk";
        library.rate(id, 1 + t % 5);
        library.favourite(id, core::Toggle::Toggle);
        library.notePlayed(id);
        library.notePrepared(id, static_cast<float>(i));
        (void)library.ratingOf(id);
        if (i % 50 == 0) {
          library.scan({dir.utf8() + "/p"}, "");
          (void)library.take();
        }
      }
    });
  }
  for (auto& worker : workers) {
    worker.join();
  }
  library.scan({dir.utf8() + "/p"}, "");
  library.flush();
  const auto changes = library.take();
  REQUIRE(changes.model);
  CHECK(changes.model->size() == 200);
  core::LibraryQuery rated;
  rated.tab = core::LibraryTab::Rated;
  CHECK(changes.model->query(rated).size() == 200);
}
