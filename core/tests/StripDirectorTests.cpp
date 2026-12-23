// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// M4: the Director's cue/take/arm/slip state machine and its auto modes (T05, T13, and the
// portable half of T14: boundary and slip behaviour against a fake clock). New in MilkDOBS.
// No threads except the one contention test, no wall clock: time is a number the rig owns.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "milkdobs/core/ControlBus.h"
#include "milkdobs/core/StripDirector.h"

using namespace milkdobs::core;
using Catch::Approx;

namespace {

constexpr std::int64_t kFrame = 16'666'667;
constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kSec = 1'000'000'000;

/// A steady grid whose beat 0 is at `anchorNs`; the ClockView a Director would publish at `nowNs`.
struct Grid {
  double bpm = 120.0;
  std::int64_t anchorNs = 0;
  std::uint32_t beatsPerBar = 4;
  std::optional<std::int64_t> drop;

  [[nodiscard]] std::int64_t period() const { return static_cast<std::int64_t>(std::llround(60.0e9 / bpm)); }
  [[nodiscard]] ClockView viewAt(std::int64_t nowNs) const {
    ClockView v;
    v.valid = true;
    v.bpm = bpm;
    v.beatsPerBar = beatsPerBar;
    const std::int64_t n = (nowNs - anchorNs) / period() + 1;
    v.nextBeatNs = anchorNs + n * period();
    v.nextBeatInBar = static_cast<std::uint32_t>(n % beatsPerBar);
    v.nextBarIndex = static_cast<std::uint64_t>(n / beatsPerBar);
    v.nextDropNs = drop;
    return v;
  }
  [[nodiscard]] bool isDownbeat(std::int64_t t) const { return (t - anchorNs) % (period() * beatsPerBar) == 0; }
};

struct TakeRecord {
  std::int64_t atNs = 0;
  DirectorAction action;
};

struct Rig {
  Grid grid;
  bool clockValid = true;
  std::int64_t now = 0;
  std::vector<DirectorAction> actions;
  std::vector<Event> events;
  std::vector<TakeRecord> takes;
  std::vector<std::pair<std::int64_t, std::string>> prepareRequests; // time, preset
  std::vector<std::string> library{"p1", "p2", "p3", "p4", "p5", "p6", "p7", "p8"};
  std::size_t pickIndex = 0;
  std::uint64_t eventSeq = 0;
  float prepMs = 200.0f; ///< How long the CUE deck needs for any preset.
  bool failPrepare = false;
  std::int64_t readyAt = -1;
  StripDirector d;

  explicit Rig(DirectorConfig config = {})
      : d(
            "strip", config,
            [this](const DirectorAction& a) {
              actions.push_back(a);
              if (a.kind == DirectorAction::Kind::PrepareCue) {
                prepareRequests.emplace_back(now, a.preset);
                readyAt = now + static_cast<std::int64_t>(prepMs * 1.0e6f);
              } else if (a.kind == DirectorAction::Kind::CancelCue) {
                readyAt = -1;
              } else if (a.kind == DirectorAction::Kind::Take) {
                takes.push_back({now, a});
              }
            },
            [this](EventPayload payload, Origin origin) {
              Event e;
              e.seq = ++eventSeq;
              e.origin = origin;
              e.payload = std::move(payload);
              events.push_back(std::move(e));
            },
            [this](PickKind kind, const std::string&) -> std::optional<std::string> {
              if (library.empty()) {
                return std::nullopt;
              }
              if (kind == PickKind::Previous) {
                pickIndex = (pickIndex + library.size() - 1) % library.size();
              }
              const std::string& p = library[pickIndex % library.size()];
              if (kind != PickKind::Previous) {
                ++pickIndex;
              }
              return p;
            }) {}

  [[nodiscard]] ClockView view() const { return clockValid ? grid.viewAt(now) : ClockView{}; }

  void step() {
    if (readyAt >= 0 && now >= readyAt) {
      readyAt = -1;
      if (failPrepare) {
        d.onCueFailed("compile error");
      } else {
        d.onCueReady(prepMs);
      }
    }
    d.tick(DirectorFrame{now, view()});
    now += kFrame;
  }
  void runUntil(std::int64_t t) {
    while (now < t) {
      step();
    }
  }

  static AppliedCommand cmd(Verb verb, Origin origin = Origin::Dock) {
    AppliedCommand a;
    a.verb = verb;
    a.origin = origin;
    return a;
  }
  void apply(const AppliedCommand& a) { d.apply(a); }
  void cue(const std::string& preset) {
    AppliedCommand a = cmd(Verb::Cue);
    a.args.text = preset;
    d.apply(a);
  }
  /// A take armed on the boundary the bus would compute: the first `q` boundary >= `notBefore`.
  BoundaryToken take(Quantize q, std::int64_t notBefore, std::uint64_t id = 1) {
    BoundaryToken t;
    t.id = id;
    t.quantize = q;
    t.videoNs = boundaryAtOrAfter(q, view(), notBefore).value();
    AppliedCommand a = cmd(Verb::Take);
    a.boundary = t;
    d.apply(a);
    return t;
  }
  void takeNow() {
    BoundaryToken t;
    t.id = 77;
    t.quantize = Quantize::Now;
    t.videoNs = now;
    AppliedCommand a = cmd(Verb::Take);
    a.boundary = t;
    d.apply(a);
  }
  void set(const std::string& key, const std::string& value) {
    AppliedCommand a = cmd(Verb::Set);
    a.args.text = key;
    a.args.value = value;
    d.apply(a);
  }

  template <typename T> [[nodiscard]] std::vector<T> all() const {
    std::vector<T> out;
    for (const auto& e : events) {
      if (const auto* p = std::get_if<T>(&e.payload)) {
        out.push_back(*p);
      }
    }
    return out;
  }
  [[nodiscard]] std::size_t statusCount(const std::string& name) const {
    std::size_t n = 0;
    for (const auto& s : all<StatusEvent>()) {
      n += s.status == name ? 1 : 0;
    }
    return n;
  }
};

DirectorConfig manual() {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Manual;
  return cfg;
}

} // namespace

// --- manual takes at boundaries --------------------------------------------------------------

TEST_CASE("a take on a bar fires on the frame that contains the boundary, with zero error",
          "[core][director][t13][t14]") {
  Rig r(manual());
  r.runUntil(300 * kMs);
  r.cue("p1");
  const BoundaryToken token = r.take(Quantize::Bar, r.now + 2 * kFrame);
  CHECK(r.grid.isDownbeat(token.videoNs));
  r.runUntil(token.videoNs + 5 * kFrame);

  REQUIRE(r.takes.size() == 1);
  const auto& t = r.takes[0];
  CHECK(t.atNs <= token.videoNs);
  CHECK(token.videoNs < t.atNs + kFrame); // the frame whose interval contains Vb
  CHECK(t.action.errorFrames == 0);
  CHECK(t.action.boundary == token);
  CHECK(t.action.preset == "p1");
  CHECK(r.d.livePreset() == "p1");
  CHECK(r.d.cueState() == CueStateKind::Empty);
  CHECK_FALSE(r.d.armed());

  const auto armed = r.all<TakeArmed>();
  const auto fired = r.all<TakeFired>();
  REQUIRE(armed.size() == 1);
  REQUIRE(fired.size() == 1);
  CHECK(fired[0].boundary == token);
  CHECK(fired[0].errorFrames == 0);
  CHECK(r.all<PresetChanged>().back().preset == "p1");
}

