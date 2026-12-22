// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/LibraryModel.h"

using namespace milkdobs::core;

namespace {

using Names = std::vector<std::string>;

Names names(const LibraryModel& library, const LibraryQuery& query) {
  Names out;
  for (const std::size_t i : library.query(query)) {
    out.push_back(library.row(i).name);
  }
  return out;
}

LibraryModel sample() {
  LibraryModel library;
  library.setPresets({{"bundle:Waveform/Wire Tangle/Geiss - Shockwaves.milk"},
                      {"bundle:Dancer/Whirl/ember lotus.milk"},
                      {"bundle:MilkDOBS Originals/Fractal Sea.milkdawp", true},
                      {"C:\\mine\\Grid Pulse.milk"}});
  PresetMetadata metadata;
  metadata.set("Fractal Sea.milk", {4, false, {"ambient", "slow"}, true});
  metadata.set("Grid Pulse.milk", {3, false, {"techno", "strobe"}});
  metadata.set("Ember Lotus.milk", {5, false, {}});
  library.setMetadata(std::move(metadata));
  return library;
}

} // namespace

TEST_CASE("search: every word, in any order, in the folder, the name or the tags", "[library]") {
  const LibraryModel library = sample();
  CHECK(names(library, {}) ==
        Names{"ember lotus", "Fractal Sea", "Geiss - Shockwaves", "Grid Pulse"});
  CHECK(names(library, {"geiss wave"}) == Names{"Geiss - Shockwaves"});
  CHECK(names(library, {"  WAVE   tangle "}) == Names{"Geiss - Shockwaves"});
  CHECK(names(library, {"waveform/wire"}) == Names{"Geiss - Shockwaves"});
  CHECK(names(library, {"techno"}) == Names{"Grid Pulse"});
  CHECK(names(library, {"slow sea"}) == Names{"Fractal Sea"});
  CHECK(names(library, {"geiss techno"}).empty());
  CHECK(names(library, {"bundle"}).empty()); // where it comes from is not its name
}

TEST_CASE("tabs: favourites, rated, originals and recent", "[library]") {
  LibraryModel library = sample();
  CHECK(names(library, {"", LibraryTab::Favourites}) == Names{"Fractal Sea"});
  CHECK(names(library, {"", LibraryTab::Rated}) ==
        Names{"ember lotus", "Fractal Sea", "Grid Pulse"});
  CHECK(names(library, {"grid", LibraryTab::Rated}) == Names{"Grid Pulse"});
  CHECK(names(library, {"", LibraryTab::Originals}) == Names{"Fractal Sea"});
  CHECK(names(library, {"", LibraryTab::Recent}).empty());

  library.notePlayed("C:\\mine\\Grid Pulse.milk");
  library.notePlayed("bundle:Dancer/Whirl/ember lotus.milk");
  library.notePlayed("not/in/the/library.milk");
  library.notePlayed("");
  CHECK(names(library, {"", LibraryTab::Recent}) == Names{"ember lotus", "Grid Pulse"});
  library.notePlayed("C:\\mine\\Grid Pulse.milk"); // played again: to the front, once
  CHECK(names(library, {"", LibraryTab::Recent, {}, LibrarySort::Name}) ==
        Names{"Grid Pulse", "ember lotus"});
  for (std::size_t i = 0; i < 2 * LibraryModel::kRecentLimit; ++i) {
    library.notePlayed("p" + std::to_string(i));
  }
  CHECK(library.recent().size() == LibraryModel::kRecentLimit);
}

TEST_CASE("the tag filter takes any of its tags", "[library]") {
  const LibraryModel library = sample();
  CHECK(library.allTags() == Names{"ambient", "slow", "strobe", "techno"});
  CHECK(names(library, {"", LibraryTab::All, {"Strobe"}}) == Names{"Grid Pulse"});
  CHECK(names(library, {"", LibraryTab::All, {"strobe", "ambient"}}) ==
        Names{"Fractal Sea", "Grid Pulse"});
  CHECK(names(library, {"sea", LibraryTab::All, {"strobe", "ambient"}}) == Names{"Fractal Sea"});
  CHECK(names(library, {"", LibraryTab::All, {"nothing"}}).empty());
}

