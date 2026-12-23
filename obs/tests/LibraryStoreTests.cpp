// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "dock/LibraryDock.Store.h"
#include "milkdobs/core/Playlist.h"
#include "milkdobs/core/RackModel.h"

using namespace milkdobs;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path top; ///< Two folders above `path`, and ours: Linux's /tmp has nothing above it to search for.
  fs::path path;
  TempDir() {
    const std::string id = std::to_string(std::random_device{}());
    top = fs::temp_directory_path() / ("mdo-above-" + id);
    path = top / "between" / ("mdo-library-" + id);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(top, ec);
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

/// However the compiler reads this file, the same as the name the file was made with.
std::string utf8(const char8_t* text) {
  return reinterpret_cast<const char*>(text);
}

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
  dir.file("Fractal/Lotus.milkdobs");
  dir.file("Top.MILK");
  dir.file("notes.txt");
  dir.file(fs::path(u8"Dancer/Glühen.milk"));

  const auto presets = obs::scanPresetFolders(
      {dir.utf8(), dir.utf8() + "/Fractal", dir.utf8() + "/nowhere", ""}, "");
  REQUIRE(presets.size() ==
          4); // Lotus.milk and .milkdawp hide behind Lotus.milkdobs; the nested root adds nothing twice
  for (const auto& preset : presets) {
    CHECK(preset.id.rfind(dir.utf8(), 0) == 0);
    CHECK(preset.id.find('\\') == std::string::npos);
    CHECK_FALSE(preset.original);
  }
  CHECK(std::any_of(presets.begin(), presets.end(), [](const auto& p) { return p.id.ends_with("Fractal/Lotus.milkdobs"); }));
  core::LibraryModel model;
  model.setPresets(presets);
  core::LibraryQuery query;
  query.text = "fractal";
  CHECK(names(model, query) == std::vector<std::string>{"Lotus", "Sea"});
  // The root's own name counts only as one of the two nearest folders (then it is a tag); nothing above that does.
  query.text = dir.path.filename().string();
  CHECK(names(model, query) == std::vector<std::string>{utf8(u8"Glühen"), "Lotus", "Sea", "Top.MILK"});
  query.text = dir.top.filename().string();
  REQUIRE_FALSE(query.text.empty());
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

TEST_CASE("ListPresets gets ratings, tags and prepare times from the store's memory", "[library][t41]") {
  TempDir dir;
  dir.file("presets/Sea.milk");
  dir.file(fs::path(u8"presets/Dancer/Gl\u00fchen.milk"));
  const std::string store = dir.utf8() + "/preset-metadata.txt";
  // The paths as the websocket has them: its own scan of the source's folder, with the platform's separators.
  const auto found = core::Playlist::scanFolder(dir.utf8() + "/presets");
  REQUIRE(found.size() == 2);
  const std::string gluehen = found[0].absolutePath;
  const std::string sea = found[1].absolutePath;
  std::string slashed = sea; // as a source names a saved preset
  std::replace(slashed.begin(), slashed.end(), '\\', '/');

  obs::LibraryStore library;
  library.open(store);
  library.rate(gluehen, 5);
  library.tag(gluehen, "Calm, slow", true);
  library.notePrepared(slashed, 42.5F);
  library.flush();
  std::error_code ec;
  REQUIRE(fs::remove(dir.path / "preset-metadata.txt", ec)); // what follows cannot come from the disk

  core::PresetEntry rated;
  rated.id = found[0].relativePath;
  library.describe(gluehen, rated);
  CHECK(rated.id == found[0].relativePath); // left as it was
  CHECK(rated.rating == 5);
  CHECK(rated.tags == std::vector<std::string>{"calm", "slow"});
  CHECK(rated.lastPrepareMs == 0.0); // never prepared

  core::PresetEntry prepared;
  prepared.rating = 3; // whatever was there before is replaced
  library.describe(sea, prepared);
  CHECK(prepared.rating == 0);
  CHECK(prepared.tags.empty());
  CHECK(prepared.lastPrepareMs == 42.5);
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
        core::PresetEntry entry;
        library.describe(id, entry); // the websocket's thread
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

TEST_CASE("A source that points at an inner folder still gives its presets their folder names", "[library]") {
  TempDir dir;
  dir.file("Particles/Blobby/a.milk");
  dir.file("Particles/Blobby/Deep/b.milk");
  // The same preset is in the same folders whichever source it was found through.
  for (const std::string& root : {dir.utf8(), dir.utf8() + "/Particles", dir.utf8() + "/Particles/Blobby"}) {
    std::map<std::string, std::string> nearest;
    for (const auto& preset : obs::scanPresetFolders({root}, "")) {
      nearest[core::presetTitle(preset.id)] = preset.nearest.value_or("");
    }
    CHECK(nearest == std::map<std::string, std::string>{{"a", "Particles/Blobby"}, {"b", "Blobby/Deep"}});
  }
  const auto originals = obs::scanPresetFolders({}, dir.utf8() + "/Particles/Blobby");
  REQUIRE(originals.size() == 2);
  for (const auto& preset : originals) { // not where the module happens to be
    CHECK(preset.nearest->starts_with("MilkDOBS Originals"));
  }
}

TEST_CASE("The library view is kept on disk, and a newer file is left alone", "[library]") {
  TempDir dir;
  dir.file("presets/Blobby/a.milk");
  const std::string ratings = dir.utf8() + "/config/preset-metadata.txt";
  const std::string file = dir.utf8() + "/config/library-view.txt";
  core::LibraryView view;
  view.group = core::LibraryGroup::Author;
  view.foldersOff = {"blobby"};
  {
    obs::LibraryStore store;
    store.open(ratings, {}, file);
    store.flush();
    CHECK(store.take().view == core::LibraryView{}); // nothing there yet
    store.setView(view);
    store.scan({dir.utf8() + "/presets"}, "");
    store.flush();
    const auto changes = store.take();
    CHECK_FALSE(changes.view); // the dock knows what it chose itself
    REQUIRE(changes.model);
    CHECK(changes.model->row(0).folderTags == std::vector<std::string>{"presets"});
  }
  CHECK_FALSE(fs::exists(dir.path / "config/preset-metadata.txt")); // choosing a view writes no ratings
  {
    obs::LibraryStore store;
    store.open(ratings, {}, file);
    store.flush();
    CHECK(store.take().view == view);
  }
  const std::string newer = "milkdobs-library-view 2\nsomething\tnew\n";
  std::ofstream(dir.path / "config/library-view.txt", std::ios::binary) << newer;
  {
    obs::LibraryStore store;
    store.open(ratings, {}, file);
    store.setView(view);
    store.flush();
  }
  std::ifstream in(dir.path / "config/library-view.txt", std::ios::binary);
  CHECK(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) == newer);
}

namespace {

struct Asked {
  obs::LibraryStore store;
  std::shared_ptr<obs::ChoiceWatch> watch = std::make_shared<obs::ChoiceWatch>();
  std::vector<std::string> presets;

  /// The names the newest answer lets through; {"-"} when there is no new one.
  std::vector<std::string> answer(obs::ChoiceWatch& of) {
    store.flush();
    const auto got = of.take();
    if (!got) {
      return {"-"};
    }
    std::vector<std::string> out;
    for (std::size_t i = 0; i < got->choice.matches.size(); ++i) {
      if (got->choice.matches[i] != 0) {
        out.push_back(core::presetTitle(presets.at(i)));
      }
    }
    return out;
  }
  std::vector<std::string> answer() { return answer(*watch); }
};

} // namespace

TEST_CASE("The loader answers a source's filter, and again when ratings or tags change it", "[library][filter]") {
  using Names = std::vector<std::string>;
  TempDir dir;
  Asked a;
  a.store.open({});
  // The source's own paths: its separators, its order.
  a.presets = {"D:\\Shows\\Pack\\Dancer\\One.milk", "D:\\Shows\\Pack\\Fractal\\Two.milk", "D:\\Shows\\Pack\\Fractal\\Three.milk"};
  a.store.setChoices(a.watch, "D:\\Shows\\Pack\\", a.presets);
  a.store.choose(a.watch, 1, {"", core::LibraryTab::Favourites, ""});
  CHECK(a.answer().empty());
  a.store.favourite("D:/Shows/Pack/Fractal/Two.milk", core::Toggle::On);
  CHECK(a.answer() == Names{"Two"});
  CHECK(a.answer() == Names{"-"}); // nothing changed since

  a.store.choose(a.watch, 2, {"fractal", core::LibraryTab::All, ""});
  CHECK(a.answer() == Names{"Two", "Three"});
  a.store.choose(a.watch, 3, {"shows", core::LibraryTab::All, ""}); // a folder above the source's is no word of a preset
  CHECK(a.answer().empty());

  a.store.choose(a.watch, 4, {"", core::LibraryTab::All, "calm"});
  CHECK(a.answer().empty());
  a.store.tag("D:/Shows/Pack/Dancer/One.milk", "calm", true);
  a.store.flush();
  const auto got = a.watch->take();
  REQUIRE(got);
  CHECK(got->ask == 4);
  CHECK(got->choice.count == 1);
  CHECK(*got->tags == Names{"calm", "dancer", "fractal", "pack"});

  a.store.choose(a.watch, 5, {"", core::LibraryTab::Recent, ""});
  CHECK(a.answer().empty());
  a.store.notePlayed("D:\\Shows\\Pack\\Fractal\\Three.milk");
  CHECK(a.answer() == Names{"Three"});

  // The names of folders that the library does not use as tags are none here either.
  a.store.choose(a.watch, 6, {"", core::LibraryTab::All, "dancer"});
  CHECK(a.answer() == Names{"One"});
  a.store.setView({core::LibraryGroup::Folder, {"dancer"}});
  CHECK(a.answer().empty());
}

TEST_CASE("Two sources with one folder each have their own filter; a source that is gone is forgotten", "[library][filter]") {
  using Names = std::vector<std::string>;
  Asked a;
  a.store.open({});
  a.presets = {"/p/One.milk", "/p/Two.milk"};
  auto other = std::make_shared<obs::ChoiceWatch>();
  a.store.setChoices(a.watch, "/p", a.presets);
  a.store.setChoices(other, "/p", a.presets);
  a.store.choose(a.watch, 1, {"one"});
  a.store.choose(other, 1, {"", core::LibraryTab::Favourites});
  CHECK(a.answer() == Names{"One"});
  CHECK(a.answer(*other).empty());
  a.store.favourite("/p/Two.milk", core::Toggle::On);
  CHECK(a.answer() == Names{"One"});
  CHECK(a.answer(*other) == Names{"Two"});

  a.store.flush();
  const std::weak_ptr<obs::ChoiceWatch> gone = other;
  other.reset();
  CHECK(gone.expired()); // the loader does not keep it
  a.store.favourite("/p/One.milk", core::Toggle::On);
  CHECK(a.answer() == Names{"One"});

  // Another folder: the answers are about the new list.
  a.presets = {"/q/One.milk", "/q/One more.milk", "/q/None of them.milk"};
  a.store.setChoices(a.watch, "/q", a.presets);
  a.store.choose(a.watch, 2, {"more"});
  CHECK(a.answer() == Names{"One more"});
}

TEST_CASE("The loader answers for ten thousand presets in milliseconds", "[library][filter]") {
  Asked a;
  a.store.open({});
  for (int i = 0; i < 10'000; ++i) {
    a.presets.push_back("/pack/Folder " + std::to_string(i % 40) + "/Author " + std::to_string(i % 500) + " - Preset " +
                        std::to_string(i) + ".milk");
  }
  a.store.setChoices(a.watch, "/pack", a.presets);
  a.store.flush();
  const auto start = std::chrono::steady_clock::now();
  a.store.choose(a.watch, 1, {"author 7", core::LibraryTab::All, ""});
  a.store.flush();
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  WARN("10 000 presets answered in " << ms << " ms");
  CHECK(a.watch->take()->choice.count > 0);
  CHECK(ms < 500.0); // the source waits this long for a Next right behind a new filter
}

TEST_CASE("What is known about one preset, from memory, however its path is written", "[library][info]") {
  TempDir dir;
  Asked a;
  a.store.open({});
  const auto none = a.store.factsOf("");
  CHECK(none.id.empty());
  a.store.rate("D:/Shows/Pack/Fractal/Two.milk", 4);
  a.store.tag("D:/Shows/Pack/Fractal/Two.milk", "calm", true);
  a.store.flush();
  auto two = a.store.factsOf("D:\\Shows\\Pack\\Fractal\\Two.milk");
  CHECK(two.id == "D:\\Shows\\Pack\\Fractal\\Two.milk");
  CHECK(two.info.rating == 4);
  CHECK(two.info.tags == std::vector<std::string>{"calm"});
  CHECK(two.folderTags == std::vector<std::string>{"pack", "fractal"});
  CHECK(two.lastPrepareMs == 0.0);
  a.store.setView({core::LibraryGroup::Folder, {"pack"}});
  a.store.flush();
  two = a.store.factsOf("D:\\Shows\\Pack\\Fractal\\Two.milk");
  CHECK(two.folderTags == std::vector<std::string>{"fractal"});
}
