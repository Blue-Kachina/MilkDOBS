// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/RackRowWidget.h"

#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDial>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMimeData>
#include <QMouseEvent>
#include <QProgressBar>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "dock/RackWidget.h"
#include "dock/SourceDisplay.h"
#include "milkdobs/core/SettingsSchema.h"

namespace milkdobs::obs {

namespace {

constexpr int kPictureWidth = 112; // 16:9
constexpr int kPictureHeight = 63;
constexpr int kCueWidth = 192; // larger than LIVE: this is where a preset is judged before it is taken
constexpr int kCueHeight = 108;
constexpr int kCueFps = 15; // docs/04: the CUE deck renders no faster for a preview
constexpr int kPictureLingerMs = 500; // a picture scrolled out of view is kept this long
constexpr int kPictureRetryMs = 1000;
constexpr std::int64_t kSettingsReadNs = 500'000'000;

bool countsBars(core::StripSnapshot::Mode mode) {
  return mode == core::StripSnapshot::Mode::Beat || mode == core::StripSnapshot::Mode::Energy;
}

QLabel* caption(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setMinimumWidth(46); // "Texture" in OBS's font: the boxes after them line up
  return label;
}

QHBoxLayout* line(QVBoxLayout* into, int spacing = 4) {
  auto* layout = new QHBoxLayout;
  layout->setSpacing(spacing);
  into->addLayout(layout);
  return layout;
}

/// A badge whose colour comes from the theme. Links 1-4 use four different palette roles.
void colourBadge(QLabel* badge, std::uint32_t link) {
  static constexpr const char* kRoles[] = {"highlight", "link", "link-visited", "dark"};
  badge->setStyleSheet(link == 0 ? QString()
                                 : QStringLiteral("background: palette(%1); color: palette(highlighted-text); "
                                                  "border-radius: 3px; padding: 0 3px;")
                                       .arg(QLatin1String(kRoles[(link - 1) % 4])));
}

core::SelectMode selectModeOf(Qt::KeyboardModifiers keys) {
  return keys.testFlag(Qt::ShiftModifier)     ? core::SelectMode::Range
         : keys.testFlag(Qt::ControlModifier) ? core::SelectMode::Toggle
                                              : core::SelectMode::Replace;
}

constexpr int kTypingPauseMs = 400;

/// Every key stays in the box: Enter must not reach the rack, where it is TAKE. Esc empties it.
class FilterBox final : public QLineEdit {
public:
  using QLineEdit::QLineEdit;

protected:
  bool event(QEvent* event) override {
    if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
      event->accept(); // before OBS or the rack takes it
      return true;
    }
    return QLineEdit::event(event);
  }
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape) {
      clear();
      emit textEdited(QString());
    } else {
      QLineEdit::keyPressEvent(event);
    }
    event->accept();
  }
};

} // namespace

QPushButton* RackRowWidget::actionButton(
    QWidget* parent, const char* key, const QString& text, core::RackAction action, bool lights) {
  const QString label = rack_.t(key);
  auto* button = makeButton(parent, prefix_ + QString::fromUtf8(key).toLower(), text, label, lights);
  connect(button, &QPushButton::clicked, this, [this, button, action, label, lights] {
    if (lights) {
      button->setChecked(!button->isChecked()); // the lamp shows what the source does, not what was pressed
    }
    rack_.rowAct(id_, action, {}, label);
  });
  return button;
}

RackRowWidget::RackRowWidget(RackWidget& rack, const core::StripId& id, std::uint32_t position)
    : Card(nullptr, Fill::Closed), rack_(rack), id_(id), position_(position), prefix_(QStringLiteral("strip%1.").arg(position)) {
  setObjectName(QStringLiteral("rackRow"));
  setAcceptDrops(true);
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(6, 6, 6, 6);
  all->setSpacing(4);

  auto* body = line(all, 6);
  auto* words = new QVBoxLayout;
  words->setSpacing(1);
  auto* head = line(words);
  header_ = new ElidedButton(this);
  header_->setObjectName(prefix_ + QStringLiteral("select"));
  header_->setFlat(true);
  header_->setCheckable(true);
  header_->setMinimumHeight(kMinTarget);
  header_->setFocusPolicy(Qt::TabFocus);
  header_->setAutoDefault(false);
  QFont bold = header_->font();
  bold.setBold(true);
  header_->setFont(bold);
  // The name is a title that can be clicked, not a box; the row's edge shows the selection.
  header_->setStyleSheet(
      QStringLiteral("QPushButton { text-align: left; padding: 0px; margin: 0px; min-height: %1px; background: "
                     "transparent; border: 1px solid transparent; color: palette(window-text); }"
                     " QPushButton:hover, QPushButton:focus { border-color: palette(highlight); }")
          .arg(kMinTarget - 2)); // and the border
  connect(header_, &QPushButton::clicked, this, [this] {
    rack_.clickHeader(id_, selectModeOf(QGuiApplication::keyboardModifiers()));
  });
  head->addWidget(header_, 1);
  head->setContentsMargins(0, 0, 1, 0); // the tally right above the middle of the info button
  side_ = new QLabel(this);
  side_->setObjectName(prefix_ + QStringLiteral("sidebadge"));
  blacked_ = new QLabel(rack_.t("Blackout"), this); // a black picture must not look like a dead one
  blacked_->setStyleSheet(QStringLiteral("background: %1; color: %2; border-radius: 3px; padding: 0 4px;")
                              .arg(QLatin1String(kWhite), QLatin1String(kInk)));
  ignores_ = new QLabel(QStringLiteral("\u2298M"), this);
  ignores_->setAccessibleName(rack_.t("IgnoreMaster"));
  ignores_->setToolTip(rack_.t("IgnoreMaster.Help"));
  link_ = new QLabel(this);
  follows_ = new QLabel(this);
  tally_ = new TallyDot(this);
  tally_->setObjectName(prefix_ + QStringLiteral("tally"));
  funnel_ = new GlyphLabel(this, Glyph::Funnel);
  funnel_->setObjectName(prefix_ + QStringLiteral("filtered"));
  head->addWidget(funnel_);
  for (auto* badge : {blacked_, ignores_, side_, link_, follows_}) {
    head->addWidget(badge);
  }
  head->addWidget(tally_);

  buildSlot(live_, this, kPictureWidth, kPictureHeight, rack_.t("Live"));
  sideTag_ = new QLabel(live_.box);
  sideTag_->setObjectName(prefix_ + QStringLiteral("sidetag"));
  sideTag_->move(kTagInset, kTagInset);
  sideTag_->hide();
  level_ = new QProgressBar(this);
  level_->setOrientation(Qt::Vertical);
  level_->setRange(0, kSteps);
  level_->setTextVisible(false);
  level_->setFixedSize(6, kPictureHeight);
  level_->setStyleSheet(QStringLiteral("QProgressBar { background: palette(window); border: none; border-radius: 2px; }"
                                       " QProgressBar::chunk { background: %1; border: none; border-radius: 2px; }")
                            .arg(QLatin1String(kMeter)));
  level_->setAccessibleName(rack_.t("Level"));
  level_->setToolTip(rack_.t("Level"));
  body->addWidget(live_.box, 0, Qt::AlignTop);
  body->addWidget(level_, 0, Qt::AlignTop);
  preset_ = new ElidedLabel(this);
  cue_ = new ElidedLabel(this);
  status_ = new ElidedLabel(this);
  status_->hide();
  info_ = makeButton(this, prefix_ + QStringLiteral("info"), {}, rack_.t("Info"));
  setGlyph(info_, Glyph::Info);
  setLook(info_, {.height = kMinTarget, .width = kMinTarget, .quiet = true});
  connect(info_, &QPushButton::clicked, this, [this] { rack_.openInfo(id_, *info_); });
  auto* name = new QHBoxLayout;
  name->setContentsMargins(0, 0, kMinTarget - 4, 0); // the button's room; it is higher than the line: placeInfo()
  name->addWidget(preset_);
  preset_->installEventFilter(this);
  words->addLayout(name);
  words->addWidget(cue_);
  words->addWidget(status_);
  words->addStretch(1);
  body->addLayout(words, 1);

  auto* transport = line(all);
  auto* prev = actionButton(this, "Prev", {}, core::RackAction::Prev, false);
  auto* next = actionButton(this, "Next", {}, core::RackAction::Next, false);
  shuffle_ = actionButton(this, "Shuffle", {}, core::RackAction::Shuffle, true);
  hold_ = actionButton(this, "Hold", {}, core::RackAction::Hold, true);
  blackout_ = actionButton(this, "Blackout", {}, core::RackAction::Blackout, true);
  more_ = makeButton(this, prefix_ + QStringLiteral("more"), rack_.t("More"), rack_.t("More"), true);
  connect(more_, &QPushButton::clicked, this, [this] { rack_.toggleOpen(id_); });
  for (auto* button : {prev, next, shuffle_, hold_, blackout_, more_}) {
    setLook(button,
            {.height = kStageHeight,
             .lamp = button == hold_       ? Lamp::Amber
                     : button == blackout_ ? Lamp::White
                                           : Lamp::Lit});
    transport->addWidget(button, button == next ? 140 : 100); // as wide as the card, however wide that is
  }
  setGlyph(prev, Glyph::Previous);
  setGlyph(next, Glyph::Next);
  setGlyph(shuffle_, Glyph::Shuffle);
  setGlyph(hold_, Glyph::Pause);
  setGlyph(blackout_, Glyph::Blackout);
  buildDrawer();
  selectWhenUsed();
}

