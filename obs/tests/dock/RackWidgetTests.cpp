// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The controller dock's widgets over a ControlBus of their own (docs/06). Nothing is shown on screen
// (WA_DontShowOnScreen) and the desktop gets no input: controls are pressed through the test hook's own functions, and
// a mouse press, where one matters, is a Qt event handed straight to the widget.
// Images of the rack are written to MILKDOBS_SHOT_DIR.

#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMainWindow>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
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
#include "dock/TallyWatch.h"
#include "milkdobs/core/ControlBus.h"

using namespace milkdobs;
using obs::InputChoice;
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
    std::string path = "D:/Shows/Pack/Fractal/Mirror/Nova + Kit - Fractal Sea.milk"; // of what it shows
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
    const char* macros[] = {"Wave", "Drift X", "Drift Y", "Motion Vectors", "Outer Border", "q4", "Echo", "Centre X"};
    for (std::size_t i = 0; i < 8; ++i) {
      core::copySnapshotText(strip.snapshot.macroNames[i], macros[i]);
      strip.snapshot.macros[i] = strip.snapshot.macroDefaults[i] = 0.5F;
    }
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

  [[nodiscard]] std::string livePresetOf(const core::StripId& id) override {
    const auto it = strips_.find(id);
    return it == strips_.end() ? std::string() : it->second.path;
  }
  [[nodiscard]] obs::PresetFacts presetFacts(const std::string& preset) override {
    obs::PresetFacts out = facts[preset];
    out.id = preset;
    return out;
  }
  void copyText(const QString& text) override { copied = text; }
  std::map<std::string, obs::PresetFacts> facts;
  QString copied;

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
  [[nodiscard]] std::vector<InputChoice> audioInputs() override {
    return {{"none", "None"}, {"mix:1", "Mix track 1"}, {"mic", "Music [ASIO]"}};
  }
  [[nodiscard]] std::vector<InputChoice> textureInputs(const core::StripId&) override {
    return {{"", "None"}, {"cam", "Camera"}, {"scene", "Desk"}};
  }
  [[nodiscard]] RowSettings settingsOf(const core::StripId&) override {
    return settings;
  }
  void nameAudioInput(const core::StripId& id, const std::string& name) override { named = id + "=" + name; }
  [[nodiscard]] QWidget* createDisplay(QWidget* parent, const std::string&, int fps) override {
    if (!pictures) {
      return nullptr;
    }
    ++displaysMade;
    lastFps = fps;
    return new FakePicture(parent, displaysAlive, fps);
  }
  [[nodiscard]] QWidget* createCueDisplay(QWidget* parent, const std::string& uuid, int fps) override {
    ++cuesMade;
    cueOf = uuid;
    lastCueFps = fps;
    return new FakePicture(parent, cuesAlive, fps);
  }
  void focusLibrary() override { ++libraryFocus; }
  void showInLibrary(const core::PresetFilter& filter) override { inLibrary.push_back(filter); }
  [[nodiscard]] bool floating() override { return floats; }
  void setFloating(bool on) override { floats = on; }
  void closeDock() override { ++closed; }
  int closed = 0;
  RowSettings settings{"mic", "cam", 8, 30.0, {"ambient", "calm", "techno"}};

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
  std::vector<core::PresetFilter> inLibrary;
  bool floats = true;
  int cuesMade = 0;
  int cuesAlive = 0;
  int lastCueFps = 0;
  std::string cueOf;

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

/// A preset that somebody cued and that is waiting for its take.
void cueWaits(FakeHost& host, RackWidget& rack, const core::StripId& id) {
  auto& s = host.strip(id).snapshot;
  s.cueState = core::CueStateKind::Ready;
  s.cueByHand = true;
  core::copySnapshotText(s.cuePreset, "Grid Pulse");
  settle(rack);
  host.now += core::RackList::kCueSettleNs;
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

/// A key pressed and let go, handed straight to the widget: no input reaches the desktop. No modifiers: Qt keeps those
/// of a sent event, and the next test's click would be a Ctrl+click.
void type(QWidget* to, int key, const QString& text = {}) {
  QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier, text);
  QApplication::sendEvent(to, &down);
  QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier, text);
  QApplication::sendEvent(to, &up);
}

/// What Tab visits in `window`, in order: its focus chain, without what is hidden, disabled or takes no Tab.
std::vector<QWidget*> tabStops(QWidget& window) {
  std::vector<QWidget*> out;
  for (QWidget* w = window.nextInFocusChain(); w != &window; w = w->nextInFocusChain()) {
    if ((w->focusPolicy() & Qt::TabFocus) != 0 && w->focusProxy() == nullptr && w->isVisibleTo(&window) &&
        w->isEnabled()) {
      out.push_back(w);
    }
  }
  return out;
}

/// Two strips, the first one open with its setup and a cue waiting: every control the rack has.
struct Opened {
  FakeHost host;
  core::StripId first;
  core::StripId second;
  RackWidget rack;
  Opened() : first(host.add("Background", 1)), second(host.add("Overlay", 2)), rack(host) {
    open(rack, 400, 2000);
    cueWaits(host, rack, first);
    REQUIRE(rack.press("strip1.more"));
    REQUIRE(rack.press("strip1.setup"));
    settle(rack);
  }
};

QString allText(RackWidget& rack) {
  QString out;
  for (const auto* label : rack.findChildren<QLabel*>()) {
    if (!label->isHidden()) {
      out += label->text() + QLatin1Char('\n');
    }
  }
  return out;
}

/// The rules of OBS's Yami theme that decide how large and in what colour a control is drawn. Its margins count as part
/// of the widget, so a widget's height says nothing about the button that is seen.
class ObsTheme {
public:
  ObsTheme() : before_(QApplication::palette()) {
    QPalette yami;
    const QColor text(255, 255, 255);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText}) {
      yami.setColor(role, text);
    }
    yami.setColor(QPalette::Window, QColor(0x1d, 0x1f, 0x26));
    yami.setColor(QPalette::Base, QColor(0x27, 0x2a, 0x33));
    yami.setColor(QPalette::Button, QColor(0x3c, 0x40, 0x4d));
    yami.setColor(QPalette::Highlight, QColor(0x28, 0x4c, 0xb8));
    yami.setColor(QPalette::Link, QColor(0x47, 0x6b, 0xd7));
    QApplication::setPalette(yami);
    qApp->setStyleSheet(QStringLiteral(
        "* { font-family: 'Segoe UI'; font-size: 10pt; }"
        "QPushButton, QComboBox, QSpinBox, QDoubleSpinBox { background-color: #3c404d; color: #ffffff; border: 1px solid #3c404d; "
        "border-radius: 4px; height: 22px; margin-top: 2px; margin-bottom: 2px; padding: 4px 16px; }"
        "QPushButton { max-height: 22px; }"
        "QPushButton:checked { background-color: #284cb8; border-color: #476bd7; }"
        "QPushButton:disabled { background-color: #30333d; border-color: #30333d; }"));
  }
  ~ObsTheme() {
    qApp->setStyleSheet({});
    QApplication::setPalette(before_);
  }
  ObsTheme(const ObsTheme&) = delete;
  ObsTheme& operator=(const ObsTheme&) = delete;

private:
  QPalette before_;
};

/// The height of what is drawn of a control, without the theme's margins.
int drawnHeight(QWidget& control) {
  QPixmap pixmap(control.size());
  pixmap.fill(Qt::magenta);
  control.render(&pixmap, {}, {}, QWidget::DrawChildren);
  const QImage image = pixmap.toImage();
  int top = -1;
  int bottom = -2;
  for (int y = 0; y < image.height(); ++y) {
    if (image.pixelColor(image.width() / 2, y) != QColor(Qt::magenta)) {
      top = top < 0 ? y : top;
      bottom = y;
    }
  }
  return bottom - top + 1;
}

/// The colour of a button's face, above its text; `edge`: of its left border.
std::string face(QPushButton* button, bool edge = false) {
  const QImage image = button->grab().toImage();
  return image.pixelColor(edge ? 1 : image.width() / 2, edge ? image.height() / 2 : 6).name().toStdString();
}

} // namespace

TEST_CASE("Controls are drawn at least 28 px high in OBS's theme, also when the rows overflow", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  for (std::uint32_t i = 1; i <= 4; ++i) {
    host.add("Source " + std::to_string(i), i);
  }
  RackWidget rack(host);
  open(rack, 400, 600);
  cueWaits(host, rack, "uuid-1");
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  REQUIRE(rack.press("strip1.setup"));
  settle(rack);
  int seen = 0;
  for (auto* widget : rack.findChildren<QWidget*>()) {
    const bool boxed = qobject_cast<QPushButton*>(widget) != nullptr || qobject_cast<QComboBox*>(widget) != nullptr ||
                       qobject_cast<QAbstractSpinBox*>(widget) != nullptr;
    if (!boxed || !widget->isVisibleTo(&rack)) {
      continue;
    }
    ++seen;
    INFO(widget->objectName().toStdString() << " " << widget->height());
    if (widget->styleSheet().contains(QStringLiteral("transparent"))) {
      // No face to measure (a row's title, a choice that is off): all of it can be clicked, as it has no margins.
      CHECK(widget->styleSheet().contains(QStringLiteral("margin: 0px")));
      CHECK(widget->height() >= obs::kMinTarget);
    } else {
      CHECK(drawnHeight(*widget) >= obs::kMinTarget);
    }
    if (qobject_cast<QPushButton*>(widget) == nullptr) {
      CHECK(drawnHeight(*widget) <= 32); // the open row is tall enough
    }
    // Its text fits: 4 px of padding and the border at each side. A header is elided instead.
    if (const auto* b = qobject_cast<QPushButton*>(widget); b && dynamic_cast<obs::ElidedButton*>(widget) == nullptr) {
      const int icon = b->icon().isNull() ? 0 : b->iconSize().width() + (b->text().isEmpty() ? 0 : 4);
      CHECK(b->fontMetrics().horizontalAdvance(b->text()) + icon + 10 <= b->width());
    }
  }
  CHECK(seen > 40);
  // docs/06 "Safe under pressure": what is pressed in a hurry is larger than the minimum.
  for (const char* name : {"strip1.take", "strip1.cut", "strip1.hold", "strip1.blackout", "strip2.next", "master.hold",
                           "master.blackout"}) {
    INFO(name);
    CHECK(drawnHeight(*button(rack, name)) >= 36);
  }
  CHECK(drawnHeight(*button(rack, "master.next")) >= 40);
  CHECK(drawnHeight(*button(rack, "master.takeall")) >= 40);
  CHECK(button(rack, "strip1.take")->width() > button(rack, "strip1.cut")->width());
  CHECK(rack.minimumSizeHint().width() <= 400);
}

TEST_CASE("One open row and three closed ones fit the dock of docs/06", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  for (std::uint32_t i = 1; i <= 4; ++i) {
    const auto id = host.add("Source " + std::to_string(i), i);
    host.strip(id).snapshot.cueState = core::CueStateKind::Ready;
    core::copySnapshotText(host.strip(id).snapshot.cuePreset, "Grid Pulse");
  }
  RackWidget rack(host);
  open(rack, 400, 1060);
  cueWaits(host, rack, "uuid-1"); // the tallest it gets
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  auto* scroll = rack.findChild<QScrollArea*>();
  REQUIRE(scroll != nullptr);
  CHECK(scroll->verticalScrollBar()->maximum() == 0); // nothing is pushed out of view
  CHECK(shot(rack, "rack-artboard"));

  // The rest is a second step, and stays open when another row is opened.
  CHECK_FALSE(rack.set("strip1.audio", 1));
  REQUIRE(rack.press("strip1.setup"));
  settle(rack);
  CHECK(rack.set("strip1.audio", 1));
  REQUIRE(rack.press("strip2.more"));
  settle(rack);
  CHECK(rack.set("strip2.audio", 1));
  REQUIRE(rack.press("strip2.setup"));
  settle(rack);
  CHECK_FALSE(rack.set("strip2.audio", 1));
}

