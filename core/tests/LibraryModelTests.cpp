// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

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
  CHECK(library.metadata().allTags() == Names{"ambient", "slow", "strobe", "techno"}); // allTags() has the folders' too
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

  // The other way round: what has no rating or no time stays at the end.
  CHECK(names(library, {"", LibraryTab::All, {}, LibrarySort::PrepareTime, true}) ==
        Names{"Fractal Sea", "Grid Pulse", "ember lotus", "Geiss - Shockwaves"});
  auto byName = names(library, {"", LibraryTab::All});
  std::reverse(byName.begin(), byName.end());
  CHECK(names(library, {"", LibraryTab::All, {}, LibrarySort::Name, true}) == byName);
  const auto worstFirst = names(library, {"", LibraryTab::All, {}, LibrarySort::Rating, true});
  CHECK(worstFirst.front() == "Grid Pulse"); // 3 stars; the others have more, or none
  CHECK(worstFirst.back() == "Geiss - Shockwaves");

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

TEST_CASE("the nearest folders and the author come out of a path", "[library]") {
  CHECK(nearestFolders("D:/Packs/Cream/Particles/Blobby") == "Particles/Blobby");
  CHECK(nearestFolders("D:\\Packs\\Blobby\\") == "Packs/Blobby");
  CHECK(nearestFolders("D:/presets") == "presets");
  CHECK(nearestFolders("D:/").empty());
  CHECK(nearestFolders("/").empty());
  CHECK(nearestFolders("").empty());

  CHECK(splitPresetName("Geiss - Drift").author == "Geiss");
  CHECK(splitPresetName("Martin - QBikal - Surface").title == "QBikal - Surface"); // only the first dash counts
  CHECK(splitPresetName("fiberglass-Fvese-remix").author.empty());
  CHECK(splitPresetName("fiberglass-Fvese-remix").title == "fiberglass-Fvese-remix");
  CHECK(splitPresetName(" - lost").author.empty());
  CHECK(splitPresetName("Geiss - ").title == "Geiss - ");
}

namespace {

/// Two sources that point straight at an inner folder, so `folder` is empty for both.
LibraryModel packs() {
  LibraryModel library;
  const auto add = [](const std::string& nearest, const std::string& name) {
    return LibraryPreset{"D:/Cream/" + nearest + "/" + name + ".milk", false, "", nearest};
  };
  library.setPresets({add("Particles/Blobby", "geite' - bornless"),
                      add("Particles/Blobby", "Lice - veritubule"),
                      add("Particles/Crystal", "Geite' - spooksville roams"),
                      add("Dancer/Blobby", "sway"),
                      add("Waveform/Wire Flower", "Geiss - Drift"),
                      add("Waveform/Wire Flower", "geiss - Flower"),
                      {"alone.milk"}});
  PresetMetadata metadata;
  metadata.set("Geiss - Drift.milk", {4, false, {"slow"}});
  metadata.set("sway.milk", {5, false, {"blobby"}}); // the user's own tag with a folder's name
  library.setMetadata(std::move(metadata));
  return library;
}

/// "name(count)", an inner group after its outer one with '>'; the kinds without a name as "?".
Names headings(const std::vector<LibraryBranch>& branches) {
  Names out;
  for (const auto& b : branches) {
    out.push_back((b.name.empty() ? "?" : b.name) + "(" + std::to_string(b.count()) + ")");
    for (const auto& inner : b.inside) {
      out.push_back("> " + inner.name + "(" + std::to_string(inner.count()) + ")");
    }
  }
  return out;
}

} // namespace

