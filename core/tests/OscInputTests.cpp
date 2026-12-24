// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// T42's portable half: OSC packets and their commands. T40's: OSC, hotkeys and the bus agree. New in MilkDOBS.

#include <bit>
#include <cstring>
#include <random>

#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/HotkeyMap.h"
#include "milkdobs/core/OscInput.h"

using namespace milkdobs::core;

namespace {

using Bytes = std::vector<std::byte>;

void putText(Bytes& out, std::string_view text) {
  for (const char c : text) {
    out.push_back(static_cast<std::byte>(c));
  }
  do {
    out.push_back(std::byte{0});
  } while (out.size() % 4 != 0);
}
void putU32(Bytes& out, std::uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    out.push_back(static_cast<std::byte>((v >> static_cast<unsigned>(shift)) & 0xFFU));
  }
}
Bytes packet(std::string_view address, const std::vector<std::variant<int, float, std::string>>& args = {}) {
  Bytes out;
  putText(out, address);
  std::string tags = ",";
  for (const auto& a : args) {
    tags += a.index() == 0 ? 'i' : a.index() == 1 ? 'f' : 's';
  }
  putText(out, tags);
  for (const auto& a : args) {
    if (const auto* i = std::get_if<int>(&a)) {
      putU32(out, static_cast<std::uint32_t>(*i));
    } else if (const auto* f = std::get_if<float>(&a)) {
      putU32(out, std::bit_cast<std::uint32_t>(*f));
    } else {
      putText(out, std::get<std::string>(a));
    }
  }
  return out;
}
Bytes bundle(const std::vector<Bytes>& parts) {
  Bytes out;
  putText(out, "#bundle");
  putU32(out, 0);
  putU32(out, 1);
  for (const auto& p : parts) {
    putU32(out, static_cast<std::uint32_t>(p.size()));
    out.insert(out.end(), p.begin(), p.end());
  }
  return out;
}

const std::vector<StripInfo>& strips() {
  static const std::vector<StripInfo> s{StripInfo{"uuid-a", 1}, StripInfo{"uuid-b", 2}};
  return s;
}
std::vector<Command> commands(const Bytes& bytes) {
  std::vector<Command> out;
  for (const auto& message : parseOscPacket(bytes)) {
    for (auto& command : commandsFromOsc(message, strips())) {
      out.push_back(std::move(command));
    }
  }
  return out;
}

} // namespace

TEST_CASE("OSC addresses become bus commands", "[core][osc][t42]") {
  auto c = commands(packet("/milkdobs/2/take"));
  REQUIRE(c.size() == 1);
  CHECK(c[0].verb == Verb::Take);
  CHECK(c[0].origin == Origin::Osc);
  CHECK(std::get<TargetStrip>(c[0].target).id == "uuid-b");

  CHECK(std::holds_alternative<TargetAll>(commands(packet("/milkdobs/all/take")).at(0).target));
  CHECK(std::holds_alternative<TargetMaster>(commands(packet("/milkdobs/master/hold")).at(0).target));
  CHECK(std::holds_alternative<TargetLeader>(commands(packet("/milkdobs/leader/tap")).at(0).target));

  c = commands(packet("/milkdobs/1/next", {1.0f}));
  REQUIRE(c.size() == 2);
  CHECK(c[0].verb == Verb::CueNext);
  CHECK(c[1].verb == Verb::Take);

  c = commands(packet("/milkdobs/1/take", {std::string("4bars"), std::string("cut")}));
  CHECK(c.at(0).args.quantize == Quantize::Bars4);
  CHECK(c.at(0).args.blend == false);
  CHECK(commands(packet("/milkdobs/1/cue", {std::string("bundle:a b.milk")})).at(0).args.text == "bundle:a b.milk");
  CHECK(commands(packet("/milkdobs/master/crossfade", {0.25f})).at(0).args.number == 0.25);
  CHECK(commands(packet("/milkdobs/master/master_side", {"a"})).at(0).args.text == "a");

  // A fader can address a setting directly; 0.1 stays "0.1" as text.
  c = commands(packet("/milkdobs/1/macro_1", {0.1f}));
  CHECK(c.at(0).verb == Verb::Set);
  CHECK(c.at(0).args.text == "macro_1");
  CHECK(c.at(0).args.value == "0.1");
  CHECK(commands(packet("/milkdobs/1/set", {std::string("quantize"), std::string("bar")})).at(0).args.value == "bar");
}