/// Whatever is used in a row selects it (docs/06 "Selection"), so that the edge is always round the row in hand.
void RackRowWidget::selectWhenUsed() {
  for (auto* button : findChildren<QPushButton*>()) {
    button->installEventFilter(&rack_); // Left and Right stay Prev and Next
    if (button != header_) { // which has its own rules
      connect(button, &QPushButton::pressed, this, [this] { rack_.useRow(id_); });
    }
  }
  for (auto* widget : findChildren<QWidget*>()) {
    if (qobject_cast<QAbstractSlider*>(widget) != nullptr || qobject_cast<QComboBox*>(widget) != nullptr ||
        qobject_cast<QAbstractSpinBox*>(widget) != nullptr || qobject_cast<QLineEdit*>(widget) != nullptr) {
      widget->installEventFilter(this);
    }
  }
}

bool RackRowWidget::eventFilter(QObject* watched, QEvent* event) {
  if (watched == preset_) {
    if (event->type() == QEvent::Move || event->type() == QEvent::Resize) {
      placeInfo();
    }
  } else if (event->type() == QEvent::MouseButtonPress) {
    rack_.useRow(id_);
  }
  return Card::eventFilter(watched, event);
}

/// On the line of the preset's name, and under the tally. No layout does that: the button is higher than the line.
void RackRowWidget::placeInfo() {
  const QRect line(preset_->mapTo(this, QPoint()), preset_->size());
  info_->move(width() - kMinTarget, line.top() + (line.height() - kMinTarget) / 2);
  info_->raise();
}

/// The row's own surface, its texts and its pictures: the same as its name.
void RackRowWidget::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    rack_.clickHeader(id_, selectModeOf(event->modifiers()));
  }
}

void RackRowWidget::buildSlot(PictureSlot& slot, QWidget* parent, int width, int height, const QString& word) {
  slot.box = new QWidget(parent);
  slot.box->setFixedSize(width, height);
  auto* box = new QVBoxLayout(slot.box);
  box->setContentsMargins(0, 0, 0, 0);
  slot.text = new QLabel(word, slot.box);
  slot.text->setAlignment(Qt::AlignCenter);
  slot.text->setStyleSheet(QStringLiteral("background: palette(dark); color: palette(bright-text);"));
  box->addWidget(slot.text);
}

/// How long auto waits: bars for Beat and Energy, seconds for Timed and Hybrid. The two are settings of their own.
class IntervalBox final : public QDoubleSpinBox {
public:
  explicit IntervalBox(QWidget* parent) : QDoubleSpinBox(parent) {
    setKeyboardTracking(false); // "30" is not first 3
  }
  /// `words`: "every %1 s".
  void setUnit(bool bars, const QString& words) {
    bars_ = bars;
    setDecimals(bars ? 0 : 2);
    setRange(1.0, bars ? 64.0 : 3600.0); // as the settings schema has them
    setPrefix(words.section(QStringLiteral("%1"), 0, 0));
    setSuffix(words.section(QStringLiteral("%1"), 1));
  }
  [[nodiscard]] bool inBars() const noexcept { return bars_; }
  [[nodiscard]] QString textFromValue(double value) const override { // "30", not "30.00"
    return locale().toString(value, 'f', QLocale::FloatingPointShortest);
  }

protected:
  void wheelEvent(QWheelEvent* event) override {
    if (hasFocus()) {
      QDoubleSpinBox::wheelEvent(event);
    } else {
      event->ignore(); // it is the rows that scroll
    }
  }

private:
  bool bars_ = false;
};