TEST_CASE("groups by folder, author, tag and rating", "[library][group]") {
  const LibraryModel library = packs();
  const auto all = library.query({});
  CHECK(library.group(all, LibraryGroup::None).empty());
  CHECK(headings(library.group(all, LibraryGroup::Folder)) == Names{"Dancer(1)",
                                                                    "> Blobby(1)",
                                                                    "Particles(3)",
                                                                    "> Blobby(2)",
                                                                    "> Crystal(1)",
                                                                    "Waveform(2)",
                                                                    "> Wire Flower(2)",
                                                                    "?(1)"});
  // Capitals do not make another author; one preset does not make a group.
  const auto authors = library.group(all, LibraryGroup::Author);
  CHECK(headings(authors) == Names{"Geiss(2)", "geite'(2)", "?(1)", "?(2)"});
  CHECK(authors[2].kind == LibraryBranch::Kind::OtherAuthors);
  CHECK(authors[3].kind == LibraryBranch::Kind::NoAuthor);
  // The same folder name under two parents is one tag, and so is the user's own; nobody is in it twice.
  CHECK(headings(library.group(all, LibraryGroup::Tag)) == Names{"blobby(3)",
                                                                 "crystal(1)",
                                                                 "dancer(1)",
                                                                 "particles(3)",
                                                                 "slow(1)",
                                                                 "waveform(2)",
                                                                 "wire flower(2)",
                                                                 "?(1)"});
  CHECK(headings(library.group(all, LibraryGroup::Rating)) == Names{"5(1)", "4(1)", "?(5)"});

  // Every preset of the query is there, in the query's order.
  LibraryQuery query;
  query.sort = LibrarySort::Rating;
  query.text = "ge";
  const auto shown = library.query(query);
  const auto folders = library.group(shown, LibraryGroup::Folder);
  REQUIRE(folders.back().inside.size() == 1);
  CHECK(library.row(folders.back().inside[0].rows.front()).name == "Geiss - Drift");
  std::size_t total = 0;
  for (const auto& b : folders) {
    total += b.count();
  }
  CHECK(total == shown.size());

  for (const auto group :
       {LibraryGroup::None, LibraryGroup::Folder, LibraryGroup::Author, LibraryGroup::Tag, LibraryGroup::Rating}) {
    CHECK(parseLibraryGroup(libraryGroupName(group)) == group);
  }
  CHECK_FALSE(parseLibraryGroup("size"));
}

TEST_CASE("folder names are tags until they are switched off, and are never stored", "[library][group]") {
  LibraryModel library = packs();
  const PresetMetadata before = library.metadata();
  CHECK(library.allTags() ==
        Names{"blobby", "crystal", "dancer", "particles", "slow", "waveform", "wire flower"});
  CHECK(names(library, {"particles crystal"}) == Names{"Geite' - spooksville roams"});
  CHECK(names(library, {"", LibraryTab::All, {"Blobby"}}) == Names{"geite' - bornless", "Lice - veritubule", "sway"});

  library.setFoldersOff({"blobby", "particles"});
  CHECK(library.allTags() == Names{"blobby", "crystal", "dancer", "slow", "waveform", "wire flower"});
  CHECK(names(library, {"", LibraryTab::All, {"blobby"}}) == Names{"sway"}); // the user's own tag stays
  CHECK(names(library, {"particles"}).empty());
  CHECK(library.group(library.query({}), LibraryGroup::Folder).size() == 4); // the folders themselves are still there
  CHECK(headings(library.folders()).size() == 8);
  CHECK(library.metadata() == before);

  library.setPresets({{"D:/x/Particles/Blobby/a.milk", false, "", "Particles/Blobby"}}); // a rescan keeps the choice
  CHECK(library.row(0).folderTags.empty());
  library.setFoldersOff({});
  CHECK(library.row(0).folderTags == Names{"particles", "blobby"});
  CHECK(library.row(0).nearest == "Particles/Blobby");
}

TEST_CASE("the library view survives a round trip and refuses a newer file", "[library][group]") {
  LibraryView view;
  CHECK(view.group == LibraryGroup::Folder);
  view.group = LibraryGroup::Tag;
  view.foldersOff = {"presets", "wire flower"};
  CHECK(LibraryView::parse(view.serialize()) == view);
  // A file of version 1, as it was first written. It must keep decoding.
  CHECK(LibraryView::parse("milkdobs-library-view 1\ngroup\ttag\nfolder-off\tpresets\nfolder-off\twire flower\n") ==
        view);
  const auto odd = LibraryView::parse("milkdobs-library-view 1\r\ngroup\tsize\r\nwhat\nnew\tthing\r\n");
  REQUIRE(odd);
  CHECK(*odd == LibraryView{});
  CHECK_FALSE(LibraryView::parse("milkdobs-library-view 2\ngroup\ttag\n"));
  CHECK_FALSE(LibraryView::parse("something else"));
}

