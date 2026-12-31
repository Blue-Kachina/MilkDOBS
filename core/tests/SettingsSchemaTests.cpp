// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T04 (docs/11-verification.md): the settings schema. New in MilkDOBS.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/SettingsSchema.h"

using namespace milkdobs::core;

namespace {

bool hasIssue(const LoadResult& r, std::string_view key, IssueKind kind) {
  for (const auto& i : r.issues) {
    if (i.key == key && i.kind == kind) {
      return true;
    }
  }
  return false;
}

LoadResult loadJson(std::string_view json) {
  const auto map = parseJsonObject(json);
  REQUIRE(map.has_value());
  return loadSettings(*map);
}

/// Legal means: loading it again changes nothing and reports nothing. The one
/// exception is a document from a newer version, which says so every time it is read.
bool isLegal(const Settings& s) {
  const auto again = loadSettings(s.values);
  const bool onlyVersionNote =
      std::all_of(again.issues.begin(), again.issues.end(), [](const Issue& i) { return i.kind == IssueKind::NewerVersion; });
  return onlyVersionNote && again.settings.values == s.values && again.extras.empty();
}

/// The "settings" object of every MilkDOBS source in a saved OBS scene collection. The schema's reader skips nested
/// values, so each object is cut out by matching braces (string-aware) and then parsed on its own.
std::vector<std::string> sourceSettings(const std::string& collection) {
  std::vector<std::string> out;
  const std::string marker = "\"versioned_id\": \"milkdobs_visualizer_v1\"";
  for (auto at = collection.find(marker); at != std::string::npos; at = collection.find(marker, at + 1)) {
    const auto open = collection.find('{', collection.find("\"settings\":", at));
    REQUIRE(open != std::string::npos);
    int depth = 0;
    bool text = false;
    for (std::size_t i = open; i < collection.size(); ++i) {
      const char c = collection[i];
      if (text) {
        if (c == '\\') {
          ++i;
        } else if (c == '"') {
          text = false;
        }
      } else if (c == '"') {
        text = true;
      } else if (c == '{') {
        ++depth;
      } else if (c == '}' && --depth == 0) {
        out.push_back(collection.substr(open, i - open + 1));
        break;
      }
    }
  }
  return out;
}

/// Equal as settings: a whole number and a double of the same value are the same setting.
bool sameValue(const SettingValue& a, const SettingValue& b) {
  const auto number = [](const SettingValue& v) -> std::optional<double> {
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
      return static_cast<double>(*i);
    }
    if (const auto* d = std::get_if<double>(&v)) {
      return *d;
    }
    return std::nullopt;
  };
  return number(a) && number(b) ? *number(a) == *number(b) : a == b;
}

} // namespace

