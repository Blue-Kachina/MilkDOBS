// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T41's portable half: the vendor API's requests, replies and events. T40's: the websocket mapping,
// hotkeys and OSC give the same event stream. New in MilkDOBS.

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/HotkeyMap.h"
#include "milkdobs/core/OscInput.h"
#include "milkdobs/core/RemoteJson.h"

using namespace milkdobs::core;

namespace {

/// A host over a real bus: what the OBS adapter does, without OBS.
struct FakeHost : RemoteHost {
  std::vector<std::pair<StripId, AppliedCommand>> delivered;
  std::vector<Event> events;
  std::vector<PresetEntry> library;
  std::optional<LeaderBeat> beat;
  std::optional<LeaderBeat> masterBeat;
  std::string leader = "none";
  StripId presetsAskedOf;
  bool beatEvents = false;
  ControlBus bus;

  explicit FakeHost(int strips = 2)
      : bus(
            [](Quantize q, const StripId&) -> std::optional<std::int64_t> {
              return 2'000'000'000 + static_cast<int>(q);
            },
            [this](const StripId& strip, const AppliedCommand& applied) {
              delivered.emplace_back(strip, applied);
            }) {
    for (int i = 1; i <= strips; ++i) {
      StripInfo info;
      info.id = "uuid-" + std::to_string(i);
      info.position = static_cast<std::uint32_t>(i);
      info.link = 1;
      REQUIRE(bus.addStrip(info));
    }
    bus.subscribe([this](const Event& e) { events.push_back(e); });
  }

