// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AdapterLogic.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

#include "milkdobs/core/HotkeyMap.h"

namespace milkdobs::obs {

std::size_t pullPcm(const core::AudioRing& ring, PcmCursor& cursor, std::int64_t audioEndNs, float* out,
                    std::size_t maxFrames, std::size_t firstFeedFrames, PcmCounters& counters,
                    std::uint32_t feed) noexcept {
  using Status = core::AudioRing::MapStatus;
  const bool renderedAllAlong = (feed & DeckFeed::kRendering) != 0 && feed == cursor.feed;
  cursor.feed = feed;
  const core::AudioRing::TimeMapping mapping = ring.frameAtTime(audioEndNs);
  if (mapping.status == Status::NoData || mapping.status == Status::Discontinuous) {
    ++counters.noData;
    cursor.nextFrame = -1;
    return 0;
  }
  const auto written = static_cast<std::int64_t>(ring.samplePosition());
  if (mapping.status == Status::Late) {
    ++counters.late;
    std::int64_t newestNs = 0;
    if (written > 0 && ring.timeAtFrame(static_cast<std::uint64_t>(written - 1), newestNs)) {
      counters.lateByNs = audioEndNs - newestNs;
    }
  }
  const std::int64_t end = std::min(static_cast<std::int64_t>(mapping.frame), written);
  if (maxFrames == 0 || end <= 0) {
    return 0;
  }
  std::int64_t from = cursor.nextFrame;
  if (from < 0 || from > end) {
    // First call, or the stream jumped backwards past our cursor: start a short way before the end.
    from = end - static_cast<std::int64_t>(std::min(firstFeedFrames, maxFrames));
  }
  const auto maxSpan = static_cast<std::int64_t>(maxFrames);
  if (end - from > maxSpan) {
    counters.skippedFrames += renderedAllAlong ? static_cast<std::uint64_t>(end - from - maxSpan) : 0U;
    from = end - maxSpan;
  }
  from = std::max<std::int64_t>(from, 0);
  const auto frames = static_cast<std::size_t>(end - from);
  if (frames > 0) {
    ring.copyRange(out, from, frames);
  }
  cursor.nextFrame = end;
  return frames;
}

float liveWeight(const ComposeState& state, std::int64_t v) noexcept {
  if (state.from < 0) {
    return 1.0F;
  }
  if (v < state.blendStartNs) {
    return 0.0F;
  }
  if (state.blendDurationNs <= 0) {
    return 1.0F;
  }
  const double t = static_cast<double>(v - state.blendStartNs) / static_cast<double>(state.blendDurationNs);
  return t >= 1.0 ? 1.0F : static_cast<float>(t);
}

bool takeStarted(const ComposeState& state, std::int64_t v) noexcept {
  return state.from < 0 || v >= state.blendStartNs;
}

bool blending(const ComposeState& state, std::int64_t v) noexcept {
  return state.from >= 0 && v < state.blendStartNs + std::max<std::int64_t>(state.blendDurationNs, 0);
}

std::string presetsFolderFrom(std::string_view text) {
  if (text.starts_with("\xEF\xBB\xBF")) { // Inno Setup's UTF-8 has a mark
    text.remove_prefix(3);
  }
  text = text.substr(0, text.find_first_of("\r\n"));
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
    text.remove_suffix(1);
  }
  std::string folder(text);
  std::replace(folder.begin(), folder.end(), '\\', '/');
  return folder;
}

core::PresetFilter filterFrom(const core::Settings& s) {
  return {s.text("filter_text"),
          core::parseLibraryTab(s.text("filter_show")).value_or(core::LibraryTab::All),
          s.text("tag_filter")};
}

core::DirectorConfig directorConfigFrom(const core::Settings& s, std::int64_t frameNs, std::uint64_t seed) {
  core::DirectorConfig c;
  c.mode = core::parseAutoMode(s.text("auto_mode")).value_or(c.mode);
  c.intervalBars = static_cast<std::uint32_t>(s.integer("interval_bars"));
  c.intervalSeconds = s.number("interval_seconds");
  c.jitterPct = static_cast<std::uint32_t>(s.integer("jitter_pct"));
  c.quantize = core::parseQuantize(s.text("quantize")).value_or(c.quantize);
  c.shuffling = s.text("selection") != "sequential";
  c.takeBlend = s.text("take_style") == "blend";
  c.blendBeats = s.number("blend_beats");
  c.blendSeconds = s.number("blend_seconds");
  c.curve = core::parseTransition(s.text("blend_curve")).value_or(core::TransitionKind::Crossfade);
  c.burnContinuity = s.boolean("burn_continuity");
  c.planner.frameNs = frameNs > 0 ? frameNs : c.planner.frameNs;
  c.seed = seed;
  return c;
}