void RackRowWidget::buildDrawer() {
  drawer_ = new QWidget(this);
  auto* drawer = new QVBoxLayout(drawer_);
  drawer->setContentsMargins(0, 4, 0, 0);
  drawer->setSpacing(4);

  dropZone_ = new DropZone(drawer_);
  dropZone_->setObjectName(prefix_ + QStringLiteral("dropzone"));
  dropZone_->setText(rack_.t("DropZone"));
  dropZone_->setAccessibleName(rack_.t("DropZone"));
  dropZone_->setToolTip(rack_.t("DropZone.Help"));
  connect(dropZone_, &QPushButton::clicked, this, [this] { rack_.host().focusLibrary(); }); // this row is selected
  drawer->addWidget(dropZone_);
  buildCuePanel(drawer);

  auto* fadeLine = line(drawer);
  auto* fade = new ResetSlider(drawer_, 1.0);
  const QString fadeText = rack_.host().text("MilkDOBS.Fade");
  nameControl(fade, prefix_ + QStringLiteral("fade"), fadeText);
  fade->setToolTip(rack_.t("Fade.Help"));
  fade->setAccessibleDescription(rack_.t("Fade.Help"));
  fade_.bind(fade, [this](double v) { rack_.send(core::RackAction::Fade, core::TargetStrip{id_}, {.number = v}, {}); });
  fadeValue_ = new QLabel(drawer_);
  fadeValue_->setMinimumWidth(36);
  fadeValue_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  fadeLine->addWidget(caption(fadeText, drawer_));
  fadeLine->addWidget(fade, 1);
  fadeLine->addWidget(fadeValue_);
  sideCombo_ = new QComboBox(drawer_);
  nameControl(sideCombo_, prefix_ + QStringLiteral("side"), rack_.t("Side"));
  sideCombo_->addItem(rack_.t("Side.none"), QStringLiteral("none"));
  sideCombo_->addItem(QStringLiteral("A"), QStringLiteral("a"));
  sideCombo_->addItem(QStringLiteral("B"), QStringLiteral("b"));
  connect(sideCombo_, &QComboBox::activated, this, [this] {
    rack_.send(core::RackAction::Group,
               core::TargetStrip{id_},
               {.text = sideCombo_->currentData().toString().toStdString()},
               rack_.t("Side"));
  });
  fadeLine->addWidget(sideCombo_);

  auto* macros = line(drawer, 2);
  for (std::size_t i = 0; i < macros_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* cell = new QVBoxLayout;
    auto* dial = new ResetDial(drawer_, 0.0);
    nameControl(dial,
                prefix_ + QStringLiteral("macro%1").arg(number),
                QStringLiteral("%1 %2").arg(rack_.host().text("MilkDOBS.Macro")).arg(number));
    dial->setFixedSize(34, 34);
    dial->setAccessibleDescription(rack_.t("Macro.Help"));
    macros_[i].bind(dial, [this, number](double v) {
      rack_.send(core::RackAction::Macro,
                 core::TargetStrip{id_},
                 {.number = v, .index = static_cast<std::uint32_t>(number)},
                 {});
    });
    auto* name = new ElidedLabel(drawer_);
    name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    name->setCentred(true);
    macroNames_[i] = name;
    cell->addWidget(dial, 0, Qt::AlignCenter);
    cell->addWidget(name);
    macros->addLayout(cell, 1);
  }

  auto* driftLine = line(drawer);
  auto* drift = new ResetSlider(drawer_, 0.0);
  nameControl(drift, prefix_ + QStringLiteral("drift"), rack_.host().text("MilkDOBS.Drift"));
  drift->setToolTip(rack_.t("Drift.Help"));
  drift->setAccessibleDescription(rack_.t("Drift.Help"));
  drift_.bind(drift, [this](double v) {
    driftShown_ = v; // the settings are read seldom: do not put the old value back meanwhile
    rack_.send(core::RackAction::MacroDrift, core::TargetStrip{id_}, {.number = v}, {});
  });
  driftValue_ = new QLabel(drawer_);
  driftValue_->setMinimumWidth(36);
  driftValue_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  driftEvery_ = new QComboBox(drawer_);
  nameControl(driftEvery_, prefix_ + QStringLiteral("driftEvery"), rack_.host().text("MilkDOBS.DriftEvery"));
  for (const char* every : {"beat", "bar", "4bars"}) {
    const std::string key = std::string("MilkDOBS.DriftEvery.") + every;
    driftEvery_->addItem(rack_.host().text(key.c_str()), QString::fromLatin1(every));
  }
  connect(driftEvery_, &QComboBox::activated, this, [this] {
    rack_.send(core::RackAction::MacroDriftEvery,
               core::TargetStrip{id_},
               {.text = driftEvery_->currentData().toString().toStdString()},
               rack_.host().text("MilkDOBS.DriftEvery") + QStringLiteral(": ") + driftEvery_->currentText());
  });
  driftLine->addWidget(caption(rack_.t("Drift"), drawer_));
  driftLine->addWidget(drift, 1);
  driftLine->addWidget(driftValue_);
  driftLine->addWidget(driftEvery_);

  buildFilters(drawer);

  auto* more = line(drawer);
  summary_ = new ElidedLabel(drawer_);
  setup_ = makeButton(drawer_, prefix_ + QStringLiteral("setup"), rack_.t("Setup"), rack_.t("Setup.Help"), true);
  setup_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  connect(setup_, &QPushButton::clicked, this, [this] { rack_.toggleSetup(); });
  more->addWidget(summary_, 1);
  more->addWidget(setup_);

  setupBox_ = new QWidget(drawer_);
  drawer->addWidget(setupBox_);
  auto* setup = new QVBoxLayout(setupBox_);
  setup->setContentsMargins(0, 0, 0, 0);
  setup->setSpacing(4);
  auto* audio = line(setup);
  audio->addWidget(caption(rack_.t("Audio"), setupBox_));
  audio_ = new QComboBox(setupBox_);
  nameControl(audio_, prefix_ + QStringLiteral("audio"), rack_.host().text("MilkDOBS.AudioInput"));
  audio_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  audio_->setMinimumContentsLength(8);
  connect(audio_, &QComboBox::activated, this, [this] {
    const QString id = audio_->currentData().toString();
    const bool named = id != QStringLiteral("none") && !id.startsWith(QStringLiteral("mix:"));
    rack_.send(core::RackAction::AudioInput,
               core::TargetStrip{id_},
               {.text = id.toStdString()},
               rack_.host().text("MilkDOBS.AudioInput"));
    rack_.host().nameAudioInput(id_, named ? audio_->currentText().toStdString() : std::string());
  });
  audio->addWidget(audio_, 1);
  beat_ = new QLabel(QStringLiteral("\u25CB"), setupBox_);
  beat_->setAccessibleName(rack_.t("Beat"));
  beat_->setToolTip(rack_.t("Beat"));
  audio->addWidget(beat_);

  auto* texture = line(setup);
  texture->addWidget(caption(rack_.t("Texture"), setupBox_));
  texture_ = new QComboBox(setupBox_);
  nameControl(texture_, prefix_ + QStringLiteral("texture"), rack_.host().text("MilkDOBS.TextureInput"));
  texture_->setToolTip(rack_.t("Texture.Help"));
  texture_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  texture_->setMinimumContentsLength(8);
  connect(texture_, &QComboBox::activated, this, [this] {
    rack_.send(core::RackAction::TextureInput,
               core::TargetStrip{id_},
               {.text = texture_->currentData().toString().toStdString()},
               rack_.t("Texture") + QStringLiteral(": ") + texture_->currentText());
  });
  texture->addWidget(texture_, 1);

  auto* mode = line(setup);
  mode->addWidget(caption(rack_.t("Auto"), setupBox_));
  auto_ = new QComboBox(setupBox_);
  nameControl(auto_, prefix_ + QStringLiteral("auto"), rack_.host().text("MilkDOBS.Auto"));
  for (const char* name : {"manual", "timed", "beat", "hybrid", "energy"}) {
    auto_->addItem(rack_.host().text((std::string("MilkDOBS.Auto.") + name).c_str()), QString::fromUtf8(name));
  }
  connect(auto_, &QComboBox::activated, this, [this] {
    rack_.send(core::RackAction::AutoMode,
               core::TargetStrip{id_},
               {.text = auto_->currentData().toString().toStdString()},
               rack_.host().text("MilkDOBS.Auto"));
  });
  mode->addWidget(auto_);
  interval_ = new IntervalBox(setupBox_);
  nameControl(interval_, prefix_ + QStringLiteral("interval"), rack_.t("Interval"));
  interval_->setFocusPolicy(Qt::StrongFocus); // typing a number needs a click to be enough
  connect(interval_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    rack_.send(interval_->inBars() ? core::RackAction::IntervalBars : core::RackAction::IntervalSeconds,
               core::TargetStrip{id_},
               {.number = value},
               rack_.t("Auto") + QStringLiteral(": ") + interval_->text());
  });
  mode->addWidget(interval_);
  held_ = new QLabel(rack_.t("Interval.hold"), setupBox_);
  mode->addWidget(held_);
  mode->addStretch(1);

  auto* links = line(setup);
  links->addWidget(caption(rack_.t("Link"), setupBox_));
  linkCombo_ = new QComboBox(setupBox_);
  nameControl(linkCombo_, prefix_ + QStringLiteral("link"), rack_.t("Link"));
  linkCombo_->addItem(rack_.t("Link.none"), QStringLiteral("0"));
  for (int n = 1; n <= static_cast<int>(core::kMaxLink); ++n) {
    linkCombo_->addItem(rack_.t("Link.n").arg(n), QString::number(n));
  }
  connect(linkCombo_, &QComboBox::activated, this, [this] {
    rack_.send(core::RackAction::Link,
               core::TargetStrip{id_},
               {.number = linkCombo_->currentData().toString().toDouble()},
               rack_.t("Link"));
  });
  links->addWidget(linkCombo_, 1);
  ignoreMaster_ =
      actionButton(setupBox_, "IgnoreMaster", rack_.t("IgnoreMaster"), core::RackAction::IgnoreMaster, true);
  ignoreMaster_->setToolTip(rack_.t("IgnoreMaster.Help"));
  links->addWidget(ignoreMaster_);

  auto* follows = line(setup);
  follows->addWidget(caption(rack_.t("Follow"), setupBox_));
  followCombo_ = new QComboBox(setupBox_);
  nameControl(followCombo_, prefix_ + QStringLiteral("follow"), rack_.t("Follow"));
  followCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  followCombo_->setMinimumContentsLength(8);
  followOffset_ = new QSpinBox(setupBox_);
  nameControl(followOffset_, prefix_ + QStringLiteral("followbars"), rack_.t("Follow.offset"));
  followOffset_->setRange(0, static_cast<int>(core::kMaxFollowOffsetBars));
  followOffset_->setSuffix(QStringLiteral(" ") + rack_.t("Follow.bars"));
  followOffset_->setFocusPolicy(Qt::StrongFocus); // typing a number needs a click to be enough
  followOffset_->setKeyboardTracking(false);
  const auto follow = [this](const QString& source) {
    rack_.send(core::RackAction::Follow,
               core::TargetStrip{id_},
               {.number = static_cast<double>(followOffset_->value()), .text = source.toStdString()},
               rack_.t("Follow"));
  };
  connect(followCombo_, &QComboBox::activated, this, [this, follow] {
    const QString source = followCombo_->currentData().toString();
    follow(source);
    if (!source.isEmpty() && auto_->currentData().toString() != QStringLiteral("manual")) {
      rack_.say(rack_.t("Follow.manual")); // its own auto would keep picking over the copies
    }
  });
  connect(followOffset_, &QSpinBox::valueChanged, this, [this, follow] {
    if (!follow_.empty()) {
      follow(qs(follow_));
    }
  });
  follows->addWidget(followCombo_, 1);
  follows->addWidget(followOffset_);

  drawer_->hide();
  static_cast<QVBoxLayout*>(layout())->addWidget(drawer_);
}