  std::vector<StripInfo> stripInfos() override { return bus.strips(); }
  std::optional<StripView> stripView(const StripInfo& info) override {
    StripView view;
    view.info = info;
    view.name = "Strip \"" + std::to_string(info.position) + "\"";
    view.status = "Ok";
    view.tally = StripSnapshot::Tally::Program;
    view.snapshot.position = info.position;
    view.snapshot.macros[2] = 0.25F;
    view.snapshot.cueState = CueStateKind::Ready;
    view.snapshot.mode = StripSnapshot::Mode::Beat;
    return view;
  }
  Result submit(const Command& command) override { return bus.submit(command); }
  std::vector<PresetEntry> presets(const StripId& strip) override {
    presetsAskedOf = strip;
    return library;
  }
  std::string leaderName() override { return leader; }
  std::optional<LeaderBeat> leaderBeat() override { return beat; }
  std::optional<LeaderBeat> masterLeaderBeat() override { return masterBeat; }
  MasterState master() override { return bus.master(); }
  void setBeatEvents(bool on) override { beatEvents = on; }
  std::int64_t nowNs() override { return 1'000'000'000; }

  JsonValue ask(std::string_view type, std::string_view json = "{}") {
    const std::string reply = handleRemoteRequest(type, json, *this);
    const auto parsed = parseJsonValue(reply);
    REQUIRE(parsed.has_value());
    requireObsDataSafe(*parsed);
    return *parsed;
  }

  /// obs_data holds only arrays of objects and has no null: anything else would be lost on the way
  /// out.
  static void requireObsDataSafe(const JsonValue& value) {
    CHECK_FALSE(std::holds_alternative<std::nullptr_t>(value.data));
    if (const auto* items = value.array()) {
      for (const auto& item : *items) {
        CHECK(item.object() != nullptr);
        requireObsDataSafe(item);
      }
    }
    if (const auto* members = value.object()) {
      for (const auto& member : *members) {
        requireObsDataSafe(member.value);
      }
    }
  }
};

std::string textAt(const JsonValue& v, std::string_view key) {
  const JsonValue* found = v.find(key);
  return found != nullptr && found->text() != nullptr ? *found->text() : std::string("<missing>");
}
double numberAt(const JsonValue& v, std::string_view key) {
  const JsonValue* found = v.find(key);
  return found != nullptr ? found->number().value_or(-1.0) : -1.0;
}

void expectRejected(FakeHost& host,
                    std::string_view type,
                    std::string_view json,
                    std::string_view reason) {
  CAPTURE(type, json);
  const std::size_t before = host.delivered.size();
  const JsonValue reply = host.ask(type, json);
  CHECK(textAt(reply, "result") == "rejected");
  CHECK(textAt(reply, "reason") == reason);
  CHECK(host.delivered.size() == before); // nothing was applied
}

} // namespace

TEST_CASE("the JSON reader takes one well-formed value and nothing else", "[core][remote]") {
  const auto ok =
      parseJsonValue(R"( {"a":[1,2.5,-3,true,false,null,"x\u00e9\ud83c\udfb5\n"],"b":{}} )");
  REQUIRE(ok.has_value());
  CHECK(writeJson(*ok) ==
        "{\"a\":[1,2.5,-3,true,false,null,\"x\xc3\xa9\xf0\x9f\x8e\xb5\\n\"],\"b\":{}}");
  CHECK(writeJson(JsonValue{2.0}) == "2.0"); // stays a real in obs_data
  for (const char* bad : {"",
                          "{",
                          "{}x",
                          "{\"a\"}",
                          "{\"a\":}",
                          "[1,]",
                          "{\"a\":01x}",
                          "\"\\ud800\"",
                          "\"\x01\"",
                          "nul",
                          "+1",
                          "1e999",
                          "{a:1}",
                          "[[[[[[[[[1]]]]]]]]]"}) {
    CAPTURE(bad);
    CHECK_FALSE(parseJsonValue(bad).has_value());
  }
  CHECK(parseJsonValue("[[[[[[[[1]]]]]]]]").has_value());
  CHECK(parseJsonValue(std::string(100'000, '[')).has_value() == false); // bounded recursion
}

TEST_CASE("a name that is not UTF-8 cannot spoil a reply", "[core][remote]") {
  const std::string bad = "\xC3\xA9 \xE9 \xC3 \xED\xA0\x80";
  const std::string written = writeJson(JsonValue{bad});
  const std::string replacement = "\xEF\xBF\xBD";
  CHECK(written == "\"\xC3\xA9 " + replacement + " " + replacement + " " + replacement +
                       replacement + replacement + "\"");
}

TEST_CASE("every request type gives its documented reply", "[core][remote][t41]") {
  FakeHost host;

  const JsonValue strips = host.ask("GetStrips", "");
  CHECK(textAt(strips, "result") == "accepted");
  REQUIRE(strips.find("strips") != nullptr);
  REQUIRE(strips.find("strips")->array()->size() == 2);
  const JsonValue& first = strips.find("strips")->array()->front();
  CHECK(textAt(first, "uuid") == "uuid-1");
  CHECK(textAt(first, "name") == "Strip \"1\"");
  CHECK(textAt(first, "tally") == "program");
  CHECK(textAt(first, "cue_state") == "ready");
  CHECK(textAt(first, "mode") == "beat");
  CHECK(textAt(first, "group") == "none");
  CHECK(numberAt(*first.find("macros"), "macro_3") == 0.25);

  for (const char* ref : {R"({"uuid":"uuid-2"})", R"({"position":2})", R"({"position":2.0})"}) {
    CAPTURE(ref);
    const JsonValue one = host.ask("GetStrip", ref);
    CHECK(textAt(one, "result") == "accepted");
    CHECK(textAt(*one.find("strip"), "uuid") == "uuid-2");
  }

  const JsonValue clock = host.ask("GetClock");
  CHECK(textAt(clock, "leader") == "none");
  CHECK_FALSE(*clock.find("valid")->boolean());
  CHECK(numberAt(clock, "bpm") == 0.0);
  host.beat = LeaderBeat{128.0, 3, 17, 4};
  host.leader = "tap";
  const JsonValue live = host.ask("GetClock");
  CHECK(textAt(live, "leader") == "tap");
  CHECK(*live.find("valid")->boolean());
  CHECK(numberAt(live, "bpm") == 128.0);
  CHECK(numberAt(live, "beat") == 3.0);
  CHECK(numberAt(live, "bar") == 17.0);

  const JsonValue master = host.ask("GetMaster");
  CHECK(textAt(master, "reach") == "all");
  CHECK(textAt(master, "side") == "any");
  CHECK(numberAt(master, "on_side_a") == 2.0);
  CHECK(numberAt(master, "on_side_b") == 2.0);
  CHECK(numberAt(master, "crossfade") == 0.5);
  CHECK(numberAt(master, "strips") == 2.0);
  CHECK(numberAt(master, "reached") == 2.0);
  CHECK(numberAt(master, "on_program") == 0.0);
  CHECK_FALSE(*master.find("valid")->boolean()); // its own source of the leader's beat
  host.masterBeat = LeaderBeat{90.0, 1, 2, 4};
  CHECK(numberAt(host.ask("GetMaster"), "bpm") == 90.0);

  const JsonValue presets = host.ask("ListPresets");
  CHECK(textAt(presets, "result") == "accepted");
  CHECK(numberAt(presets, "total") == 0.0);
}

TEST_CASE("Command resolves every kind of target", "[core][remote][t41]") {
  FakeHost host(3);
  const auto reached = [&](std::string_view target) {
    CAPTURE(target);
    host.delivered.clear();
    // Every strip here is in link 1: a verb that links do not pass on shows what the target itself names.
    const JsonValue reply = host.ask(
        "Command", std::string(R"({"verb":"shuffle","target":)") + std::string(target) + "}");
    CHECK(textAt(reply, "result") == "accepted");
    std::string ids;
    for (const auto& [strip, applied] : host.delivered) {
      CHECK(applied.origin == Origin::Websocket);
      ids += strip.substr(strip.size() - 1);
    }
    CHECK(reply.find("targets")->array()->size() == host.delivered.size());
    return ids;
  };
  CHECK(reached(R"({"uuid":"uuid-2"})") == "2");
  CHECK(reached(R"({"uuids":["uuid-3","uuid-1"]})") == "13");
  CHECK(reached(R"({"uuids":[{"uuid":"uuid-3"},{"uuid":"uuid-1"}]})") ==
        "13"); // obs-websocket's form
  CHECK(reached(R"({"uuids":"uuid-2, uuid-3"})") == "23");
  CHECK(reached(R"({"position":3})") == "3");
  CHECK(reached(R"({"link":1})") == "123");
  CHECK(reached(R"({"all":true})") == "123");
  CHECK(reached(R"({"master":true})") == "123");
  CHECK(reached(R"("all")") == "123");
  CHECK(reached(R"("master")") == "123");
}

TEST_CASE("invalid targets are refused and nothing is applied", "[core][remote][t41]") {
  FakeHost host;
  const std::vector<std::pair<const char*, const char*>> cases{
      {R"({})", "invalid_target"},
      {R"({"all":false})", "invalid_target"},
      {R"({"all":true,"position":1})", "invalid_target"},
      {R"({"planet":1})", "invalid_target"},
      {R"("everyone")", "invalid_target"},
      {R"(7)", "invalid_target"},
      {R"({"position":0})", "invalid_target"},
      {R"({"position":1.5})", "invalid_target"},
      {R"({"position":"1"})", "invalid_target"},
      {R"({"link":-1})", "invalid_target"},
      {R"({"uuid":5})", "invalid_target"},
      {R"({"uuids":[]})", "invalid_target"},
      {R"({"uuids":[1]})", "invalid_target"},
      {R"({"position":9})", "unknown_strip"},
      {R"({"uuid":"nope"})", "unknown_strip"},
      {R"({"uuids":["uuid-1","nope"]})", "unknown_strip"},
      {R"({"link":7})", "unknown_link"},
      {R"({"leader":true})", "no_leader"},
  };
  for (const auto& [target, reason] : cases) {
    expectRejected(
        host, "Command", std::string(R"({"verb":"cut","target":)") + target + "}", reason);
  }
  expectRejected(host, "Command", R"({"verb":"cut"})", "invalid_target");
  expectRejected(host, "GetStrip", R"({})", "invalid_target");
  expectRejected(host, "GetStrip", R"({"uuid":"uuid-1","position":1})", "invalid_target");
  expectRejected(host, "GetStrip", R"({"position":99})", "unknown_strip");
  expectRejected(host, "GetStrip", R"({"uuid":"nope"})", "unknown_strip");
  expectRejected(host, "ListPresets", R"({"position":99})", "unknown_strip");

  FakeHost empty(0);
  expectRejected(empty, "Command", R"({"verb":"cut","target":"all"})", "no_targets");
}

TEST_CASE("unknown verbs, unknown fields and bad arguments are refused", "[core][remote][t41]") {
  FakeHost host;
  expectRejected(host, "Command", R"({"verb":"explode","target":"all"})", "unknown_verb");
  expectRejected(host, "Command", R"({"verb":5,"target":"all"})", "unknown_verb");
  expectRejected(host, "Command", R"({"target":"all"})", "unknown_verb");
  expectRejected(host, "Command", R"({"verb":"CUT","target":"all"})", "unknown_verb");

  const std::vector<const char*> bad{
      R"({"verb":"cut","target":"all","arg":{}})",
      R"({"verb":"cut","target":"all","args":[]})",
      R"({"verb":"cut","target":"all","args":{"now":true}})",
      R"({"verb":"cut","target":"all","seq":0})",
      R"({"verb":"cue","target":"all"})",
      R"({"verb":"cue","target":"all","args":{"preset":""}})",
      R"({"verb":"cue","target":"all","args":{"preset":3}})",
      R"({"verb":"cue","target":"all","args":{"preset":"a\nb"}})",
      R"({"verb":"cue_next","target":"all","args":{"tag":1}})",
      R"({"verb":"take","target":"all","args":{"quantize":"week"}})",
      R"({"verb":"take","target":"all","args":{"quantise":"bar"}})",
      R"({"verb":"take","target":"all","args":{"style":"fade"}})",
      R"({"verb":"take","target":"all","args":{"blend":1}})",
      R"({"verb":"hold","target":"all","args":{"state":"maybe"}})",
      R"({"verb":"blackout","target":"all","args":{"mode":"white"}})",
      R"({"verb":"rate","target":"all"})",
      R"({"verb":"rate","target":"all","args":{"rating":9}})",
      R"({"verb":"rate","target":"all","args":{"rating":2.5}})",
      R"({"verb":"tag","target":"all","args":{"op":"toggle","tag":"x"}})",
      R"({"verb":"set","target":"all","args":{"key":"fade"}})",
      R"({"verb":"set","target":"all","args":{"key":"volume","value":1}})",
      R"({"verb":"set","target":"all","args":{"key":"settings_version","value":9}})",
      R"({"verb":"set","target":"all","args":{"key":"fade","value":2}})",
      R"({"verb":"set","target":"all","args":{"key":"fade","value":"loud"}})",
      R"({"verb":"set","target":"all","args":{"key":"auto_mode","value":"sometimes"}})",
      R"({"verb":"set","target":"all","args":{"key":"fade","value":{}}})",
      R"({"verb":"set_leader"})",
      R"({"verb":"master_reach","args":{"reach":"preview"}})",
      R"({"verb":"master_side","args":{"side":"c"}})",
      R"({"verb":"crossfade","args":{"value":2}})",
      R"({"verb":"group","target":"all","args":{"group":"c"}})",
      R"({"verb":"tempo_scale","args":{"factor":3}})",
      R"({"verb":"subscribe_beats","args":{"enabled":"yes"}})",
  };
  for (const char* json : bad) {
    expectRejected(host, "Command", json, "invalid_args");
  }
  expectRejected(host, "ListPresets", R"({"limit":0})", "invalid_args");
  expectRejected(host, "ListPresets", R"({"limit":100000})", "invalid_args");
  expectRejected(host, "ListPresets", R"({"offset":-1})", "invalid_args");
  expectRejected(host, "ListPresets", R"({"sort":"size"})", "invalid_args");
  expectRejected(host, "ListPresets", R"({"page":2})", "invalid_args");
  expectRejected(host, "GetStrip", R"({"name":"x"})", "invalid_args");
  expectRejected(host, "Nonsense", R"({})", "unknown_request");
}

TEST_CASE("oversized and unreadable request data is refused", "[core][remote][t41]") {
  FakeHost host;
  const std::string big = R"({"verb":"cue","target":"all","args":{"preset":")" +
                          std::string(kMaxRemoteRequestBytes, 'a') + R"("}})";
  for (const char* type : kRemoteRequestTypes) {
    expectRejected(host, type, big, "too_large");
    expectRejected(host, type, "[1]", "invalid_json");
    expectRejected(host, type, "{\"a\":", "invalid_json");
  }
  // Under the request limit but over the field's: refused by the field.
  expectRejected(host,
                 "Command",
                 R"({"verb":"cue","target":"all","args":{"preset":")" + std::string(2000, 'a') +
                     R"("}})",
                 "invalid_args");
}