TEST_CASE("a button's release does nothing, and a switch sends on and off", "[core][osc][t42]") {
  for (const char* verb : {"next", "take", "cut", "back", "panic", "tap", "cue_random"}) {
    const std::string address = std::string("/milkdobs/1/") + verb;
    CHECK_FALSE(commands(packet(address, {1.0f})).empty());
    CHECK(commands(packet(address, {0.0f})).empty());
    CHECK(commands(packet(address, {0})).empty());
  }
  CHECK(commands(packet("/milkdobs/1/hold")).at(0).args.toggle == Toggle::Toggle);
  CHECK(commands(packet("/milkdobs/1/hold", {1.0f})).at(0).args.toggle == Toggle::On);
  CHECK(commands(packet("/milkdobs/1/hold", {0.0f})).at(0).args.toggle == Toggle::Off);
  CHECK(commands(packet("/milkdobs/1/ignore_master", {1})).at(0).args.toggle == Toggle::On);
  CHECK(commands(packet("/milkdobs/1/favourite")).at(0).args.toggle == Toggle::Toggle);
  CHECK(commands(packet("/milkdobs/1/favourite")).at(0).args.text.empty());
  const auto named = commands(packet("/milkdobs/all/favourite", {1, std::string("C:/p/Sea.milk")}));
  CHECK(named.at(0).args.toggle == Toggle::On);
  CHECK(named.at(0).args.text == "C:/p/Sea.milk");
  const auto rated = commands(packet("/milkdobs/all/rate", {4, std::string("Sea.milk")}));
  CHECK(rated.at(0).args.number == 4.0);
  CHECK(rated.at(0).args.text == "Sea.milk");
  CHECK(commands(packet("/milkdobs/1/rate", {4, 1})).at(0).args.text.empty()); // a controller's second number
  const auto tagged = commands(
      packet("/milkdobs/all/tag", {std::string("add"), std::string("calm"), std::string("Sea.milk")}));
  CHECK(tagged.at(0).args.text == "calm");
  CHECK(tagged.at(0).args.value == "Sea.milk");
  CHECK(commands(packet("/milkdobs/1/shuffle", {std::string("toggle")})).at(0).args.toggle == Toggle::Toggle);
  CHECK(commands(packet("/milkdobs/1/crossfade", {0.0f})).at(0).args.number == 0.0); // a fader's 0 is a value
}

TEST_CASE("addresses and arguments that mean nothing give no command", "[core][osc][t42]") {
  for (const char* address : {"/milkdobs", "/milkdobs/", "/milkdobs/take", "/milkdobs/3/take", "/milkdobs/0/take",
                              "/milkdobs/1x/take", "/milkdobs/-1/take", "/milkdobs/1/nope", "/milkdobs/1/", "/milkdawp/1/next",
                              "/milkdobs/1/take/now", "/milkdobs/99999999999999/take", "/milkdobs/1/cue", "/milkdobs/1/set",
                              "/milkdobs/1/crossfade"}) {
    INFO(address);
    CHECK(commands(packet(address)).empty());
  }
  CHECK(commands(packet("/milkdobs/1/take", {std::string("soon")})).empty());
  CHECK(commands(packet("/milkdobs/1/hold", {std::string("maybe")})).empty());
}

TEST_CASE("bundles are read in order, and a broken one is dropped whole", "[core][osc][t42]") {
  const Bytes good = bundle({packet("/milkdobs/1/cue_next"), bundle({packet("/milkdobs/2/cut")}), packet("/milkdobs/1/take")});
  const auto c = commands(good);
  REQUIRE(c.size() == 3);
  CHECK(c[0].verb == Verb::CueNext);
  CHECK(c[1].verb == Verb::Cut);
  CHECK(c[2].verb == Verb::Take);
  for (std::size_t n = 0; n < good.size(); ++n) { // every truncation
    const Bytes cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n));
    CHECK(commands(cut).size() < 3);
  }
  Bytes deep = packet("/milkdobs/1/take");
  for (int i = 0; i < 6; ++i) {
    deep = bundle({deep});
  }
  CHECK(parseOscPacket(deep).empty());
  CHECK(parseOscPacket(Bytes(9000, std::byte{'/'})).empty());
}

TEST_CASE("random and mutated packets never crash the parser", "[core][osc][t42]") {
  std::mt19937 rng(20261221);
  const Bytes seed = bundle({packet("/milkdobs/1/take", {std::string("bar"), 1.0f, 7}), packet("/milkdobs/2/macro_1", {0.5f})});
  std::size_t parsed = 0;
  for (int i = 0; i < 100'000; ++i) {
    Bytes bytes = seed;
    if (i % 4 == 0) {
      bytes.resize(rng() % 128);
      for (auto& b : bytes) {
        b = static_cast<std::byte>(rng() & 0xFFU);
      }
    } else {
      for (unsigned k = 0; k <= rng() % 4; ++k) {
        bytes[rng() % bytes.size()] = static_cast<std::byte>(rng() & 0xFFU);
      }
      bytes.resize(bytes.size() - rng() % 8);
    }
    parsed += commands(bytes).size();
  }
  CHECK(parsed > 0); // the mutations reach past the first check
}