TEST_CASE("T52: collections of every earlier settings_version load with nothing lost", "[core][settings][t52]") {
  std::set<std::int64_t> versions;
  std::size_t files = 0;
  for (const auto& entry : std::filesystem::directory_iterator(MILKDOBS_COLLECTIONS_DIR)) {
    std::ifstream in(entry.path(), std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    const auto sources = sourceSettings(text.str());
    CAPTURE(entry.path().filename().string());
    REQUIRE(sources.size() == 2);
    ++files;
    for (const auto& json : sources) {
      const auto document = parseJsonObject(json);
      REQUIRE(document.has_value());
      const LoadResult r = loadSettings(*document);
      versions.insert(r.sourceVersion);
      CHECK(r.migrated == (r.sourceVersion < kSettingsVersion));
      for (const auto& issue : r.issues) {
        CAPTURE(issue.key, issue.detail);
        CHECK(issue.kind == IssueKind::Migrated); // nothing was reset to a default
      }
      const SettingsMap saved = toMap(r);
      const Settings defaults = defaultSettings();
      for (const auto& [key, value] : *document) {
        CAPTURE(key);
        if (key != "settings_version") {
          REQUIRE(saved.count(key) == 1);
          CHECK(sameValue(saved.at(key), value));
        }
      }
      for (const auto& [key, value] : defaults.values) {
        CAPTURE(key);
        if (key != "settings_version" && document->count(key) == 0) {
          CHECK(saved.at(key) == value); // a key the old version did not have arrives at its default
        }
      }
      CHECK(r.settings.integer("settings_version") == kSettingsVersion);
      const LoadResult again = loadSettings(saved);
      CHECK_FALSE(again.migrated);
      CHECK(toMap(again) == saved);
    }
  }
  CHECK(files >= 3);
  // A new settings_version needs a fixture of the one before it, and of itself.
  for (std::int64_t v = 0; v <= kSettingsVersion; ++v) {
    CAPTURE(v);
    CHECK(versions.count(v) == 1);
  }
}

TEST_CASE("defaults: every documented key has its documented default", "[core][settings][t04]") {
  const Settings d = defaultSettings();
  CHECK(d.integer("settings_version") == kSettingsVersion);
  CHECK(d.boolean("audio_ignore_mute") == true);
  CHECK(d.number("audio_gain_db") == 0.0);
  CHECK(d.integer("visual_offset_ms") == 0);
  CHECK(d.text("size_mode") == "canvas");
  CHECK(d.text("quality") == "auto");
  CHECK(d.boolean("show_status") == true);
  CHECK(d.integer("delivery_slack_frames") == 1); // on by default: T20 passes only with it (D16)
  CHECK(d.text("delivery_path") == "readback"); // until T21 passes with zero-copy (docs/09)
  CHECK(d.text("selection") == "sequential");
  CHECK(d.text("auto_mode") == "hybrid");
  CHECK(d.integer("interval_bars") == 8);
  CHECK(d.integer("jitter_pct") == 20);
  CHECK(d.text("quantize") == "bar");
  CHECK(d.text("take_style") == "blend");
  CHECK(d.number("blend_beats") == 2.0);
  CHECK(d.text("blend_curve") == "crossfade");
  CHECK(d.boolean("burn_continuity") == true);
  CHECK(d.boolean("follow_leader") == false);
  CHECK(d.text("preset_cue_kind") == "unset");
  CHECK(d.number("fade") == 1.0);
  CHECK(d.text("fade_mode") == "alpha"); // also what a collection saved without the key gets
  CHECK(d.number("look_sat") == 1.0);
  CHECK(d.text("look_mirror") == "off");
  for (const char* macro : {"macro_1", "macro_4", "macro_8"}) {
    CHECK(d.number(macro) == 0.0);
  }
  CHECK(d.text("macro_preset").empty()); // a collection saved without the key: every preset starts at its own defaults
  CHECK(d.number("macro_drift") == 0.0);  // D60: a collection saved without the keys does not drift
  CHECK(d.text("macro_drift_every") == "bar");
  CHECK(isLegal(d));
  // Every known key is present, once.
  CHECK(d.values.size() == knownKeys().size());
  for (const auto& key : knownKeys()) {
    CHECK(d.values.count(std::string(key.name)) == 1);
  }
}

TEST_CASE("v0 to v1: an empty document becomes the defaults, reported as a migration", "[core][settings][t04]") {
  const LoadResult r = loadSettings({});
  CHECK(r.sourceVersion == 0);
  CHECK(r.migrated);
  CHECK(hasIssue(r, "settings_version", IssueKind::Migrated));
  CHECK(r.settings.values == defaultSettings().values);
  CHECK(r.extras.empty());
  // Only the informational note: a brand-new source is not "in trouble".
  CHECK(r.issues.size() == 1);
}

TEST_CASE("v1 to v2: every v1 value is kept and delivery slack arrives at its default", "[core][settings][t04]") {
  const LoadResult r = loadJson(R"({"settings_version": 1, "quantize": "beat", "width": 1280, "fade": 0.5})");
  CHECK(r.sourceVersion == 1);
  CHECK(r.migrated);
  CHECK(r.issues.size() == 1); // only the informational note
  CHECK(r.settings.integer("settings_version") == 2);
  CHECK(r.settings.text("quantize") == "beat");
  CHECK(r.settings.integer("width") == 1280);
  CHECK(r.settings.number("fade") == 0.5);
  CHECK(r.settings.integer("delivery_slack_frames") == 1);
}

TEST_CASE("macro drift: the two keys round-trip, and bad values are refused", "[core][settings][drift]") {
  const LoadResult r = loadJson(R"({"settings_version": 2, "macro_drift": 0.4, "macro_drift_every": "4bars"})");
  CHECK(r.issues.empty());
  CHECK(loadSettings(toMap(r)).settings.values == r.settings.values);
  CHECK(r.settings.number("macro_drift") == 0.4);
  CHECK(r.settings.text("macro_drift_every") == "4bars");
  const LoadResult bad = loadJson(R"({"settings_version": 2, "macro_drift": 2, "macro_drift_every": "8bars"})");
  CHECK(hasIssue(bad, "macro_drift", IssueKind::OutOfRange));
  CHECK(hasIssue(bad, "macro_drift_every", IssueKind::UnknownEnum));
  CHECK(bad.settings.number("macro_drift") == 0.0);
  CHECK(bad.settings.text("macro_drift_every") == "bar");
}

TEST_CASE("delivery path: a document without the key reads back, and an unknown path does too", "[core][settings][t04]") {
  CHECK(loadJson(R"({"settings_version": 2})").settings.text("delivery_path") == "readback");
  CHECK(loadJson(R"({"settings_version": 2, "delivery_path": "zero_copy"})").settings.text("delivery_path") == "zero_copy");
  const LoadResult r = loadJson(R"({"settings_version": 2, "delivery_path": "teleport"})");
  CHECK(hasIssue(r, "delivery_path", IssueKind::UnknownEnum));
  CHECK(r.settings.text("delivery_path") == "readback");
}

TEST_CASE("delivery slack: 0 to 2 frames are kept, anything else is the default and reported", "[core][settings][t04]") {
  for (const std::int64_t frames : {0, 1, 2}) {
    SettingsMap m = defaultSettings().values;
    m["delivery_slack_frames"] = frames;
    const LoadResult r = loadSettings(m);
    CHECK(r.issues.empty());
    CHECK(r.settings.integer("delivery_slack_frames") == frames);
  }
  for (const std::int64_t frames : {-1, 3}) {
    SettingsMap m = defaultSettings().values;
    m["delivery_slack_frames"] = frames;
    const LoadResult r = loadSettings(m);
    CHECK(hasIssue(r, "delivery_slack_frames", IssueKind::OutOfRange));
    CHECK(r.settings.integer("delivery_slack_frames") == 1);
  }
}

TEST_CASE("v0 documents that already carry values keep the valid ones", "[core][settings][t04]") {
  const LoadResult r = loadJson(R"({"audio_gain_db": 6.5, "quantize": "beat", "width": 1280, "fade": 7})");
  CHECK(r.migrated);
  CHECK(r.settings.number("audio_gain_db") == 6.5);
  CHECK(r.settings.text("quantize") == "beat");
  CHECK(r.settings.integer("width") == 1280);
  CHECK(r.settings.number("fade") == 1.0); // 7 is out of 0..1: default, and reported
  CHECK(hasIssue(r, "fade", IssueKind::OutOfRange));
  CHECK(isLegal(r.settings));
}

TEST_CASE("a current document loads without migration or issues, and round-trips", "[core][settings][t04]") {
  Settings s = defaultSettings();
  s.values["audio_gain_db"] = 3.25;
  s.values["audio_source_uuid"] = std::string("0a1b-uuid");
  s.values["look_kaleido"] = std::int64_t{6};
  const LoadResult r = loadSettings(s.values);
  CHECK_FALSE(r.migrated);
  CHECK(r.issues.empty());
  CHECK(r.settings.values == s.values);
  const auto parsed = parseJsonObject(toJson(toMap(r)));
  REQUIRE(parsed.has_value());
  CHECK(*parsed == toMap(r));
}

TEST_CASE("a newer document is read best-effort, its unknown keys kept, its version not lowered", "[core][settings][t04]") {
  const LoadResult r = loadJson(R"({"settings_version": 7, "quantize": "drop", "future_thing": {"a": 1}, "also_future": 12})");
  CHECK(r.sourceVersion == 7);
  CHECK_FALSE(r.migrated);
  CHECK(hasIssue(r, "settings_version", IssueKind::NewerVersion));
  CHECK(r.settings.text("quantize") == "drop");
  CHECK(r.extras.count("also_future") == 1); // scalar unknowns survive
  CHECK(r.extras.count("future_thing") == 0); // nested values are not settings and are dropped on read
  const SettingsMap out = toMap(r);
  CHECK(std::get<std::int64_t>(out.at("settings_version")) == 7); // saving must not claim v1
  CHECK(std::get<std::int64_t>(out.at("also_future")) == 12);
}

TEST_CASE("every rule: invalid input becomes the default and is reported", "[core][settings][t04]") {
  struct Case {
    const char* json;
    const char* key;
    IssueKind kind;
  };
  const Case cases[] = {
      {R"({"audio_ignore_mute": "yes"})", "audio_ignore_mute", IssueKind::WrongType},
      {R"({"audio_ignore_mute": 1})", "audio_ignore_mute", IssueKind::WrongType},
      {R"({"audio_gain_db": 99})", "audio_gain_db", IssueKind::OutOfRange},
      {R"({"audio_gain_db": -24.0001})", "audio_gain_db", IssueKind::OutOfRange},
      {R"({"audio_gain_db": "loud"})", "audio_gain_db", IssueKind::WrongType},
      {R"({"visual_offset_ms": 501})", "visual_offset_ms", IssueKind::OutOfRange},
      {R"({"visual_offset_ms": 1.5})", "visual_offset_ms", IssueKind::OutOfRange}, // not whole
      {R"({"visual_offset_ms": null})", "visual_offset_ms", IssueKind::WrongType},
      {R"({"size_mode": "huge"})", "size_mode", IssueKind::UnknownEnum},
      {R"({"size_mode": 3})", "size_mode", IssueKind::WrongType},
      {R"({"width": 8})", "width", IssueKind::OutOfRange},
      {R"({"height": 99999})", "height", IssueKind::OutOfRange},
      {R"({"quality": 10})", "quality", IssueKind::OutOfRange},
      {R"({"quality": "best"})", "quality", IssueKind::UnknownEnum},
      {R"({"quality": true})", "quality", IssueKind::WrongType},
      {R"({"auto_mode": "Hybrid"})", "auto_mode", IssueKind::UnknownEnum}, // spellings are exact
      {R"({"quantize": "16bars"})", "quantize", IssueKind::UnknownEnum},
      {R"({"interval_bars": 0})", "interval_bars", IssueKind::OutOfRange},
      {R"({"jitter_pct": 101})", "jitter_pct", IssueKind::OutOfRange},
      {R"({"blend_curve": "Cross Fade"})", "blend_curve", IssueKind::BadText},
      {R"({"blend_curve": ""})", "blend_curve", IssueKind::BadText},
      {"{\"preset_folder\": \"a\\u0000b\"}", "preset_folder", IssueKind::BadText},
      {R"({"preset_folder": "line\nbreak"})", "preset_folder", IssueKind::BadText},
      {R"({"look_kaleido": 2})", "look_kaleido", IssueKind::OutOfRange}, // off, or 3..12
      {R"({"look_kaleido": 13})", "look_kaleido", IssueKind::OutOfRange},
      {R"({"fade_mode": "white"})", "fade_mode", IssueKind::UnknownEnum},
      {R"({"look_mirror": "diagonal"})", "look_mirror", IssueKind::UnknownEnum},
      {R"({"macro_3": 1.5})", "macro_3", IssueKind::OutOfRange},
      {R"({"macro_8": -0.1})", "macro_8", IssueKind::OutOfRange},
      {R"({"settings_version": "one"})", "settings_version", IssueKind::WrongType},
      {R"({"settings_version": -3})", "settings_version", IssueKind::OutOfRange},
  };
  for (const auto& c : cases) {
    CAPTURE(c.json);
    const LoadResult r = loadJson(c.json);
    CHECK(hasIssue(r, c.key, c.kind));
    CHECK(isLegal(r.settings));
    if (std::string_view(c.key) != "settings_version") {
      CHECK(r.settings.values.at(c.key) == defaultSettings().values.at(c.key));
    }
  }
}

TEST_CASE("valid edge values are accepted as they are", "[core][settings][t04]") {
  const LoadResult r = loadJson(R"({"settings_version":2,"audio_gain_db":-24,"visual_offset_ms":500,"width":8192,
      "quality":25,"look_kaleido":3,"look_hue":-180,"macro_1":1,"blend_curve":"ease_in_2","preset_current":"é ü 日本"})");
  CHECK(r.issues.empty());
  CHECK(r.settings.number("audio_gain_db") == -24.0);
  CHECK(r.settings.integer("visual_offset_ms") == 500);
  CHECK(std::get<std::int64_t>(r.settings.values.at("quality")) == 25);
  CHECK(r.settings.text("blend_curve") == "ease_in_2");
  CHECK(r.settings.text("preset_current") == "é ü 日本");
  // 5.0 is a whole number even when written as a double.
  CHECK(loadJson(R"({"settings_version":2,"width":1280.0})").settings.integer("width") == 1280);
}

