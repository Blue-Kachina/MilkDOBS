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
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QProgressBar>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "dock/RackWidget.h"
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
constexpr std::int64_t kSpinnerNs = 125'000'000;

QLabel* caption(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setMinimumWidth(40);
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

constexpr int kDrawerWidth = 520; // a wide dock does not pull the open row's controls apart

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
  side_ = new QLabel(this);
  blacked_ = new QLabel(rack_.t("Blackout"), this); // a black picture must not look like a dead one
  blacked_->setStyleSheet(QStringLiteral("background: %1; color: %2; border-radius: 3px; padding: 0 4px;")
                              .arg(QLatin1String(kWhite), QLatin1String(kInk)));
  ignores_ = new QLabel(QStringLiteral("\u2298M"), this);
  ignores_->setAccessibleName(rack_.t("IgnoreMaster"));
  ignores_->setToolTip(rack_.t("IgnoreMaster.Help"));
  link_ = new QLabel(this);
  follows_ = new QLabel(this);
  tally_ = new QLabel(this);
  tally_->setAlignment(Qt::AlignCenter);
  tally_->setMinimumWidth(40);
  for (auto* badge : {blacked_, ignores_, side_, link_, follows_, tally_}) {
    head->addWidget(badge);
  }

  buildSlot(live_, this, kPictureWidth, kPictureHeight, rack_.t("Live"));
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
  words->addWidget(preset_);
  words->addWidget(cue_);
  words->addWidget(status_);
  words->addStretch(1);
  body->addLayout(words, 1);

  auto* transport = line(all);
  auto* prev = actionButton(this, "Prev", {}, core::RackAction::Prev, false);
  auto* next = actionButton(this, "Next", {}, core::RackAction::Next, false);
  shuffle_ = actionButton(this, "Shuffle", {}, core::RackAction::Shuffle, true);
  hold_ = actionButton(this, "Hold", rack_.t("Hold"), core::RackAction::Hold, true);
  blackout_ = actionButton(this, "Blackout", {}, core::RackAction::Blackout, true);
  more_ = makeButton(this, prefix_ + QStringLiteral("more"), rack_.t("More"), rack_.t("More"), true);
  connect(more_, &QPushButton::clicked, this, [this] { rack_.toggleOpen(id_); });
  for (auto* button : {prev, next, shuffle_, hold_, blackout_, more_}) {
    setLook(button,
            {.height = kStageHeight,
             .lamp = button == hold_       ? Lamp::Amber
                     : button == blackout_ ? Lamp::White
                                           : Lamp::Lit});
    button->setMaximumWidth(button == next ? 112 : 80); // a wide dock does not make wide buttons
    transport->addWidget(button, button == next ? 140 : 100);
  }
  transport->addStretch(1);
  setGlyph(prev, Glyph::Previous);
  setGlyph(next, Glyph::Next);
  setGlyph(shuffle_, Glyph::Shuffle);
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
  if (event->type() == QEvent::MouseButtonPress) {
    rack_.useRow(id_);
  }
  return Card::eventFilter(watched, event);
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

namespace {
QString dropZoneLook(bool under) {
  return QStringLiteral("QPushButton { margin: 0px; padding: 0px 8px; height: %1px; min-height: %1px; "
                        "max-height: %1px; "
                        "background: transparent; border: 1px dashed palette(%2); border-radius: 4px; "
                        "color: palette(window-text); }"
                        " QPushButton:hover, QPushButton:focus { border-color: palette(link); }")
      .arg(kStageHeight - 2)
      .arg(under ? QLatin1String("link") : QLatin1String("button-text"));
}
} // namespace

void RackRowWidget::buildDrawer() {
  drawer_ = new QWidget(this);
  auto* drawer = new QVBoxLayout(drawer_);
  drawer->setContentsMargins(0, 4, 0, 0);
  drawer->setSpacing(4);

  dropZone_ = new ElidedButton(drawer_);
  dropZone_->setObjectName(prefix_ + QStringLiteral("dropzone"));
  dropZone_->setText(rack_.t("DropZone"));
  dropZone_->setAccessibleName(rack_.t("DropZone"));
  dropZone_->setToolTip(rack_.t("DropZone.Help"));
  dropZone_->setAutoDefault(false);
  dropZone_->setFocusPolicy(Qt::TabFocus);
  dropZone_->setStyleSheet(dropZoneLook(false));
  connect(dropZone_, &QPushButton::clicked, this, [this] { rack_.host().focusLibrary(); }); // this row is selected
  drawer->addWidget(dropZone_);
  buildCuePanel(drawer);

  auto* fadeLine = line(drawer);
  auto* fade = new QSlider(Qt::Horizontal, drawer_);
  const QString fadeText = rack_.host().text("MilkDOBS.Fade");
  nameControl(fade, prefix_ + QStringLiteral("fade"), fadeText);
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
  heart_ = makeButton(
      drawer_, prefix_ + QStringLiteral("favourite"), QStringLiteral("\u2661"), rack_.t("Favourite"), true);
  heart_->setToolTip(rack_.t("Favourite.Help"));
  connect(heart_, &QPushButton::clicked, this, [this] {
    heart_->setChecked(!heart_->isChecked()); // the lamp shows what is stored
    rack_.send(core::RackAction::Favourite,
               core::TargetStrip{id_},
               {.number = favourite_ ? 0.0 : 1.0},
               rack_.t("Favourite"));
  });
  setLook(heart_, {.height = kMinTarget + 2, .width = 34});
  heart_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  fadeLine->addWidget(heart_);

  auto* macros = line(drawer, 2);
  const core::Settings defaults = core::defaultSettings();
  for (std::size_t i = 0; i < macros_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* cell = new QVBoxLayout;
    auto* dial = new ResetDial(drawer_, defaults.number("macro_" + std::to_string(number)));
    nameControl(dial,
                prefix_ + QStringLiteral("macro%1").arg(number),
                QStringLiteral("%1 %2").arg(rack_.host().text("MilkDOBS.Macro")).arg(number));
    dial->setFixedSize(34, 34);
    dial->setAccessibleDescription(rack_.t("Macro.Help"));
    dial->setToolTip(dial->accessibleName() + QLatin1Char('\n') + rack_.t("Macro.Help"));
    macros_[i].bind(dial, [this, number](double v) {
      rack_.send(core::RackAction::Macro,
                 core::TargetStrip{id_},
                 {.number = v, .index = static_cast<std::uint32_t>(number)},
                 {});
    });
    auto* name = new QLabel(QStringLiteral("M%1").arg(number), drawer_);
    name->setAlignment(Qt::AlignCenter);
    cell->addWidget(dial, 0, Qt::AlignCenter);
    cell->addWidget(name);
    macros->addLayout(cell);
  }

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
  auto* rating = line(setup, 2);
  rating->addWidget(caption(rack_.t("Rating"), setupBox_));
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* star = makeButton(setupBox_,
                            prefix_ + QStringLiteral("rate%1").arg(number),
                            QStringLiteral("\u2606"),
                            rack_.t("Rate").arg(number),
                            true);
    star->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(star, &QPushButton::clicked, this, [this, star, number] {
      star->setChecked(!star->isChecked());
      rack_.send(core::RackAction::Rate,
                 core::TargetStrip{id_},
                 {.number = static_cast<double>(number == rating_ ? 0 : number)},
                 rack_.t("Rating"));
    });
    stars_[i] = star;
    rating->addWidget(star);
  }
  rating->addStretch(1);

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
  interval_ = new QLabel(setupBox_);
  mode->addWidget(interval_, 1);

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
  drawer_->setMaximumWidth(kDrawerWidth);
  auto* place = line(static_cast<QVBoxLayout*>(layout()), 0);
  place->addWidget(drawer_, 1000);
  place->addStretch(1);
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
  take_->setMaximumWidth(160);
  cut_->setMaximumWidth(96);
  takes->addWidget(take_, 180); // the one to hit
  takes->addWidget(cut_, 100);
  takes->addStretch(1);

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
    button->setMaximumWidth(128);
  }
  others->addWidget(back);
  others->addWidget(random);
  others->addStretch(1);
  choices->addWidget(cuePreview_);
  choices->addWidget(cancel);
  choices->addStretch(1);
}