/// What Next, Random and auto pick from (docs/06 "Filters"). The library has the same three.
void RackRowWidget::buildFilters(QVBoxLayout* into) {
  auto* title = line(into);
  auto* name = makeButton(drawer_, prefix_ + QStringLiteral("filter.open"), rack_.t("Filter"), rack_.t("Filter.open"));
  name->setToolTip(rack_.t("Filter.open.Help") + QLatin1Char('\n') + rack_.t("Filter.Help"));
  setLook(name, {.height = kMinTarget, .flat = true});
  setGlyph(name, Glyph::GoTo, 14);
  name->setIconSize({14, 14});
  name->setLayoutDirection(Qt::RightToLeft); // the arrow after the word
  name->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  connect(name, &QPushButton::clicked, this, [this] { openFilterInLibrary(); });
  title->addWidget(name);
  filterCount_ = new ElidedLabel(drawer_);
  filterCount_->setObjectName(prefix_ + QStringLiteral("filter.count"));
  title->addWidget(filterCount_, 1);
  filterClear_ = makeButton(
      drawer_, prefix_ + QStringLiteral("filter.clear"), rack_.t("Filter.clear"), rack_.t("Filter.clear.Help"));
  setLook(filterClear_, {.height = kMinTarget});
  filterClear_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  title->addWidget(filterClear_);

  auto* boxes = line(into);
  filterText_ = new FilterBox(drawer_);
  nameControl(filterText_, prefix_ + QStringLiteral("filter.text"), rack_.t("Filter.text"));
  filterText_->setToolTip(rack_.t("Filter.text.Help"));
  filterText_->setPlaceholderText(rack_.t("Filter.text"));
  filterText_->setFocusPolicy(Qt::StrongFocus);
  filterText_->setMaxLength(120);
  filterTyped_ = new QTimer(this);
  filterTyped_->setSingleShot(true);
  filterTyped_->setInterval(kTypingPauseMs);
  connect(filterText_, &QLineEdit::textEdited, this, [this] { filterTyped_->start(); });
  connect(filterText_, &QLineEdit::editingFinished, this, [this] {
    if (filterTyped_->isActive()) {
      sendFilterText();
    }
  });
  connect(filterTyped_, &QTimer::timeout, this, [this] { sendFilterText(); });
  boxes->addWidget(filterText_, 3);

  const auto combo = [&](QComboBox* box, const char* id, const char* key) {
    nameControl(box, prefix_ + QString::fromLatin1(id), rack_.t(key));
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(6);
    box->setMaxVisibleItems(20);
    boxes->addWidget(box, 2);
    return box;
  };
  filterShow_ = combo(new QComboBox(drawer_), "filter.show", "Filter.show");
  for (const auto tab : {core::LibraryTab::All, core::LibraryTab::Favourites, core::LibraryTab::Rated,
                         core::LibraryTab::Recent, core::LibraryTab::Originals}) {
    const std::string id(core::libraryTabName(tab));
    filterShow_->addItem(rack_.host().text(("MilkDOBS.Library.Tab." + id).c_str()), qs(id));
  }
  connect(filterShow_, &QComboBox::activated, this, [this] {
    rack_.send(core::RackAction::FilterShow,
               core::TargetStrip{id_},
               {.text = filterShow_->currentData().toString().toStdString()},
               rack_.t("Filter"));
  });
  filterTag_ = new PickBox(drawer_);
  combo(filterTag_, "filter.tag", "Filter.tag");
  filterTag_->setFocusPolicy(Qt::StrongFocus); // for typing
  filterTag_->setToolTip(rack_.t("Filter.tag.Help"));
  filterTag_->addItem(rack_.t("Filter.tag.any"), QString());
  connect(filterTag_, &QComboBox::activated, this, [this] {
    rack_.send(core::RackAction::FilterTag,
               core::TargetStrip{id_},
               {.text = filterTag_->currentData().toString().toStdString()},
               rack_.t("Filter"));
  });
  connect(filterClear_, &QPushButton::clicked, this, [this] {
    filterTyped_->stop();
    const QSignalBlocker quiet(filterText_);
    filterText_->clear();
    filterTag_->settle();
    rack_.send(core::RackAction::FilterClear, core::TargetStrip{id_}, {}, rack_.t("Filter.clear.Help"));
  });
}