TEST_CASE("sort by name, rating or the last prepare time", "[library]") {
  LibraryModel library = sample();
  CHECK(names(library, {"", LibraryTab::All, {}, LibrarySort::Rating}) ==
        Names{"ember lotus", "Fractal Sea", "Grid Pulse", "Geiss - Shockwaves"});
  library.setPrepareTime("C:\\mine\\Grid Pulse.milk", 88.0F);
  library.setPrepareTime("bundle:MilkDOBS Originals/Fractal Sea.milkdawp", 312.0F);
  CHECK(names(library, {"", LibraryTab::All, {}, LibrarySort::PrepareTime}) ==
        Names{"Grid Pulse", "Fractal Sea", "ember lotus", "Geiss - Shockwaves"});

  // A rescan keeps the times, the ratings and the recent list.
  library.setPresets({{"C:\\mine\\Grid Pulse.milk"}, {"C:\\mine\\Grid Pulse.milk"}});
  REQUIRE(library.size() == 1);
  const LibraryRow row = library.row(0);
  CHECK(row.lastPrepareMs == 88.0F);
  CHECK(row.info.rating == 3);
  CHECK(row.folder == "C:/mine");

  for (const auto sort : {LibrarySort::Name, LibrarySort::Rating, LibrarySort::PrepareTime}) {
    CHECK(parseLibrarySort(librarySortName(sort)) == sort);
  }
  CHECK_FALSE(parseLibrarySort("size"));
}

TEST_CASE("a library of ten thousand stays in order", "[library]") {
  std::vector<LibraryPreset> presets;
  for (int i = 9999; i >= 0; --i) {
    presets.push_back(
        {"Pack " + std::to_string(i % 7) + "/preset " + std::to_string(100000 + i) + ".milk"});
  }
  LibraryModel library;
  library.setPresets(std::move(presets));
  const auto all = library.query({});
  REQUIRE(all.size() == 10000);
  CHECK(library.row(all.front()).name == "preset 100000");
  CHECK(library.row(all.back()).name == "preset 109999");
  CHECK(library.query({"pack 3"}).size() > 1000);
}

TEST_CASE("stars and tags from the library name their preset and need no strip", "[library][bus]") {
  CHECK_FALSE(libraryRate("", 3));
  const auto rate = libraryRate("x.milk", 3);
  REQUIRE(rate);
  CHECK(rate->args.number == 3.0);
  CHECK(namedPreset(rate->verb, rate->args) == "x.milk");

  CHECK(libraryTags("", {}, "calm").empty());
  CHECK(libraryTags("x.milk", {"calm", "slow"}, " Slow, calm ").empty()); // the same tags
  const auto both = libraryTags("x.milk", {"calm", "slow"}, "slow, Techno, strobe");
  REQUIRE(both.size() == 2);
  CHECK(both[0].args.toggle == Toggle::Off);
  CHECK(both[0].args.text == "calm");
  CHECK(both[1].args.toggle == Toggle::On);
  CHECK(PresetMetadata::parseTags(both[1].args.text) == PresetMetadata::parseTags("strobe, techno"));
  CHECK(namedPreset(both[1].verb, both[1].args) == "x.milk");
  CHECK(libraryTags("x.milk", {"calm"}, "").size() == 1); // an empty box removes them all
}

TEST_CASE("a cue from the library goes to the strips given", "[library][bus]") {
  CHECK_FALSE(libraryCue("", {"a"}));
  CHECK_FALSE(libraryCue("x.milk", {}));
  std::vector<std::pair<StripId, std::string>> cued;
  ControlBus bus([](Quantize, const StripId&) { return std::nullopt; },
                 [&](const StripId& id, const AppliedCommand& applied) {
                   cued.emplace_back(id, applied.args.text);
                 });
  StripInfo info;
  info.id = "a";
  info.position = 1;
  REQUIRE(bus.addStrip(info));
  const auto command = libraryCue("bundle:x.milk", {"a"});
  REQUIRE(command);
  CHECK(command->origin == Origin::Dock);
  CHECK(bus.submit(*command).outcome == Outcome::Accepted);
  CHECK(cued == std::vector<std::pair<StripId, std::string>>{{"a", "bundle:x.milk"}});
}
