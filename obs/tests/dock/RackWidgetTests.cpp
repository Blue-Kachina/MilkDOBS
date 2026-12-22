// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The controller dock's widgets over a ControlBus of their own (docs/06). Nothing is shown on screen
// (WA_DontShowOnScreen) and no input event is made: controls are pressed through the test hook's own functions.
// Images of the rack are written to MILKDOBS_SHOT_DIR.

#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyleFactory>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include "dock/RackRowWidget.h"
#include "dock/RackWidget.h"
#include "milkdobs/core/ControlBus.h"

using namespace milkdobs;
using obs::AudioChoice;
using obs::RackWidget;
using obs::RowSettings;

namespace {

class FakePicture final : public QLabel {
public:
  FakePicture(QWidget* parent, int& alive, int fps) : QLabel(QStringLiteral("%1 fps").arg(fps), parent), alive_(alive) {
    setAlignment(Qt::AlignCenter);
    ++alive_;
  }
  ~FakePicture() override { --alive_; }

private:
  int& alive_;
};

class FakeHost final : public obs::DockHost {
public:
  struct Strip {
    core::StripSnapshot snapshot;
    bool failed = false;
    std::string statusText;
  };
  struct Sent {
    core::StripId id;
    core::AppliedCommand command;
  };

  FakeHost()
      : bus([this](core::Quantize, const core::StripId&) -> std::optional<std::int64_t> { return now + 500'000'000; },
            [this](const core::StripId& id, const core::AppliedCommand& command) { sent.push_back({id, command}); }) {
    QFile file(QStringLiteral(MILKDOBS_LOCALE_FILE));
    REQUIRE(file.open(QIODevice::ReadOnly));
    for (const QByteArray& raw : file.readAll().split('\n')) {
      const QString line = QString::fromUtf8(raw).trimmed();
      const auto at = line.indexOf(QLatin1Char('='));
      if (at > 0) {
        QString value = line.mid(at + 1);
        if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"'))) {
          value = value.mid(1, value.size() - 2);
        }
        locale[line.left(at)] = value;
      }
    }
  }

  core::StripId add(const std::string& name, std::uint32_t position, bool program = true) {
    const core::StripId id = "uuid-" + std::to_string(position);
    core::StripInfo info;
    info.id = id;
    info.position = position;
    REQUIRE(bus.addStrip(info));
    bus.setOnProgram(id, program);
    Strip strip;
    core::copySnapshotText(strip.snapshot.name, name);
    core::copySnapshotText(strip.snapshot.livePreset, "Fractal Sea");
    strip.snapshot.tally = program ? core::StripSnapshot::Tally::Program : core::StripSnapshot::Tally::Preview;
    strip.snapshot.audioLevel = 0.2F;
    strips_[id] = strip;
    return id;
  }
  void remove(const core::StripId& id) {
    bus.removeStrip(id);
    strips_.erase(id);
  }
  Strip& strip(const core::StripId& id) { return strips_.at(id); }
  core::StripInfo info(const core::StripId& id) const {
    for (const auto& s : bus.strips()) {
      if (s.id == id) {
        return s;
      }
    }
    FAIL("no such strip");
    return {};
  }
  /// What was delivered since the last call, as "<strip position>:<verb>".
  std::vector<std::string> took() {
    std::vector<std::string> out;
    for (const auto& s : sent) {
      out.push_back(s.id.substr(5) + ":" + std::string(core::verbName(s.command.verb)));
    }
    sent.clear();
    return out;
  }