/// The library with the same three filters. What is typed counts, also when it has not been sent yet.
void RackRowWidget::openFilterInLibrary() {
  if (filterTyped_->isActive()) {
    sendFilterText();
  }
  core::PresetFilter filter;
  filter.text = filterText_->text().trimmed().toStdString();
  filter.show = core::parseLibraryTab(filterShow_->currentData().toString().toStdString()).value_or(core::LibraryTab::All);
  filter.tag = filterTag_->currentData().toString().toStdString();
  rack_.host().showInLibrary(filter);
}

void RackRowWidget::sendFilterText() {
  filterTyped_->stop();
  rack_.send(core::RackAction::FilterText,
             core::TargetStrip{id_},
             {.text = filterText_->text().trimmed().toStdString()},
             rack_.t("Filter"));
}

void RackRowWidget::showFilters(const core::RackRow& row) {
  // Only a change is shown, and never under somebody's typing.
  if (row.filterText != filterTextShown_ && !filterTyped_->isActive()) {
    filterTextShown_ = row.filterText;
    if (filterText_->text().trimmed() != qs(row.filterText)) {
      const QSignalBlocker quiet(filterText_);
      filterText_->setText(qs(row.filterText));
    }
  }
  if (!filterShow_->view()->isVisible()) {
    filterShow_->setCurrentIndex(static_cast<int>(row.filterShow));
  }
  if (!filterTag_->choosing()) {
    if (filterTag_->findData(qs(row.filterTag)) < 0) { // one that no preset has, or not read yet
      filterTag_->addItem(qs(row.filterTag), qs(row.filterTag));
    }
    filterTag_->setCurrentIndex(filterTag_->findData(qs(row.filterTag)));
  }
  filterClear_->setEnabled(row.filterOn);
  const QLocale locale;
  const QString all = locale.toString(row.presets);
  const bool none = row.filterOn && !row.filterPending && row.matches == 0;
  filterCount_->setLine(!row.filterOn ? rack_.t("Filter.all").arg(all)
                        : none        ? rack_.t("Filter.none")
                                      : rack_.t("Filter.count").arg(locale.toString(row.matches), all));
  filterCount_->setTone(none ? ElidedLabel::Tone::Plain : ElidedLabel::Tone::Muted);
}

/// What a cue that waits is for: see it, then take it, cut to it or drop it.
void RackRowWidget::buildCuePanel(QVBoxLayout* into) {
  cuePanel_ = new QWidget(drawer_);
  into->addWidget(cuePanel_);
  cuePanel_->hide();
  auto* cueLine = new QHBoxLayout(cuePanel_);
  cueLine->setContentsMargins(0, 0, 0, 0);
  cueLine->setSpacing(6);
  buildSlot(upNext_, cuePanel_, kCueWidth, kCueHeight, rack_.t("CuePreview.off"));
  upNext_.box->setObjectName(prefix_ + QStringLiteral("cuepicture"));
  upNext_.box->setAccessibleName(rack_.t("CuePreview"));
  cueLine->addWidget(upNext_.box, 0, Qt::AlignTop);
  auto* beside = new QVBoxLayout;
  beside->setSpacing(3);
  cueLine->addLayout(beside, 1);

  auto* takes = line(beside);
  take_ = actionButton(cuePanel_, "Take", rack_.t("Take"), core::RackAction::Take, false);
  cut_ = actionButton(cuePanel_, "Cut", rack_.t("Cut"), core::RackAction::Cut, false);
  cut_->setToolTip(rack_.t("Cut.Help"));
  setLook(take_, {.height = kStageHeight});
  setLook(cut_, {.height = kStageHeight});
  takes->addWidget(take_, 180); // the one to hit
  takes->addWidget(cut_, 100);

  auto* others = line(beside);
  auto* back = actionButton(cuePanel_, "Back", {}, core::RackAction::Back, false);
  auto* random = actionButton(cuePanel_, "Random", {}, core::RackAction::Random, false);
  setGlyph(back, Glyph::Back);
  setGlyph(random, Glyph::Dice);
  auto* choices = line(beside);
  cuePreview_ = makeButton(
      cuePanel_, prefix_ + QStringLiteral("cuepreview"), rack_.t("CuePreview.short"), rack_.t("CuePreview"), true);
  cuePreview_->setToolTip(rack_.t("CuePreview.Help"));
  connect(cuePreview_, &QPushButton::clicked, this, [this] { rack_.toggleCuePreview(id_); });
  auto* cancel = actionButton(cuePanel_, "Cancel", rack_.t("Cancel"), core::RackAction::Cancel, false);
  cancel->setToolTip(rack_.t("Cancel.Help"));
  for (auto* button : {back, random, cuePreview_, cancel}) {
    setLook(button, {.height = button == back || button == random ? kStageHeight : kMinTarget + 2});
  }
  others->addWidget(back);
  others->addWidget(random);
  choices->addWidget(cuePreview_);
  choices->addWidget(cancel);
}