void RackRowWidget::showCue(const core::RackRow& row, std::int64_t nowNs) {
  const QString cue = qs(row.cuePreset);
  const bool preparing = row.cueLabel == core::CueLabel::Preparing || row.cueLabel == core::CueLabel::ArmedWaiting;
  if (!preparing || preparing_ != row.cuePreset) {
    preparing_ = preparing ? row.cuePreset : std::string();
    preparingSince_ = nowNs;
  }
  const QString elapsed = QString::number(static_cast<double>(nowNs - preparingSince_) * 1e-9, 'f', 1);
  const QString spinner(QStringLiteral("\u25D0\u25D3\u25D1\u25D2").at(static_cast<int>((nowNs / kSpinnerNs) % 4)));
  QString text;
  switch (row.cueLabel) {
    case core::CueLabel::Removed:
      text = rack_.t("Cue.removed");
      break;
    case core::CueLabel::SourceProblem:
      text = QStringLiteral("\u26A0 ") + (row.statusText.empty() ? rack_.t("Cue.problem") : qs(row.statusText));
      break;
    case core::CueLabel::Empty:
      text = rack_.t("Cue.none");
      break;
    case core::CueLabel::Preparing:
      text = spinner + QLatin1Char(' ') + rack_.t("Cue.preparing").arg(cue, elapsed);
      break;
    case core::CueLabel::ArmedWaiting:
      text = spinner + QLatin1Char(' ') + rack_.t("Cue.armed_waiting").arg(cue, elapsed);
      break;
    case core::CueLabel::Ready:
      text = QStringLiteral("\u2713 ") + rack_.t("Cue.ready").arg(cue);
      break;
    case core::CueLabel::Armed: {
      const std::string name(core::quantizeName(row.quantize));
      text = rack_.t("Cue.armed").arg(rack_.host().text(("MilkDOBS.Quantize." + name).c_str()), cue);
      // A take on the next drop has no time to count down to.
      const double seconds = static_cast<double>(std::max<std::int64_t>(0, row.armedBoundaryNs - nowNs)) * 1e-9;
      if (seconds < 600.0) {
        text += QLatin1Char(' ') + rack_.t("Cue.in").arg(QString::number(seconds, 'f', 1));
      }
      break;
    }
    case core::CueLabel::Failed:
      text = QStringLiteral("\u2717 ") + rack_.t("Cue.failed").arg(cue);
      break;
  }
  cue_->setLine(text);
  cue_->setTone(row.cueLabel == core::CueLabel::Armed || row.cueLabel == core::CueLabel::ArmedWaiting
                    ? ElidedLabel::Tone::Armed
                : row.cueLabel == core::CueLabel::Ready ? ElidedLabel::Tone::Ready
                                                        : ElidedLabel::Tone::Plain);
  const bool extra = !row.statusText.empty() && row.cueLabel != core::CueLabel::SourceProblem &&
                     row.cueLabel != core::CueLabel::Removed;
  status_->setLine(extra ? QStringLiteral("\u26A0 ") + qs(row.statusText) : QString());
  status_->setVisible(extra);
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
  rating_ = row.rating;
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    const bool lit = static_cast<int>(i) < rating_;
    stars_[i]->setChecked(lit);
    stars_[i]->setText(lit ? QStringLiteral("\u2605") : QStringLiteral("\u2606"));
  }
  favourite_ = row.favourite;
  heart_->setChecked(favourite_);
  heart_->setText(favourite_ ? QStringLiteral("\u2665") : QStringLiteral("\u2661"));
  beat_->setText(snapshot.bpm > 0.0F && snapshot.beatPhase < 0.2F ? QStringLiteral("\u25CF")
                                                                  : QStringLiteral("\u25CB"));
  if (!auto_->view()->isVisible()) {
    auto_->setCurrentIndex(static_cast<int>(snapshot.mode));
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
  interval_->setText(interval);
  QStringList summary;
  for (const auto& [name, id] : inputs) {
    if (id == qs(settings.audioId)) {
      summary << name;
    }
  }
  summary << (interval.isEmpty() ? auto_->currentText() : auto_->currentText() + QStringLiteral(", ") + interval);
  summary_->setLine(summary.join(QStringLiteral(" \u00B7 ")));
}