TEST_CASE("every quantize kind lands exactly on its boundary", "[core][director][t13]") {
  for (const Quantize q : {Quantize::Beat, Quantize::Bar, Quantize::Bars2, Quantize::Bars4, Quantize::Bars8}) {
    Rig r(manual());
    r.runUntil(100 * kMs);
    r.cue("p1");
    const BoundaryToken token = r.take(q, r.now + 400 * kMs);
    r.runUntil(token.videoNs + 3 * kFrame);
    REQUIRE(r.takes.size() == 1);
    CHECK(r.takes[0].action.errorFrames == 0);
    CHECK(r.takes[0].atNs <= token.videoNs);
    CHECK(token.videoNs < r.takes[0].atNs + kFrame);
  }
}

TEST_CASE("a take without a cue is refused with a status, and nothing fires", "[core][director]") {
  Rig r(manual());
  r.runUntil(100 * kMs);
  BoundaryToken t;
  t.id = 1;
  t.videoNs = r.now + kSec;
  AppliedCommand a = Rig::cmd(Verb::Take);
  a.boundary = t;
  r.apply(a);
  CHECK(r.statusCount("no_cue") == 1);
  CHECK_FALSE(r.d.armed());
  r.runUntil(3 * kSec);
  CHECK(r.takes.empty());
}

TEST_CASE("a cue that is not READY at the boundary slips exactly one boundary", "[core][director][t05][t14]") {
  Rig r(manual());
  r.grid.bpm = 120.0;  // bar = 2 s
  r.prepMs = 2'500.0f; // longer than one bar
  r.runUntil(100 * kMs);
  r.cue("slow");
  const BoundaryToken first = r.take(Quantize::Bar, r.now + 100 * kMs);
  const std::int64_t bar = r.grid.period() * 4;
  r.runUntil(first.videoNs + 6 * kSec);

  REQUIRE(r.takes.size() == 1);
  // READY at about 2.6 s; the first bar boundary is 2 s, so it slips once to 4 s.
  CHECK(r.takes[0].action.boundary.videoNs == first.videoNs + bar);
  CHECK(r.takes[0].action.errorFrames == 0); // the slip moved the boundary; the take is still exact on it
  CHECK(r.statusCount("slip") == 1);
  CHECK(r.statusCount("slow_preset") == 0);
  const auto armed = r.all<TakeArmed>();
  REQUIRE(armed.size() == 2);
  CHECK(armed[1].boundary.id == armed[0].boundary.id);
  CHECK(armed[1].boundary.videoNs == armed[0].boundary.videoNs + bar);
}

TEST_CASE("two slips mark the preset slow and keep its estimate at least as long as it took",
          "[core][director][t05]") {
  Rig r(manual());
  r.prepMs = 5'000.0f; // about three bars at 120 BPM
  r.runUntil(100 * kMs);
  r.cue("heavy");
  r.take(Quantize::Bar, r.now + 100 * kMs);
  r.runUntil(12 * kSec);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.statusCount("slip") >= 2);
  CHECK(r.statusCount("slow_preset") == 1);
  REQUIRE(r.d.compileTimes().estimateMs("heavy").has_value());
  CHECK(*r.d.compileTimes().estimateMs("heavy") >= 5'000.0f);
}

TEST_CASE("a slip never moves the boundary earlier or by more than one step", "[core][director][t05]") {
  for (const Quantize q : {Quantize::Beat, Quantize::Bar, Quantize::Bars2}) {
    Rig r(manual());
    r.prepMs = 700.0f;
    r.runUntil(50 * kMs);
    r.cue("p");
    const BoundaryToken first = r.take(q, r.now + 50 * kMs);
    r.runUntil(first.videoNs + 10 * kSec);
    REQUIRE(r.takes.size() == 1);
    const auto armed = r.all<TakeArmed>();
    for (std::size_t i = 1; i < armed.size(); ++i) {
      const auto expected = slipOnce(q, r.grid.viewAt(armed[i - 1].boundary.videoNs), armed[i - 1].boundary.videoNs);
      REQUIRE(expected.has_value());
      CHECK(armed[i].boundary.videoNs == *expected);
    }
  }
}

TEST_CASE("a quantize of now waits for READY without counting slips", "[core][director]") {
  Rig r(manual());
  r.prepMs = 800.0f;
  r.runUntil(100 * kMs);
  r.cue("p");
  r.takeNow();
  r.runUntil(2 * kSec);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.statusCount("slip") == 0);
  CHECK(r.takes[0].atNs >= 100 * kMs + 800 * kMs); // not before the cue was READY
  CHECK(r.takes[0].atNs <= 100 * kMs + 800 * kMs + 2 * kFrame);
}

TEST_CASE("a second take while armed fires on the next READY frame", "[core][director]") {
  Rig r(manual());
  r.runUntil(100 * kMs);
  r.cue("p");
  r.runUntil(600 * kMs); // READY
  const BoundaryToken far = r.take(Quantize::Bars8, r.now + 100 * kMs);
  REQUIRE(far.videoNs > r.now + 10 * kSec);
  r.runUntil(r.now + 3 * kFrame);
  CHECK(r.takes.empty());
  r.apply(Rig::cmd(Verb::Take)); // second take
  r.runUntil(r.now + 3 * kFrame);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.errorFrames == 0);
  CHECK(r.takes[0].atNs < far.videoNs);
}

TEST_CASE("cut fires without a blend as soon as the cue is READY", "[core][director]") {
  Rig r(manual());
  r.runUntil(100 * kMs);
  r.cue("p");
  r.apply(Rig::cmd(Verb::Cut));
  r.runUntil(1 * kSec);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.blendNs == 0);
  CHECK(r.takes[0].action.errorFrames == 0);
}

TEST_CASE("blend length follows the beat when there is a clock and seconds when there is not",
          "[core][director]") {
  DirectorConfig cfg = manual();
  cfg.blendBeats = 2.0;
  cfg.blendSeconds = 3.0;
  {
    Rig r(cfg);
    r.runUntil(100 * kMs);
    r.cue("p");
    r.take(Quantize::Beat, r.now + 300 * kMs);
    r.runUntil(2 * kSec);
    REQUIRE(r.takes.size() == 1);
    CHECK(r.takes[0].action.blendNs == 2 * r.grid.period()); // 1 s at 120 BPM
  }
  {
    Rig r(cfg);
    r.clockValid = false;
    r.runUntil(100 * kMs);
    r.cue("p");
    r.takeNow();
    r.runUntil(1 * kSec);
    REQUIRE(r.takes.size() == 1);
    CHECK(r.takes[0].action.blendNs == 3 * kSec);
  }
}

TEST_CASE("take style cut and a per-take blend override are honoured", "[core][director]") {
  DirectorConfig cfg = manual();
  cfg.takeBlend = false;
  Rig r(cfg);
  r.runUntil(100 * kMs);
  r.cue("p");
  r.take(Quantize::Beat, r.now + 300 * kMs, 1);
  r.runUntil(1500 * kMs);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.blendNs == 0);

  r.cue("q");
  BoundaryToken t;
  t.id = 2;
  t.quantize = Quantize::Beat;
  t.videoNs = boundaryAtOrAfter(Quantize::Beat, r.view(), r.now + 800 * kMs).value();
  AppliedCommand a = Rig::cmd(Verb::Take);
  a.boundary = t;
  a.args.blend = true;
  r.apply(a);
  r.runUntil(r.now + 3 * kSec);
  REQUIRE(r.takes.size() == 2);
  CHECK(r.takes[1].action.blendNs > 0);
}