/// Only what somebody asked for, or what went wrong: an automatic change says nothing beforehand.
void RackRowWidget::showCue(const core::RackRow& row, std::int64_t nowNs) {
  const QString cue = qs(row.cuePreset);
  const bool preparing = row.cueLabel == core::CueLabel::Preparing || row.cueLabel == core::CueLabel::ArmedWaiting;
  if (!preparing || preparing_ != row.cuePreset) {
    preparing_ = preparing ? row.cuePreset : std::string();
    preparingSince_ = nowNs;
  }
  QString text;
  switch (row.cueLabel) {
    case core::CueLabel::Removed:
      text = rack_.t("Cue.removed");
      break;
    case core::CueLabel::SourceProblem:
      text = QStringLiteral("\u26A0 ") + (row.statusText.empty() ? rack_.t("Cue.problem") : qs(row.statusText));
      break;
    case core::CueLabel::Failed:
      text = QStringLiteral("\u2717 ") + rack_.t("Cue.failed").arg(cue);
      break;
    case core::CueLabel::Empty:
      break;
    case core::CueLabel::Preparing:
    case core::CueLabel::ArmedWaiting:
      text = rack_.t("Cue.preparing").arg(cue, QString::number(static_cast<double>(nowNs - preparingSince_) * 1e-9, 'f', 1));
      break;
    case core::CueLabel::Ready:
      text = rack_.t("Cue.ready").arg(cue);
      break;
    case core::CueLabel::Armed: {
      // A take on the next drop has no time to count down to.
      const double seconds = static_cast<double>(std::max<std::int64_t>(0, row.armedBoundaryNs - nowNs)) * 1e-9;
      text = seconds < 600.0 ? rack_.t("Cue.in").arg(cue, QString::number(seconds, 'f', 1))
                             : rack_.t("Cue.on").arg(cue,
                                                     rack_.host().text(("MilkDOBS.Quantize." +
                                                                        std::string(core::quantizeName(row.quantize)))
                                                                           .c_str()));
      break;
    }
  }
  const bool trouble = row.cueLabel == core::CueLabel::Removed || row.cueLabel == core::CueLabel::SourceProblem ||
                       row.cueLabel == core::CueLabel::Failed;
  if (!trouble && !row.cueByHand) {
    text.clear();
  }
  cue_->setLine(text);
  cue_->setTone(trouble ? ElidedLabel::Tone::Plain : ElidedLabel::Tone::Muted);
  const bool extra = !row.statusText.empty() && row.cueLabel != core::CueLabel::SourceProblem &&
                     row.cueLabel != core::CueLabel::Removed;
  status_->setLine(extra ? QStringLiteral("\u26A0 ") + qs(row.statusText) : QString());
  status_->setVisible(extra);
}

/// A knob says what it does in the LIVE preset, and cannot be turned when that is nothing.
void RackRowWidget::nameMacro(std::size_t index, const core::RackRow& row) {
  auto* dial = static_cast<ResetDial*>(macros_[index].widget);
  const bool used = !row.macroNames[index].empty();
  dial->setFallback(static_cast<double>(row.macroDefaults[index]));
  dial->setEnabled(used);
  const QString number = QStringLiteral("%1 %2").arg(rack_.host().text("MilkDOBS.Macro")).arg(index + 1);
  const QString name = used ? number + QStringLiteral(": ") + qs(row.macroNames[index]) : number;
  const QString help = name + QLatin1Char('\n') + rack_.t(used ? "Macro.Help" : "Macro.Unused");
  if (dial->toolTip() == help) {
    return;
  }
  dial->setSliderDown(false); // a drag ends with its preset: it must not carry the old value into the new one
  dial->setAccessibleName(name);
  dial->setAccessibleDescription(rack_.t(used ? "Macro.Help" : "Macro.Unused"));
  dial->setToolTip(help);
  auto* label = macroNames_[index];
  label->setLine(used ? qs(row.macroNames[index]) : QStringLiteral("\u2013"));
  label->setToolTip(help);
  label->setTone(used ? ElidedLabel::Tone::Plain : ElidedLabel::Tone::Muted);
}

void RackRowWidget::showDrawer(const core::RackRow& row, const core::StripSnapshot& snapshot) {
  // Out first, then in: with both there for a moment the row is laid out too tall and jumps.
  QWidget* const out = row.cueWaits ? static_cast<QWidget*>(dropZone_) : cuePanel_;
  QWidget* const in = row.cueWaits ? cuePanel_ : static_cast<QWidget*>(dropZone_);
  out->hide();
  in->show();
  cuePreview_->setChecked(!row.cuePreviewOff);
  setup_->setChecked(rack_.setupOpen());
  setupBox_->setVisible(rack_.setupOpen());
  fade_.refresh(static_cast<double>(row.fade));
  fadeValue_->setText(QStringLiteral("%1%").arg(static_cast<int>(std::lround(fade_.widget->value() * 100.0 / kSteps))));
  for (std::size_t i = 0; i < macros_.size(); ++i) {
    nameMacro(i, row);
    macros_[i].refresh(static_cast<double>(row.macros[i]));
  }
  const bool armed = row.cueLabel == core::CueLabel::Armed; // pressing Take again fires at once
  const QString take = rack_.t(armed ? "TakeNow" : "Take");
  if (take_->text() != take) {
    take_->setText(take);
    take_->setAccessibleName(take);
    take_->setToolTip(take);
  }
  setLook(take_, {.height = kStageHeight, .armed = armed});
  take_->setEnabled(row.takeEnabled);
  cut_->setEnabled(row.takeEnabled);
  if (!sideCombo_->view()->isVisible()) {
    sideCombo_->setCurrentIndex(static_cast<int>(row.group));
  }
  showFilters(row);
  beat_->setText(snapshot.bpm > 0.0F && snapshot.beatPhase < 0.2F ? QStringLiteral("\u25CF")
                                                                  : QStringLiteral("\u25CB"));
  if (!auto_->view()->isVisible()) {
    auto_->setCurrentIndex(static_cast<int>(snapshot.mode));
  }
  held_->setVisible(row.mode == core::ModeLabel::Hold);
  if (snapshot.mode != modeShown_) {
    modeShown_ = snapshot.mode;
    audioReadNs_ = 0; // the interval may be the other one now
  }
  if (!linkCombo_->view()->isVisible()) {
    linkCombo_->setCurrentIndex(static_cast<int>(row.link));
  }

  std::vector<std::pair<QString, QString>> others{{rack_.t("Follow.none"), QString()}};
  for (const auto& strip : rack_.strips()) {
    if (strip.info.id != id_) {
      others.emplace_back(QStringLiteral("%1  %2").arg(strip.info.position).arg(QString::fromUtf8(strip.snapshot.name)),
                          qs(strip.info.id));
    }
  }
  follow_ = row.follows;
  refreshCombo(followCombo_, others, qs(row.follows));
  followOffset_->setEnabled(!follow_.empty());
  // Set the box only when the bus's value changed, so that a number typed before choosing whom to follow stays.
  const auto offset = static_cast<std::int64_t>(follow_.empty() ? -1 : row.followOffsetBars);
  if (offset >= 0 && offset != followOffsetShown_ && !followOffset_->hasFocus()) {
    const QSignalBlocker quiet(followOffset_);
    followOffset_->setValue(static_cast<int>(offset));
  }
  followOffsetShown_ = offset;

  drift_.refresh(driftShown_); // every tick: a moved slider sends from here
  driftValue_->setText(QStringLiteral("%1%").arg(static_cast<int>(std::lround(drift_.widget->value() * 100.0 / kSteps))));

  // Settings are read from the source, not from its snapshot: seldom is enough.
  const std::int64_t now = rack_.host().nowNs();
  if (audioReadNs_ != 0 && now - audioReadNs_ < kSettingsReadNs) {
    return;
  }
  audioReadNs_ = now;
  const RowSettings settings = rack_.host().settingsOf(id_);
  std::vector<std::pair<QString, QString>> inputs;
  for (const auto& choice : rack_.host().audioInputs()) {
    inputs.emplace_back(qs(choice.name), qs(choice.id));
  }
  refreshCombo(audio_, inputs, qs(settings.audioId));
  std::vector<std::pair<QString, QString>> textures;
  for (const auto& choice : rack_.host().textureInputs(id_)) {
    textures.emplace_back(qs(choice.name), qs(choice.id));
  }
  refreshCombo(texture_, textures, qs(settings.textureId));
  showInterval(snapshot.mode, settings);
  driftShown_ = settings.drift;
  if (!driftEvery_->view()->isVisible()) { // not while somebody is choosing
    driftEvery_->setCurrentIndex(driftEvery_->findData(qs(settings.driftEvery)));
  }
  std::vector<std::pair<QString, QString>> tags{{rack_.t("Filter.tag.any"), QString()}};
  bool listed = row.filterTag.empty();
  for (const auto& tag : settings.tags) {
    tags.emplace_back(qs(tag), qs(tag));
    listed = listed || tag == row.filterTag;
  }
  if (!listed) {
    tags.emplace_back(qs(row.filterTag), qs(row.filterTag));
  }
  refreshCombo(filterTag_, tags, qs(row.filterTag));
  QString interval;
  switch (row.mode) {
    case core::ModeLabel::Hold:
      interval = rack_.t("Interval.hold");
      break;
    case core::ModeLabel::Manual:
      break;
    case core::ModeLabel::Timed:
    case core::ModeLabel::Hybrid:
      interval = rack_.t("Interval.seconds").arg(QString::number(settings.intervalSeconds, 'g', 4));
      break;
    case core::ModeLabel::Beat:
    case core::ModeLabel::Energy:
      interval = rack_.t("Interval.bars").arg(settings.intervalBars);
      break;
  }
  QStringList summary;
  for (const auto& [name, id] : inputs) {
    if (id == qs(settings.audioId)) {
      summary << name;
    }
  }
  summary << (interval.isEmpty() ? auto_->currentText() : auto_->currentText() + QStringLiteral(", ") + interval);
  summary_->setLine(summary.join(QStringLiteral(" \u00B7 ")));
}