QString RackRowWidget::titleText() const {
  return header_->accessibleName();
}

QString RackRowWidget::tallyText() const {
  return tally_->text();
}

void RackRowWidget::present(const core::RackRow& row,
                            const core::StripSnapshot& snapshot,
                            bool compact,
                            std::int64_t nowNs) {
  const QString title = QStringLiteral("%1  %2").arg(row.position).arg(qs(row.name));
  if (header_->text() != title) {
    header_->setText(title);
    header_->setAccessibleName(title);
    header_->setToolTip(title);
  }
  header_->setChecked(row.selected);

  side_->setText(row.group == core::CrossfadeGroup::A   ? QStringLiteral("[A]")
                 : row.group == core::CrossfadeGroup::B ? QStringLiteral("[B]")
                                                        : QString());
  side_->setVisible(row.group != core::CrossfadeGroup::None);
  blacked_->setVisible(row.blackout);
  ignores_->setVisible(row.ignoreMaster);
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
  const int tally = static_cast<int>(row.tally);
  if (tally != tallyShown_) {
    tallyShown_ = tally;
    tally_->setText(rack_.t(row.tally == core::StripSnapshot::Tally::Program   ? "Program"
                            : row.tally == core::StripSnapshot::Tally::Preview ? "Preview"
                                                                               : "Off"));
    // Fixed colours, as docs/06 "Accessibility" allows; the text says the same.
    tally_->setStyleSheet(row.tally == core::StripSnapshot::Tally::Program
                              ? QStringLiteral("background: #c62828; color: white; font-weight: bold;")
                          : row.tally == core::StripSnapshot::Tally::Preview
                              ? QStringLiteral("background: #2e7d32; color: white; font-weight: bold;")
                              : QString());
  }
  // The header is the row's first Tab stop: it says in words what the badges and the row's edge show (docs/11 T36).
  QStringList said{tally_->text()};
  if (row.hold) {
    said << rack_.t("Hold");
  }
  if (row.blackout) {
    said << rack_.t("Blackout");
  }
  if (row.ignoreMaster) {
    said << rack_.t("IgnoreMaster");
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
  cue_->setVisible(!compact || row.open || row.cueLabel != core::CueLabel::Empty);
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
  dropZone_->setStyleSheet(dropZoneLook(on));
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