TEST_CASE("burn continuity and the curve travel with the take", "[core][director]") {
  DirectorConfig cfg = manual();
  cfg.burnContinuity = true;
  cfg.curve = TransitionKind::ZoomThrough;
  Rig r(cfg);
  r.runUntil(100 * kMs);
  r.cue("p");
  r.take(Quantize::Beat, r.now + 300 * kMs);
  r.runUntil(2 * kSec);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.burn);
  CHECK(r.takes[0].action.curve == TransitionKind::ZoomThrough);

  r.set("burn_continuity", "false");
  r.set("blend_curve", "bloom");
  r.cue("q");
  r.take(Quantize::Beat, r.now + 300 * kMs, 2);
  r.runUntil(r.now + 3 * kSec);
  REQUIRE(r.takes.size() == 2);
  CHECK_FALSE(r.takes[1].action.burn);
  CHECK(r.takes[1].action.curve == TransitionKind::AdditiveBloom);
}

// --- other verbs -----------------------------------------------------------------------------

TEST_CASE("back swaps with the parked preset, twice returns, and refuses when nothing is parked",
          "[core][director]") {
  Rig r(manual());
  r.apply(Rig::cmd(Verb::Back));
  CHECK(r.statusCount("no_previous") == 1);

  r.runUntil(100 * kMs);
  r.cue("a");
  r.apply(Rig::cmd(Verb::Cut));
  r.runUntil(1 * kSec);
  r.cue("b");
  r.apply(Rig::cmd(Verb::Cut));
  r.runUntil(2 * kSec);
  REQUIRE(r.takes.size() == 2);
  CHECK(r.d.livePreset() == "b");
  CHECK(r.d.previousPreset() == "a");

  r.apply(Rig::cmd(Verb::Back));
  CHECK(r.d.livePreset() == "a");
  CHECK(r.d.previousPreset() == "b");
  CHECK(r.actions.back().kind == DirectorAction::Kind::Back);
  CHECK(r.actions.back().preset == "a");
  r.apply(Rig::cmd(Verb::Back));
  CHECK(r.d.livePreset() == "b");
  CHECK(r.all<PresetChanged>().back().preset == "b");
}

TEST_CASE("the preset the host started with is what back returns to after the first take", "[core][director]") {
  Rig r(manual());
  r.d.setLivePreset("first");
  CHECK(r.d.livePreset() == "first");
  CHECK(r.d.previousPreset().empty());
  r.runUntil(100 * kMs);
  r.cue("a");
  r.apply(Rig::cmd(Verb::Cut));
  r.runUntil(1 * kSec);
  REQUIRE(r.takes.size() == 1);
  r.apply(Rig::cmd(Verb::Back));
  CHECK(r.d.livePreset() == "first");
  CHECK(r.actions.back().preset == "first");
}

TEST_CASE("cancel clears the arm and the cue; a late READY from the dropped cue is ignored", "[core][director]") {
  Rig r(manual());
  r.prepMs = 500.0f;
  r.runUntil(100 * kMs);
  r.cue("p");
  r.take(Quantize::Bar, r.now + 100 * kMs);
  r.apply(Rig::cmd(Verb::Cancel));
  CHECK_FALSE(r.d.armed());
  CHECK(r.d.cueState() == CueStateKind::Empty);
  CHECK(r.actions.back().kind == DirectorAction::Kind::CancelCue);
  r.d.onCueReady(500.0f); // the deck was already finishing it
  CHECK(r.d.cueState() == CueStateKind::Empty);
  r.runUntil(6 * kSec);
  CHECK(r.takes.empty());
}

TEST_CASE("replacing a cue keeps the arm and takes the new preset", "[core][director]") {
  Rig r(manual());
  r.runUntil(100 * kMs);
  r.cue("first");
  const BoundaryToken t = r.take(Quantize::Bar, r.now + 100 * kMs);
  r.cue("second");
  r.runUntil(t.videoNs + 3 * kFrame);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.preset == "second");
}

TEST_CASE("a cue that fails drops the arm with a status", "[core][director]") {
  Rig r(manual());
  r.failPrepare = true;
  r.runUntil(100 * kMs);
  r.cue("bad");
  r.take(Quantize::Bar, r.now + 100 * kMs);
  r.runUntil(3 * kSec);
  CHECK(r.takes.empty());
  CHECK_FALSE(r.d.armed());
  CHECK(r.d.cueState() == CueStateKind::Failed);
  CHECK(r.statusCount("cue_failed") >= 1);
}

TEST_CASE("cue_next and cue_random ask the library; nothing to pick is reported", "[core][director]") {
  Rig r(manual());
  r.apply(Rig::cmd(Verb::CueNext));
  CHECK(r.d.cuePreset() == "p1");
  r.apply(Rig::cmd(Verb::CueNext));
  CHECK(r.d.cuePreset() == "p2");
  r.library.clear();
  r.apply(Rig::cmd(Verb::CueRandom));
  CHECK(r.statusCount("no_preset") == 1);
  CHECK(r.d.cuePreset() == "p2"); // unchanged
}