  [[nodiscard]] QString text(const char* key) const override {
    const auto it = locale.find(QString::fromUtf8(key));
    if (it == locale.end()) {
      missing.insert(key);
      return QString::fromUtf8(key);
    }
    return it->second;
  }
  [[nodiscard]] std::int64_t nowNs() const override { return now; }
  [[nodiscard]] std::vector<core::RackStrip> strips(bool) override {
    std::vector<core::RackStrip> out;
    for (const auto& info : bus.strips()) {
      const Strip& s = strips_.at(info.id);
      core::RackStrip strip;
      strip.info = info;
      strip.snapshot = s.snapshot;
      strip.snapshot.position = info.position;
      strip.failed = s.failed;
      strip.statusText = s.statusText;
      out.push_back(strip);
    }
    return out;
  }
  [[nodiscard]] core::MasterState master() override { return bus.master(); }
  [[nodiscard]] core::ClockView leaderClock(std::int64_t) override { return clock; }
  core::Result submit(const core::Command& command) override {
    submitted.push_back(command);
    return bus.submit(command);
  }
  [[nodiscard]] std::vector<AudioChoice> audioInputs() override {
    return {{"none", "None"}, {"mix:1", "Mix track 1"}, {"mic", "Music [ASIO]"}};
  }
  [[nodiscard]] RowSettings settingsOf(const core::StripId&) override { return {"mic", 8, 30.0}; }
  void nameAudioInput(const core::StripId& id, const std::string& name) override { named = id + "=" + name; }
  [[nodiscard]] QWidget* createDisplay(QWidget* parent, const std::string&, int fps) override {
    if (!pictures) {
      return nullptr;
    }
    ++displaysMade;
    lastFps = fps;
    return new FakePicture(parent, displaysAlive, fps);
  }
  void focusLibrary() override { ++libraryFocus; }

  std::int64_t now = 100'000'000'000;
  core::ControlBus bus;
  core::ClockView clock;
  std::map<QString, QString> locale;
  mutable std::set<std::string> missing;
  std::vector<core::Command> submitted;
  std::vector<Sent> sent;
  std::string named;
  bool pictures = true;
  int displaysMade = 0;
  int displaysAlive = 0;
  int lastFps = 0;
  int libraryFocus = 0;

private:
  std::map<core::StripId, Strip> strips_;
};

void settle(RackWidget& rack) {
  for (int i = 0; i < 2; ++i) {
    rack.refresh();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QApplication::processEvents();
  }
}

/// Lays the rack out as it would be on screen, without a window.
void open(RackWidget& rack, int width = 400, int height = 900) {
  rack.setAttribute(Qt::WA_DontShowOnScreen);
  rack.resize(width, height);
  rack.show();
  settle(rack);
}

QPushButton* button(RackWidget& rack, const char* name) {
  auto* found = rack.findChild<QPushButton*>(QString::fromUtf8(name));
  REQUIRE(found != nullptr);
  return found;
}

bool shot(RackWidget& rack, const char* name) {
  return rack.grab().save(QStringLiteral(MILKDOBS_SHOT_DIR "/%1.png").arg(QString::fromUtf8(name)));
}

QString allText(RackWidget& rack) {
  QString out;
  for (const auto* label : rack.findChildren<QLabel*>()) {
    if (!label->isHidden()) {
      out += label->text() + QLatin1Char('\n');
    }
  }
  return out;
}

} // namespace

TEST_CASE("Every control of the rack is named, 28 px and themed, and every string is in the locale", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2);
  host.strip(first).snapshot.cueState = core::CueStateKind::Ready;
  core::copySnapshotText(host.strip(first).snapshot.cuePreset, "Grid Pulse");
  RackWidget rack(host);
  open(rack, 400, 900);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);

  int controls = 0;
  for (auto* widget : rack.findChildren<QWidget*>()) {
    const bool control =
        qobject_cast<QPushButton*>(widget) != nullptr || qobject_cast<QComboBox*>(widget) != nullptr ||
        qobject_cast<QSpinBox*>(widget) != nullptr ||
        (qobject_cast<QAbstractSlider*>(widget) != nullptr && qobject_cast<QScrollBar*>(widget) == nullptr);
    if (!control || !widget->isVisibleTo(&rack)) {
      continue;
    }
    ++controls;
    INFO(widget->objectName().toStdString() << " " << widget->width() << "x" << widget->height());
    CHECK_FALSE(widget->objectName().isEmpty());
    CHECK_FALSE(widget->accessibleName().isEmpty());
    CHECK(widget->height() >= obs::kMinTarget);
    CHECK(widget->width() >= obs::kMinTarget);
    CHECK((widget->focusPolicy() & Qt::TabFocus) != 0); // reachable with the keyboard
  }
  CHECK(controls > 40);

  // Fixed colours: only the tally's red and green and the amber of a failed source.
  for (const auto* widget : rack.findChildren<QWidget*>()) {
    QString sheet = widget->styleSheet();
    for (const char* allowed : {"#c62828", "#2e7d32", "#ffa000", "color: white"}) {
      sheet.remove(QString::fromUtf8(allowed));
    }
    INFO(widget->styleSheet().toStdString());
    CHECK_FALSE(sheet.contains(QRegularExpression(QStringLiteral("#[0-9A-Fa-f]{3}"))));
    CHECK_FALSE(sheet.contains(QStringLiteral("rgb")));
  }
  // The dock fits the width docs/06 gives it: nothing needs more than 400 px.
  CHECK(rack.minimumSizeHint().width() <= 400);
  CHECK(rack.width() == 400);
  for (const auto& key : host.missing) {
    INFO("missing from en-US.ini: " << key);
    CHECK(key.empty());
  }
  CHECK(shot(rack, "rack-open-row"));
}