void RackRowWidget::showInterval(core::StripSnapshot::Mode mode, const RowSettings& settings) {
  interval_->setVisible(mode != core::StripSnapshot::Mode::Manual);
  if (interval_->hasFocus() && interval_->inBars() == countsBars(mode)) {
    return; // somebody is typing
  }
  const QSignalBlocker quiet(interval_);
  const bool bars = countsBars(mode);
  interval_->setUnit(bars, rack_.t(bars ? "Interval.bars" : "Interval.seconds"));
  interval_->setValue(bars ? settings.intervalBars : settings.intervalSeconds);
}

/// A or B in the thumbnail's corner; without a thumbnail, in the title's line.
void RackRowWidget::showSide(const core::RackRow& row) {
  const bool any = row.group != core::CrossfadeGroup::None;
  if (row.group != sideShown_ || (any && sideImage_.devicePixelRatio() != devicePixelRatioF())) {
    sideShown_ = row.group;
    const QChar letter = row.group == core::CrossfadeGroup::A ? QLatin1Char('A') : QLatin1Char('B');
    sideImage_ = any ? sideTag(letter, devicePixelRatioF()) : QImage();
    const QString name = any ? rack_.t("Side") + QLatin1Char(' ') + letter : QString();
    for (auto* label : {side_, sideTag_}) {
      label->setPixmap(QPixmap::fromImage(sideImage_));
      label->setAccessibleName(name);
      label->setToolTip(name);
      label->adjustSize();
    }
    if (live_.picture != nullptr) {
      live_.picture->setProperty(kTagProperty, sideImage_);
    }
  }
  side_->setVisible(any && !row.thumbnail);
  sideTag_->setVisible(any && live_.picture == nullptr);
}

QString RackRowWidget::titleText() const {
  return header_->accessibleName();
}

QString RackRowWidget::tallyText() const {
  return rack_.t(tally_->state() == TallyDot::State::Program   ? "Program"
                 : tally_->state() == TallyDot::State::Preview ? "Preview"
                                                               : "Off");
}