TEST_CASE("non-finite and huge numbers cannot enter", "[core][settings][t04]") {
  SettingsMap m;
  m["settings_version"] = kSettingsVersion;
  m["audio_gain_db"] = std::numeric_limits<double>::quiet_NaN();
  m["fade"] = std::numeric_limits<double>::infinity();
  m["width"] = 1.0e300;
  m["interval_seconds"] = -std::numeric_limits<double>::infinity();
  const LoadResult r = loadSettings(m);
  CHECK(hasIssue(r, "audio_gain_db", IssueKind::OutOfRange));
  CHECK(hasIssue(r, "fade", IssueKind::OutOfRange));
  CHECK(hasIssue(r, "width", IssueKind::OutOfRange));
  CHECK(hasIssue(r, "interval_seconds", IssueKind::OutOfRange));
  CHECK(isLegal(r.settings));
  // The JSON reader refuses what a double cannot hold.
  CHECK_FALSE(parseJsonObject(R"({"x": 1e999})").has_value());
}

TEST_CASE("JSON reader: strict about shape, skips nested values, never throws", "[core][settings][t04]") {
  CHECK(parseJsonObject("{}").has_value());
  CHECK(parseJsonObject("  { \"a\" : 1 , \"b\" : [1,2,{\"c\":[]}] , \"d\":{\"e\":{}} }  ")->size() == 1);
  CHECK(parseJsonObject(R"({"a":1,"a":2})")->at("a") == SettingValue(std::int64_t{2})); // last wins
  CHECK(std::get<std::string>(parseJsonObject("{\"s\":\"\\u00e9\\ud83d\\ude00\\n\\\"\\\\\\/\"}")->at("s")) ==
        std::string("\xC3\xA9\xF0\x9F\x98\x80\n\"\\/"));

  for (const char* bad : {"", " ", "[]", "[1]", "1", "\"x\"", "{", "}", "{\"a\"}", "{\"a\":}", "{\"a\":1,}", "{,}", "{\"a\":1}x",
                          "{\"a\":01}", "{\"a\":1.}", "{\"a\":-}", "{\"a\":+1}", "{\"a\":.5}", "{\"a\":tru}", "{a:1}",
                          "{\"a\":\"\\x\"}", "{\"a\":\"\\ud800\"}", "{\"a\":\"\\udc00\"}", "{\"a\":\"\\u12\"}",
                          "{\"a\":\"tab\there\"}", "{\"a\":[}", "{\"a\":[1,]}", "{'a':1}"}) {
    CAPTURE(bad);
    CHECK_FALSE(parseJsonObject(bad).has_value());
  }

  // Limits.
  std::string deep = "{\"a\":";
  for (int i = 0; i < 100; ++i) {
    deep += '[';
  }
  for (int i = 0; i < 100; ++i) {
    deep += ']';
  }
  deep += "}";
  CHECK_FALSE(parseJsonObject(deep).has_value()); // deeper than maxDepth
  JsonLimits tiny;
  tiny.maxBytes = 16;
  CHECK_FALSE(parseJsonObject(R"({"aaaaaaaaaaaaaaaaaaaa":1})", tiny).has_value());
  JsonLimits fewKeys;
  fewKeys.maxKeys = 2;
  CHECK_FALSE(parseJsonObject(R"({"a":1,"b":2,"c":3})", fewKeys).has_value());
  JsonLimits shortStrings;
  shortStrings.maxStringBytes = 4;
  CHECK_FALSE(parseJsonObject(R"({"a":"123456789"})", shortStrings).has_value());
}