TEST_CASE("Row and master controls send the commands of docs/06", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const auto second = host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);

  REQUIRE(rack.press("strip1.next"));
  CHECK(host.took() == std::vector<std::string>{"1:cue_next", "1:take"});
  REQUIRE(rack.press("master.next"));
  CHECK(host.took() == std::vector<std::string>{"1:cue_next", "2:cue_next", "1:take", "2:take"});
  CHECK(host.submitted.back().origin == core::Origin::Dock);

  REQUIRE(rack.press("strip2.hold"));
  settle(rack);
  CHECK(host.info(second).hold);
  CHECK(button(rack, "strip2.hold")->isChecked());
  CHECK(button(rack, "master.hold")->text() == QStringLiteral("Hold 1/2"));
  CHECK_FALSE(button(rack, "master.hold")->isChecked());
  REQUIRE(rack.press("master.hold")); // any strip off: all on
  settle(rack);
  CHECK(button(rack, "master.hold")->text() == QStringLiteral("Hold 2/2"));
  CHECK(button(rack, "master.hold")->isChecked());
  host.took();

  REQUIRE(rack.press("master.quantize.beat"));
  settle(rack);
  CHECK(host.took() == std::vector<std::string>{"1:set", "2:set"});
  REQUIRE(rack.press("master.panic"));
  CHECK(host.took() == std::vector<std::string>{"1:panic", "2:panic"});
  REQUIRE(rack.press("master.reach.program"));
  settle(rack);
  CHECK(host.bus.master().reach == core::MasterReach::Program);

  // TAKE and CUT are dead while nothing is cued (and hidden until More).
  CHECK_FALSE(rack.press("strip1.take"));
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK_FALSE(button(rack, "strip1.take")->isEnabled());
  host.strip(first).snapshot.cueState = core::CueStateKind::Ready;
  settle(rack);
  host.took();
  REQUIRE(rack.press("strip1.take"));
  REQUIRE(rack.press("strip1.cut"));
  CHECK(host.took() == std::vector<std::string>{"1:take", "1:cut"});
}

TEST_CASE("One row is open at a time", "[dock]") {
  FakeHost host;
  host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(button(rack, "strip1.back")->isVisibleTo(&rack));
  CHECK_FALSE(button(rack, "strip2.back")->isVisibleTo(&rack));
  REQUIRE(rack.press("strip2.more"));
  settle(rack);
  CHECK_FALSE(button(rack, "strip1.back")->isVisibleTo(&rack));
  CHECK(button(rack, "strip2.back")->isVisibleTo(&rack));
  REQUIRE(rack.press("strip2.more"));
  settle(rack);
  CHECK_FALSE(button(rack, "strip2.back")->isVisibleTo(&rack));
}