bool needsNewDecks(const core::Settings& before, const core::Settings& after) {
  return before.text("size_mode") != after.text("size_mode") || before.integer("width") != after.integer("width") ||
         before.integer("height") != after.integer("height") ||
         before.integer("delivery_slack_frames") != after.integer("delivery_slack_frames") ||
         before.text("delivery_path") != after.text("delivery_path");
}

core::VisualControls visualControlsFrom(const core::Settings& s) {
  const auto number = [&](const char* key) { return static_cast<float>(s.number(key)); };
  core::VisualControls v;
  v.hueDegrees = number("look_hue");
  v.saturation = number("look_sat");
  v.brightness = number("look_bright");
  v.speed = number("look_speed");
  v.zoom = number("look_zoom");
  v.rotation = number("look_rotation");
  v.trails = number("look_trails");
  v.pixelate = number("look_pixelate");
  v.glow = number("look_glow");
  v.blur = number("look_blur");
  v.rgbSplit = number("look_rgbsplit");
  const std::string& mirror = s.text("look_mirror");
  v.mirror = mirror == "left_right"   ? core::MirrorMode::LeftRight
             : mirror == "top_bottom" ? core::MirrorMode::TopBottom
             : mirror == "quad"       ? core::MirrorMode::Quad
                                      : core::MirrorMode::Off;
  v.kaleidoscopeSegments = static_cast<int>(s.integer("look_kaleido"));
  return v;
}

bool LookState::advance(const core::VisualControls& target, float dtSeconds) noexcept {
  if (!primed_) {
    smoothed_ = target;
    primed_ = true;
  } else {
    smoothed_ = core::smoothVisualControls(smoothed_, target, dtSeconds);
  }
  constexpr float kPi = std::numbers::pi_v<float>;
  const float dt = std::clamp(dtSeconds, 0.0F, 0.25F);
  if (smoothed_.rotation != 0.0F) {
    angle_ = std::remainder(angle_ + smoothed_.rotation * kPi * dt, 2.0F * kPi); // half a turn a second at full
  } else if (angle_ != 0.0F) {
    angle_ -= angle_ * std::min(1.0F, dt / 0.3F); // back upright by the short way
    if (std::abs(angle_) < 1.0e-3F) {
      angle_ = 0.0F;
    }
  }
  active_ = !core::postEffectsNeutral(smoothed_) || angle_ != 0.0F;
  return active_;
}

LookTargets lookTargetsFor(const core::VisualControls& target, const LookTargets& have) noexcept {
  return {have.base || !core::postEffectsNeutral(target), have.glow || target.glow > 0.0F,
          have.trails || target.trails > 0.0F};
}

std::vector<std::string> projectMCandidates(std::string_view moduleDir, std::string_view overridePath) {
  if (!overridePath.empty()) {
    return {std::string(overridePath)};
  }
  std::string dir(moduleDir);
  while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) {
    dir.pop_back();
  }
  if (dir.empty()) {
    return {};
  }
  const std::string file(kProjectMLibraryName);
#ifdef __APPLE__
  return {dir + "/../Frameworks/" + file, dir + "/milkdobs/" + file, dir + "/" + file};
#else
  return {dir + "/milkdobs/" + file, dir + "/" + file};
#endif
}

SampleRing::Summary summarizeValues(std::vector<std::uint32_t> values) {
  SampleRing::Summary s;
  s.n = values.size();
  if (values.empty()) {
    return s;
  }
  std::sort(values.begin(), values.end());
  const auto rank = [&](double p) {
    const auto index = static_cast<std::size_t>(p * static_cast<double>(values.size() - 1) + 0.5);
    return values[std::min(index, values.size() - 1)];
  };
  s.p50 = rank(0.50);
  s.p99 = rank(0.99);
  s.max = values.back();
  return s;
}

SampleRing::Summary SampleRing::summarize() const {
  const std::uint64_t n = count();
  const std::size_t take = static_cast<std::size_t>(std::min<std::uint64_t>(n, kCapacity));
  std::vector<std::uint32_t> values;
  values.reserve(take);
  for (std::size_t i = 0; i < take; ++i) {
    values.push_back(samples_[i].load(std::memory_order_relaxed));
  }
  return summarizeValues(std::move(values));
}

namespace {

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
    s.remove_prefix(1);
  }
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
    s.remove_suffix(1);
  }
  return s;
}