TEST_CASE("Command maps every verb's arguments", "[core][remote][t41]") {
  FakeHost host;
  const auto applied = [&](std::string_view json) {
    CAPTURE(json);
    host.delivered.clear();
    const JsonValue reply = host.ask("Command", json);
    CHECK(textAt(reply, "result") != "rejected");
    REQUIRE_FALSE(host.delivered.empty());
    return host.delivered.front().second;
  };
  CHECK(applied(R"({"verb":"cue","target":"all","args":{"preset":"a/b.milk"}})").args.text ==
        "a/b.milk");
  CHECK(applied(R"({"verb":"cue_random","target":"all","args":{"tag":"calm"}})").args.text ==
        "calm");
  const AppliedCommand take =
      applied(R"({"verb":"take","target":"all","args":{"quantize":"beat","style":"cut"}})");
  CHECK(take.args.quantize == Quantize::Beat);
  CHECK(take.args.blend == false);
  CHECK(applied(R"({"verb":"hold","target":"all","args":{"state":"on"}})").args.toggle ==
        Toggle::On);
  CHECK(applied(R"({"verb":"hold","target":"all","args":{"state":false}})").args.toggle ==
        Toggle::Off);
  CHECK(applied(R"({"verb":"hold","target":"all"})").args.toggle ==
        Toggle::On); // toggle, resolved by the bus
  CHECK(applied(R"({"verb":"blackout","target":"all","args":{"mode":"black"}})").args.value ==
        "black");
  const AppliedCommand fade =
      applied(R"({"verb":"set","target":"all","args":{"key":"fade","value":0.5}})");
  CHECK(fade.args.text == "fade");
  CHECK(fade.args.value == "0.5");
  CHECK(fade.args.number == 0.5);
  CHECK(applied(R"({"verb":"set","target":"all","args":{"key":"fade","value":"0.25"}})")
            .args.number == 0.25);
  CHECK(applied(R"({"verb":"set","target":"all","args":{"key":"burn_continuity","value":false}})")
            .args.value == "false");
  CHECK(applied(R"({"verb":"set","target":"all","args":{"key":"quantize","value":"beat"}})")
            .args.value == "beat");
  CHECK(applied(R"({"verb":"rate","target":"all","args":{"rating":4}})").args.number == 4.0);
  CHECK(applied(R"({"verb":"tag","target":"all","args":{"op":"remove","tag":"x"}})").args.toggle ==
        Toggle::Off);
  CHECK(applied(R"({"verb":"group","target":{"position":1},"args":{"group":"a"}})").args.text ==
        "a");
  CHECK(applied(R"({"verb":"panic"})").memberCount == 2);
  CHECK(applied(R"({"verb":"take_all"})").memberCount == 2);

  CHECK(textAt(host.ask("Command", R"({"verb":"master_reach","args":{"reach":"all"}})"),
               "result") == "accepted");
  CHECK(textAt(host.ask("Command", R"({"verb":"master_side","args":{"side":"b"}})"), "result") ==
        "accepted");
  CHECK(host.bus.master().side == CrossfadeGroup::B);
  CHECK(textAt(host.ask("Command", R"({"verb":"crossfade","args":{"value":1}})"), "result") ==
        "accepted");
  CHECK(host.bus.master().crossfade == 1.0);
  CHECK(textAt(host.ask("Command", R"({"verb":"set_leader","args":{"leader":"tap"}})"), "result") ==
        "accepted");
  CHECK(textAt(host.ask("Command", R"({"verb":"tempo_scale","args":{"factor":2}})"), "result") ==
        "accepted");
  CHECK(textAt(host.ask("Command", R"({"verb":"tap"})"), "result") == "accepted");

  const JsonValue queued = host.ask("Command", R"({"verb":"take","target":{"position":1}})");
  CHECK(textAt(queued, "result") == "queued");
  REQUIRE(queued.find("boundary") != nullptr);
  CHECK(numberAt(*queued.find("boundary"), "video_ns") > 1.9e9);
  CHECK(numberAt(*queued.find("boundary"), "in_ms") > 999.0);

  // docs/07: a repeated (origin, seq) gives the first answer and applies nothing.
  host.delivered.clear();
  const std::string once = R"({"verb":"cut","target":"all","seq":7})";
  const std::string reply = handleRemoteRequest("Command", once, host);
  CHECK(handleRemoteRequest("Command", once, host) == reply);
  CHECK(host.delivered.size() == 2);
}