TEST_CASE("The open row's controls send their settings", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const auto second = host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);

  auto last = [&](const core::StripId& id) {
    core::AppliedCommand out;
    for (const auto& s : host.sent) {
      if (s.id == id) {
        out = s.command;
      }
    }
    return out;
  };

  REQUIRE(rack.set("strip1.fade", 0.5));
  rack.refresh(); // a moved fader sends on the next tick
  CHECK(last(first).args.text == "fade");
  CHECK(last(first).args.number == 0.5);
  REQUIRE(rack.set("strip1.macro3", 0.75));
  rack.refresh();
  CHECK(last(first).args.text == "macro_3");
  CHECK(last(first).args.number == 0.75);

  REQUIRE(rack.set("strip1.side", 1));
  settle(rack);
  CHECK(host.info(first).group == core::CrossfadeGroup::A);
  REQUIRE(rack.set("strip1.link", 2));
  settle(rack);
  CHECK(host.info(first).link == 2);

  REQUIRE(rack.set("strip1.auto", 1)); // timed
  CHECK(last(first).args.text == "auto_mode");
  CHECK(last(first).args.value == "timed");
  REQUIRE(rack.set("strip1.audio", 2));
  CHECK(last(first).args.text == "audio_source_uuid");
  CHECK(last(first).args.value == "mic");
  CHECK(host.named == first + "=Music [ASIO]");
  REQUIRE(rack.set("strip1.audio", 1));
  CHECK(host.named == first + "="); // a mix track has no source name

  REQUIRE(rack.press("strip1.rate4"));
  CHECK(last(first).verb == core::Verb::Rate);
  CHECK(last(first).args.number == 4.0);
  host.strip(first).snapshot.liveRating = 4;
  settle(rack);
  REQUIRE(rack.press("strip1.rate4")); // the same star again clears it
  CHECK(last(first).args.number == 0.0);

  // Follow: choose whom, then how many bars later.
  CHECK_FALSE(rack.set("strip1.followbars", 2)); // nobody followed yet
  REQUIRE(rack.set("strip1.follow", 1));
  settle(rack);
  CHECK(host.info(first).follow == second);
  CHECK(allText(rack).contains(QStringLiteral("Manual"))); // the hint: its own auto would keep picking
  REQUIRE(rack.set("strip1.followbars", 4));
  settle(rack);
  CHECK(host.info(first).followOffsetBars == 4);
  REQUIRE(rack.set("strip1.follow", 0));
  settle(rack);
  CHECK(host.info(first).follow.empty());
}

TEST_CASE("A linked strip passes transport on to its link", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const auto second = host.add("Overlay", 2);
  host.add("Third", 3);
  core::Command link;
  link.verb = core::Verb::Link;
  link.args.number = 1;
  link.target = core::TargetStrips{{first, second}};
  REQUIRE(host.bus.submit(link).outcome != core::Outcome::Rejected);
  RackWidget rack(host);
  open(rack);
  host.took();
  REQUIRE(rack.press("strip2.next"));
  CHECK(host.took() == std::vector<std::string>{"1:cue_next", "2:cue_next", "1:take", "2:take"});
  REQUIRE(rack.press("strip3.next"));
  CHECK(host.took() == std::vector<std::string>{"3:cue_next", "3:take"});
}

TEST_CASE("The dock's keys act on the selection", "[dock][keyboard]") {
  FakeHost host;
  host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);

  REQUIRE(rack.press("key.space")); // handled, but there is nothing to act on
  CHECK(host.took().empty());
  CHECK(allText(rack).contains(host.text("MilkDOBS.Dock.NoSelection")));

  REQUIRE(rack.press("key.2"));
  CHECK(button(rack, "strip2.select")->isChecked());
  CHECK_FALSE(button(rack, "strip1.select")->isChecked());
  REQUIRE(rack.press("key.space"));
  CHECK(host.took() == std::vector<std::string>{"2:take"});
  REQUIRE(rack.press("key.shift+space"));
  CHECK(host.took() == std::vector<std::string>{"2:cut"});
  REQUIRE(rack.press("key.ctrl+1"));
  CHECK(rack.selection().size() == 2);
  REQUIRE(rack.press("key.right"));
  CHECK(host.took() == std::vector<std::string>{"1:cue_next", "2:cue_next", "1:take", "2:take"});
  REQUIRE(rack.press("key.esc"));
  CHECK(host.took() == std::vector<std::string>{"1:cancel", "2:cancel"});
  REQUIRE(rack.press("key.enter"));
  CHECK(host.took() == std::vector<std::string>{"1:take_all", "2:take_all"});
  REQUIRE(rack.press("key.slash"));
  CHECK(host.libraryFocus == 1);
  CHECK_FALSE(rack.press("key.x"));

  REQUIRE(rack.press("select.1"));
  CHECK(rack.selection() == std::vector<core::StripId>{"uuid-1"});
  REQUIRE(rack.press("select.2.toggle"));
  CHECK(rack.selection().size() == 2);
  REQUIRE(rack.press("strip1.select")); // the header itself
  CHECK(rack.selection() == std::vector<core::StripId>{"uuid-1"});
  REQUIRE(rack.press("select.2.range"));
  CHECK(rack.selection().size() == 2);
}