TEST_CASE("hold stops auto and cancels an auto arm; release starts a fresh interval", "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Timed;
  cfg.intervalSeconds = 10.0;
  cfg.jitterPct = 0;
  Rig r(cfg);
  r.runUntil(9'800 * kMs); // the cue has been requested and the take armed for t = 10 s
  REQUIRE(r.d.armed());
  AppliedCommand hold = Rig::cmd(Verb::Hold);
  hold.args.toggle = Toggle::On;
  r.apply(hold);
  CHECK_FALSE(r.d.armed());
  CHECK(r.d.hold());
  r.runUntil(60 * kSec);
  CHECK(r.takes.empty());

  const std::int64_t releasedAt = r.now;
  hold.args.toggle = Toggle::Off;
  r.apply(hold);
  r.runUntil(releasedAt + 30 * kSec);
  REQUIRE(r.takes.size() >= 1);
  CHECK(r.takes[0].atNs >= releasedAt + 10 * kSec - 2 * kFrame); // a full interval after the release
}

TEST_CASE("panic cancels cue and arm, holds, and freezes a blackout fade where it is", "[core][director]") {
  DirectorConfig cfg = manual();
  cfg.blendBeats = 4.0; // 2 s fade at 120 BPM
  Rig r(cfg);
  r.runUntil(100 * kMs);
  r.cue("p");
  r.take(Quantize::Bar, r.now + 100 * kMs);
  AppliedCommand b = Rig::cmd(Verb::Blackout);
  b.args.toggle = Toggle::On;
  r.apply(b);
  r.runUntil(r.now + 1 * kSec);
  const float mid = r.d.blackoutLevel();
  CHECK(mid > 0.3f);
  CHECK(mid < 0.7f);
  const std::string liveBefore = r.d.livePreset();
  r.apply(Rig::cmd(Verb::Panic));
  CHECK_FALSE(r.d.armed());
  CHECK(r.d.cueState() == CueStateKind::Empty);
  CHECK(r.d.hold());
  CHECK(r.d.livePreset() == liveBefore); // what is live does not change
  r.runUntil(r.now + 5 * kSec);
  CHECK(r.d.blackoutLevel() == mid); // frozen, not completed
  CHECK(r.takes.empty());
}

TEST_CASE("blackout ramps up over the blend time and back", "[core][director]") {
  DirectorConfig cfg = manual();
  cfg.blendBeats = 2.0; // 1 s at 120 BPM
  Rig r(cfg);
  r.runUntil(100 * kMs);
  CHECK(r.d.blackoutLevel() == 0.0f);
  AppliedCommand b = Rig::cmd(Verb::Blackout);
  b.args.toggle = Toggle::On;
  r.apply(b);
  const std::int64_t start = r.now;
  float previous = 0.0f;
  while (r.now < start + 1500 * kMs) {
    r.step();
    CHECK(r.d.blackoutLevel() >= previous);
    previous = r.d.blackoutLevel();
  }
  CHECK(r.d.blackoutLevel() == 1.0f);
  b.args.toggle = Toggle::Toggle; // toggle from on goes off
  r.apply(b);
  r.runUntil(r.now + 1500 * kMs);
  CHECK(r.d.blackoutLevel() == 0.0f);
}

TEST_CASE("set updates the director and is forwarded to the host; bad values are refused", "[core][director]") {
  Rig r{DirectorConfig{}};
  r.set("auto_mode", "manual");
  CHECK(r.d.config().mode == AutoMode::Manual);
  r.set("quantize", "4bars");
  CHECK(r.d.config().quantize == Quantize::Bars4);
  r.set("interval_bars", "16");
  CHECK(r.d.config().intervalBars == 16);
  r.set("take_style", "cut");
  CHECK_FALSE(r.d.config().takeBlend);
  r.set("macro_3", "0.5"); // a host key: forwarded only
  CHECK(r.actions.back().kind == DirectorAction::Kind::ApplySetting);
  CHECK(r.actions.back().text == "macro_3");

  const auto before = r.actions.size();
  r.set("auto_mode", "chaos");
  r.set("quantize", "16bars");
  r.set("interval_bars", "0");
  r.set("interval_bars", "65");
  r.set("take_style", "fade");
  r.set("blend_curve", "wobble");
  CHECK(r.statusCount("invalid_setting") == 6);
  CHECK(r.actions.size() == before); // nothing was forwarded
  CHECK(r.d.config().mode == AutoMode::Manual);
  CHECK(r.d.config().intervalBars == 16);
}

TEST_CASE("rate and tag are forwarded for the LIVE preset", "[core][director]") {
  Rig r{DirectorConfig{}};
  AppliedCommand rate = Rig::cmd(Verb::Rate);
  rate.args.number = 4.0;
  r.apply(rate);
  CHECK(r.actions.back().kind == DirectorAction::Kind::RateLive);
  CHECK(r.actions.back().number == 4.0);
  AppliedCommand tag = Rig::cmd(Verb::Tag);
  tag.args.text = "calm";
  tag.args.toggle = Toggle::Off;
  r.apply(tag);
  CHECK(r.actions.back().kind == DirectorAction::Kind::TagLive);
  CHECK_FALSE(r.actions.back().flag);
  tag.args.toggle = Toggle::On;
  r.apply(tag);
  CHECK(r.actions.back().flag);
  AppliedCommand heart = Rig::cmd(Verb::Favourite);
  heart.args.toggle = Toggle::Off;
  r.apply(heart);
  CHECK(r.actions.back().kind == DirectorAction::Kind::FavouriteLive);
  CHECK_FALSE(r.actions.back().flag);
}

// --- clock behaviour -------------------------------------------------------------------------

TEST_CASE("the armed boundary stays fixed through a tempo change while the cue is ready", "[core][director][t13]") {
  Rig r(manual());
  r.runUntil(100 * kMs);
  r.cue("p");
  r.runUntil(600 * kMs);
  const BoundaryToken t = r.take(Quantize::Bar, r.now + 100 * kMs);
  r.grid.bpm = 150.0; // the tempo changes before the boundary; the armed time does not move
  r.runUntil(t.videoNs + 3 * kFrame);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.boundary.videoNs == t.videoNs);
  CHECK(r.takes[0].action.errorFrames == 0);
}

TEST_CASE("a slip after a tempo change uses the new grid", "[core][director][t05]") {
  Rig r(manual());
  r.prepMs = 2'600.0f;
  r.runUntil(100 * kMs);
  r.cue("p");
  const BoundaryToken t = r.take(Quantize::Beat, r.now + 100 * kMs); // a beat at 500 ms
  r.grid.bpm = 60.0;                                                  // beats now every second
  r.runUntil(10 * kSec);
  REQUIRE(r.takes.size() == 1);
  const auto armed = r.all<TakeArmed>();
  REQUIRE(armed.size() >= 2);
  CHECK(armed[1].boundary.videoNs % kSec == 0); // the first slip was computed from the 60 BPM grid
  CHECK(armed[1].boundary.videoNs > t.videoNs);
}

TEST_CASE("losing the clock while waiting degrades a beat take to now instead of stalling", "[core][director]") {
  Rig r(manual());
  r.prepMs = 1'200.0f;
  r.runUntil(100 * kMs);
  r.cue("p");
  r.take(Quantize::Bar, r.now + 100 * kMs); // boundary at 2 s; cue READY at 1.3 s: fires fine
  r.clockValid = false;
  r.runUntil(5 * kSec);
  REQUIRE(r.takes.size() == 1); // fired on its fixed boundary; losing the clock did not matter
  CHECK(r.takes[0].action.errorFrames == 0);

  // A cue that is late AND a lost clock: it must still take, as soon as READY.
  Rig r2(manual());
  r2.prepMs = 3'000.0f;
  r2.runUntil(100 * kMs);
  r2.cue("p");
  r2.take(Quantize::Bar, r2.now + 100 * kMs);
  r2.clockValid = false;
  r2.runUntil(8 * kSec);
  REQUIRE(r2.takes.size() == 1);
  CHECK(r2.statusCount("clock_lost") == 1);
  CHECK(r2.takes[0].atNs >= 3 * kSec);
}

TEST_CASE("a drop take waits for a predicted drop without touching the picture", "[core][director]") {
  Rig r(manual());
  r.grid.drop = 4 * kSec;
  r.runUntil(100 * kMs);
  r.cue("p");
  r.runUntil(600 * kMs);
  const BoundaryToken t = r.take(Quantize::Drop, r.now);
  CHECK(t.videoNs == 4 * kSec);
  r.runUntil(3 * kSec);
  CHECK(r.takes.empty());
  r.runUntil(4 * kSec + 3 * kFrame);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.errorFrames == 0);
}

TEST_CASE("beat events come once per beat with a rising index and the bar", "[core][director]") {
  Rig r(manual());
  r.runUntil(5 * kSec + 100 * kMs); // 120 BPM: a beat every 500 ms
  const auto beats = r.all<BeatEvent>();
  REQUIRE(beats.size() >= 9);
  REQUIRE(beats.size() <= 11);
  for (std::size_t i = 1; i < beats.size(); ++i) {
    CHECK(beats[i].beat == beats[i - 1].beat + 1);
    CHECK(beats[i].bar == beats[i].beat / 4);
  }
  CHECK(beats[0].bpm == Approx(120.0f));
}

// --- auto modes ------------------------------------------------------------------------------

TEST_CASE("beat mode takes every N bars on a downbeat with zero error, and requests the cue early enough",
          "[core][director][t05][t14]") {
  // The portable analogue of T14: 128 BPM, 8 bars, ten minutes of video time.
  DirectorConfig cfg;
  cfg.mode = AutoMode::Beat;
  cfg.intervalBars = 8;
  Rig r(cfg);
  r.grid.bpm = 128.0;
  r.prepMs = 180.0f;
  r.runUntil(600 * kSec);

  const std::int64_t bar = r.grid.period() * 4;
  REQUIRE(r.takes.size() >= 35);
  REQUIRE(r.takes.size() <= 42);
  for (std::size_t i = 0; i < r.takes.size(); ++i) {
    const auto& t = r.takes[i];
    CHECK(t.action.errorFrames == 0);
    CHECK(r.grid.isDownbeat(t.action.boundary.videoNs));
    CHECK(t.atNs <= t.action.boundary.videoNs);
    CHECK(t.action.boundary.videoNs < t.atNs + kFrame);
    if (i > 0) {
      const std::int64_t gap = t.action.boundary.videoNs - r.takes[i - 1].action.boundary.videoNs;
      CHECK(gap == 8 * bar); // every 8 bars exactly once the first take sets the grid
    }
  }
  CHECK(r.statusCount("slip") == 0);
  CHECK(r.statusCount("auto_late") == 0);

  // The cue was requested at least estimate + 2 frames before the boundary it targets.
  // The first has no measurement (500 ms assumed); the rest use the 180 ms measured.
  REQUIRE(r.prepareRequests.size() >= r.takes.size());
  for (std::size_t i = 0; i < r.takes.size(); ++i) {
    const float estimate = i == 0 ? 500.0f : 180.0f;
    const std::int64_t lead = static_cast<std::int64_t>(estimate * 1.0e6f) + 2 * kFrame;
    CHECK(r.takes[i].action.boundary.videoNs - r.prepareRequests[i].first >= lead);
  }
}