TEST_CASE("subscribe_beats switches the one beat stream and reaches no strip", "[core][remote]") {
  FakeHost host;
  CHECK(*host.ask("Command", R"({"verb":"subscribe_beats"})").find("beats")->boolean());
  CHECK(host.beatEvents);
  CHECK_FALSE(*host.ask("Command", R"({"verb":"subscribe_beats","args":{"enabled":false}})")
                   .find("beats")
                   ->boolean());
  CHECK_FALSE(host.beatEvents);
  CHECK(host.delivered.empty());
}

TEST_CASE("ListPresets filters, sorts and pages", "[core][remote][t41]") {
  FakeHost host;
  host.library = {{"Geiss/Sea.milk", "Sea", 2, {"calm"}, 12.0},
                  {"b.milk", "beta", 5, {"dark", "calm"}, 0.0},
                  {"Geiss/Alpha.milk", "Alpha", 0, {}, 0.0}};
  const auto ids = [&](std::string_view json) {
    CAPTURE(json);
    const JsonValue reply = host.ask("ListPresets", json);
    CHECK(textAt(reply, "result") == "accepted");
    std::string out;
    for (const auto& preset : *reply.find("presets")->array()) {
      out += textAt(preset, "name") + " ";
    }
    return out;
  };
  CHECK(ids("{}") == "Alpha beta Sea ");
  CHECK(host.presetsAskedOf == "uuid-1");
  CHECK(ids(R"({"position":2})") == "Alpha beta Sea ");
  CHECK(host.presetsAskedOf == "uuid-2");
  CHECK(ids(R"({"sort":"rating"})") == "beta Sea Alpha ");
  CHECK(ids(R"({"query":"geiss"})") == "Alpha Sea ");
  CHECK(ids(R"({"query":"SEA"})") == "Sea ");
  CHECK(ids(R"({"tags":"Dark"})") == "beta ");
  CHECK(ids(R"({"tags":[{"tag":"calm"}]})") == "beta Sea ");
  CHECK(ids(R"({"limit":1,"offset":1})") == "beta ");
  CHECK(ids(R"({"offset":50})").empty());
  CHECK(numberAt(host.ask("ListPresets", R"({"limit":1})"), "total") == 3.0);
  const JsonValue page = host.ask("ListPresets", R"({"query":"beta"})");
  CHECK(textAt(page.find("presets")->array()->front(), "tags") == "dark,calm");
}