TEST_CASE("Key events are read as docs/06 names them", "[dock][keyboard]") {
  const auto space = obs::keyPressOf(Qt::Key_Space, Qt::ShiftModifier, false);
  CHECK(space.key == core::Key::Space);
  CHECK(space.shift);
  const auto digit = obs::keyPressOf(Qt::Key_7, Qt::ControlModifier | Qt::KeypadModifier, false);
  CHECK(digit.key == core::Key::Digit);
  CHECK(digit.digit == 7);
  CHECK(digit.ctrl);
  CHECK(obs::keyPressOf(Qt::Key_Enter, Qt::KeypadModifier, false).key == core::Key::Enter);
  CHECK(obs::keyPressOf(Qt::Key_Return, Qt::NoModifier, true).autoRepeat);
  CHECK(obs::keyPressOf(Qt::Key_F1, Qt::NoModifier, false).key == core::Key::Other);
  CHECK(obs::parseKeyName("ctrl+shift+esc")->ctrl);
  CHECK_FALSE(obs::parseKeyName("meta+x").has_value());
}

TEST_CASE("The master menu sets the longer quantize values and the view", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2, false);
  RackWidget rack(host);
  open(rack);
  host.took();
  CHECK_FALSE(rack.press("master.more")); // a button with a menu would block the hook
  REQUIRE(rack.press("menu.quantize.8bars"));
  CHECK(host.sent.size() == 2);
  CHECK(host.sent.front().command.args.value == "8bars");

  REQUIRE(rack.press("menu.view.program"));
  settle(rack);
  CHECK(rack.viewPrefs().filter == core::ViewFilter::Program);
  CHECK(rack.findChild<QPushButton*>(QStringLiteral("strip1.next")) != nullptr);
  CHECK(rack.findChild<QPushButton*>(QStringLiteral("strip2.next")) == nullptr);
  REQUIRE(rack.press("menu.view.all"));
  REQUIRE(rack.press("menu.fps.30"));
  REQUIRE(rack.press("menu.programfirst"));
  CHECK(rack.viewPrefs() == obs::ViewPrefs{core::ViewFilter::All, true, 30});
  CHECK_FALSE(rack.press("menu.no.such"));

  for (const auto filter : {core::ViewFilter::All,
                            core::ViewFilter::Program,
                            core::ViewFilter::ProgramOrPreview,
                            core::ViewFilter::Showing}) {
    CHECK(obs::parseViewFilter(obs::viewFilterName(filter)) == filter);
  }
  CHECK(obs::parseViewFilter("nonsense") == core::ViewFilter::All);
  rack.setViewPrefs({core::ViewFilter::All, false, 500});
  CHECK(rack.viewPrefs().thumbnailFps == core::kMaxThumbnailFps);
  (void)first;
}

TEST_CASE("The clock line names the leader and the position", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  RackWidget rack(host);
  open(rack);
  auto* leader = rack.findChild<QComboBox*>(QStringLiteral("master.leader"));
  REQUIRE(leader != nullptr);
  CHECK(leader->currentIndex() == -1);
  REQUIRE(leader->count() == 2); // tap tempo and the one strip
  REQUIRE(rack.set("master.leader", 1));
  CHECK(host.bus.leaderClock() == first);
  host.clock.valid = true;
  host.clock.bpm = 124.0;
  host.clock.nextBeatNs = host.now + 100'000'000;
  host.clock.nextBeatInBar = 2;
  host.clock.nextBarIndex = 11;
  settle(rack);
  CHECK(leader->currentData().toString() == QString::fromStdString(first));
  CHECK(allText(rack).contains(QStringLiteral("124.0")));
}