void RackRowWidget::present(const core::RackRow& row,
                            const core::StripSnapshot& snapshot,
                            std::int64_t nowNs) {
  const QString title = QStringLiteral("%1  %2").arg(row.position).arg(qs(row.name));
  if (header_->text() != title) {
    header_->setText(title);
    header_->setAccessibleName(title);
    header_->setToolTip(title);
  }
  header_->setChecked(row.selected);

  showSide(row);
  blacked_->setVisible(row.blackout);
  ignores_->setVisible(row.ignoreMaster);
  const bool nothing = row.filterOn && !row.filterPending && row.matches == 0;
  const QLocale locale;
  const QString filtered = !row.filterOn ? QString()
                           : nothing     ? rack_.t("Filter.none")
                                         : rack_.t("Filter.on").arg(locale.toString(row.matches), locale.toString(row.presets));
  funnel_->setToolTip(filtered);
  funnel_->setAccessibleName(filtered);
  funnel_->setWarning(nothing);
  funnel_->setVisible(row.filterOn);
  ignoreMaster_->setChecked(row.ignoreMaster);
  const QString linkText = row.link == 0 ? QString() : QStringLiteral("\u26D3%1").arg(row.link);
  if (link_->text() != linkText) {
    link_->setText(linkText);
    link_->setToolTip(row.link == 0 ? QString() : rack_.t("Link.n").arg(row.link));
    colourBadge(link_, row.link);
  }
  link_->setVisible(row.link != 0);
  follows_->setText(row.follows.empty() ? QString() : QStringLiteral("\u21E2%1").arg(row.followsPosition));
  follows_->setToolTip(row.follows.empty() ? QString()
                                           : rack_.t("Follow.of").arg(row.followsPosition).arg(row.followOffsetBars));
  follows_->setVisible(!row.follows.empty());
  tally_->setState(row.tally == core::StripSnapshot::Tally::Program   ? TallyDot::State::Program
                   : row.tally == core::StripSnapshot::Tally::Preview ? TallyDot::State::Preview
                                                                      : TallyDot::State::Off);
  const QString onAir = rack_.t(row.tally == core::StripSnapshot::Tally::Program   ? "Program.Help"
                                : row.tally == core::StripSnapshot::Tally::Preview ? "Preview.Help"
                                                                                   : "Off.Help");
  if (tally_->toolTip() != onAir) {
    tally_->setToolTip(onAir);
  }
  // The header is the row's first Tab stop: it says in words what the badges and the row's edge show (docs/11 T36).
  QStringList said{onAir};
  if (row.group != core::CrossfadeGroup::None) {
    said << side_->accessibleName();
  }
  if (row.hold) {
    said << rack_.t("Hold");
  }
  if (row.blackout) {
    said << rack_.t("Blackout");
  }
  if (row.ignoreMaster) {
    said << rack_.t("IgnoreMaster");
  }
  if (row.filterOn) {
    said << filtered;
  }
  if (row.link != 0) {
    said << rack_.t("Link.n").arg(row.link);
  }
  if (!row.follows.empty()) {
    said << rack_.t("Follow.of").arg(row.followsPosition).arg(row.followOffsetBars);
  }
  const QString description = said.join(QStringLiteral(", "));
  if (header_->accessibleDescription() != description) {
    header_->setAccessibleDescription(description);
  }

  const QString stars = QString(row.rating, QChar(0x2605)) + (row.favourite ? QStringLiteral("\u2665") : QString());
  preset_->setLine(stars.isEmpty() ? qs(row.livePreset) : qs(row.livePreset) + QStringLiteral("  ") + stars);
  if (snapshot.lastLoadMs > 0.0F) {
    preset_->setToolTip(qs(row.livePreset) + QLatin1Char('\n') +
                        rack_.t("LastPrepare").arg(std::lround(snapshot.lastLoadMs)));
  }
  info_->setEnabled(!row.livePreset.empty());
  if (info_->accessibleDescription() != qs(row.livePreset)) {
    info_->setAccessibleDescription(qs(row.livePreset));
  }
  showCue(row, nowNs);

  const double db = row.audioLevel > 0.0F ? 20.0 * std::log10(static_cast<double>(row.audioLevel)) : -60.0;
  level_->setValue(static_cast<int>(std::clamp((db + 60.0) / 60.0, 0.0, 1.0) * kSteps));
  shuffle_->setChecked(row.shuffle);
  hold_->setChecked(row.hold);
  blackout_->setChecked(row.blackout);
  more_->setChecked(row.open);

  // Nine rows or more: number, tally, name and transport, and no picture unless the row is open.
  live_.box->setVisible(row.thumbnail);
  level_->setVisible(row.thumbnail);
  QSizePolicy room = cue_->sizePolicy();
  if (room.retainSizeWhenHidden() != row.thumbnail) { // beside a picture its line costs 3 px: kept, so the row never jumps
    room.setRetainSizeWhenHidden(row.thumbnail);
    cue_->setSizePolicy(room);
  }
  cue_->setVisible(!cue_->text().isEmpty());
  if (row.open) {
    showDrawer(row, snapshot);
  } else {
    audioReadNs_ = 0;
  }
  drawer_->setVisible(row.open); // after what is in it, so that it opens at its own height

  // Selection is the theme's highlight; a source that cannot show its picture is amber (docs/06 "Edge cases").
  setFace(row.open ? Fill::Open : Fill::Closed,
          dropping_ || (row.selected && !row.failed) ? Edge::Selected
          : row.failed                               ? Edge::Failed
                                                     : Edge::None);
  setEnabled(!row.removed); // a ghost: nothing on it can be used
}

void RackRowWidget::updatePictures(bool live, bool cue, int fps, const QWidget* viewport) {
  updateSlot(live_, false, live, fps, viewport);
  // Never both: beside a native picture the label becomes a native window too, and lies over it as an empty box.
  sideTag_->setVisible(sideShown_ != core::CrossfadeGroup::None && live_.picture == nullptr);
  updateSlot(upNext_, true, cue, std::min(fps, kCueFps), viewport);
}

void RackRowWidget::updateSlot(PictureSlot& slot, bool cue, bool wanted, int fps, const QWidget* viewport) {
  if (!wanted) {
    dropSlot(slot);
    return;
  }
  if (slot.picture != nullptr && slot.fps != fps) {
    dropSlot(slot); // the rate is given when the picture is made
    slot.retry.invalidate();
  }
  // Geometry, not visibleRegion(): the picture itself covers the box and would read as "not visible".
  const QRect box(slot.box->mapTo(viewport, QPoint(0, 0)), slot.box->size());
  const bool seen = slot.box->isVisible() && viewport->rect().intersects(box);
  const bool settled = seen && slot.seen;
  slot.seen = seen;
  if (seen) {
    slot.unseen.invalidate();
    if (settled && slot.picture == nullptr && (!slot.retry.isValid() || slot.retry.elapsed() >= kPictureRetryMs)) {
      slot.picture =
          cue ? rack_.host().createCueDisplay(slot.box, id_, fps) : rack_.host().createDisplay(slot.box, id_, fps);
      if (slot.picture != nullptr) {
        slot.fps = fps;
        slot.text->hide();
        slot.box->layout()->addWidget(slot.picture);
        if (!cue) {
          slot.picture->setProperty(kTagProperty, sideImage_);
        }
        slot.picture->show();
      } else {
        slot.retry.start();
      }
    }
  } else if (slot.picture != nullptr) {
    if (!slot.unseen.isValid()) {
      slot.unseen.start();
    } else if (slot.unseen.elapsed() >= kPictureLingerMs) {
      dropSlot(slot);
    }
  }
}

void RackRowWidget::dropSlot(PictureSlot& slot) {
  if (slot.picture != nullptr) {
    delete slot.picture; // now, not later: it holds a reference to the source
    slot.picture = nullptr;
    slot.text->show();
  }
  slot.unseen.invalidate();
}

void RackRowWidget::dropPictures() {
  dropSlot(live_);
  dropSlot(upNext_);
}

void RackRowWidget::setDropping(bool on) {
  dropping_ = on; // the edge follows on the next tick
  dropZone_->setUnder(on);
}

void RackRowWidget::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasFormat(QString::fromLatin1(kPresetMimeType))) {
    event->acceptProposedAction();
    setDropping(true);
  }
}

void RackRowWidget::dragLeaveEvent(QDragLeaveEvent*) {
  setDropping(false);
}

void RackRowWidget::dropEvent(QDropEvent* event) {
  setDropping(false);
  const QByteArray preset = event->mimeData()->data(QString::fromLatin1(kPresetMimeType));
  if (!preset.isEmpty() && rack_.cueOnStrip(id_, preset.toStdString())) {
    event->acceptProposedAction();
  }
}

} // namespace milkdobs::obs