TEST_CASE("A row is a surface of its own and says when it is blacked out; the last action comes to rest", "[dock][theme]") {
  FakeHost host;
  host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  auto* row = button(rack, "strip1.next")->parentWidget();
  const QImage image = rack.grab().toImage();
  const QPoint corner = row->mapTo(&rack, QPoint(3, row->height() / 2));
  const QPoint gap = row->mapTo(&rack, QPoint(row->width() / 2, row->height() + 3));
  CHECK(image.pixelColor(corner) != image.pixelColor(gap));

  CHECK(allText(rack).contains(QStringLiteral("Showing 2 of 2")));
  const auto blacked = [&] {
    int badges = 0;
    for (const auto* label : row->findChildren<QLabel*>()) {
      badges += label->text() == QStringLiteral("Blackout") && !label->isHidden() ? 1 : 0;
    }
    return badges;
  };
  CHECK(blacked() == 0);
  const int height = row->height();
  REQUIRE(rack.press("strip1.blackout"));
  settle(rack);
  CHECK(blacked() == 1);
  CHECK(row->height() == height); // nothing moves under the hand
  CHECK(allText(rack).contains(QStringLiteral("Blackout: sent to 1")));
  host.now += 7'000'000'000;
  settle(rack);
  CHECK(allText(rack).contains(QStringLiteral("Showing 2 of 2")));
}

TEST_CASE("Hold, Blackout and an armed take have colours of their own", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  const std::string plain = "#3c404d";
  const std::string amber = "#f2b544";
  const std::string white = "#f2f3f6";
  CHECK(face(button(rack, "strip1.hold")) == plain);
  CHECK(face(button(rack, "master.hold"), true) == plain);

  // Some on: an outline in the colour of the lamp. All on: the lamp.
  REQUIRE(rack.press("strip1.hold"));
  REQUIRE(rack.press("strip1.blackout"));
  REQUIRE(rack.press("strip1.shuffle"));
  settle(rack);
  CHECK(face(button(rack, "strip1.hold")) == amber);
  CHECK(face(button(rack, "strip1.blackout")) == white);
  CHECK(face(button(rack, "strip1.shuffle")) == "#284cb8"); // the theme's own
  CHECK(face(button(rack, "master.hold")) == plain);
  CHECK(face(button(rack, "master.hold"), true) == amber);
  CHECK(face(button(rack, "master.blackout"), true) == white);
  CHECK(face(button(rack, "master.shuffle"), true) != plain);
  const int height = button(rack, "master.hold")->height();
  REQUIRE(rack.press("master.hold"));
  settle(rack);
  CHECK(face(button(rack, "master.hold")) == amber);
  CHECK(button(rack, "master.hold")->height() == height); // the outline moves nothing
  REQUIRE(rack.press("master.hold"));
  settle(rack);
  CHECK(face(button(rack, "master.hold")) == plain);
  CHECK(face(button(rack, "master.hold"), true) == plain);

  // Armed: pressing Take again fires now, and the button says so.
  auto& s = host.strip(first).snapshot;
  cueWaits(host, rack, first);
  CHECK(button(rack, "strip1.take")->text() == QStringLiteral("Take"));
  CHECK(face(button(rack, "strip1.take")) == plain);
  s.armed = true;
  s.armedBoundaryNs = host.now + 1'000'000'000;
  settle(rack);
  CHECK(button(rack, "strip1.take")->text() == QStringLiteral("Take now"));
  CHECK(button(rack, "strip1.take")->accessibleName() == QStringLiteral("Take now"));
  CHECK(face(button(rack, "strip1.take")) == amber);
  CHECK(shot(rack, "rack-state-colours"));
  s.armed = false;
  settle(rack);
  CHECK(button(rack, "strip1.take")->text() == QStringLiteral("Take"));
  CHECK(face(button(rack, "strip1.take")) == plain);
}