TEST_CASE("toJson is deterministic, escapes, and keeps doubles doubles", "[core][settings][t04]") {
  SettingsMap m;
  m["b"] = std::int64_t{2};
  m["a"] = 2.0;
  m["c"] = std::string("q\"\\\n\x01");
  m["d"] = true;
  m["e"] = std::monostate{};
  m["f"] = 0.1;
  const std::string json = toJson(m);
  CHECK(json == "{\"a\":2.0,\"b\":2,\"c\":\"q\\\"\\\\\\n\\u0001\",\"d\":true,\"e\":null,\"f\":0.1}");
  const auto back = parseJsonObject(json);
  REQUIRE(back.has_value());
  CHECK(*back == m);
}

TEST_CASE("T04: 100,000 mutated documents never crash and always load to legal settings", "[core][settings][t04][fuzz]") {
  Settings base = defaultSettings();
  base.values["audio_gain_db"] = 6.5;
  base.values["audio_source_uuid"] = std::string("5a0f6c2e-8a77-4a11-9d01-1f6a3c0c9a11");
  base.values["preset_folder"] = std::string("C:\\Music\\Presets");
  base.values["quantize"] = std::string("4bars");
  base.values["look_kaleido"] = std::int64_t{8};
  SettingsMap doc = base.values;
  doc["x_extra_number"] = 12.5;
  doc["x_extra_text"] = std::string("kept");
  const std::string original = toJson(doc);

  const std::string alphabet = "{}[]\",:0123456789.-+eEtrufalsn\\/ \t\n\"abcdefghijklmnopqrstuvwxyz_\xC3\xA9";
  std::mt19937 rng(0xC0FFEE);
  const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(rng() % n); };

  std::size_t parsed = 0;
  std::size_t withIssues = 0;
  std::size_t clean = 0;
  for (int iteration = 0; iteration < 100000; ++iteration) {
    std::string text = original;
    const int edits = 1 + static_cast<int>(pick(4));
    for (int e = 0; e < edits && !text.empty(); ++e) {
      switch (pick(7)) {
      case 0: // flip a byte
        text[pick(text.size())] = static_cast<char>(rng());
        break;
      case 1: // replace with a JSON-ish character (more likely to stay parseable)
        text[pick(text.size())] = alphabet[pick(alphabet.size())];
        break;
      case 2: // delete a span
        text.erase(pick(text.size()), 1 + pick(8));
        break;
      case 3: // insert a character
        text.insert(text.begin() + static_cast<std::ptrdiff_t>(pick(text.size() + 1)), alphabet[pick(alphabet.size())]);
        break;
      case 4: // truncate
        text.resize(pick(text.size() + 1));
        break;
      case 5: { // duplicate a span
        const std::size_t from = pick(text.size());
        const std::size_t len = std::min<std::size_t>(1 + pick(24), text.size() - from);
        text.insert(pick(text.size() + 1), text.substr(from, len));
        break;
      }
      default: { // swap one value for a hostile one
        static const char* const hostile[] = {"null",   "true",     "false",    "-1",       "0",       "1e308",
                                              "-1e308", "99999999999999999999", "0.0000001", "\"\"",     "\"auto\"", "[]",
                                              "{}",     "\"\\u0000\"", "1.5",   "-0",       "\"zzzz\"", "12345678901234567890123"};
        const std::size_t colon = text.find(':', pick(text.size()));
        if (colon != std::string::npos) {
          const std::size_t end = text.find_first_of(",}", colon);
          if (end != std::string::npos) {
            text.replace(colon + 1, end - colon - 1, hostile[pick(sizeof(hostile) / sizeof(hostile[0]))]);
          }
        }
        break;
      }
      }
    }

    const auto map = parseJsonObject(text);
    if (!map) {
      continue; // rejected as malformed: the adapter keeps defaults. Reaching here without a crash is the point.
    }
    ++parsed;
    const LoadResult loaded = loadSettings(*map);
    REQUIRE(loaded.settings.values.size() == knownKeys().size());
    REQUIRE(isLegal(loaded.settings));
    REQUIRE(loaded.settings.integer("settings_version") >= kSettingsVersion);
    // What we would hand back to obs_data survives a trip through JSON unchanged.
    const SettingsMap out = toMap(loaded);
    const auto reparsed = parseJsonObject(toJson(out));
    REQUIRE(reparsed.has_value());
    REQUIRE(*reparsed == out);
    if (loaded.issues.empty()) {
      ++clean;
    } else {
      ++withIssues;
    }
  }
  // The run must have exercised both paths, or it proved nothing.
  CHECK(parsed > 20000);
  CHECK(withIssues > 5000);
  CHECK(clean > 1000);
}

TEST_CASE("T04: typed hostile values on every key always end up legal", "[core][settings][t04][fuzz]") {
  const std::vector<SettingValue> hostile = {
      std::monostate{},
      true,
      false,
      std::int64_t{0},
      std::int64_t{-1},
      std::int64_t{std::numeric_limits<std::int64_t>::max()},
      std::int64_t{std::numeric_limits<std::int64_t>::min()},
      0.0,
      -0.0,
      0.5,
      1.0e300,
      -1.0e300,
      std::numeric_limits<double>::quiet_NaN(),
      std::numeric_limits<double>::infinity(),
      std::numeric_limits<double>::denorm_min(),
      std::string(),
      std::string("auto"),
      std::string("bar"),
      std::string(100000, 'x'),
      std::string("a\0b", 3),
      std::string("\x7f"),
  };
  for (const auto& key : knownKeys()) {
    for (const auto& value : hostile) {
      SettingsMap m;
      m["settings_version"] = kSettingsVersion;
      m[std::string(key.name)] = value;
      const LoadResult r = loadSettings(m);
      INFO("key " << key.name);
      REQUIRE(isLegal(r.settings));
    }
  }
}