TEST_CASE("Pictures exist only for rows that draw one and can be seen", "[dock][thumbnails]") {
  FakeHost host;
  std::vector<core::StripId> ids;
  for (std::uint32_t i = 1; i <= 5; ++i) {
    ids.push_back(host.add("Source " + std::to_string(i), i));
  }
  RackWidget rack(host);
  open(rack, 400, 1600);
  CHECK(host.displaysAlive == 5);
  CHECK(host.lastFps == core::thumbnailRate(core::kDefaultThumbnailFps, 5)); // more than four: the rate drops
  CHECK(host.lastFps < core::kDefaultThumbnailFps);

  rack.hide();
  QApplication::processEvents();
  CHECK(host.displaysAlive == 0); // a hidden dock draws nothing
  rack.show();
  settle(rack);
  CHECK(host.displaysAlive == 5);

  host.remove(ids[4]);
  settle(rack);
  CHECK(host.displaysAlive == 4); // at once, though its row stays as a ghost for three seconds
  CHECK(host.lastFps == core::kDefaultThumbnailFps);
  CHECK(allText(rack).isEmpty() == false);
  auto* ghost = rack.findChild<QPushButton*>(QStringLiteral("strip5.next"));
  REQUIRE(ghost != nullptr);
  CHECK_FALSE(ghost->isEnabled());
  CHECK_FALSE(rack.press("strip5.next"));
  host.now += core::kGhostNs + 1;
  settle(rack);
  CHECK(rack.findChild<QPushButton*>(QStringLiteral("strip5.next")) == nullptr);

  rack.reset(); // another scene collection
  CHECK(host.displaysAlive == 0);
  CHECK(rack.findChild<QPushButton*>(QStringLiteral("strip1.next")) == nullptr);
  settle(rack);
  CHECK(host.displaysAlive == 4);
  rack.stop();
  CHECK(host.displaysAlive == 0);
}

TEST_CASE("A row scrolled out of view gives its picture back", "[dock][thumbnails]") {
  FakeHost host;
  for (std::uint32_t i = 1; i <= 8; ++i) {
    host.add("Source " + std::to_string(i), i);
  }
  RackWidget rack(host);
  open(rack, 400, 640);
  const int atTop = host.displaysAlive;
  CHECK(atTop > 0);
  CHECK(atTop < 8);
  CHECK(host.displaysMade == atTop); // none was made for a row that was never in view

  auto* scroll = rack.findChild<QScrollArea*>();
  REQUIRE(scroll != nullptr);
  scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
  settle(rack);
  settle(rack);
  CHECK(host.displaysAlive > atTop); // the lower rows got theirs; the upper ones are kept a moment
  QElapsedTimer wait;
  wait.start();
  while (wait.elapsed() < 700) {
    QApplication::processEvents(QEventLoop::AllEvents, 50);
  }
  settle(rack);
  CHECK(host.displaysAlive < 8);
}

TEST_CASE("Nine rows or more are minimal, and a wide dock has columns", "[dock]") {
  FakeHost host;
  for (std::uint32_t i = 1; i <= 10; ++i) {
    host.add("Source " + std::to_string(i), i, i % 2 == 0);
  }
  RackWidget rack(host);
  open(rack, 400, 900);
  CHECK(host.displaysAlive == 0); // minimal rows draw nothing
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(host.displaysAlive == 1); // but the open one does
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(host.displaysAlive == 0);
  CHECK(shot(rack, "rack-compact"));

  auto* one = button(rack, "strip1.next");
  auto* two = button(rack, "strip2.next");
  CHECK(one->mapTo(&rack, QPoint()).y() < two->mapTo(&rack, QPoint()).y()); // one column
  rack.resize(820, 900);
  settle(rack);
  CHECK(one->mapTo(&rack, QPoint()).y() == two->mapTo(&rack, QPoint()).y()); // two
  CHECK(one->mapTo(&rack, QPoint()).x() < two->mapTo(&rack, QPoint()).x());
  CHECK(shot(rack, "rack-wide"));
  rack.resize(400, 900);
  settle(rack);
  CHECK(one->mapTo(&rack, QPoint()).x() == two->mapTo(&rack, QPoint()).x());
}