TEST_CASE("Every control of the rack is named, 28 px and themed, and every string is in the locale", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack, 400, 900);
  cueWaits(host, rack, first);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  REQUIRE(rack.press("strip1.setup"));
  settle(rack);

  int controls = 0;
  for (auto* widget : rack.findChildren<QWidget*>()) {
    const bool control =
        qobject_cast<QPushButton*>(widget) != nullptr || qobject_cast<QComboBox*>(widget) != nullptr ||
        qobject_cast<QAbstractSpinBox*>(widget) != nullptr ||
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

  // Fixed colours: only those of docs/06 "Accessibility" (tally, failed source, and the state colours of D40).
  for (const auto* widget : rack.findChildren<QWidget*>()) {
    QString sheet = widget->styleSheet();
    for (const char* allowed : {"#c62828", "#2e7d32", "#ffa000", "color: white", "#f2b544", "#f2f3f6", "#7d1f27", "#15161b", "#5fc98a"}) {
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
  CHECK(button(rack, "master.hold")->toolTip().endsWith(QStringLiteral("On for 1 of 2")));
  CHECK_FALSE(button(rack, "master.hold")->isChecked());
  REQUIRE(rack.press("master.hold")); // any strip off: all on
  settle(rack);
  CHECK(button(rack, "master.hold")->toolTip().endsWith(QStringLiteral("On for 2 of 2")));
  CHECK(button(rack, "master.hold")->isChecked());
  host.took();

  REQUIRE(rack.set("master.quantize", 1));
  settle(rack);
  CHECK(host.took() == std::vector<std::string>{"1:set", "2:set"});
  CHECK_FALSE(rack.press("master.panic")); // no button (D56); Shift+Esc is tested below
  REQUIRE(rack.press("master.reach.program"));
  settle(rack);
  CHECK(host.bus.master().reach == core::MasterReach::Program);

  // TAKE and CUT are not there while nothing is cued, nor until More.
  CHECK_FALSE(rack.press("strip1.take"));
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK_FALSE(rack.press("strip1.take"));
  cueWaits(host, rack, first);
  host.took();
  REQUIRE(rack.press("strip1.take"));
  REQUIRE(rack.press("strip1.cut"));
  REQUIRE(rack.press("strip1.cancel"));
  CHECK(host.took() == std::vector<std::string>{"1:take", "1:cut", "1:cancel"});
}

TEST_CASE("The logo's word fills the header; the line under it filters the rows and the transport", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2);
  host.add("Titles", 3);
  RackWidget rack(host);
  open(rack, 420, 700);
  const auto group = [&](const core::StripId& id, const char* side) {
    core::Command c;
    c.verb = core::Verb::Group;
    c.target = core::TargetStrip{id};
    c.args.text = side;
    REQUIRE(host.bus.submit(c).outcome == core::Outcome::Accepted);
  };
  group(first, "a");
  group(host.bus.strips()[1].id, "b");
  for (const auto& info : host.bus.strips()) {
    host.bus.setOnProgram(info.id, info.id == first);
  }
  settle(rack);

  auto* logo = rack.findChild<QWidget*>(QStringLiteral("master.logo"));
  REQUIRE(logo != nullptr);
  CHECK(logo->accessibleName() == QStringLiteral("MilkDOBS"));
  const QImage picture = rack.grab().toImage();
  const QRect header = logo->geometry();
  int left = header.right();
  int right = header.left();
  for (int y = header.top(); y <= header.bottom(); ++y) {
    for (int x = header.left(); x <= header.right(); ++x) {
      if (picture.pixelColor(x, y).lightness() > 180) {
        left = std::min(left, x);
        right = std::max(right, x);
      }
    }
  }
  CHECK(right - left > header.width() * 3 / 4); // the picture is in the library, was found, and is this large
  { // It stays in its band: nothing of it is where the rows were.
    const QColor plain = QApplication::palette().color(QPalette::Window);
    auto* bar = rack.findChild<QWidget*>(QStringLiteral("master.tempo"));
    RackWidget none(host);
    host.bus.setOnProgram(first, false);
    open(none, 420, 700);
    REQUIRE(none.press("master.reach.program"));
    settle(none);
    const QImage empty = none.grab().toImage();
    int lines = 0;
    for (int y = 140; y < bar->mapTo(&rack, QPoint()).y() - 20; ++y) {
      lines += empty.pixelColor(60, y) != plain ? 1 : 0;
    }
    CHECK(lines == 0);
    CHECK(allText(none).contains(QStringLiteral("Showing 0 of 3")));
    CHECK(shot(none, "rack-none"));
    REQUIRE(none.press("master.showall")); // the way back is where the rows were
    settle(none);
    CHECK(host.bus.master().reach == core::MasterReach::All);
    CHECK(allText(none).contains(QStringLiteral("Showing 3 of 3")));
    host.bus.setOnProgram(first, true);
    settle(rack);
  }

  auto* air = button(rack, "master.reach.program");
  auto* a = button(rack, "master.side.a");
  auto* b = button(rack, "master.side.b");
  auto* both = button(rack, "master.side.any");
  CHECK(both->isChecked());
  CHECK(both->accessibleDescription() == QStringLiteral("3 sources"));
  CHECK(air->text() == host.text("MilkDOBS.Dock.OnAir")); // no number in the text
  CHECK(air->accessibleDescription() == QStringLiteral("1 source"));
  CHECK(a->accessibleDescription() == QStringLiteral("2 sources"));
  CHECK(b->accessibleDescription() == QStringLiteral("2 sources"));
  CHECK(shot(rack, "rack-header"));
  CHECK(allText(rack).contains(QStringLiteral("Showing 3 of 3")));

  REQUIRE(rack.press("master.side.b"));
  settle(rack);
  CHECK(host.bus.master().side == core::CrossfadeGroup::B);
  CHECK(b->isChecked());
  CHECK_FALSE(a->isChecked());
  host.took();
  CHECK_FALSE(rack.press("strip1.next")); // not shown
  REQUIRE(rack.press("master.hold"));
  CHECK(host.took() == std::vector<std::string>{"2:hold", "3:hold"}); // what is shown is what is controlled
  CHECK(air->accessibleDescription() == QStringLiteral("0 sources"));
  CHECK(shot(rack, "rack-side-b"));
  REQUIRE(rack.press("master.side.a")); // straight to the other
  settle(rack);
  CHECK(a->isChecked());
  CHECK_FALSE(b->isChecked());
  CHECK(allText(rack).contains(QStringLiteral("Showing 2 of 3"))); // at once, not after the last action
  REQUIRE(rack.press("master.side.any"));
  settle(rack);
  CHECK(host.bus.master().side == core::CrossfadeGroup::None);
  CHECK_FALSE(a->isChecked());
  CHECK(both->isChecked());
  REQUIRE(rack.press("strip1.next"));

  REQUIRE(rack.press("master.reach.program"));
  settle(rack);
  CHECK(air->isChecked());
  CHECK(shot(rack, "rack-onair"));
  CHECK(allText(rack).contains(QStringLiteral("Showing 1 of 3")));
  CHECK_FALSE(rack.press("strip2.next")); // not on Program: not shown
  REQUIRE(rack.press("master.reach.program"));
  settle(rack);
  REQUIRE(host.bus.master().side == core::CrossfadeGroup::None);
  group(first, "b"); // now two on B and one without a side
  core::Command only;
  only.verb = core::Verb::MasterSide;
  only.args.text = "a";
  REQUIRE(host.bus.submit(only).outcome == core::Outcome::Accepted);
  settle(rack);
  CHECK(allText(rack).contains(QStringLiteral("Showing 1 of 3")));
  CHECK_FALSE(air->isChecked());
  CHECK(host.bus.master().reach == core::MasterReach::All);
}

TEST_CASE("Ctrl+click and Delete put the crossfader in the middle and a fade at 100%", "[dock]") {
  Opened o;
  const auto click = [](QWidget* to, Qt::KeyboardModifiers keys) {
    const QPointF at(4, to->height() / 2.0);
    QMouseEvent down(QEvent::MouseButtonPress, at, to->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, keys);
    QApplication::sendEvent(to, &down);
    QMouseEvent up(QEvent::MouseButtonRelease, at, to->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, keys);
    QApplication::sendEvent(to, &up);
    QMouseEvent rest(QEvent::MouseMove, at, to->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(to, &rest); // Qt keeps the modifiers of a sent event
  };
  auto* cross = o.rack.findChild<QSlider*>(QStringLiteral("master.crossfade"));
  auto* fade = o.rack.findChild<QSlider*>(QStringLiteral("strip1.fade"));
  REQUIRE((cross != nullptr && fade != nullptr));
  const int middle = (cross->minimum() + cross->maximum()) / 2;
  for (const bool byKey : {false, true}) {
    cross->setValue(cross->maximum());
    fade->setValue(fade->maximum() / 4);
    settle(o.rack);
    CHECK(o.host.bus.master().crossfade == 1.0);
    o.host.sent.clear();
    for (auto* slider : {cross, fade}) {
      if (byKey) {
        QKeyEvent ask(QEvent::ShortcutOverride, Qt::Key_Delete, Qt::NoModifier);
        ask.ignore();
        QApplication::sendEvent(slider, &ask);
        CHECK(ask.isAccepted()); // or OBS removes the selected source
        type(slider, Qt::Key_Delete);
      } else {
        click(slider, Qt::ControlModifier);
      }
      CHECK_FALSE(slider->isSliderDown());
    }
    settle(o.rack); // a slider is sent on the next tick
    CHECK(cross->value() == middle);
    CHECK(fade->value() == fade->maximum());
    CHECK(o.host.bus.master().crossfade == 0.5);
    REQUIRE_FALSE(o.host.sent.empty());
    CHECK(o.host.sent.back().command.args.text == "fade");
    CHECK(o.host.sent.back().command.args.number == 1.0);
  }

  // The middle is marked, above and below the groove, also when the handle is elsewhere.
  cross->setValue(cross->minimum());
  const QImage image = cross->grab().toImage();
  const int x = image.width() / 2;
  const int y = (image.height() - std::min(18, image.height() - 4)) / 2 + 1;
  CHECK(image.pixelColor(x, y) != image.pixelColor(x + 12, y));
}

TEST_CASE("Filters under More opens the library with the same filters", "[dock][filter]") {
  Opened o;
  auto& s = o.host.strip(o.first).snapshot;
  core::copySnapshotText(s.filterText, "lotus");
  core::copySnapshotText(s.filterTag, "calm");
  s.filterShow = static_cast<std::uint8_t>(core::LibraryTab::Favourites);
  settle(o.rack);
  o.host.sent.clear();
  REQUIRE(o.rack.press("strip1.filter.open"));
  REQUIRE(o.host.inLibrary.size() == 1);
  CHECK(o.host.inLibrary[0].text == "lotus");
  CHECK(o.host.inLibrary[0].show == core::LibraryTab::Favourites);
  CHECK(o.host.inLibrary[0].tag == "calm");
  CHECK(o.host.sent.empty()); // looking changes nothing

  // What was typed a moment ago counts too, for the source and for the library.
  auto* text = o.rack.findChild<QLineEdit*>(QStringLiteral("strip1.filter.text"));
  REQUIRE(text != nullptr);
  type(text, Qt::Key_X, QStringLiteral("x"));
  REQUIRE(o.rack.press("strip1.filter.open"));
  CHECK(o.host.inLibrary.back().text == text->text().toStdString());
  REQUIRE(o.host.sent.size() == 1);
  CHECK(o.host.sent[0].command.args.value == text->text().toStdString());
}

TEST_CASE("One row is open at a time", "[dock]") {
  FakeHost host;
  host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(button(rack, "strip1.setup")->isVisibleTo(&rack));
  CHECK_FALSE(button(rack, "strip2.setup")->isVisibleTo(&rack));
  REQUIRE(rack.press("strip2.more"));
  settle(rack);
  CHECK_FALSE(button(rack, "strip1.setup")->isVisibleTo(&rack));
  CHECK(button(rack, "strip2.setup")->isVisibleTo(&rack));
  REQUIRE(rack.press("strip2.more"));
  settle(rack);
  CHECK_FALSE(button(rack, "strip2.setup")->isVisibleTo(&rack));
}

TEST_CASE("The open row has a drop zone until somebody cues a preset, then what the cue needs", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  auto* row = button(rack, "strip1.next")->parentWidget();
  auto* zone = button(rack, "strip1.dropzone");
  const char* const needs[] = {"strip1.take", "strip1.cut", "strip1.back", "strip1.random", "strip1.cuepreview",
                               "strip1.cancel"};
  const auto shown = [&](bool cue) {
    CHECK(zone->isVisibleTo(&rack) != cue);
    for (const char* name : needs) {
      INFO(name);
      CHECK(button(rack, name)->isVisibleTo(&rack) == cue);
    }
    for (const char* name : {"strip1.info", "strip1.setup"}) { // no part of a cue
      CHECK(button(rack, name)->isVisibleTo(&rack));
    }
  };
  shown(false);
  const int small = row->height();
  CHECK(shot(rack, "rack-dropzone"));
  const auto at = [&](const char* name) {
    auto* widget = rack.findChild<QWidget*>(QString::fromUtf8(name));
    return QRect(widget->mapTo(&rack, QPoint()), widget->size());
  };
  INFO("zone " << at("strip1.dropzone").top() << "-" << at("strip1.dropzone").bottom());
  INFO("side " << at("strip1.side").top() << " more " << at("strip1.more").bottom());
  CHECK(zone->height() == 36);
  CHECK(at("strip1.side").top() - at("strip1.dropzone").bottom() >= 5);

  // Next: a cue and its take. The row must not jump.
  auto& s = host.strip(first).snapshot;
  s.cueState = core::CueStateKind::Preparing;
  s.cueByHand = true;
  settle(rack);
  shown(false);
  s.armed = true;
  host.now += 2'000'000'000;
  settle(rack);
  shown(false);
  CHECK(row->height() == small);
  s.armed = false;
  s.cueState = core::CueStateKind::Empty;
  settle(rack);

  cueWaits(host, rack, first);
  shown(true);
  CHECK(row->height() >= small + 60);
  CHECK(shot(rack, "rack-cue-waits"));
  s.cueState = core::CueStateKind::Empty;
  settle(rack);
  shown(false);
  CHECK(row->height() == small);

  // It leads to the library, with this row as the one that is cued.
  REQUIRE(rack.press("strip2.select"));
  REQUIRE(rack.press("strip1.dropzone"));
  CHECK(host.libraryFocus == 1);
  CHECK(rack.selection() == std::vector<core::StripId>{first});
}

TEST_CASE("A preset dragged over a row lights its drop zone, and dropping it cues it there", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip2.more"));
  settle(rack);
  auto* row = button(rack, "strip2.next")->parentWidget();
  auto* zone = button(rack, "strip2.dropzone");
  const QImage resting = zone->grab().toImage();
  QMimeData preset;
  preset.setData(QString::fromLatin1(obs::kPresetMimeType), "a/Grid Pulse.milk");
  QMimeData other;
  other.setText(QStringLiteral("not a preset"));
  const auto enter = [&](const QMimeData& data) { // handed straight to the widget: nothing is dragged on the desktop
    QDragEnterEvent event(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    event.ignore();
    QApplication::sendEvent(row, &event);
    return event.isAccepted();
  };
  CHECK_FALSE(enter(other));
  CHECK(zone->grab().toImage() == resting);
  CHECK(enter(preset));
  CHECK(zone->grab().toImage() != resting);
  QDragLeaveEvent leave;
  QApplication::sendEvent(row, &leave);
  CHECK(zone->grab().toImage() == resting);

  host.took();
  CHECK(enter(preset));
  QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &preset, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(row, &drop);
  CHECK(zone->grab().toImage() == resting);
  CHECK(host.took() == std::vector<std::string>{"2:cue"});
}

TEST_CASE("A row says nothing about automatic changes, and does not jump when it has something to say", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2, false);
  RackWidget rack(host);
  open(rack);
  auto* row = button(rack, "strip1.next")->parentWidget();
  const int height = row->height();
  auto& s = host.strip(first).snapshot;
  core::copySnapshotText(s.cuePreset, "Grid Pulse");
  const auto shows = [&](bool byHand, core::CueStateKind state, bool armed) {
    s.cueByHand = byHand;
    s.cueState = state;
    s.armed = armed;
    s.armedBoundaryNs = host.now + 1'200'000'000;
    settle(rack);
    CHECK(row->height() == height);
    return allText(rack).contains(QStringLiteral("Grid Pulse"));
  };
  using enum core::CueStateKind;
  CHECK_FALSE(shows(true, Empty, false));
  for (const auto state : {Preparing, Ready}) {
    for (const bool armed : {false, true}) {
      CHECK_FALSE(shows(false, state, armed));
      CHECK(shows(true, state, armed));
    }
  }
  CHECK(shows(false, Failed, false)); // trouble is always said

  // The tally is a dot: red on Program, green in the preview, nothing when off. Its words are for the mouse.
  const auto dot = [&](const char* name) {
    auto* found = dynamic_cast<obs::TallyDot*>(rack.findChild<QWidget*>(QString::fromUtf8(name)));
    REQUIRE(found != nullptr);
    return found;
  };
  CHECK(dot("strip1.tally")->state() == obs::TallyDot::State::Program);
  CHECK(dot("strip2.tally")->state() == obs::TallyDot::State::Preview);
  CHECK(dot("strip1.tally")->toolTip() == host.text("MilkDOBS.Dock.Program.Help"));
  CHECK_FALSE(allText(rack).contains(QStringLiteral("PGM")));
  CHECK(shot(rack, "rack-quiet"));
}

TEST_CASE("Whatever is used in a row selects it", "[dock]") {
  FakeHost host;
  host.add("Background", 1);
  host.add("Overlay", 2);
  host.add("Cam Melt", 3);
  RackWidget rack(host);
  open(rack, 400, 1200);
  using Ids = std::vector<core::StripId>;
  const auto press = [&](QWidget* widget, QPoint at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
    QMouseEvent event(
        QEvent::MouseButtonPress, at, widget->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, keys);
    QApplication::sendEvent(widget, &event);
  };
  REQUIRE(rack.press("strip1.select"));
  CHECK(rack.selection() == Ids{"uuid-1"});
  REQUIRE(rack.press("strip2.more")); // the user's report: row 2 opened and row 1 kept the edge
  settle(rack);
  CHECK(rack.selection() == Ids{"uuid-2"});
  CHECK(button(rack, "strip2.select")->isChecked());
  CHECK_FALSE(button(rack, "strip1.select")->isChecked());
  REQUIRE(rack.press("strip3.hold"));
  CHECK(rack.selection() == Ids{"uuid-3"});

  // A slider, a dial and a menu: pressing them is enough.
  for (const char* name : {"strip2.fade", "strip2.macro1", "strip2.side"}) {
    REQUIRE(rack.press("strip1.select"));
    auto* widget = rack.findChild<QWidget*>(QString::fromUtf8(name));
    REQUIRE(widget != nullptr);
    const bool menu = qobject_cast<QComboBox*>(widget) != nullptr;
    press(widget, menu ? QPoint(-5, -5) : QPoint(3, 3)); // beside the menu's arrow: nothing may pop up on the desktop
    INFO(name);
    CHECK(rack.selection() == Ids{"uuid-2"});
  }

  // The row's surface is the same as its name, with Ctrl and Shift too.
  auto* first = button(rack, "strip1.next")->parentWidget();
  press(first, {2, 2});
  CHECK(rack.selection() == Ids{"uuid-1"});
  press(button(rack, "strip3.next")->parentWidget(), {2, 2}, Qt::ControlModifier);
  CHECK(rack.selection() == Ids{"uuid-1", "uuid-3"});
  // Using one row of a selection keeps the selection.
  REQUIRE(rack.press("strip3.shuffle"));
  CHECK(rack.selection() == Ids{"uuid-1", "uuid-3"});
  REQUIRE(rack.press("master.next")); // the master is no row
  CHECK(rack.selection() == Ids{"uuid-1", "uuid-3"});
}

TEST_CASE("The dock's own switch floats and docks it", "[dock]") {
  FakeHost host;
  host.add("Background", 1);
  RackWidget rack(host);
  open(rack);
  auto* action = rack.findChild<QAction*>(QStringLiteral("menu.floating"));
  REQUIRE(action != nullptr);
  CHECK(action->isChecked());
  REQUIRE(rack.press("menu.floating"));
  settle(rack);
  CHECK_FALSE(host.floats);
  CHECK_FALSE(action->isChecked());
  CHECK_FALSE(rack.press("master.close")); // docked it is a part of OBS's window
  REQUIRE(rack.press("menu.floating"));
  settle(rack);
  CHECK(host.floats);
  CHECK(action->isChecked());
  CHECK(host.closed == 0);
  REQUIRE(rack.press("master.close"));
  CHECK(host.closed == 1);
}

TEST_CASE("At every width all of a card can be seen and reached, and it fills the card", "[dock][theme]") {
  const ObsTheme theme;
  const QFont before = QApplication::font();
  QFont wide = before; // OBS's own font is about this much wider than the one of the tests
  wide.setPointSizeF(before.pointSizeF() * 1.12);
  QApplication::setFont(wide);
  {
    Opened o;
    for (const bool cue : {true, false}) {
      if (!cue) {
        o.host.strip(o.first).snapshot.cueState = core::CueStateKind::Empty;
      }
      for (int width = 380; width <= 1240; width += 20) {
        o.rack.resize(width, width % 40 == 0 ? 2000 : 420); // with and without a scroll bar
        settle(o.rack);
        settle(o.rack);
        auto* header = o.rack.findChild<QWidget*>(QStringLiteral("strip1.select"));
        QWidget* card = header->parentWidget();
        const auto* area = card->parentWidget()->parentWidget(); // the viewport
        INFO("dock " << width << ", card " << card->width() << ", cue " << cue);
        CHECK(card->mapTo(area, QPoint(card->width(), 0)).x() <= area->width());
        for (auto* w : card->findChildren<QWidget*>()) {
          if (!w->isVisibleTo(card) || w->objectName().isEmpty() || !w->objectName().startsWith(QStringLiteral("strip1."))) {
            continue;
          }
          const int end = w->mapTo(card, QPoint(w->width(), 0)).x();
          INFO(w->objectName().toStdString() << " ends at " << end << ", is " << w->width() << " wide and needs "
                                             << w->minimumSizeHint().width());
          CHECK(end <= card->width() - (w->objectName() == QStringLiteral("strip1.info") ? 0 : 4));
          CHECK((w->mapTo(card, QPoint()).x() >= 4 || w->objectName() == QStringLiteral("strip1.sidetag")));
          CHECK(w->width() >= std::min(w->minimumSizeHint().width(), w->maximumWidth()));
        }
        const auto edge = [&](const char* name) {
          auto* w = o.rack.findChild<QWidget*>(QString::fromUtf8(name));
          return w->mapTo(card, QPoint(w->width(), 0)).x();
        };
        CHECK(edge("strip1.more") >= card->width() - 8);
        CHECK(edge("strip1.side") >= card->width() - 8);
        CHECK(edge("strip1.setup") >= card->width() - 8);
        CHECK(edge("strip1.filter.tag") >= card->width() - 8);
        if (cue) {
          CHECK(edge("strip1.cut") >= card->width() - 8);
          CHECK(edge("strip1.cancel") >= card->width() - 8);
        }
      }
    }
  }
  QApplication::setFont(before);
}

TEST_CASE("The info button is on the line of the preset's name, right under the tally", "[dock][theme]") {
  const ObsTheme theme;
  Opened o;
  for (const int width : {380, 717, 1000}) {
    o.rack.resize(width, 900);
    settle(o.rack);
    auto* info = button(o.rack, "strip1.info");
    auto* tally = o.rack.findChild<QWidget*>(QStringLiteral("strip1.tally"));
    REQUIRE(tally != nullptr);
    const obs::ElidedLabel* name = nullptr;
    for (const auto* label : info->parentWidget()->findChildren<QLabel*>()) {
      if (name == nullptr && label->toolTip().startsWith(QStringLiteral("Fractal Sea"))) {
        name = dynamic_cast<const obs::ElidedLabel*>(label);
      }
    }
    REQUIRE(name != nullptr);
    const auto middle = [&](const QWidget* w) { return w->mapTo(&o.rack, QPoint(w->width() / 2, w->height() / 2)); };
    INFO(width);
    CHECK(std::abs(middle(info).y() - middle(name).y()) <= 1);
    CHECK(middle(info).x() == middle(tally).x());
    CHECK(name->mapTo(&o.rack, QPoint(name->width(), 0)).x() <= middle(info).x() - 8); // not under the icon
    CHECK(info->width() == obs::kMinTarget);
    CHECK(info->height() == obs::kMinTarget);
  }
}

TEST_CASE("A or B is a tag on the thumbnail, and in the title's line when there is none", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  host.pictures = true;
  for (std::uint32_t i = 1; i <= 9; ++i) {
    host.add("Source " + std::to_string(i), i);
  }
  RackWidget rack(host);
  open(rack, 420, 900);
  settle(rack);
  const auto shown = [&](const char* name) {
    auto* w = rack.findChild<QLabel*>(QString::fromUtf8(name));
    REQUIRE(w != nullptr);
    return w->isVisibleTo(&rack);
  };
  // Nine rows: no thumbnails, but for the open one.
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  REQUIRE(rack.set("strip1.side", 1));
  settle(rack);
  settle(rack);
  CHECK_FALSE(shown("strip1.sidetag")); // under a live picture it would be an empty box over it
  CHECK_FALSE(shown("strip1.sidebadge"));
  CHECK_FALSE(allText(rack).contains(QStringLiteral("[A]")));
  CHECK(button(rack, "strip1.select")->accessibleDescription().contains(QStringLiteral("Crossfader side A")));
  auto* tag = rack.findChild<QLabel*>(QStringLiteral("strip1.sidetag"));
  CHECK(tag->mapTo(tag->parentWidget(), QPoint()) == QPoint(3, 3));
  // The live picture is a window of its own and draws the tag itself.
  const auto drawn = [&] {
    for (auto* w : tag->parentWidget()->findChildren<QWidget*>()) {
      if (w->property("tag").isValid()) {
        return w->property("tag").value<QImage>();
      }
    }
    FAIL("no picture");
    return QImage();
  };
  const QImage a = drawn();
  CHECK_FALSE(a.isNull());
  REQUIRE(rack.set("strip1.side", 2));
  settle(rack);
  CHECK_FALSE(drawn().isNull());
  CHECK(drawn() != a);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(shown("strip1.sidebadge"));
  REQUIRE(rack.press("strip1.more"));
  REQUIRE(rack.set("strip1.side", 0));
  settle(rack);
  CHECK(drawn().isNull());
  CHECK_FALSE(shown("strip1.sidetag"));

  // No live picture: the dock's own tag.
  FakeHost dark;
  dark.pictures = false;
  dark.add("Background", 1);
  RackWidget without(dark);
  open(without);
  auto* own = without.findChild<QLabel*>(QStringLiteral("strip1.sidetag"));
  REQUIRE(own != nullptr);
  CHECK_FALSE(own->isVisibleTo(&without));
  REQUIRE(without.press("strip1.more"));
  settle(without);
  REQUIRE(without.set("strip1.side", 1));
  settle(without);
  CHECK(own->isVisibleTo(&without));
  CHECK_FALSE(own->pixmap().isNull());
}

TEST_CASE("The transport is below the rows, and a wide dock does not stretch its controls", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  for (std::uint32_t i = 1; i <= 3; ++i) {
    host.add("Source " + std::to_string(i), i);
  }
  RackWidget rack(host);
  open(rack, 420, 960);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  const auto at = [&](const char* name) {
    auto* widget = rack.findChild<QWidget*>(QString::fromUtf8(name));
    REQUIRE(widget != nullptr);
    return QRect(widget->mapTo(&rack, QPoint()), widget->size());
  };
  CHECK(at("master.reach.program").bottom() < at("strip1.next").top());
  CHECK(at("master.next").top() > at("strip3.next").bottom());
  CHECK(at("master.quantize").bottom() < at("master.next").top());
  CHECK(at("master.next").center().y() == at("master.blackout").center().y()); // one line of buttons
  CHECK(shot(rack, "rack-narrow"));

  for (const int width : {380, 420, 700, 900, 1300, 1900}) {
    rack.resize(width, 960);
    settle(rack);
    settle(rack);
    CHECK(shot(rack, ("rack-" + std::to_string(width)).c_str()));
    CHECK(rack.width() == width);
    for (auto* b : rack.findChildren<QPushButton*>()) {
      if (!b->isVisibleTo(&rack) || dynamic_cast<obs::ElidedButton*>(b) != nullptr) {
        continue;
      }
      const QRect r(b->mapTo(&rack, QPoint()), b->size());
      const int icon = b->icon().isNull() ? 0 : b->iconSize().width() + (b->text().isEmpty() ? 0 : 4);
      INFO(width << " " << b->objectName().toStdString() << " " << r.x() << "+" << r.width());
      CHECK(r.width() <= 170);
      CHECK(r.right() < width);
      CHECK(b->fontMetrics().horizontalAdvance(b->text()) + icon + 10 <= b->width());
    }
    CHECK(at("master.crossfade").width() >= 60);
    CHECK(at("master.crossfade").width() <= 260);
    CHECK(at("master.next").width() == 38);
    if (width >= 800) { // one line, and together in the middle
      CHECK(std::abs(at("master.quantize").center().y() - at("master.next").center().y()) <= 2);
      CHECK(at("master.blackout").right() < at("master.tempo").left());
      CHECK(std::abs((at("master.prev").left() + at("master.crossfade").right()) - width) <= 40);
    } else { // the buttons in the middle, under the display
      CHECK(std::abs((at("master.prev").left() + at("master.blackout").right()) - width) <= 6);
    }
  }
}

TEST_CASE("The transport's buttons are icons that say in a tooltip what they do", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  for (const char* name :
       {"prev", "next", "random", "takeall", "shuffle", "hold", "blackout"}) {
    auto* b = button(rack, (std::string("master.") + name).c_str());
    INFO(name);
    CHECK(b->text().isEmpty());
    CHECK_FALSE(b->icon().isNull());
    CHECK(b->toolTip().size() > b->accessibleName().size());
    CHECK(b->toolTip().startsWith(b->accessibleName().section(QLatin1Char(' '), 0, 0)));
  }
  auto* hold = button(rack, "strip1.hold"); // the same icon as in the transport
  CHECK(hold->text().isEmpty());
  CHECK_FALSE(hold->icon().isNull());
  CHECK(hold->accessibleName() == QStringLiteral("Hold"));

  // One value for all, or "Mixed".
  auto* when = rack.findChild<QComboBox*>(QStringLiteral("master.quantize"));
  REQUIRE(when != nullptr);
  const auto reports = [&](const char* id, core::Quantize q) { // as a source does once it has the setting
    core::StripInfo info = host.info(id);
    info.defaultQuantize = q;
    host.bus.updateStrip(info);
  };
  REQUIRE(rack.set("master.quantize", 5));
  CHECK(host.sent.back().command.args.value == "8bars");
  reports("uuid-1", core::Quantize::Bars8);
  reports("uuid-2", core::Quantize::Bars8);
  settle(rack);
  CHECK(when->currentText() == QStringLiteral("8 bars"));
  reports("uuid-1", core::Quantize::Beat);
  settle(rack);
  CHECK(when->currentIndex() == -1);
  CHECK(when->placeholderText() == QStringLiteral("Mixed"));
}

TEST_CASE("The tempo's controls are in a popover of the transport, not in the header", "[dock][theme]") {
  const ObsTheme theme;
  FakeHost host;
  const auto first = host.add("Background", 1);
  RackWidget rack(host);
  open(rack);
  auto* box = rack.findChild<QWidget*>(QStringLiteral("master.tempo.popover"));
  REQUIRE(box != nullptr);
  CHECK(box->windowType() == Qt::Popup);
  CHECK_FALSE(box->isVisible());
  for (const char* name : {"master.leader", "master.tap", "master.half", "master.double"}) {
    auto* control = rack.findChild<QWidget*>(QString::fromUtf8(name));
    REQUIRE(control != nullptr);
    INFO(name);
    CHECK(box->isAncestorOf(control));
    CHECK_FALSE(control->accessibleName().isEmpty());
  }
  // The hook uses them without opening it: a popup would be on the desktop.
  REQUIRE(rack.set("master.leader", 1));
  CHECK(host.bus.leaderClock() == first);
  host.took();
  REQUIRE(rack.press("master.tap"));
  CHECK(host.took() == std::vector<std::string>{"1:tap"});
  CHECK_FALSE(box->isVisible());

  // Opened where nothing reaches the desktop: above the tempo, with nothing cut off.
  box->setAttribute(Qt::WA_DontShowOnScreen);
  REQUIRE(rack.press("master.tempo"));
  settle(rack);
  CHECK(box->isVisible());
  CHECK(box->width() >= box->minimumSizeHint().width());
  CHECK(box->height() >= box->minimumSizeHint().height());
  CHECK(box->grab().save(QStringLiteral(MILKDOBS_SHOT_DIR "/tempo-popover.png")));
  box->close();
  CHECK_FALSE(box->isVisible());
}

TEST_CASE("The open row's controls send their settings", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const auto second = host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  REQUIRE(rack.press("strip1.setup"));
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

  // The texture source, and "none", which is an empty value.
  auto* texture = rack.findChild<QComboBox*>(QStringLiteral("strip1.texture"));
  CHECK(texture->currentText() == QStringLiteral("Camera"));
  REQUIRE(rack.set("strip1.texture", 2));
  CHECK(last(first).args.text == "texture_source_uuid");
  CHECK(last(first).args.value == "scene");
  REQUIRE(rack.set("strip1.texture", 0));
  CHECK(last(first).args.value.empty());

  // Macro drift (D60): the slider and how often.
  host.sent.clear();
  REQUIRE(rack.set("strip1.drift", 0.4));
  rack.refresh(); // as a fader: it sends on the next tick
  CHECK(last(first).args.text == "macro_drift");
  CHECK(last(first).args.value == "0.4");
  auto* every = rack.findChild<QComboBox*>(QStringLiteral("strip1.driftEvery"));
  REQUIRE(every != nullptr);
  CHECK(every->currentData().toString() == QStringLiteral("bar"));
  REQUIRE(rack.set("strip1.driftEvery", 2));
  CHECK(last(first).args.text == "macro_drift_every");
  CHECK(last(first).args.value == "4bars");

  // The interval is the one that the mode uses.
  auto* interval = rack.findChild<QDoubleSpinBox*>(QStringLiteral("strip1.interval"));
  REQUIRE(interval != nullptr);
  const auto mode = [&](core::StripSnapshot::Mode to) {
    host.strip(first).snapshot.mode = to;
    settle(rack);
  };
  mode(core::StripSnapshot::Mode::Hybrid);
  CHECK(interval->text() == QStringLiteral("every 30 s"));
  host.sent.clear();
  REQUIRE(rack.set("strip1.interval", 12.5));
  CHECK(last(first).args.text == "interval_seconds");
  CHECK(last(first).args.value == "12.5");
  host.settings.intervalSeconds = 12.5;
  host.now += 1'000'000'000;
  settle(rack);
  CHECK(interval->text() == QStringLiteral("every 12.5 s"));
  host.sent.clear();
  mode(core::StripSnapshot::Mode::Beat); // shown at once, and showing it sends nothing
  CHECK(interval->text() == QStringLiteral("every 8 bars"));
  CHECK(host.sent.empty());
  REQUIRE(rack.set("strip1.interval", 16));
  CHECK(last(first).args.text == "interval_bars");
  CHECK(last(first).args.value == "16");
  CHECK(allText(rack).contains(QStringLiteral("Auto: every 16 bars")));
  host.settings.intervalBars = 16;
  host.now += 1'000'000'000;
  settle(rack);
  CHECK(shot(rack, "rack-settings"));
  mode(core::StripSnapshot::Mode::Manual);
  CHECK_FALSE(rack.set("strip1.interval", 4));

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

TEST_CASE("Ignore master is a lamp under More, with a badge on the row", "[dock]") {
  FakeHost host;
  const auto first = host.add("Overlay", 1);
  host.add("Background", 2);
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  REQUIRE(rack.press("strip1.setup"));
  settle(rack);
  CHECK_FALSE(button(rack, "strip1.ignoremaster")->isChecked());
  host.took();
  REQUIRE(rack.press("strip1.ignoremaster"));
  settle(rack);
  CHECK(host.info(first).ignoreMaster);
  CHECK(button(rack, "strip1.ignoremaster")->isChecked());
  CHECK(allText(rack).contains(QStringLiteral("\u2298M")));
  host.took();
  REQUIRE(rack.press("master.hold"));
  CHECK(host.took() == std::vector<std::string>{"2:hold"});
  REQUIRE(rack.press("key.shift+esc"));
  CHECK(host.took() == std::vector<std::string>{"1:panic", "2:panic"});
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
  CHECK(core::mapKey(*obs::parseKeyName("shift+esc"))->action == core::RackAction::Panic);
  CHECK_FALSE(obs::parseKeyName("meta+x").has_value());
}

TEST_CASE("The master menu sets the view", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2, false);
  RackWidget rack(host);
  open(rack);
  host.took();
  CHECK_FALSE(rack.press("master.more")); // a button with a menu would block the hook
  REQUIRE(rack.set("master.quantize", 5));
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
  CHECK(button(rack, "master.tempo")->text() == QStringLiteral("124.0"));
  int lit = 0;
  for (auto* widget : rack.findChildren<QWidget*>()) {
    const auto* lamp = dynamic_cast<obs::BeatLamp*>(widget);
    lit += lamp != nullptr && lamp->isOn() ? 1 : 0;
  }
  CHECK(lit == 1);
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

TEST_CASE("The open row shows what is up next, one row at a time", "[dock][thumbnails]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const auto second = host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack, 400, 1200);
  cueWaits(host, rack, first);
  cueWaits(host, rack, second);
  CHECK(host.cuesMade == 0); // no row is open

  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(host.cuesAlive == 1);
  CHECK(host.cueOf == first);
  CHECK(host.lastCueFps == 15);
  CHECK(host.displaysAlive == 2); // the LIVE pictures are separate

  // Another cue in its place: the picture is made once. It goes with the cue.
  for (const auto state : {core::CueStateKind::Preparing, core::CueStateKind::Ready}) {
    host.strip(first).snapshot.cueState = state;
    settle(rack);
  }
  CHECK(host.cuesMade == 1);
  CHECK(shot(rack, "rack-cue-preview"));
  host.strip(first).snapshot.cueState = core::CueStateKind::Empty;
  settle(rack);
  CHECK(host.cuesAlive == 0);

  REQUIRE(rack.press("strip2.more")); // opens this row and closes the other
  settle(rack);
  CHECK(host.cuesAlive == 1);
  CHECK(host.cueOf == second);

  // A higher picture rate does not speed the cue up; a lower one slows it down.
  auto prefs = rack.viewPrefs();
  prefs.thumbnailFps = 30;
  rack.setViewPrefs(prefs);
  settle(rack);
  CHECK(host.lastFps == 30);
  CHECK(host.lastCueFps == 15);
  prefs.thumbnailFps = 5;
  rack.setViewPrefs(prefs);
  settle(rack);
  CHECK(host.lastCueFps == 5);

  rack.hide();
  QApplication::processEvents();
  CHECK(host.cuesAlive == 0);
  rack.show();
  settle(rack);
  CHECK(host.cuesAlive == 1);
  host.remove(second);
  settle(rack);
  CHECK(host.cuesAlive == 0);
}

TEST_CASE("The cue preview can be turned off for one source, and that is kept", "[dock][thumbnails]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const auto second = host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack, 400, 1200);
  cueWaits(host, rack, first);
  cueWaits(host, rack, second);
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(button(rack, "strip1.cuepreview")->isChecked());
  REQUIRE(rack.press("strip1.cuepreview"));
  settle(rack);
  CHECK(host.cuesAlive == 0);
  CHECK_FALSE(button(rack, "strip1.cuepreview")->isChecked());
  CHECK(allText(rack).contains(host.text("MilkDOBS.Dock.CuePreview.off")));
  CHECK(rack.viewPrefs().noCuePreview == std::set<core::StripId>{first});

  REQUIRE(rack.press("strip2.more")); // only that source's
  settle(rack);
  CHECK(host.cuesAlive == 1);

  // OBS loads the preferences first and then says that the collection has changed.
  rack.reset();
  CHECK(host.cuesAlive == 0);
  settle(rack);
  host.now += core::RackList::kCueSettleNs;
  REQUIRE(rack.press("strip1.more"));
  settle(rack);
  CHECK(host.cuesAlive == 0);
  rack.setViewPrefs({}); // a collection that never turned it off
  settle(rack);
  CHECK(host.cuesAlive == 1);
  rack.stop();
  CHECK(host.cuesAlive == 0);
}

// docs/11 T30: "preferences scoped to each collection". OBS drops a collection (CLEANUP) before it loads the next one,
// and tells a module nothing when the next one is new, so it is the drop that has to forget.
TEST_CASE("A collection that is dropped takes its view preferences with it", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2, false);
  host.strip(first).snapshot.tally = core::StripSnapshot::Tally::None;
  RackWidget rack(host);
  open(rack);
  const obs::ViewPrefs mine{core::ViewFilter::Program, true, 30, {first}};
  rack.setViewPrefs(mine);
  rack.reset(); // the new collection has loaded its own: they stay
  CHECK(rack.viewPrefs() == mine);

  rack.forgetCollection();
  CHECK(rack.viewPrefs() == obs::ViewPrefs{});
  settle(rack);
  CHECK(rack.shownRows().size() == 2); // nothing is filtered out any more
}

TEST_CASE("The rack says what each row shows, and counts its ticks", "[dock]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  host.add("Overlay", 2);
  RackWidget rack(host);
  open(rack);
  host.strip(first).snapshot.tally = core::StripSnapshot::Tally::None;
  rack.refresh();
  const auto rows = rack.shownRows();
  REQUIRE(rows.size() == 2);
  CHECK(rows[0].id == first);
  CHECK(rows[0].position == 1);
  CHECK(rows[0].title == QStringLiteral("1  Background"));
  CHECK(rows[0].tally == host.text("MilkDOBS.Dock.Off"));

  const auto before = rack.ticks();
  host.strip(first).snapshot.tally = core::StripSnapshot::Tally::Program;
  CHECK(rack.shownRows()[0].tally == host.text("MilkDOBS.Dock.Off")); // not until the next tick
  rack.refresh();
  CHECK(rack.ticks() == before + 1);
  CHECK(rack.shownRows()[0].tally == host.text("MilkDOBS.Dock.Program"));
}

TEST_CASE("The tally watch counts the ticks until a row agrees with OBS", "[dock]") {
  obs::TallyWatch watch;
  watch.sample("a", "Off", "Off", 1);
  CHECK(watch.result().changes == 0);
  watch.sample("a", "PGM", "Off", 1); // switched between two ticks
  CHECK(watch.result().behind == 1);
  watch.sample("a", "PGM", "PGM", 2);
  CHECK(watch.result().changes == 1);
  CHECK(watch.result().maxLag == 1);
  CHECK(watch.result().behind == 0);

  watch.sample("a", "PVW", "PGM", 5);
  watch.sample("a", "PVW", "PGM", 6);
  watch.sample("a", "Off", "PGM", 7); // another change does not restart the count
  watch.sample("a", "Off", "Off", 8);
  CHECK(watch.result().changes == 3);
  CHECK(watch.result().maxLag == 3);

  watch.sample("b", "Off", "PGM", 8); // wrong without a change
  CHECK(watch.result().behind == 1);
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
  host.strip(first).snapshot.cueByHand = true;
  core::copySnapshotText(host.strip(first).snapshot.cuePreset, "Grid Pulse");
  host.strip(second).failed = true;
  host.strip(second).statusText = "projectM-4.dll was not found";
  RackWidget rack(host);
  open(rack, 400, 640);
  CHECK(allText(rack).contains(QStringLiteral("Next: Grid Pulse \u00B7 preparing, 0.0 s")));
  CHECK(allText(rack).contains(QStringLiteral("projectM-4.dll was not found")));
  host.now += 1'500'000'000;
  settle(rack);
  CHECK(allText(rack).contains(QStringLiteral("Next: Grid Pulse \u00B7 preparing, 1.5 s")));
  CHECK(rack.width() == 400);
  CHECK(button(rack, "strip2.select")->width() <= 400);

  host.strip(first).snapshot.cueState = core::CueStateKind::Ready;
  host.strip(first).snapshot.armed = true;
  host.strip(first).snapshot.armedBoundaryNs = host.now + 1'200'000'000;
  settle(rack);
  CHECK(allText(rack).contains(QStringLiteral("Next: Grid Pulse \u00B7 1.2 s")));
  CHECK_FALSE(allText(rack).contains(QStringLiteral("ARMED")));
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
// docs/11 T36, the part that needs no person: what a screen reader is told (QAccessible), and the keyboard.
TEST_CASE("T36: every control of the rack has a name and a state a screen reader can say", "[dock][t36]") {
  Opened o;
  std::vector<QWidget*> controls = tabStops(o.rack);
  auto* popover = o.rack.findChild<QWidget*>(QStringLiteral("master.tempo.popover"));
  REQUIRE(popover != nullptr);
  for (auto* w : popover->findChildren<QWidget*>()) {
    // Its own window only: a combo box's list is another.
    if (w->window() == popover && (w->focusPolicy() & Qt::TabFocus) != 0 && w->focusProxy() == nullptr) {
      controls.push_back(w);
    }
  }
  CHECK(controls.size() > 40);
  for (auto* control : controls) {
    INFO(control->metaObject()->className() << " " << control->objectName().toStdString());
    CHECK_FALSE(control->objectName().isEmpty());
    QAccessibleInterface* face = QAccessible::queryAccessibleInterface(control);
    REQUIRE(face != nullptr);
    CHECK_FALSE(face->text(QAccessible::Name).isEmpty());
    CHECK(face->state().focusable);
    if (auto* b = qobject_cast<QPushButton*>(control); b != nullptr && b->isCheckable()) {
      CHECK(face->state().checkable);
      CHECK(static_cast<bool>(face->state().checked) == b->isChecked());
    } else if (auto* combo = qobject_cast<QComboBox*>(control)) {
      CHECK(face->text(QAccessible::Value) == combo->currentText());
    } else if (qobject_cast<QAbstractSlider*>(control) != nullptr || qobject_cast<QAbstractSpinBox*>(control) != nullptr) {
      REQUIRE(face->valueInterface() != nullptr);
      CHECK(face->valueInterface()->currentValue().isValid());
    }
  }
  std::vector<QMenu*> menus{button(o.rack, "master.more")->menu()};
  for (std::size_t i = 0; i < menus.size(); ++i) {
    for (auto* action : menus[i]->actions()) {
      CHECK((action->isSeparator() || !action->text().isEmpty()));
      if (action->menu() != nullptr) {
        menus.push_back(action->menu());
      }
    }
  }
  CHECK(menus.size() > 1);
}

TEST_CASE("T36: a row says its tally and state in words", "[dock][t36]") {
  Opened o;
  const auto described = [&](const char* header) {
    return QAccessible::queryAccessibleInterface(button(o.rack, header))->text(QAccessible::Description);
  };
  CHECK(described("strip1.select").startsWith(o.host.text("MilkDOBS.Dock.Program.Help")));
  o.host.strip(o.second).snapshot.tally = core::StripSnapshot::Tally::Preview;
  settle(o.rack);
  CHECK(described("strip2.select") == o.host.text("MilkDOBS.Dock.Preview.Help"));
  o.host.strip(o.second).snapshot.tally = core::StripSnapshot::Tally::None;
  settle(o.rack);
  CHECK(described("strip2.select") == o.host.text("MilkDOBS.Dock.Off.Help"));

  // Blackout and "ignores master" are badges on a row: the header says them too.
  REQUIRE(o.rack.press("strip1.blackout"));
  REQUIRE(o.rack.press("strip1.ignoremaster"));
  o.host.strip(o.first).snapshot.blackout = true;
  settle(o.rack);
  CHECK(described("strip1.select").contains(o.host.text("MilkDOBS.Dock.Blackout")));
  CHECK(described("strip1.select").contains(o.host.text("MilkDOBS.Dock.IgnoreMaster")));
}

/// Where a control is: 0 the header, a strip's number its row, 100 the transport.
int tabZone(const QString& name) {
  if (name.startsWith(QStringLiteral("strip"))) {
    return name.mid(5, name.indexOf(QLatin1Char('.')) - 5).toInt();
  }
  return name.startsWith(QStringLiteral("master.reach")) || name.startsWith(QStringLiteral("master.side")) || name == QStringLiteral("master.more") || name == QStringLiteral("master.close") ? 0 : 100;
}

TEST_CASE("T36: Tab goes through the header, the rows as they are laid out, then the transport", "[dock][t36]") {
  Opened o;
  const auto check = [&](const std::vector<int>& rows) {
    std::vector<int> seen;
    std::string walk;
    QWidget* last = nullptr;
    for (auto* w : tabStops(o.rack)) {
      const int z = tabZone(w->objectName());
      walk += w->objectName().toStdString() + " ";
      if (seen.empty() || seen.back() != z) {
        seen.push_back(z);
      }
      if (last != nullptr && tabZone(last->objectName()) == z && z != 100) {
        // Within a header or a row: down, or to the right on the same line.
        const QPoint a = last->mapTo(&o.rack, last->rect().center());
        const QPoint b = w->mapTo(&o.rack, w->rect().center());
        const bool sameLine = std::abs(b.y() - a.y()) <= obs::kMinTarget / 2;
        INFO(last->objectName().toStdString() << " then " << w->objectName().toStdString());
        CHECK((sameLine ? b.x() > a.x() : b.y() > a.y()));
      }
      last = w;
    }
    std::vector<int> want{0};
    want.insert(want.end(), rows.begin(), rows.end());
    want.push_back(100);
    INFO(walk);
    CHECK(seen == want);
  };
  check({1, 2});

  o.host.add("Third", 3); // a source that appears later
  settle(o.rack);
  check({1, 2, 3});

  o.host.strip(o.first).snapshot.tally = core::StripSnapshot::Tally::None;
  auto prefs = o.rack.viewPrefs();
  prefs.programFirst = true;
  o.rack.setViewPrefs(prefs);
  settle(o.rack);
  check({2, 3, 1});
}

// OBS docks the rack in its main window, and the rack then shares that window's focus chain.
TEST_CASE("T36: a docked rack keeps its Tab stops together, apart from the rest of the window", "[dock][t36]") {
  FakeHost host;
  host.add("Background", 1);
  QMainWindow window;
  window.setAttribute(Qt::WA_DontShowOnScreen);
  const auto other = [](const char* name) {
    auto* button = new QPushButton;
    button->setObjectName(QString::fromLatin1(name));
    return button;
  };
  const auto dock = [&](Qt::DockWidgetArea area, QWidget* content) {
    auto* docked = new QDockWidget(&window);
    docked->setWidget(content);
    window.addDockWidget(area, docked);
  };
  window.setCentralWidget(other("obs.central"));
  dock(Qt::LeftDockWidgetArea, other("obs.mixer"));
  auto* rack = new RackWidget(host); // the window's from here on
  dock(Qt::RightDockWidgetArea, rack);
  dock(Qt::BottomDockWidgetArea, other("obs.controls"));
  window.resize(1600, 2000);
  window.show();
  settle(*rack);

  const auto check = [&](const std::vector<int>& rows) {
    const auto stops = tabStops(window);
    const auto inRack = [&](std::size_t i) {
      const QWidget* w = stops[i % stops.size()];
      return w == rack || rack->isAncestorOf(w);
    };
    std::string walk;
    std::vector<std::size_t> starts; // where Tab comes into the rack: the chain is a circle
    std::vector<std::string> others;
    for (std::size_t i = 0; i < stops.size(); ++i) {
      walk += stops[i]->objectName().toStdString() + " ";
      if (!inRack(i)) {
        others.push_back(stops[i]->objectName().toStdString());
      } else if (!inRack(i + stops.size() - 1)) {
        starts.push_back(i);
      }
    }
    INFO(walk);
    CHECK(others.size() == 3);
    REQUIRE(starts.size() == 1);
    CHECK(stops[starts[0]] == rack); // its own stop, then what is in it
    std::vector<int> seen;
    for (std::size_t i = starts[0] + 1; i < starts[0] + stops.size() && inRack(i); ++i) {
      const int z = tabZone(stops[i % stops.size()]->objectName());
      if (seen.empty() || seen.back() != z) {
        seen.push_back(z);
      }
    }
    std::vector<int> want{0};
    want.insert(want.end(), rows.begin(), rows.end());
    want.push_back(100);
    CHECK(seen == want);
  };
  check({1});

  host.add("Overlay", 2); // added after docking: Qt puts its controls at the end of the window's chain
  settle(*rack);
  check({1, 2});
}

/// The widget that gives a person at the keyboard this action, or the key that does. A new action has to be added here.
std::vector<const char*> keyboardRoute(core::RackAction action) {
  using A = core::RackAction;
  switch (action) {
    case A::Prev: return {"strip1.prev", "master.prev"};
    case A::Next: return {"strip1.next", "master.next"};
    case A::Random: return {"strip1.random", "master.random"};
    case A::Back: return {"strip1.back"};
    case A::Take: return {"strip1.take"};
    case A::Cut: return {"strip1.cut"};
    case A::TakeAll: return {"master.takeall"};
    case A::Shuffle: return {"strip1.shuffle", "master.shuffle"};
    case A::Hold: return {"strip1.hold", "master.hold"};
    case A::Blackout: return {"strip1.blackout", "master.blackout"};
    case A::Tap: return {"master.tap"};
    case A::Panic: return {}; // Shift+Esc only (D56)
    case A::Cancel: return {"strip1.cancel"};
    case A::HalfTempo: return {"master.half"};
    case A::DoubleTempo: return {"master.double"};
    case A::Quantize: return {"master.quantize"};
    case A::ReachAll: return {"master.reach.program"}; // off
    case A::ReachSide: return {"master.side.a", "master.side.any", "master.side.b"};
    case A::ReachOnAir: return {"master.reach.program"};
    case A::Crossfade: return {"master.crossfade"};
    case A::Fade: return {"strip1.fade"};
    case A::Macro: return {"strip1.macro1", "strip1.macro8"};
    case A::Group: return {"strip1.side"};
    case A::Leader: return {"master.leader"};
    case A::Link: return {"strip1.link"};
    case A::Follow: return {"strip1.follow", "strip1.followbars"};
    case A::Rate: return {"info.rate1", "info.rate5"};
    case A::AutoMode: return {"strip1.auto"};
    case A::AudioInput: return {"strip1.audio"};
    case A::IgnoreMaster: return {"strip1.ignoremaster"};
    case A::Favourite: return {"info.favourite"};
    case A::FilterText: return {"strip1.filter.text"};
    case A::FilterShow: return {"strip1.filter.show"};
    case A::FilterTag: return {"strip1.filter.tag"};
    case A::FilterClear: return {"strip1.filter.clear"};
    case A::IntervalBars:
    case A::IntervalSeconds: return {"strip1.interval"};
    case A::TextureInput: return {"strip1.texture"};
    case A::MacroDrift: return {"strip1.drift"};
    case A::MacroDriftEvery: return {"strip1.driftEvery"};
  }
  return {};
}

QString infoLine(RackWidget& rack, const char* name) {
  auto* label = rack.findChild<QLabel*>(QString::fromLatin1(name));
  REQUIRE(label != nullptr);
  return label->text();
}

TEST_CASE("About a preset: everything known about the one on screen, from any row", "[dock][info]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const std::string path = host.strip(first).path;
  auto& facts = host.facts[path];
  facts.info.rating = 3;
  facts.info.favourite = true;
  facts.info.tags = {"calm", "opener"};
  facts.folderTags = {"fractal", "mirror"};
  facts.lastPrepareMs = 41.6;
  core::copySnapshotText(host.strip(first).snapshot.macroNames[7], "");
  RackWidget rack(host);
  open(rack);
  CHECK_FALSE(rack.press("info.favourite")); // closed: nothing in it can be pressed
  REQUIRE(rack.press("strip1.info")); // the row is closed
  settle(rack);
  CHECK(rack.findChild<QLabel*>(QStringLiteral("info.title"))->text() == QStringLiteral("Fractal Sea"));
  CHECK(infoLine(rack, "info.author") == QStringLiteral("Nova + Kit"));
  CHECK(infoLine(rack, "info.folder").contains(QStringLiteral("Mirror")));
  CHECK(infoLine(rack, "info.foldertags") == QStringLiteral("fractal, mirror"));
  CHECK(infoLine(rack, "info.type").contains(QStringLiteral(".milk")));
  CHECK(infoLine(rack, "info.macros") == QStringLiteral("Wave, Drift X, Drift Y, Motion Vectors, Outer Border, q4, Echo"));
  CHECK(infoLine(rack, "info.prepared").contains(QStringLiteral("42")));
  CHECK(QDir::fromNativeSeparators(infoLine(rack, "info.path")).toStdString() == path);
  CHECK(rack.findChild<QLineEdit*>(QStringLiteral("info.tags"))->text() == QStringLiteral("calm, opener"));
  CHECK(button(rack, "info.favourite")->isChecked());
  CHECK(button(rack, "info.rate3")->isChecked());
  CHECK_FALSE(button(rack, "info.rate4")->isChecked());
  auto* box = rack.findChild<QWidget*>(QStringLiteral("info.popover"));
  box->adjustSize();
  CHECK(box->grab().save(QStringLiteral(MILKDOBS_SHOT_DIR "/rack-info.png")));

  REQUIRE(rack.press("info.copy"));
  CHECK(QDir::fromNativeSeparators(host.copied).toStdString() == path);

  // A preset about which nothing is known, and a strip that shows none.
  host.strip(first).path = "/p/lonely.milkdobs";
  REQUIRE(rack.press("strip1.info"));
  CHECK(rack.findChild<QLabel*>(QStringLiteral("info.title"))->text() == QStringLiteral("lonely"));
  CHECK(infoLine(rack, "info.author") == host.text("MilkDOBS.Dock.Info.noauthor"));
  CHECK(infoLine(rack, "info.foldertags") == host.text("MilkDOBS.Dock.Info.none"));
  CHECK(infoLine(rack, "info.type").contains(QStringLiteral(".milkdobs")));
  CHECK(infoLine(rack, "info.prepared") == host.text("MilkDOBS.Dock.Info.notyet"));
  core::copySnapshotText(host.strip(first).snapshot.livePreset, "");
  settle(rack);
  CHECK_FALSE(button(rack, "strip1.info")->isEnabled());
}

TEST_CASE("About a preset: edits name the preset it was opened for, also after a take", "[dock][info]") {
  FakeHost host;
  const auto first = host.add("Background", 1);
  const std::string path = host.strip(first).path;
  host.facts[path].info.tags = {"calm"};
  RackWidget rack(host);
  open(rack);
  REQUIRE(rack.press("strip1.info"));
  auto& edits = host.submitted;
  edits.clear();

  auto* gone = rack.findChild<QLabel*>(QStringLiteral("info.gone"));
  settle(rack);
  CHECK(gone->isHidden());
  host.strip(first).path = "D:/Shows/Pack/Other.milk"; // the picture changes under it
  core::copySnapshotText(host.strip(first).snapshot.livePreset, "Other");
  settle(rack);
  CHECK_FALSE(gone->isHidden());
  CHECK(rack.findChild<QLabel*>(QStringLiteral("info.title"))->text() == QStringLiteral("Fractal Sea"));

  REQUIRE(rack.press("info.rate4"));
  REQUIRE(edits.size() == 1);
  CHECK(edits.back().verb == core::Verb::Rate);
  CHECK(edits.back().args.text == path);
  CHECK(edits.back().args.number == 4.0);
  CHECK_FALSE(button(rack, "info.rate4")->isChecked()); // not until it is stored
  host.facts[path].info.rating = 4;
  settle(rack);
  CHECK(button(rack, "info.rate4")->isChecked());
  REQUIRE(rack.press("info.rate4")); // the same star again clears it
  CHECK(edits.back().args.number == 0.0);

  REQUIRE(rack.press("info.favourite"));
  CHECK(edits.back().verb == core::Verb::Favourite);
  CHECK(edits.back().args.text == path);
  CHECK(edits.back().args.toggle == core::Toggle::On);
  host.facts[path].info.favourite = true;
  settle(rack);
  CHECK(button(rack, "info.favourite")->isChecked());
  REQUIRE(rack.press("info.favourite"));
  CHECK(edits.back().args.toggle == core::Toggle::Off);

  // Tags: what is being typed is left alone, and Enter sends the difference only.
  auto* tags = rack.findChild<QLineEdit*>(QStringLiteral("info.tags"));
  edits.clear();
  tags->setText(QStringLiteral("opener"));
  tags->setModified(true);
  host.facts[path].info.tags = {"calm", "late"};
  settle(rack);
  CHECK(tags->text() == QStringLiteral("opener"));
  type(tags, Qt::Key_Return);
  REQUIRE(edits.size() == 2); // "calm" out, "opener" in; "late" is somebody else's
  for (const auto& command : edits) {
    CHECK(command.verb == core::Verb::Tag);
    CHECK(command.args.value == path);
    CHECK(command.args.text != "late");
  }

  // Opening it for another preset keeps what was typed for the first.
  edits.clear();
  tags->setText(QStringLiteral("late, encore"));
  tags->setModified(true);
  REQUIRE(rack.press("strip1.info"));
  REQUIRE_FALSE(edits.empty());
  for (const auto& command : edits) {
    CHECK(command.args.value == path);
  }
  CHECK(rack.findChild<QLabel*>(QStringLiteral("info.title"))->text() == QStringLiteral("Other"));
  CHECK(tags->text().isEmpty());

  // The source goes: so does the popover, without an edit to anything.
  edits.clear();
  rack.reset();
  CHECK_FALSE(rack.press("info.favourite"));
  CHECK(edits.empty());
}

TEST_CASE("About a preset: usable without a mouse and with a screen reader", "[dock][info][t36]") {
  Opened o;
  REQUIRE(o.rack.press("strip1.info"));
  auto* box = o.rack.findChild<QWidget*>(QStringLiteral("info.popover"));
  int stops = 0;
  for (auto* w : box->findChildren<QWidget*>()) {
    if ((w->focusPolicy() & Qt::TabFocus) != 0) {
      INFO(w->objectName().toStdString());
      CHECK_FALSE(w->accessibleName().isEmpty());
      CHECK(w->height() >= 24);
      ++stops;
    }
  }
  CHECK(stops == 8); // heart, five stars, tags, copy
  CHECK(button(o.rack, "strip1.info")->accessibleDescription() == QStringLiteral("Fractal Sea"));

  // Enter in the tags is no TAKE, and Esc first undoes the typing.
  o.host.took();
  auto* tags = o.rack.findChild<QLineEdit*>(QStringLiteral("info.tags"));
  type(tags, Qt::Key_Return);
  type(tags, Qt::Key_Space, QStringLiteral(" "));
  CHECK(o.host.took().empty());
}

TEST_CASE("T36: every action of the rack can be had from the keyboard", "[dock][t36]") {
  Opened o;
  auto* tempo = o.rack.findChild<QWidget*>(QStringLiteral("master.tempo.popover"));
  auto* info = o.rack.findChild<QWidget*>(QStringLiteral("info.popover"));
  REQUIRE(info != nullptr);
  for (int i = 0; i <= static_cast<int>(core::kLastRackAction); ++i) {
    const auto route = keyboardRoute(static_cast<core::RackAction>(i));
    if (static_cast<core::RackAction>(i) == core::RackAction::Panic) { // a key of its own, and no button (D56)
      CHECK(core::mapKey(*obs::parseKeyName("shift+esc"))->action == core::RackAction::Panic);
      continue;
    }
    REQUIRE_FALSE(route.empty());
    for (const char* name : route) {
      auto* w = o.rack.findChild<QWidget*>(QString::fromLatin1(name));
      INFO("action " << i << ": " << name);
      REQUIRE(w != nullptr);
      CHECK((w->focusPolicy() & Qt::TabFocus) != 0);
      // In a popover: Tab goes round inside it once its button has opened it.
      CHECK((tempo->isAncestorOf(w) || info->isAncestorOf(w) || w->isVisibleTo(&o.rack)));
    }
  }
  // The popovers and the menu open from a Tab stop.
  CHECK((button(o.rack, "strip1.info")->focusPolicy() & Qt::TabFocus) != 0);
  CHECK((button(o.rack, "master.tempo")->focusPolicy() & Qt::TabFocus) != 0);
  CHECK(button(o.rack, "master.more")->menu() != nullptr);
  CHECK((button(o.rack, "master.more")->focusPolicy() & Qt::TabFocus) != 0);
}

TEST_CASE("T36: a focused button takes Space, and the dock's other keys still work from it", "[dock][t36]") {
  Opened o;
  REQUIRE(o.rack.press("select.2"));
  o.host.took();
  type(button(o.rack, "strip1.hold"), Qt::Key_Space); // presses that button: not TAKE on the selection
  CHECK(o.host.took() == std::vector<std::string>{"1:hold"});
  type(button(o.rack, "strip1.hold"), Qt::Key_Right); // Next, on what is selected: using strip 1 selected it
  CHECK(o.host.took() == std::vector<std::string>{"1:cue_next", "1:take"});
  type(button(o.rack, "strip1.prev"), Qt::Key_2, QStringLiteral("2"));
  CHECK(o.rack.selection() == std::vector<core::StripId>{o.second});
  type(button(o.rack, "master.prev"), Qt::Key_1, QStringLiteral("1"));
  CHECK(o.rack.selection() == std::vector<core::StripId>{o.first});
}

TEST_CASE("T36: a macro dial goes back to its default from the keyboard too", "[dock][t36]") {
  Opened o;
  auto* dial = o.rack.findChild<QAbstractSlider*>(QStringLiteral("strip1.macro1"));
  REQUIRE(dial != nullptr);
  const int fallback = dial->value();
  dial->setValue(fallback + 100);
  type(dial, Qt::Key_Delete);
  CHECK(dial->value() == fallback);
}

TEST_CASE("A macro dial is dragged up and down like in a DAW, and Ctrl+click resets it", "[dock][macros]") {
  Opened o;
  auto* dial = o.rack.findChild<QAbstractSlider*>(QStringLiteral("strip1.macro1"));
  REQUIRE(dial != nullptr);
  const int fallback = dial->value();
  const auto mouse = [&](QEvent::Type type, QPoint at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
    const bool move = type == QEvent::MouseMove;
    const bool up = type == QEvent::MouseButtonRelease;
    QMouseEvent event(type,
                      at,
                      dial->mapToGlobal(at),
                      move ? Qt::NoButton : Qt::LeftButton,
                      up ? Qt::NoButton : Qt::LeftButton,
                      keys);
    QApplication::sendEvent(dial, &event);
  };
  const auto macros = [&] {
    std::vector<core::Verb> out;
    for (const auto& sent : std::exchange(o.host.sent, {})) {
      out.push_back(sent.command.verb);
    }
    return out;
  };
  o.host.sent.clear();

  // A click changes nothing, wherever on the dial it lands.
  for (const QPoint at : {QPoint(3, 3), QPoint(30, 5), QPoint(17, 32)}) {
    mouse(QEvent::MouseButtonPress, at);
    mouse(QEvent::MouseButtonRelease, at);
    CHECK(dial->value() == fallback);
  }
  settle(o.rack);
  CHECK(macros().empty());

  // Up is more, down is less, sideways nothing; it goes on outside the dial and stops at the ends.
  REQUIRE(dial->value() == 500);
  mouse(QEvent::MouseButtonPress, {10, 10});
  mouse(QEvent::MouseMove, {90, 10});
  CHECK(dial->value() == 500);
  mouse(QEvent::MouseMove, {10, -20}); // 30 of 150 pixels
  CHECK(dial->value() == 700);
  settle(o.rack);
  CHECK(dial->value() == 700); // the source's older value does not pull it back
  CHECK(macros().size() == 1);
  mouse(QEvent::MouseMove, {10, 10});
  CHECK(dial->value() == 500);
  mouse(QEvent::MouseMove, {10, -20}, Qt::ShiftModifier); // a tenth of it
  CHECK(dial->value() == 520);
  mouse(QEvent::MouseMove, {10, -900});
  CHECK(dial->value() == dial->maximum());
  mouse(QEvent::MouseMove, {10, -885}); // turning round answers at once
  CHECK(dial->value() == 900);
  mouse(QEvent::MouseMove, {10, 900});
  CHECK(dial->value() == dial->minimum());
  mouse(QEvent::MouseButtonRelease, {10, 900});
  mouse(QEvent::MouseMove, {10, 10}); // let go
  CHECK(dial->value() == dial->minimum());

  dial->setValue(fallback + 200);
  mouse(QEvent::MouseButtonPress, {5, 5}, Qt::ControlModifier);
  CHECK(dial->value() == fallback);
  mouse(QEvent::MouseMove, {5, -60}, Qt::ControlModifier); // and that is no drag
  CHECK(dial->value() == fallback);
  mouse(QEvent::MouseButtonRelease, {5, -60});
  settle(o.rack);
  CHECK(macros().size() == 1);

  // A take in the middle of a drag ends it: the old value is not carried into the new preset.
  mouse(QEvent::MouseButtonPress, {10, 10});
  core::copySnapshotText(o.host.strip(o.first).snapshot.macroNames[0], "Swirl");
  settle(o.rack);
  mouse(QEvent::MouseMove, {10, -50});
  CHECK(dial->value() == fallback);
  mouse(QEvent::MouseButtonRelease, {10, -50});
}

TEST_CASE("The tag box of a row gets shorter while one types", "[dock][filter]") {
  Opened o;
  o.rack.show();
  settle(o.rack);
  auto* tag = o.rack.findChild<QComboBox*>(QStringLiteral("strip1.filter.tag"));
  REQUIRE(tag != nullptr);
  REQUIRE(tag->completer() != nullptr);
  auto* list = tag->completer()->popup();
  const auto left = [&] {
    QStringList out;
    for (int i = 0; i < list->model()->rowCount(); ++i) {
      out << list->model()->index(i, 0).data().toString();
    }
    return out;
  };
  const auto sets = [&] {
    std::vector<std::string> out;
    for (const auto& sent : std::exchange(o.host.sent, {})) {
      CHECK(sent.command.args.text == "tag_filter");
      out.push_back(sent.command.args.value);
    }
    return out;
  };
  using Sets = std::vector<std::string>;
  REQUIRE(tag->count() == 4); // any, and three
  const QString any = tag->itemText(0);
  o.host.sent.clear();

  tag->showPopup();
  CHECK(list->isVisible());
  CHECK(left().size() == 4);
  CHECK(tag->lineEdit()->selectedText() == any); // typing replaces it
  type(tag, Qt::Key_L, QStringLiteral("L")); // anywhere in the word, whatever its capitals
  CHECK(tag->lineEdit()->text() == QStringLiteral("L"));
  CHECK(left().contains(QStringLiteral("calm")));
  CHECK(left().size() < 4);
  settle(o.rack);
  CHECK(tag->lineEdit()->text() == QStringLiteral("L")); // the refresh leaves the typing alone
  type(tag, Qt::Key_M, QStringLiteral("m"));
  CHECK(left() == QStringList{QStringLiteral("calm")});
  CHECK(shot(o.rack, "rack-tag-typed"));
  CHECK(sets().empty()); // nothing is sent until it is chosen
  type(tag, Qt::Key_Return);
  CHECK(sets() == Sets{"calm"}); // and Enter is not TAKE here
  CHECK_FALSE(list->isVisible());
  CHECK(tag->currentText() == QStringLiteral("calm"));

  // Esc, and Enter on something that is no tag, go back.
  for (const int key : {Qt::Key_Escape, Qt::Key_Return}) {
    tag->showPopup();
    type(tag, Qt::Key_Z, QStringLiteral("z"));
    type(tag, Qt::Key_1, QStringLiteral("1"));
    type(tag, key);
    CHECK(tag->currentText() == QStringLiteral("calm"));
    CHECK(sets().empty());
    CHECK_FALSE(list->isVisible());
  }

  // A line marked with the arrows, and a click on one.
  tag->showPopup();
  CHECK(left().size() == 4);
  list->setCurrentIndex(list->model()->index(1, 0));
  type(tag, Qt::Key_Return);
  CHECK(sets() == Sets{tag->itemText(1).toStdString()});
  tag->showPopup();
  emit list->clicked(list->model()->index(2, 0));
  CHECK(sets() == Sets{tag->itemText(2).toStdString()});

  // Emptied: any tag.
  tag->showPopup();
  type(tag, Qt::Key_Backspace);
  type(tag, Qt::Key_Return);
  CHECK(sets() == Sets{""});
  CHECK(tag->currentText() == any);
}

TEST_CASE("A knob is named after what it does in the preset on screen, and one that does nothing is off", "[dock][macros]") {
  Opened o;
  auto& s = o.host.strip(o.first).snapshot;
  auto* first = o.rack.findChild<QAbstractSlider*>(QStringLiteral("strip1.macro1"));
  auto* eighth = o.rack.findChild<QAbstractSlider*>(QStringLiteral("strip1.macro8"));
  REQUIRE(first != nullptr);
  REQUIRE(eighth != nullptr);
  CHECK(first->accessibleName() == QStringLiteral("Macro 1: Wave"));
  CHECK(allText(o.rack).contains(QStringLiteral("Wave")));

  // A take: another preset, with its own names, defaults and fewer controls.
  core::copySnapshotText(s.macroNames[0], "Swirl");
  s.macroNames[7][0] = '\0';
  s.macros[0] = s.macroDefaults[0] = 0.25F;
  settle(o.rack);
  CHECK(first->accessibleName() == QStringLiteral("Macro 1: Swirl"));
  CHECK(first->toolTip().contains(QStringLiteral("Swirl")));
  CHECK_FALSE(eighth->isEnabled());
  CHECK(eighth->toolTip().contains(o.host.text("MilkDOBS.Dock.Macro.Unused")));
  const int made = first->value();
  first->setValue(first->maximum());
  type(first, Qt::Key_Delete);
  CHECK(first->value() == made); // the new preset's default, not the old one's
  CHECK(shot(o.rack, "rack-macros"));
}

TEST_CASE("The filters of a row: what they send, what they say, and the mark on a closed row", "[dock][filter]") {
  Opened o;
  auto& s = o.host.strip(o.first).snapshot;
  s.presets = s.matches = 9795;
  s.filterPending = false;
  settle(o.rack);
  auto* text = o.rack.findChild<QLineEdit*>(QStringLiteral("strip1.filter.text"));
  auto* which = o.rack.findChild<QComboBox*>(QStringLiteral("strip1.filter.show"));
  auto* tag = o.rack.findChild<QComboBox*>(QStringLiteral("strip1.filter.tag"));
  auto* clear = o.rack.findChild<QPushButton*>(QStringLiteral("strip1.filter.clear"));
  auto* count = o.rack.findChild<QLabel*>(QStringLiteral("strip1.filter.count"));
  auto* mark = o.rack.findChild<QWidget*>(QStringLiteral("strip1.filtered"));
  REQUIRE((text != nullptr && which != nullptr && tag != nullptr && clear != nullptr && count != nullptr && mark != nullptr));
  CHECK_FALSE(clear->isEnabled());
  CHECK_FALSE(mark->isVisibleTo(&o.rack));
  CHECK(count->text() == o.host.text("MilkDOBS.Dock.Filter.all").arg(QLocale().toString(9795)));
  const auto sets = [&] {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& sent : std::exchange(o.host.sent, {})) {
      CHECK(sent.command.verb == core::Verb::Set);
      out.emplace_back(sent.command.args.text, sent.command.args.value);
    }
    return out;
  };
  using Sets = std::vector<std::pair<std::string, std::string>>;
  o.host.sent.clear();

  // Typing is sent after a pause or on Enter, once; Enter is not TAKE here, and a digit selects no row.
  for (const int key : {Qt::Key_G, Qt::Key_1}) {
    type(text, key, QString(QChar(key)).toLower());
  }
  settle(o.rack);
  CHECK(text->text() == QStringLiteral("g1")); // the older text the source still reports does not come back
  CHECK(sets().empty());
  type(text, Qt::Key_Return);
  CHECK(sets() == Sets{{"filter_text", "g1"}});
  core::copySnapshotText(s.filterText, "g1");
  s.filterOn = true;
  s.matches = 312;
  settle(o.rack);
  CHECK(sets().empty());
  CHECK(count->text() == o.host.text("MilkDOBS.Dock.Filter.count").arg(QLocale().toString(312), QLocale().toString(9795)));
  CHECK(clear->isEnabled());
  CHECK(mark->isVisibleTo(&o.rack));
  CHECK(mark->toolTip().contains(QStringLiteral("312")));
  CHECK(shot(o.rack, "rack-filter"));

  CHECK(which->count() == 5);
  CHECK(o.rack.set("strip1.filter.show", 2));
  CHECK(sets() == Sets{{"filter_show", "rated"}});
  CHECK(tag->count() == 4); // any, and the source's three
  CHECK(o.rack.set("strip1.filter.tag", 2));
  CHECK(sets() == Sets{{"tag_filter", "calm"}});

  // From elsewhere: a tag that no preset has any more is still shown.
  core::copySnapshotText(s.filterTag, "gone");
  core::copySnapshotText(s.filterText, "lotus");
  s.filterShow = static_cast<std::uint8_t>(core::LibraryTab::Favourites);
  settle(o.rack);
  CHECK(tag->currentText() == QStringLiteral("gone"));
  CHECK(text->text() == QStringLiteral("lotus"));
  CHECK(which->currentIndex() == 1);

  // Nothing matches: it says so, in the open row and on the closed one.
  s.matches = 0;
  settle(o.rack);
  CHECK(count->text() == o.host.text("MilkDOBS.Dock.Filter.none"));
  CHECK(mark->toolTip() == o.host.text("MilkDOBS.Dock.Filter.none"));
  CHECK(shot(o.rack, "rack-filter-none"));
  CHECK(o.rack.press("strip1.more"));
  settle(o.rack);
  CHECK(mark->isVisibleTo(&o.rack));
  CHECK(o.rack.findChild<QPushButton*>(QStringLiteral("strip1.select"))
            ->accessibleDescription()
            .contains(o.host.text("MilkDOBS.Dock.Filter.none")));
  CHECK(shot(o.rack, "rack-filter-closed"));
  CHECK(o.rack.press("strip1.more"));
  settle(o.rack);
  o.host.sent.clear();

  CHECK(o.rack.press("strip1.filter.clear"));
  CHECK(sets() == Sets{{"filter_text", ""}, {"filter_show", "all"}, {"tag_filter", ""}});
  CHECK(text->text().isEmpty());

  // Esc empties the box instead of cancelling a cue.
  text->setText(QStringLiteral("abc"));
  type(text, Qt::Key_Escape);
  CHECK(text->text().isEmpty());
  CHECK(sets().empty());
  type(text, Qt::Key_Return);
  CHECK(sets() == Sets{{"filter_text", ""}});
}

TEST_CASE("Every dock step of the host scripts finds its control", "[dock][host-scripts]") {
  struct Script {
    const char* name;
    std::uint32_t strips; // the sources its run has
  };
  for (const auto& [script, strips] :
       {Script{"m6-dock.txt", 2}, Script{"m6-dock-storm.txt", 2}, Script{"m6-crossfade.txt", 2}, Script{"m6-rack.txt", 2},
        Script{"m6-rack-reopen.txt", 2}, Script{"m6-dock-return.txt", 2}, Script{"m6-dock-float.txt", 2},
        Script{"m6-t30.txt", 12}, Script{"m6-t31.txt", 3}, Script{"m6-t32.txt", 4}, Script{"m6-t33.txt", 3},
        Script{"m6-t35.txt", 8}}) {
    FakeHost host;
    for (std::uint32_t i = 1; i <= strips; ++i) {
      host.add("Source " + std::to_string(i), i);
    }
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
      if (control.starts_with("library.")) {
        continue; // the library dock's own steps (TestHook sends them there)
      }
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
    CHECK((steps > 0 || QString::fromUtf8(script) == QStringLiteral("m6-dock-storm.txt") ||
           QString::fromUtf8(script) == QStringLiteral("m6-t31.txt")));
    if (QString::fromUtf8(script) == QStringLiteral("m6-t33.txt")) { // what the host run then measures is set up
      const auto first = core::StripId("uuid-1");
      CHECK(host.info(first).link == 1);
      CHECK(host.info("uuid-2").link == 1);
      CHECK(host.info("uuid-3").follow == first);
      CHECK(host.info("uuid-3").followOffsetBars == 2);
    }
  }
}

int main(int argc, char* argv[]) {
  QApplication app(argc, argv);
  QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion"))); // one look on every machine
  return Catch::Session().run(argc, argv);
}