TEST_CASE("auto lookahead grows with the measured compile time", "[core][director][t05]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Beat;
  cfg.intervalBars = 4;
  Rig r(cfg);
  r.prepMs = 1'400.0f; // heavy but well under the interval
  r.runUntil(120 * kSec);
  REQUIRE(r.takes.size() >= 5);
  REQUIRE(r.prepareRequests.size() >= r.takes.size());
  for (std::size_t i = 1; i < r.takes.size(); ++i) { // after the first measurement
    // Take i was prepared by request i (each take consumes exactly one cue).
    CHECK(r.takes[i].action.boundary.videoNs - r.prepareRequests[i].first >= 1'400 * kMs + 2 * kFrame);
  }
  for (const auto& t : r.takes) {
    CHECK(t.action.errorFrames == 0);
  }
}

TEST_CASE("a never-measured heavy preset is exact on whatever boundary it reaches", "[core][director][t05]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Beat;
  cfg.intervalBars = 1;
  Rig r(cfg);
  r.prepMs = 1'800.0f; // more than the 500 ms assumed for an unknown preset, nearly a bar at 120 BPM
  r.runUntil(60 * kSec);
  REQUIRE(r.takes.size() >= 5);
  for (const auto& t : r.takes) {
    CHECK(t.action.errorFrames == 0);
    CHECK(r.grid.isDownbeat(t.action.boundary.videoNs));
    CHECK(t.atNs >= 0);
  }
}

TEST_CASE("timed mode intervals stay within the jitter and are deterministic for a seed", "[core][director]") {
  const auto run = [](std::uint64_t seed) {
    DirectorConfig cfg;
    cfg.mode = AutoMode::Timed;
    cfg.intervalSeconds = 10.0;
    cfg.jitterPct = 30;
    cfg.seed = seed;
    auto r = std::make_unique<Rig>(cfg);
    r->prepMs = 100.0f;
    r->runUntil(300 * kSec);
    return r;
  };
  const auto a = run(7);
  const auto b = run(7);
  const auto c = run(8);
  REQUIRE(a->takes.size() > 15);
  REQUIRE(a->takes.size() == b->takes.size());
  bool differs = false;
  for (std::size_t i = 0; i < a->takes.size(); ++i) {
    CHECK(a->takes[i].atNs == b->takes[i].atNs); // same seed, same schedule
    CHECK(a->takes[i].action.preset == b->takes[i].action.preset);
    if (i < c->takes.size() && a->takes[i].atNs != c->takes[i].atNs) {
      differs = true;
    }
    if (i > 0) {
      const double gap = static_cast<double>(a->takes[i].atNs - a->takes[i - 1].atNs) * 1.0e-9;
      CHECK(gap >= 7.0 - 0.1);
      CHECK(gap <= 13.0 + 0.1);
    }
  }
  CHECK(differs);
}

TEST_CASE("hybrid mode waits for the next downbeat after the timer", "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Hybrid;
  cfg.intervalSeconds = 7.3;
  cfg.jitterPct = 0;
  Rig r(cfg);
  r.prepMs = 150.0f;
  r.runUntil(120 * kSec);
  REQUIRE(r.takes.size() >= 10);
  for (const auto& t : r.takes) {
    CHECK(r.grid.isDownbeat(t.action.boundary.videoNs));
    CHECK(t.action.errorFrames == 0);
  }
}

TEST_CASE("beat mode with no clock falls back to the slow timer", "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Beat;
  cfg.intervalSeconds = 12.0;
  cfg.jitterPct = 0;
  Rig r(cfg);
  r.clockValid = false;
  r.runUntil(60 * kSec);
  REQUIRE(r.takes.size() >= 3);
  REQUIRE(r.takes.size() <= 5);
  CHECK(r.statusCount("slip") == 0);
}

TEST_CASE("manual mode never acts on its own", "[core][director]") {
  Rig r(manual());
  r.runUntil(300 * kSec);
  CHECK(r.takes.empty());
  CHECK(r.prepareRequests.empty());
}

TEST_CASE("auto waits while the operator has a cue pending and resumes after cancel", "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Timed;
  cfg.intervalSeconds = 5.0;
  cfg.jitterPct = 0;
  Rig r(cfg);
  r.runUntil(100 * kMs);
  r.cue("mine"); // READY soon, never taken
  r.runUntil(60 * kSec);
  CHECK(r.takes.empty()); // auto did not take or replace the operator's cue
  CHECK(r.d.cuePreset() == "mine");
  r.apply(Rig::cmd(Verb::Cancel));
  r.runUntil(r.now + 30 * kSec);
  CHECK(r.takes.size() >= 1);
}

TEST_CASE("energy mode cuts on a drop when a cue is READY, honours the cooldown and counts misses",
          "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Energy;
  cfg.intervalBars = 64; // keep the beat fallback out of the way
  cfg.energyCooldownBars = 2;
  Rig r(cfg);
  r.runUntil(3 * kSec); // a speculative cue is READY
  REQUIRE(r.d.cueState() == CueStateKind::Ready);

  r.d.onDrop(r.now);
  r.runUntil(r.now + 3 * kFrame);
  REQUIRE(r.takes.size() == 1);
  CHECK(r.takes[0].action.blendNs == 0); // a hard cut
  CHECK(r.takes[0].action.errorFrames == 0);
  const std::int64_t firstDropAt = r.takes[0].atNs;

  // A second drop inside the 2-bar cooldown (4 s at 120 BPM) is ignored even with a READY cue.
  r.runUntil(r.now + 1 * kSec);
  REQUIRE(r.d.cueState() == CueStateKind::Ready);
  r.d.onDrop(r.now);
  r.runUntil(r.now + 3 * kFrame);
  CHECK(r.takes.size() == 1);

  // After the cooldown a drop cuts again.
  r.runUntil(firstDropAt + 6 * kSec);
  REQUIRE(r.d.cueState() == CueStateKind::Ready);
  r.d.onDrop(r.now);
  r.runUntil(r.now + 3 * kFrame);
  CHECK(r.takes.size() == 2);

  // A drop while the cue is still preparing is a miss, and no frame is delayed.
  r.prepMs = 3'000.0f;
  r.runUntil(r.now + 6 * kSec); // the speculative cue for the next drop is now preparing
  r.runUntil(r.now + 3 * kFrame);
  if (r.d.cueState() == CueStateKind::Preparing) {
    const std::size_t takesBefore = r.takes.size();
    r.d.onDrop(r.now);
    CHECK(r.d.missedDrops() >= 1);
    CHECK(r.takes.size() == takesBefore);
  }
  CHECK(r.all<DropEvent>().size() >= 3);
}

TEST_CASE("an auto cue that fails is dropped and retried later without spinning", "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Timed;
  cfg.intervalSeconds = 5.0;
  cfg.jitterPct = 0;
  Rig r(cfg);
  r.failPrepare = true;
  r.runUntil(60 * kSec);
  CHECK(r.takes.empty());
  CHECK(r.prepareRequests.size() < 20); // retried at a backoff, not every frame
  CHECK(r.statusCount("auto_cue_failed") >= 1);
}

TEST_CASE("an empty library is reported and does not spin", "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Timed;
  cfg.intervalSeconds = 2.0;
  cfg.jitterPct = 0;
  Rig r(cfg);
  r.library.clear();
  r.runUntil(60 * kSec);
  CHECK(r.takes.empty());
  CHECK(r.statusCount("no_preset") >= 1);
  CHECK(r.statusCount("no_preset") < 30);
}

TEST_CASE("the whole schedule is deterministic: two runs give identical actions and events", "[core][director]") {
  const auto run = [] {
    DirectorConfig cfg;
    cfg.mode = AutoMode::Hybrid;
    cfg.intervalSeconds = 9.0;
    cfg.jitterPct = 25;
    cfg.seed = 99;
    auto r = std::make_unique<Rig>(cfg);
    r->prepMs = 220.0f;
    r->runUntil(200 * kSec);
    return r;
  };
  const auto a = run();
  const auto b = run();
  REQUIRE(a->events.size() == b->events.size());
  REQUIRE(a->actions.size() == b->actions.size());
  CHECK(a->takes.size() > 5);
  for (std::size_t i = 0; i < a->actions.size(); ++i) {
    CHECK(a->actions[i].kind == b->actions[i].kind);
    CHECK(a->actions[i].preset == b->actions[i].preset);
    CHECK(a->actions[i].boundary == b->actions[i].boundary);
    CHECK(a->actions[i].blendNs == b->actions[i].blendNs);
  }
  for (std::size_t i = 0; i < a->events.size(); ++i) {
    CHECK(a->events[i].payload.index() == b->events[i].payload.index());
    CHECK(a->events[i].origin == b->events[i].origin);
  }
}

TEST_CASE("snapshot carries the cue, the arm, the mode and the beat", "[core][director]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Beat;
  Rig r(cfg);
  r.runUntil(100 * kMs);
  r.apply(Rig::cmd(Verb::Cancel));
  r.cue("a-very-long-name-that-still-fits");
  const BoundaryToken t = r.take(Quantize::Bar, r.now + 100 * kMs);
  r.runUntil(600 * kMs);
  StripSnapshot s;
  r.d.fillSnapshot(s, r.view(), r.now);
  CHECK(s.armed);
  CHECK(s.armedBoundaryNs == t.videoNs);
  CHECK(s.cueState == CueStateKind::Armed);
  CHECK(std::string(s.cuePreset) == "a-very-long-name-that-still-fits");
  CHECK(s.mode == StripSnapshot::Mode::Beat);
  CHECK(s.bpm == Approx(120.0f));
  CHECK(s.beatPhase >= 0.0f);
  CHECK(s.beatPhase < 1.0f);

  r.set("auto_mode", "manual");
  r.runUntil(t.videoNs + 3 * kFrame);
  r.d.fillSnapshot(s, r.view(), r.now);
  CHECK_FALSE(s.armed);
  CHECK(std::string(s.livePreset) == "a-very-long-name-that-still-fits");
  CHECK(s.mode == StripSnapshot::Mode::Manual);
}

// --- through the real ControlBus -------------------------------------------------------------

TEST_CASE("TAKE ALL across four strips fires every strip on the one boundary, on the same frame",
          "[core][director][t13]") {
  Grid grid;
  grid.bpm = 128.0;
  std::int64_t now = 0;
  struct Strip {
    std::unique_ptr<StripDirector> d;
    std::vector<AppliedCommand> inbox;
    std::vector<DirectorAction> takes;
    std::vector<std::int64_t> takeAt;
    std::int64_t readyAt = -1;
  };
  std::vector<std::unique_ptr<Strip>> strips;
  const std::vector<StripId> ids{"s1", "s2", "s3", "s4"};
  ControlBus bus(
      [&](Quantize q, const StripId&) { return boundaryAtOrAfter(q, grid.viewAt(now), now + kFrame); },
      [&](const StripId& id, const AppliedCommand& a) {
        for (std::size_t i = 0; i < ids.size(); ++i) {
          if (ids[i] == id) {
            strips[i]->inbox.push_back(a);
          }
        }
      });
  for (std::size_t i = 0; i < ids.size(); ++i) {
    auto s = std::make_unique<Strip>();
    Strip* raw = s.get();
    const std::int64_t prep = 100 * kMs * static_cast<std::int64_t>(1 + i); // 100..400 ms
    s->d = std::make_unique<StripDirector>(
        ids[i], manual(),
        [raw, &now, prep](const DirectorAction& a) {
          if (a.kind == DirectorAction::Kind::PrepareCue) {
            raw->readyAt = now + prep;
          } else if (a.kind == DirectorAction::Kind::Take) {
            raw->takes.push_back(a);
            raw->takeAt.push_back(now);
          }
        },
        [](EventPayload, Origin) {},
        [](PickKind, const std::string&) { return std::optional<std::string>{"x"}; });
    strips.push_back(std::move(s));
    REQUIRE(bus.addStrip(StripInfo{ids[i], static_cast<std::uint32_t>(i + 1)}));
  }
  const auto stepAll = [&] {
    for (auto& s : strips) {
      for (const auto& a : s->inbox) {
        s->d->apply(a);
      }
      s->inbox.clear();
      if (s->readyAt >= 0 && now >= s->readyAt) {
        s->readyAt = -1;
        s->d->onCueReady(100.0f);
      }
      s->d->tick(DirectorFrame{now, grid.viewAt(now)});
    }
    now += kFrame;
  };
  for (int i = 0; i < 10; ++i) {
    stepAll();
  }
  for (const auto& id : ids) {
    Command c;
    c.target = TargetStrip{id};
    c.verb = Verb::CueNext;
    REQUIRE(bus.submit(c).outcome == Outcome::Accepted);
  }
  for (int i = 0; i < 60; ++i) {
    stepAll(); // every cue is READY
  }
  Command all;
  all.verb = Verb::TakeAll;
  all.args.quantize = Quantize::Bar;
  const Result res = bus.submit(all);
  REQUIRE(res.outcome == Outcome::Queued);
  REQUIRE(res.targets.size() == 4);
  while (now < res.boundary.videoNs + 5 * kFrame) {
    stepAll();
  }
  for (const auto& s : strips) {
    REQUIRE(s->takes.size() == 1);
    CHECK(s->takes[0].boundary == res.boundary); // one Vb, one token
    CHECK(s->takes[0].errorFrames == 0);
    CHECK(s->takeAt[0] == strips[0]->takeAt[0]); // the same video frame
  }
  CHECK(grid.isDownbeat(res.boundary.videoNs));
}

// --- contention ------------------------------------------------------------------------------

TEST_CASE("commands from many threads through the bus into one Director thread keep it consistent",
          "[core][director][contention]") {
  // The bus sink only enqueues (as the real adapter must); one Director thread drains and ticks.
  std::mutex inboxMutex;
  std::vector<AppliedCommand> inbox;
  ControlBus bus(
      [](Quantize q, const StripId&) -> std::optional<std::int64_t> {
        return q == Quantize::Now ? std::optional<std::int64_t>{0} : std::optional<std::int64_t>{1'000'000'000};
      },
      [&](const StripId&, const AppliedCommand& a) {
        const std::lock_guard lock(inboxMutex);
        inbox.push_back(a);
      });
  REQUIRE(bus.addStrip(StripInfo{"s", 1}));

  Grid grid;
  std::int64_t now = 0;
  std::size_t takeActions = 0;
  std::size_t fired = 0;
  std::int64_t readyAt = -1;
  StripDirector d(
      "s", DirectorConfig{}, // Hybrid auto is on as well: commands and auto compete
      [&](const DirectorAction& a) {
        if (a.kind == DirectorAction::Kind::PrepareCue) {
          readyAt = now + 50 * kMs;
        }
        takeActions += a.kind == DirectorAction::Kind::Take ? 1 : 0;
      },
      [&](EventPayload p, Origin) { fired += std::holds_alternative<TakeFired>(p) ? 1 : 0; },
      [](PickKind, const std::string&) { return std::optional<std::string>{"x"}; });

  std::atomic<bool> stop{false};
  std::vector<std::thread> producers;
  for (int t = 0; t < 4; ++t) {
    producers.emplace_back([&, t] {
      std::uint64_t seq = 0;
      std::uint32_t n = static_cast<std::uint32_t>(t) * 7919u + 1u;
      while (!stop.load(std::memory_order_relaxed)) {
        n = n * 1664525u + 1013904223u;
        Command c;
        c.target = TargetStrip{"s"};
        c.origin = static_cast<Origin>(t % 4);
        c.seq = ++seq;
        switch ((n >> 16) % 7) {
        case 0:
          c.verb = Verb::CueNext;
          break;
        case 1:
          c.verb = Verb::Take;
          break;
        case 2:
          c.verb = Verb::Cut;
          break;
        case 3:
          c.verb = Verb::Cancel;
          break;
        case 4:
          c.verb = Verb::Back;
          break;
        case 5:
          c.verb = Verb::Hold;
          c.args.toggle = Toggle::Toggle;
          break;
        default:
          c.verb = Verb::Blackout;
          c.args.toggle = Toggle::Toggle;
          break;
        }
        (void)bus.submit(c);
      }
    });
  }

  const auto runFrame = [&] {
    std::vector<AppliedCommand> mine;
    {
      const std::lock_guard lock(inboxMutex);
      mine.swap(inbox);
    }
    for (const auto& a : mine) {
      d.apply(a);
    }
    if (readyAt >= 0 && now >= readyAt) {
      readyAt = -1;
      d.onCueReady(50.0f);
    }
    d.tick(DirectorFrame{now, grid.viewAt(now)});
    // Invariants after every frame.
    REQUIRE(d.blackoutLevel() >= 0.0f);
    REQUIRE(d.blackoutLevel() <= 1.0f);
    if (d.armed()) {
      REQUIRE(d.cueState() != CueStateKind::Empty);
    }
    now += kFrame;
  };
  for (int frame = 0; frame < 4000; ++frame) {
    runFrame();
    if (frame % 64 == 0) {
      std::this_thread::yield();
    }
  }
  stop.store(true);
  for (auto& t : producers) {
    t.join();
  }
  // Whether a take fired so far depends on the scheduler: threads that never pause replace the cue on every frame, before
  // it is ready (seen on Linux). Once they are quiet, one cue and one take have to work.
  std::uint64_t seq = std::uint64_t{1} << 40;
  const auto submit = [&](Verb verb, std::optional<Toggle> toggle = {}) {
    Command c;
    c.target = TargetStrip{"s"};
    c.seq = ++seq;
    c.verb = verb;
    c.args.toggle = toggle;
    (void)bus.submit(c);
  };
  submit(Verb::Hold, Toggle::Off);
  submit(Verb::Cancel);
  submit(Verb::CueNext);
  for (int frame = 0; frame < 10; ++frame) {
    runFrame();
  }
  const std::size_t before = takeActions;
  submit(Verb::Take);
  for (int frame = 0; frame < 400; ++frame) {
    runFrame();
  }
  CHECK(takeActions > before);
  CHECK(takeActions == fired); // every Take action produced exactly one TakeFired
  CHECK(takeActions > 0);
}

TEST_CASE("shuffle writes the selection setting, and keeps weighted when it is already on", "[core][director][t38]") {
  Rig r; // starts sequential
  const auto shuffle = [&](std::optional<Toggle> value) {
    r.actions.clear();
    AppliedCommand c;
    c.verb = Verb::Shuffle;
    c.args.toggle = value;
    r.d.apply(c);
    return r.actions;
  };
  auto actions = shuffle(Toggle::On);
  REQUIRE(actions.size() == 1);
  CHECK(actions[0].kind == DirectorAction::Kind::ApplySetting);
  CHECK(actions[0].text == "selection");
  CHECK(actions[0].value == "shuffle");
  CHECK(shuffle(Toggle::On).empty()); // already on
  actions = shuffle(Toggle::Off);
  REQUIRE(actions.size() == 1);
  CHECK(actions[0].value == "sequential");
  r.d.setShuffling(true); // the properties dialog chose "weighted"
  CHECK(shuffle(Toggle::On).empty());
  CHECK(shuffle(std::nullopt).at(0).value == "sequential");
}

// --- T50: the cue in a saved collection ------------------------------------------------------

namespace {
/// What a collection keeps, through the text form of the kind.
SavedCue reload(const SavedCue& saved, AutoMode mode) {
  return {parseSavedCueKind(savedCueKindName(saved.kind), mode), saved.preset};
}
} // namespace

TEST_CASE("an operator's cue comes back after a restart and still waits for a take", "[core][director][t50]") {
  for (const AutoMode mode : {AutoMode::Manual, AutoMode::Timed, AutoMode::Energy}) {
    CAPTURE(autoModeName(mode));
    DirectorConfig cfg;
    cfg.mode = mode;
    cfg.intervalSeconds = 2.0;
    Rig before(cfg);
    before.d.setLivePreset("live");
    before.cue("p5");
    before.runUntil(kSec);
    const SavedCue saved = before.d.savedCue();
    REQUIRE(saved == SavedCue{SavedCue::Kind::Cue, "p5"});

    Rig after(cfg);
    after.now = 1000 * kSec; // OBS video time does not start at 0
    after.d.setLivePreset("live");
    after.d.restoreCue(reload(saved, mode), after.now);
    CHECK(after.d.cueState() == CueStateKind::Preparing);
    CHECK(after.d.savedCue() == saved); // saved again before it is READY
    after.runUntil(1000 * kSec + 10 * kSec);
    CHECK(after.d.cueState() == CueStateKind::Ready);
    CHECK(after.d.savedCue() == saved);
    CHECK(after.takes.empty()); // auto does not take it
    REQUIRE(after.prepareRequests.size() == 1); // the normal path, once
    CHECK(after.prepareRequests[0].second == "p5");
    for (const auto& state : after.all<CueState>()) {
      CHECK(state.elapsedMs < 1000); // counted from the restore, not from time 0
    }
    after.takeNow();
    after.runUntil(1000 * kSec + 11 * kSec);
    REQUIRE_FALSE(after.takes.empty());
    CHECK(after.takes[0].action.preset == "p5");
  }
}

TEST_CASE("auto's own cue comes back as auto's, and auto goes on", "[core][director][t50]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Energy;
  Rig before(cfg);
  before.d.setLivePreset("live");
  before.runUntil(kSec);
  const SavedCue saved = before.d.savedCue();
  REQUIRE(saved == SavedCue{SavedCue::Kind::Auto, "p1"});

  // "unset" is what a collection from before preset_cue_kind has: it must not stop auto either.
  for (const SavedCue::Kind kind : {SavedCue::Kind::Auto, SavedCue::Kind::None}) {
    cfg.mode = AutoMode::Timed;
    cfg.intervalSeconds = 2.0;
    Rig after(cfg);
    after.library = {"other"};
    after.d.setLivePreset("live");
    after.d.restoreCue(reload({kind, "p7"}, cfg.mode), 0);
    after.runUntil(5 * kSec);
    REQUIRE(after.takes.size() >= 2);
    CHECK(after.takes[0].action.preset == "p7");
    CHECK(after.takes[1].action.preset == "other");
  }
  CHECK(parseSavedCueKind("unset", AutoMode::Manual) == SavedCue::Kind::Cue);
}

TEST_CASE("the parked preset is saved as parked: Back finds it again and auto is not held up", "[core][director][t50]") {
  Rig before(manual());
  before.d.setLivePreset("live");
  CHECK(before.d.savedCue() == SavedCue{});
  before.cue("p2");
  before.runUntil(kSec);
  before.takeNow();
  before.runUntil(2 * kSec);
  const SavedCue saved = before.d.savedCue();
  REQUIRE(saved == SavedCue{SavedCue::Kind::Parked, "live"});

  Rig after(manual());
  after.d.setLivePreset("p2");
  after.d.restoreCue(reload(saved, AutoMode::Manual), 0);
  after.runUntil(kSec);
  CHECK(after.d.cueState() == CueStateKind::Empty);
  CHECK(after.prepareRequests.empty());
  CHECK(after.d.savedCue() == saved);
  after.apply(Rig::cmd(Verb::Back));
  CHECK(after.d.livePreset() == "live");
}

TEST_CASE("the snapshot says whether somebody asked for the cue", "[core][director]") {
  const auto byHand = [](const Rig& r) {
    StripSnapshot s;
    r.d.fillSnapshot(s, r.view(), r.now);
    return s.cueByHand;
  };
  Rig r(manual());
  CHECK_FALSE(byHand(r));
  for (const Origin origin : {Origin::Dock, Origin::Hotkey, Origin::Websocket, Origin::Osc, Origin::Auto}) {
    AppliedCommand cue = Rig::cmd(Verb::Cue);
    cue.args.text = "p1";
    cue.origin = origin;
    r.apply(cue);
    CHECK(byHand(r) == (origin != Origin::Auto)); // Auto: a follower's copy
  }
  r.cue("p2");
  CHECK(byHand(r));
  r.apply(Rig::cmd(Verb::Cancel));
  CHECK_FALSE(byHand(r));

  // After a restart: one that waited for its take still does.
  for (const SavedCue::Kind kind : {SavedCue::Kind::Cue, SavedCue::Kind::Auto}) {
    Rig after(manual());
    after.d.restoreCue({kind, "p3"}, 0);
    CHECK(byHand(after) == (kind == SavedCue::Kind::Cue));
  }
}

TEST_CASE("a restored cue never replaces one the operator already made, and a cancelled one is not saved",
          "[core][director][t50]") {
  Rig r(manual());
  r.cue("p3");
  r.d.restoreCue({SavedCue::Kind::Cue, "p4"}, 0);
  CHECK(r.d.cuePreset() == "p3");
  r.apply(Rig::cmd(Verb::Cancel));
  CHECK(r.d.savedCue() == SavedCue{});
}

// --- T40: the order of a take's events --------------------------------------------------------

TEST_CASE("a take publishes TakeFired, PresetChanged, CueState in that order whoever else reports",
          "[core][director][t40][contention]") {
  ControlBus bus([](Quantize, const StripId&) -> std::optional<std::int64_t> { return 0; },
                 [](const StripId&, const AppliedCommand&) {});
  std::vector<Event> got; // the subscriber runs under the bus lock
  bus.subscribe([&](const Event& e) { got.push_back(e); });
  std::atomic<bool> stop{false};
  std::vector<std::thread> others;
  for (int i = 0; i < 3; ++i) {
    others.emplace_back([&] {
      while (!stop) {
        bus.report(DropEvent{"other"});
        std::this_thread::yield();
      }
    });
  }
  constexpr std::size_t kTakes = 300;
  for (std::size_t i = 0; i < kTakes; ++i) {
    StripDirector d("strip", manual(), {}, [&](EventPayload p, Origin o) { bus.report(std::move(p), o); }, {});
    AppliedCommand cue = Rig::cmd(Verb::Cue, Origin::Hotkey);
    cue.args.text = "p";
    d.apply(cue);
    d.onCueReady(1.0f);
    d.apply(Rig::cmd(Verb::Cut, Origin::Hotkey));
    d.tick(DirectorFrame{kFrame, {}});
  }
  stop = true;
  for (auto& t : others) {
    t.join();
  }
  std::string order;
  std::uint64_t last = 0;
  for (const Event& e : got) {
    REQUIRE(e.seq > last);
    last = e.seq;
    if (std::holds_alternative<TakeFired>(e.payload)) {
      order += 'T';
    } else if (std::holds_alternative<PresetChanged>(e.payload)) {
      order += 'P';
    } else if (const auto* c = std::get_if<CueState>(&e.payload); c != nullptr && c->reason == "taken") {
      order += 'E';
    }
  }
  std::string want;
  for (std::size_t i = 0; i < kTakes; ++i) {
    want += "TPE";
  }
  CHECK(order == want);
}

TEST_CASE("a new filter replaces auto's own choice and leaves the operator's cue", "[core][director][filter]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Timed;
  cfg.intervalSeconds = 10.0;
  cfg.jitterPct = 0;
  const auto none = [](const std::string&) { return false; };

  SECTION("auto's cue goes, armed or not, and the next one is taken on time") {
    Rig r(cfg);
    r.runUntil(9'800 * kMs);
    REQUIRE(r.d.armed());
    REQUIRE(r.d.cuePreset() == "p1");
    r.library = {"calm"};
    r.d.filterChanged([](const std::string& p) { return p == "calm"; });
    CHECK_FALSE(r.d.armed());
    CHECK(r.d.cueState() == CueStateKind::Empty);
    r.runUntil(12 * kSec);
    REQUIRE(r.takes.size() == 1);
    CHECK(r.takes[0].action.preset == "calm");
  }
  SECTION("one that still matches stays as it is") {
    Rig r(cfg);
    r.runUntil(9'800 * kMs);
    r.d.filterChanged([](const std::string&) { return true; });
    CHECK(r.d.armed());
    CHECK(r.d.cuePreset() == "p1");
  }
  SECTION("a cue by hand stays") {
    Rig r(cfg);
    r.runUntil(100 * kMs);
    r.cue("mine");
    r.runUntil(1 * kSec);
    r.d.filterChanged(none);
    CHECK(r.d.cuePreset() == "mine");
  }
  SECTION("so does auto's cue once somebody has asked to take it") {
    cfg.mode = AutoMode::Energy; // keeps one ready
    Rig r(cfg);
    r.runUntil(1 * kSec);
    REQUIRE(r.d.cueState() == CueStateKind::Ready);
    r.take(Quantize::Bar, r.now + 1 * kSec);
    r.d.filterChanged(none);
    CHECK(r.d.armed());
    r.runUntil(4'500 * kMs); // the next bar is at 4 s
    CHECK(r.takes.size() == 1);
  }
}

TEST_CASE("auto says once that nothing matches, and picks as soon as something does", "[core][director][filter]") {
  DirectorConfig cfg;
  cfg.mode = AutoMode::Timed;
  cfg.intervalSeconds = 5.0;
  cfg.jitterPct = 0;
  Rig r(cfg);
  r.library.clear();
  r.runUntil(60 * kSec);
  CHECK(r.takes.empty());
  CHECK(r.statusCount("no_preset") == 1);
  r.library = {"p"};
  r.d.filterChanged([](const std::string&) { return true; });
  r.runUntil(62 * kSec);
  CHECK(r.takes.size() == 1);
}