TEST_CASE("Rows say what the source says", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const auto second = host.add("A source with a very long name that must not widen the dock at all", 2, false);
  host.strip(first).snapshot.cueState = core::CueStateKind::Preparing;
  core::copySnapshotText(host.strip(first).snapshot.cuePreset, "Grid Pulse");
  host.strip(second).failed = true;
  host.strip(second).statusText = "projectM-4.dll was not found";
  RackWidget rack(host);
  open(rack, 400, 640);
  CHECK(allText(rack).contains(QStringLiteral("Preparing Grid Pulse (0.0 s)")));
  CHECK(allText(rack).contains(QStringLiteral("projectM-4.dll was not found")));
  host.now += 1'500'000'000;
  settle(rack);
  CHECK(allText(rack).contains(QStringLiteral("Preparing Grid Pulse (1.5 s)")));
  CHECK(rack.width() == 400);
  CHECK(button(rack, "strip2.select")->width() <= 400);

  host.strip(first).snapshot.cueState = core::CueStateKind::Ready;
  host.strip(first).snapshot.armed = true;
  host.strip(first).snapshot.armedBoundaryNs = host.now + 1'200'000'000;
  settle(rack);
  CHECK(allText(rack).contains(QStringLiteral("ARMED \u00B7 Bar: Grid Pulse in 1.2 s")));
  CHECK(shot(rack, "rack-states"));

  // The same in a dark theme: everything but the tally and the failed frame follows the palette.
  QPalette dark;
  dark.setColor(QPalette::Window, QColor(30, 31, 34));
  dark.setColor(QPalette::WindowText, QColor(220, 221, 222));
  dark.setColor(QPalette::Base, QColor(43, 45, 49));
  dark.setColor(QPalette::Text, QColor(220, 221, 222));
  dark.setColor(QPalette::Button, QColor(55, 57, 63));
  dark.setColor(QPalette::ButtonText, QColor(220, 221, 222));
  dark.setColor(QPalette::Highlight, QColor(40, 76, 184));
  dark.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
  dark.setColor(QPalette::Mid, QColor(80, 82, 88));
  dark.setColor(QPalette::Dark, QColor(20, 20, 22));
  dark.setColor(QPalette::BrightText, QColor(220, 221, 222));
  const QPalette before = QApplication::palette();
  QApplication::setPalette(dark);
  RackWidget themed(host);
  themed.setAutoFillBackground(true);
  open(themed, 400, 640);
  REQUIRE(themed.press("strip1.more"));
  settle(themed);
  CHECK(shot(themed, "rack-dark"));
  QApplication::setPalette(before);
}

// The host scripts press controls by name: a renamed or hidden control must fail here, not in OBS.
TEST_CASE("Every dock step of the host scripts finds its control", "[dock][host-scripts]") {
  for (const char* script : {"m6-dock.txt", "m6-dock-storm.txt", "m6-crossfade.txt", "m6-rack.txt",
                             "m6-rack-reopen.txt"}) {
    FakeHost host;
    host.add("Background", 1);
    host.add("Overlay", 2);
    RackWidget rack(host);
    open(rack);
    QFile file(QStringLiteral(MILKDOBS_HOST_SCRIPTS "/") + QString::fromUtf8(script));
    REQUIRE(file.open(QIODevice::ReadOnly));
    int steps = 0;
    for (const QByteArray& raw : file.readAll().split('\n')) {
      const QStringList words = QString::fromUtf8(raw).simplified().split(QLatin1Char(' '));
      if (words[0] == QStringLiteral("collection")) {
        rack.reset();
        settle(rack);
      }
      if (words.size() < 3 || words[0] != QStringLiteral("dock")) {
        continue;
      }
      const std::string control = words[2].toStdString();
      INFO(script << ": " << raw.trimmed().toStdString());
      if (words[1] == QStringLiteral("press") && !control.starts_with("size.")) {
        CHECK(rack.press(control));
        ++steps;
      } else if (words[1] == QStringLiteral("set")) {
        REQUIRE(words.size() == 4);
        CHECK(rack.set(control, words[3].toDouble()));
        ++steps;
      }
      settle(rack); // a script waits, or the next queued task runs after a tick
    }
    INFO(script);
    CHECK((steps > 0 || QString::fromUtf8(script) == QStringLiteral("m6-dock-storm.txt")));
  }
}

int main(int argc, char* argv[]) {
  QApplication app(argc, argv);
  QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion"))); // one look on every machine
  return Catch::Session().run(argc, argv);
}