TEST_CASE("bus events become the documented vendor events", "[core][remote][t41]") {
  FakeHost host;
  host.events.clear();
  host.bus.report(PresetChanged{"uuid-2", "Geiss/Sea.milk"}, Origin::Osc);
  host.bus.report(CueState{"uuid-1", CueStateKind::Failed, 12, "bad"});
  host.bus.report(TakeFired{"uuid-1", BoundaryToken{3, Quantize::Bar, 5}, 1});
  host.bus.report(StatusEvent{"uuid-1", "slip", "cue_not_ready"});
  host.bus.report(BeatEvent{"uuid-1", 9, 2, 128.0F});
  host.bus.report(DropEvent{"uuid-1"});
  host.bus.report(StripAdded{"uuid-9", 9});
  host.bus.report(StripRemoved{"uuid-9"});
  host.bus.report(MasterChanged{MasterReach::Program, 0.25});
  host.bus.report(TakeArmed{"uuid-1", {}});
  host.bus.report(LeaderChanged{"tap", ""});

  std::vector<std::string> names;
  std::vector<JsonValue> data;
  for (const auto& event : host.events) {
    if (const auto remote = remoteEvent(event, host.bus.strips())) {
      names.push_back(remote->name);
      data.push_back(*parseJsonValue(remote->json));
      FakeHost::requireObsDataSafe(data.back());
    }
  }
  CHECK(names == std::vector<std::string>{"PresetChanged",
                                          "CueState",
                                          "TakeFired",
                                          "Status",
                                          "Beat",
                                          "Drop",
                                          "StripAdded",
                                          "StripRemoved",
                                          "MasterChanged"});
  CHECK(textAt(data[0], "uuid") == "uuid-2");
  CHECK(numberAt(data[0], "position") == 2.0);
  CHECK(textAt(data[0], "preset") == "Geiss/Sea.milk");
  CHECK(textAt(data[0], "name") == "Sea");
  CHECK(textAt(data[0], "origin") == "osc");
  CHECK(numberAt(data[0], "seq") > 0.0);
  CHECK(textAt(data[1], "state") == "failed");
  CHECK(numberAt(data[2], "error_frames") == 1.0);
  CHECK(numberAt(data[4], "bpm") == 128.0);
  CHECK(textAt(data[8], "reach") == "program");
}