/// Splits off the first whitespace-separated word.
std::string_view nextWord(std::string_view& rest) {
  rest = trim(rest);
  std::size_t i = 0;
  while (i < rest.size() && rest[i] != ' ' && rest[i] != '\t') {
    ++i;
  }
  const std::string_view word = rest.substr(0, i);
  rest = trim(rest.substr(i));
  return word;
}

bool parseInt(std::string_view word, std::int64_t& out, std::int64_t min, std::int64_t max) {
  std::int64_t value = 0;
  const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), value);
  if (ec != std::errc{} || end != word.data() + word.size() || value < min || value > max) {
    return false;
  }
  out = value;
  return true;
}

} // namespace

ParsedScript parseScript(std::string_view text) {
  ParsedScript result;
  int lineNumber = 0;
  while (!text.empty()) {
    const std::size_t eol = text.find('\n');
    std::string_view line = trim(text.substr(0, eol));
    text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
    ++lineNumber;
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const auto fail = [&](const char* why) {
      result.errors.push_back("line " + std::to_string(lineNumber) + ": " + why);
    };
    std::string_view rest = line;
    const std::string_view word = nextWord(rest);
    ScriptStep step;
    step.line = lineNumber;
    constexpr std::int64_t kMaxMs = 24LL * 3600 * 1000;
    if (word == "wait" || word == "wait_live") {
      step.kind = word == "wait" ? ScriptStep::Kind::Wait : ScriptStep::Kind::WaitLive;
      if (!parseInt(nextWord(rest), step.a, 0, kMaxMs) || !rest.empty()) {
        fail("expected: wait <ms>");
        continue;
      }
    } else if (word == "hotkey") {
      step.kind = ScriptStep::Kind::Hotkey;
      if (!core::parseHotkey(rest)) {
        fail("expected: hotkey <a MilkDOBS hotkey name>");
        continue;
      }
      step.text = std::string(rest);
    } else if (word == "audio") {
      step.kind = ScriptStep::Kind::Audio;
      step.verb = std::string(nextWord(rest));
      const auto bar = rest.find('|');
      const bool two = bar != std::string_view::npos && bar > 0 && bar + 1 < rest.size();
      if (rest.empty() || (step.verb != "remove" && step.verb != "rename" && step.verb != "create" && step.verb != "mute") ||
          (step.verb != "remove" && !two) ||
          (step.verb == "mute" && rest.substr(bar + 1) != "on" && rest.substr(bar + 1) != "off")) {
        fail("expected: audio remove <name> | rename <old>|<new> | create <name>|<file> | mute <name>|on or off");
        continue;
      }
      step.text = std::string(rest);
    } else if (word == "cmd" || word == "cmdat") {
      step.kind = ScriptStep::Kind::Command;
      if (word == "cmdat" && !parseInt(nextWord(rest), step.b, 1, 1000)) {
        fail("expected: cmdat <position> <verb> [text]");
        continue;
      }
      step.verb = std::string(nextWord(rest));
      step.text = std::string(rest);
      if (step.verb.empty()) {
        fail("expected: cmd <verb> [text]");
        continue;
      }
    } else if (word == "storm") {
      step.kind = ScriptStep::Kind::Storm;
      if (!parseInt(nextWord(rest), step.a, 1, 100000) || !parseInt(nextWord(rest), step.b, 1, kMaxMs)) {
        fail("expected: storm <count> <interval ms> [cut|blend]");
        continue;
      }
      step.text = std::string(nextWord(rest));
      if ((!step.text.empty() && step.text != "cut" && step.text != "blend" && step.text != "alternate") ||
          !rest.empty()) {
        fail("expected: storm <count> <interval ms> [cut|blend|alternate]");
        continue;
      }
    } else if (word == "churn") {
      step.kind = ScriptStep::Kind::Churn;
      if (!parseInt(nextWord(rest), step.a, 1, 100000) || !parseInt(nextWord(rest), step.b, 0, kMaxMs) || !rest.empty()) {
        fail("expected: churn <count> <lifetime ms>");
        continue;
      }
    } else if (word == "settings") {
      step.kind = ScriptStep::Kind::Settings;
      step.text = std::string(rest); // a free label for the log lines
    } else if (word == "duplicate") {
      step.kind = ScriptStep::Kind::Duplicate;
      if (!parseInt(nextWord(rest), step.a, 1, 1000) || (rest != "copy" && rest != "ref")) {
        fail("expected: duplicate <position> copy|ref");
        continue;
      }
      step.text = std::string(rest);
    } else if (word == "resources") {
      step.kind = ScriptStep::Kind::Resources;
      step.text = std::string(rest);
    } else if (word == "collection") {
      step.kind = ScriptStep::Kind::Collection;
      step.text = std::string(rest);
      if (step.text.empty()) {
        fail("expected: collection <name>");
        continue;
      }
    } else if (word == "dock") {
      step.kind = ScriptStep::Kind::Dock;
      step.verb = std::string(nextWord(rest));
      step.text = std::string(rest);
      const bool bare = step.verb == "show" || step.verb == "hide";
      const bool named = step.verb == "shot" || step.verb == "press" || step.verb == "set" || step.verb == "rows";
      const bool watch = step.verb == "watch" && (step.text == "on" || step.text == "off");
      if ((!bare && !named && !watch) || step.text.empty() != bare) {
        fail("expected: dock show | hide | shot <name> | press <control> | set <control> <0-1> | rows <label> | watch on|off");
        continue;
      }
    } else if (word == "scene") {
      step.kind = ScriptStep::Kind::Scene;
      step.verb = std::string(nextWord(rest));
      step.text = std::string(rest);
      const auto parts = [&] { // "a|b|c": how many non-empty parts, 0 when one is empty
        std::size_t count = 0;
        std::string_view left = rest;
        while (true) {
          const auto bar = left.find('|');
          if (left.substr(0, bar).empty()) {
            return std::size_t{0};
          }
          ++count;
          if (bar == std::string_view::npos) {
            return count;
          }
          left.remove_prefix(bar + 1);
        }
      }();
      const auto& v = step.verb;
      const bool one = (v == "new" || v == "program" || v == "preview") && parts == 1;
      const bool two = (v == "add" || v == "remove" || v == "hide" || v == "show" || v == "source") && parts == 2;
      const bool group = v == "group" && parts == 3;
      const bool studio = v == "studio" && (step.text == "on" || step.text == "off");
      if (!one && !two && !group && !studio) {
        fail("expected: scene new|program|preview <scene> | add|remove|hide|show <scene>|<item> | source <scene>|<name> | "
             "group <scene>|<item>|<group> | studio on|off");
        continue;
      }
    } else if (word == "obsstats") {
      step.kind = ScriptStep::Kind::ObsStats;
      step.text = std::string(rest); // a free label for the log line
    } else if (word == "record") {
      step.kind = ScriptStep::Kind::Record;
      step.text = std::string(nextWord(rest));
      if ((step.text != "start" && step.text != "stop") || !rest.empty()) {
        fail("expected: record start|stop");
        continue;
      }
    } else if (word == "stats" || word == "screenshot" || word == "quit") {
      step.kind = word == "stats"        ? ScriptStep::Kind::Stats
                  : word == "screenshot" ? ScriptStep::Kind::Screenshot
                                         : ScriptStep::Kind::Quit;
      if (word == "screenshot" && rest == "program") {
        step.text = rest;
      } else if (!rest.empty()) {
        fail("this command takes no arguments");
        continue;
      }
    } else {
      fail("unknown command");
      continue;
    }
    result.steps.push_back(std::move(step));
  }
  return result;
}