TEST_CASE("a source's filter: words, which presets and a tag, all three at once", "[library][filter]") {
  LibraryModel library = sample();
  const auto chosen = [&](const PresetFilter& filter) {
    const PresetChoice choice = library.choose(filter);
    Names out;
    REQUIRE(choice.matches.size() == library.size());
    for (std::size_t i = 0; i < choice.matches.size(); ++i) {
      if (choice.matches[i] != 0) {
        out.push_back(library.nameAt(i)); // in the order the presets were given
      }
    }
    CHECK(choice.count == out.size());
    return out;
  };
  CHECK_FALSE(PresetFilter{}.active());
  CHECK_FALSE(PresetFilter{"  ", LibraryTab::All, " , "}.active());
  CHECK(chosen({}).size() == 4);
  CHECK(chosen({"geiss"}) == Names{"Geiss - Shockwaves"});
  CHECK(chosen({"whirl LOTUS"}) == Names{"ember lotus"});
  CHECK(chosen({"", LibraryTab::Rated}) == Names{"ember lotus", "Fractal Sea", "Grid Pulse"});
  CHECK(chosen({"", LibraryTab::Favourites}) == Names{"Fractal Sea"});
  CHECK(chosen({"", LibraryTab::Originals}) == Names{"Fractal Sea"});
  CHECK(chosen({"", LibraryTab::Recent}).empty());
  library.notePlayed("C:\\mine\\Grid Pulse.milk");
  CHECK(chosen({"", LibraryTab::Recent}) == Names{"Grid Pulse"});
  CHECK(chosen({"", LibraryTab::All, "dancer, Techno"}) == Names{"ember lotus", "Grid Pulse"}); // a folder tag and an own one
  CHECK(chosen({"sea", LibraryTab::Rated, "techno"}).empty());
  CHECK(PresetFilter{"", LibraryTab::Recent}.active());
  CHECK(PresetFilter{"", LibraryTab::All, "x"}.active());

  const PresetChoice all = library.choose({});
  CHECK(all.weights == std::vector<float>{PresetMetadata::weightFor({}), PresetMetadata::weightFor({5}),
                                          PresetMetadata::weightFor({4}), PresetMetadata::weightFor({3})});
  CHECK(all.tagged.at("techno") == std::vector<std::size_t>{3});
  CHECK(all.tagged.at("dancer") == std::vector<std::size_t>{1});
}

TEST_CASE("which presets: the names in the settings", "[library][filter]") {
  for (const auto tab :
       {LibraryTab::All, LibraryTab::Favourites, LibraryTab::Rated, LibraryTab::Recent, LibraryTab::Originals}) {
    CHECK(parseLibraryTab(libraryTabName(tab)) == tab);
  }
  CHECK(libraryTabName(LibraryTab::Favourites) == "favourites"); // persisted
  CHECK_FALSE(parseLibraryTab("starred"));
}

TEST_CASE("the originals are known by their folder", "[library][filter]") {
  CHECK(inOriginalsFolder("D:/Presets/MilkDOBS Originals/Fractal Sea.milkdobs"));
  CHECK(inOriginalsFolder("C:\\x\\milkdobs originals\\sub\\a.milk"));
  CHECK_FALSE(inOriginalsFolder("D:/Presets/MilkDOBS Originals.milk"));
  CHECK_FALSE(inOriginalsFolder("D:/My MilkDOBS Originals/a.milk"));
  CHECK_FALSE(inOriginalsFolder(""));
}

TEST_CASE("A preset's folders become its tags, outer one first, without those turned off", "[library]") {
  CHECK(folderPathOf("D:\\Shows\\Fractal\\a.milk") == "D:/Shows/Fractal");
  CHECK(folderPathOf("a.milk").empty());
  CHECK(folderTagsIn("Fractal/Mirror", {}) == std::vector<std::string>{"fractal", "mirror"});
  CHECK(folderTagsIn("Fractal/fractal", {}) == std::vector<std::string>{"fractal"});
  CHECK(folderTagsIn("Fractal/Mirror", {"fractal"}) == std::vector<std::string>{"mirror"});
  CHECK(folderTagsIn("", {}).empty());
}