TEST_CASE("the leader's beat is read off its clock", "[core][remote]") {
  ClockView clock;
  CHECK_FALSE(leaderBeatAt(clock, 0).has_value());
  clock.valid = true;
  clock.bpm = 120.0; // 500 ms a beat
  clock.nextBeatNs = 10'000'000'000;
  clock.nextBeatInBar = 0;
  clock.nextBarIndex = 8;
  const auto at = [&](std::int64_t now) {
    const auto beat = leaderBeatAt(clock, now);
    REQUIRE(beat.has_value());
    return std::pair<std::uint64_t, std::uint32_t>{beat->bar, beat->beat};
  };
  CHECK(at(9'900'000'000) ==
        std::pair<std::uint64_t, std::uint32_t>{7, 4}); // just before the downbeat
  CHECK(at(10'000'000'000) == std::pair<std::uint64_t, std::uint32_t>{8, 1});
  CHECK(at(10'600'000'000) == std::pair<std::uint64_t, std::uint32_t>{8, 2});
  CHECK(at(12'100'000'000) ==
        std::pair<std::uint64_t, std::uint32_t>{9, 1}); // a stale clock runs on
  CHECK(at(0) == std::pair<std::uint64_t, std::uint32_t>{3, 1});
}

TEST_CASE("websocket, hotkeys and OSC give the same event stream", "[core][remote][t40]") {
  // The same actions through each front end, on three equal buses (docs/07 "Parity rule").
  const auto describe = [](const FakeHost& host) {
    std::string out;
    for (const auto& event : host.events) {
      out += std::to_string(event.payload.index()) + " ";
    }
    for (const auto& [strip, applied] : host.delivered) {
      out += strip + ":" + std::string(verbName(applied.verb)) + ":" +
             (applied.args.toggle ? std::to_string(static_cast<int>(*applied.args.toggle)) : "-") +
             ":" + std::to_string(applied.memberCount) + " ";
    }
    return out;
  };

  FakeHost web;
  for (const char* json : {R"({"verb":"hold","target":{"position":1}})",
                           R"({"verb":"cue_next","target":{"position":2}})",
                           R"({"verb":"take","target":{"position":2}})",
                           R"({"verb":"hold","target":"master"})",
                           R"({"verb":"blackout","target":"master"})",
                           R"({"verb":"take_all","target":"master"})",
                           R"({"verb":"panic"})"}) {
    CHECK(textAt(web.ask("Command", json), "result") != "rejected");
  }

  FakeHost keys;
  for (const char* name : {"milkdobs.strip1.hold",
                           "milkdobs.strip2.next",
                           "milkdobs.global.hold_all",
                           "milkdobs.global.blackout_all",
                           "milkdobs.global.take_all",
                           "milkdobs.global.panic"}) {
    const auto action = parseHotkey(name);
    REQUIRE(action.has_value());
    const Target target = TargetStrip{"uuid-" + std::to_string(action->position)};
    for (const auto& command : buildHotkeyCommands(*action, target)) {
      CHECK(keys.bus.submit(command).outcome != Outcome::Rejected);
    }
  }

  FakeHost osc;
  for (const char* address : {"/milkdobs/1/hold",
                              "/milkdobs/2/next",
                              "/milkdobs/master/hold",
                              "/milkdobs/master/blackout",
                              "/milkdobs/master/take_all",
                              "/milkdobs/all/panic"}) {
    const auto commands = commandsFromOsc(OscMessage{address, {}}, osc.bus.strips());
    REQUIRE_FALSE(commands.empty());
    for (const auto& command : commands) {
      CHECK(osc.bus.submit(command).outcome != Outcome::Rejected);
    }
  }

  CHECK(describe(web) == describe(keys));
  CHECK(describe(web) == describe(osc));
  CHECK_FALSE(web.events.empty());
  CHECK(std::all_of(web.events.begin(), web.events.end(), [](const Event& e) {
    return e.origin == Origin::Websocket;
  }));
  CHECK(std::all_of(keys.events.begin(), keys.events.end(), [](const Event& e) {
    return e.origin == Origin::Hotkey;
  }));
  CHECK(std::all_of(osc.events.begin(), osc.events.end(), [](const Event& e) {
    return e.origin == Origin::Osc;
  }));
}

TEST_CASE("websocket ignore_master is a switch and shows in the strip", "[core][remote][t37]") {
  FakeHost host;
  const JsonValue on = host.ask(
      "Command", R"({"target":{"position":2},"verb":"ignore_master","args":{"state":"on"}})");
  CHECK(textAt(on, "result") == "accepted");
  CHECK(host.bus.strips().at(1).ignoreMaster);
  CHECK_FALSE(host.bus.strips().at(0).ignoreMaster);
  const std::string strip = handleRemoteRequest("GetStrip", R"({"position":2})", host);
  CHECK(strip.find("\"ignore_master\":true") != std::string::npos);
  expectRejected(host,
                 "Command",
                 R"({"target":{"position":2},"verb":"ignore_master","args":{"state":"maybe"}})",
                 "invalid_args");
}

TEST_CASE("websocket favourite: the live preset, or one by name without a target", "[core][remote]") {
  FakeHost host;
  CHECK(textAt(host.ask("Command", R"({"target":{"position":2},"verb":"favourite","args":{"state":"on"}})"),
               "result") == "accepted");
  CHECK(host.bus.strips().at(1).favourite);
  CHECK(textAt(host.ask("Command", R"({"verb":"favourite","args":{"preset":"C:/p/Sea.milk","state":"off"}})"),
               "result") == "accepted");
  CHECK(host.bus.strips().at(1).favourite); // that was another preset
  CHECK(handleRemoteRequest("GetStrip", R"({"position":2})", host).find("\"favourite\":") != std::string::npos);
  for (const char* args : {R"("rate","args":{"rating":3,"preset":"Sea.milk"}})",
                           R"("tag","args":{"op":"add","tag":"calm","preset":"Sea.milk"}})"}) {
    CHECK(textAt(host.ask("Command", std::string(R"({"verb":)") + args), "result") == "accepted");
  }
  expectRejected(host, "Command", R"({"verb":"rate","args":{"rating":3}})", "invalid_target");
  expectRejected(host, "Command", R"({"verb":"rate","args":{"preset":"Sea.milk"}})", "invalid_args");
  expectRejected(host, "Command", R"({"verb":"cue","args":{"preset":"Sea.milk"}})", "invalid_target");
  expectRejected(host, "Command", R"({"verb":"favourite"})", "invalid_target");
  expectRejected(host, "Command", R"({"verb":"favourite","args":{"preset":""}})", "invalid_args");
}

TEST_CASE("a websocket command to one strip reaches its link", "[core][remote][t33]") {
  FakeHost host; // both strips are in link 1
  const JsonValue reply = host.ask("Command", R"({"target":{"position":2},"verb":"cut"})");
  CHECK(textAt(reply, "result") == "accepted");
  CHECK(host.delivered.size() == 2);
}

TEST_CASE("websocket link and follow need their arguments", "[core][remote][t33]") {
  FakeHost host(3);
  const auto send = [&](const char* json) { return textAt(host.ask("Command", json), "result"); };
  CHECK(send(R"({"target":{"position":2},"verb":"link","args":{"link":3}})") == "accepted");
  CHECK(host.bus.strips().at(1).link == 3);
  // Left out, the number would default to 0 and silently unlink: it is refused instead.
  CHECK(send(R"({"target":{"position":2},"verb":"link"})") == "rejected");
  CHECK(host.bus.strips().at(1).link == 3);
  CHECK(send(R"({"target":{"position":2},"verb":"follow","args":{"source":"uuid-1","bars":2}})") ==
        "accepted");
  CHECK(host.bus.strips().at(1).follow == "uuid-1");
  CHECK(host.bus.strips().at(1).followOffsetBars == 2);
  CHECK(send(R"({"target":{"position":2},"verb":"follow"})") == "rejected");
  CHECK(
      send(R"({"target":{"position":2},"verb":"follow","args":{"source":"uuid-1","bars":"x"}})") ==
      "rejected");
  CHECK(send(R"({"target":{"position":2},"verb":"follow","args":{"source":"none"}})") ==
        "accepted");
  CHECK(host.bus.strips().at(1).follow.empty());
}

TEST_CASE("the user guide's obs-websocket examples are accepted", "[core][remote][docs]") {
  std::ifstream file(MILKDOBS_FIXTURES_DIR "/../docs/12-operations.md");
  REQUIRE(file.is_open());
  std::stringstream text;
  text << file.rdbuf();
  const std::string guide = text.str();

  FakeHost host;
  std::vector<std::string> verbs;
  const std::string open = "```json\n";
  for (auto at = guide.find(open); at != std::string::npos; at = guide.find(open, at)) {
    at += open.size();
    const auto end = guide.find("```", at);
    REQUIRE(end != std::string::npos);
    const auto block = parseJsonValue(std::string_view(guide).substr(at, end - at));
    REQUIRE(block.has_value());
    const JsonValue* vendor = block->find("vendorName");
    if (vendor == nullptr) {
      continue; // not a vendor request (the OSC settings file)
    }
    REQUIRE(vendor->text() != nullptr);
    CHECK(*vendor->text() == kRemoteVendorName);
    const JsonValue* type = block->find("requestType");
    const JsonValue* data = block->find("requestData");
    REQUIRE((type != nullptr && type->text() != nullptr && data != nullptr));
    const std::string request = writeJson(*data);
    INFO(request);
    CHECK(textAt(host.ask(*type->text(), request.c_str()), "result") != "rejected");
    if (const JsonValue* verb = data->find("verb"); verb != nullptr && verb->text() != nullptr) {
      verbs.push_back(*verb->text());
    }
  }
  // The guide shows how to change the preset on screen: cue one, then take it.
  CHECK(verbs == std::vector<std::string>{"cue_next", "take"});
}