SlowCue parseSlowCue(std::string_view value) {
  SlowCue out;
  const auto colon = value.rfind(':');
  if (colon != std::string_view::npos && colon > 0 && parseInt(value.substr(colon + 1), out.ms, 1, 60'000)) {
    out.preset = std::string(value.substr(0, colon));
  } else {
    out.ms = 0;
  }
  return out;
}

std::string_view statusName(SourceStatus status) noexcept {
  switch (status) {
  case SourceStatus::Starting:
    return "Starting";
  case SourceStatus::Ok:
    return "Ok";
  case SourceStatus::NoProjectM:
    return "NoProjectM";
  case SourceStatus::GlUnavailable:
    return "GLUnavailable";
  case SourceStatus::AudioSourceMissing:
    return "AudioSourceMissing";
  case SourceStatus::PresetFailed:
    return "PresetFailed";
  case SourceStatus::NoPresets:
    return "NoPresets";
  case SourceStatus::InteropFallback:
    return "InteropFallback";
  }
  return "Unknown";
}

bool statusBlocksPicture(SourceStatus status) noexcept {
  switch (status) {
  case SourceStatus::Starting:
  case SourceStatus::NoProjectM:
  case SourceStatus::GlUnavailable:
  case SourceStatus::NoPresets:
    return true;
  case SourceStatus::Ok:
  case SourceStatus::AudioSourceMissing: // the visuals continue with silence (docs/08)
  case SourceStatus::PresetFailed:       // the last good frame stays (docs/02)
  case SourceStatus::InteropFallback:    // the same picture, read back
    return false;
  }
  return true;
}

} // namespace milkdobs::obs