TEST_CASE("the rate limiter passes a steady stream and cuts a flood", "[core][osc][t42]") {
  RateLimiter limiter(500.0);
  int steady = 0;
  for (int i = 0; i < 2000; ++i) { // 200 a second for 10 s
    steady += limiter.allow(1'000'000'000LL + i * 5'000'000LL) ? 1 : 0;
  }
  CHECK(steady == 2000);
  RateLimiter flooded(500.0);
  int passed = 0;
  for (int i = 0; i < 100'000; ++i) { // 10,000 a second for 10 s
    passed += flooded.allow(1'000'000'000LL + i * 100'000LL) ? 1 : 0;
  }
  CHECK(passed >= 5000);
  CHECK(passed <= 5600); // the rate, plus one burst
}

TEST_CASE("OSC and a hotkey give the same event stream apart from the origin", "[core][osc][t40]") {
  const auto run = [](const std::vector<Command>& script) {
    ControlBus bus([](Quantize q, const StripId&) { return std::optional<std::int64_t>(1000 + static_cast<int>(q)); },
                   [](const StripId&, const AppliedCommand&) {});
    for (const auto& strip : strips()) {
      (void)bus.addStrip(strip);
    }
    (void)bus.drainLog();
    std::vector<std::tuple<std::size_t, std::uint64_t, StripId, BoundaryToken>> events;
    for (const auto& command : script) {
      (void)bus.submit(command);
    }
    for (const auto& e : bus.drainLog()) {
      const auto* armed = std::get_if<TakeArmed>(&e.payload);
      events.emplace_back(e.payload.index(), e.seq, armed ? armed->strip : StripId{}, armed ? armed->boundary : BoundaryToken{});
    }
    const MasterState m = bus.master();
    return std::tuple(events, m.holdOn, m.blackoutOn, m.shuffleOn);
  };
  const std::pair<const char*, const char*> pairs[] = {
      {"milkdobs.global.next_all", "/milkdobs/master/next"},       {"milkdobs.global.hold_all", "/milkdobs/master/hold"},
      {"milkdobs.strip2.hold", "/milkdobs/2/hold"},                {"milkdobs.global.hold_all", "/milkdobs/master/hold"},
      {"milkdobs.global.shuffle_all", "/milkdobs/master/shuffle"}, {"milkdobs.strip1.take", "/milkdobs/1/take"},
      {"milkdobs.global.take_all", "/milkdobs/master/take_all"},   {"milkdobs.global.blackout_all", "/milkdobs/master/blackout"},
      {"milkdobs.global.panic", "/milkdobs/all/panic"},
  };
  std::vector<Command> byHotkey;
  std::vector<Command> byOsc;
  for (const auto& [hotkey, address] : pairs) {
    const auto action = parseHotkey(hotkey);
    REQUIRE(action);
    const Target slot = TargetStrip{action->position == 2 ? "uuid-b" : "uuid-a"};
    for (auto& c : buildHotkeyCommands(*action, slot)) {
      byHotkey.push_back(std::move(c));
    }
    for (auto& c : commands(packet(address))) {
      byOsc.push_back(std::move(c));
    }
  }
  CHECK(byHotkey.size() == byOsc.size());
  const auto a = run(byHotkey);
  CHECK(a == run(byOsc));
  CHECK(std::get<0>(a).size() == 5); // 2 strips next, 1 take, 2 take_all
}

TEST_CASE("OSC link and follow", "[core][osc][t33]") {
  const auto link = commands(packet("/milkdobs/2/link", {3}));
  REQUIRE(link.size() == 1);
  CHECK(link[0].verb == Verb::Link);
  CHECK(link[0].args.number == 3.0);
  CHECK(commands(packet("/milkdobs/2/link")).empty()); // no number: not an unlink

  const auto follow = commands(packet("/milkdobs/2/follow", {std::string("uuid-a"), 4}));
  REQUIRE(follow.size() == 1);
  CHECK(follow[0].verb == Verb::Follow);
  CHECK(follow[0].args.text == "uuid-a");
  CHECK(follow[0].args.number == 4.0);
  CHECK(commands(packet("/milkdobs/2/follow")).empty());
}
