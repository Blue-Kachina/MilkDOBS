// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/RackRowWidget.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDial>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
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

constexpr int kPictureWidth = 96; // 16:9
constexpr int kPictureHeight = 54;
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
    : rack_(rack), id_(id), position_(position), prefix_(QStringLiteral("strip%1.").arg(position)) {
  setObjectName(QStringLiteral("rackRow"));
  setAcceptDrops(true);
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(6, 6, 6, 6);
  all->setSpacing(4);

  auto* head = line(all);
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
  header_->setStyleSheet(QStringLiteral("text-align: left; padding-left: 4px;"));
  connect(header_, &QPushButton::clicked, this, [this] {
    const auto keys = QGuiApplication::keyboardModifiers();
    rack_.clickHeader(id_,
                      keys.testFlag(Qt::ShiftModifier)     ? core::SelectMode::Range
                      : keys.testFlag(Qt::ControlModifier) ? core::SelectMode::Toggle
                                                           : core::SelectMode::Replace);
  });
  head->addWidget(header_, 1);
  side_ = new QLabel(this);
  link_ = new QLabel(this);
  follows_ = new QLabel(this);
  tally_ = new QLabel(this);
  tally_->setAlignment(Qt::AlignCenter);
  tally_->setMinimumWidth(40);
  for (auto* badge : {side_, link_, follows_, tally_}) {
    head->addWidget(badge);
  }

  auto* body = line(all, 6);
  pictureBox_ = new QWidget(this);
  pictureBox_->setFixedSize(kPictureWidth, kPictureHeight);
  auto* box = new QVBoxLayout(pictureBox_);
  box->setContentsMargins(0, 0, 0, 0);
  pictureText_ = new QLabel(rack_.t("Live"), pictureBox_);
  pictureText_->setAlignment(Qt::AlignCenter);
  pictureText_->setStyleSheet(QStringLiteral("background: palette(dark); color: palette(bright-text);"));
  box->addWidget(pictureText_);
  level_ = new QProgressBar(this);
  level_->setOrientation(Qt::Vertical);
  level_->setRange(0, kSteps);
  level_->setTextVisible(false);
  level_->setFixedSize(8, kPictureHeight);
  level_->setAccessibleName(rack_.t("Level"));
  level_->setToolTip(rack_.t("Level"));
  body->addWidget(pictureBox_, 0, Qt::AlignTop);
  body->addWidget(level_, 0, Qt::AlignTop);
  auto* words = new QVBoxLayout;
  words->setSpacing(2);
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
  transport->addWidget(actionButton(this, "Prev", QStringLiteral("\u25C0"), core::RackAction::Prev, false));
  transport->addWidget(actionButton(this, "Next", QStringLiteral("\u25B6"), core::RackAction::Next, false));
  shuffle_ = actionButton(this, "Shuffle", rack_.t("Shuffle"), core::RackAction::Shuffle, true);
  hold_ = actionButton(this, "Hold", rack_.t("Hold"), core::RackAction::Hold, true);
  blackout_ = actionButton(this, "Blackout", rack_.t("BO"), core::RackAction::Blackout, true);
  more_ = makeButton(this, prefix_ + QStringLiteral("more"), rack_.t("More"), rack_.t("More"), true);
  connect(more_, &QPushButton::clicked, this, [this] { rack_.toggleOpen(id_); });
  for (auto* button : {shuffle_, hold_, blackout_, more_}) {
    transport->addWidget(button);
  }
  buildDrawer();
}

void RackRowWidget::buildDrawer() {
  drawer_ = new QWidget(this);
  auto* drawer = new QVBoxLayout(drawer_);
  drawer->setContentsMargins(0, 4, 0, 0);
  drawer->setSpacing(4);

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

  auto* takes = line(drawer);
  takes->addWidget(actionButton(drawer_, "Back", rack_.t("Back"), core::RackAction::Back, false));
  takes->addWidget(actionButton(drawer_, "Random", rack_.t("Random"), core::RackAction::Random, false));
  take_ = actionButton(drawer_, "Take", rack_.t("Take"), core::RackAction::Take, false);
  cut_ = actionButton(drawer_, "Cut", rack_.t("Cut"), core::RackAction::Cut, false);
  takes->addWidget(take_);
  takes->addWidget(cut_);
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
  takes->addWidget(sideCombo_);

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

  auto* rating = line(drawer, 2);
  rating->addWidget(caption(rack_.t("Rating"), drawer_));
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* star = makeButton(drawer_,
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

  auto* audio = line(drawer);
  audio->addWidget(caption(rack_.t("Audio"), drawer_));
  audio_ = new QComboBox(drawer_);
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
  beat_ = new QLabel(QStringLiteral("\u25CB"), drawer_);
  beat_->setAccessibleName(rack_.t("Beat"));
  beat_->setToolTip(rack_.t("Beat"));
  audio->addWidget(beat_);

  auto* mode = line(drawer);
  mode->addWidget(caption(rack_.t("Auto"), drawer_));
  auto_ = new QComboBox(drawer_);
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
  interval_ = new QLabel(drawer_);
  mode->addWidget(interval_, 1);

  auto* links = line(drawer);
  links->addWidget(caption(rack_.t("Link"), drawer_));
  linkCombo_ = new QComboBox(drawer_);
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

  auto* follows = line(drawer);
  follows->addWidget(caption(rack_.t("Follow"), drawer_));
  followCombo_ = new QComboBox(drawer_);
  nameControl(followCombo_, prefix_ + QStringLiteral("follow"), rack_.t("Follow"));
  followCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  followCombo_->setMinimumContentsLength(8);
  followOffset_ = new QSpinBox(drawer_);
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
  const bool extra = !row.statusText.empty() && row.cueLabel != core::CueLabel::SourceProblem &&
                     row.cueLabel != core::CueLabel::Removed;
  status_->setLine(extra ? QStringLiteral("\u26A0 ") + qs(row.statusText) : QString());
  status_->setVisible(extra);
}

void RackRowWidget::showDrawer(const core::RackRow& row, const core::StripSnapshot& snapshot) {
  fade_.refresh(static_cast<double>(row.fade));
  fadeValue_->setText(QStringLiteral("%1%").arg(static_cast<int>(std::lround(fade_.widget->value() * 100.0 / kSteps))));
  for (std::size_t i = 0; i < macros_.size(); ++i) {
    macros_[i].refresh(static_cast<double>(row.macros[i]));
  }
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

  const QString stars = QString(row.rating, QChar(0x2605));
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
  pictureBox_->setVisible(row.thumbnail);
  level_->setVisible(row.thumbnail);
  cue_->setVisible(!compact || row.open || row.cueLabel != core::CueLabel::Empty);
  drawer_->setVisible(row.open);
  if (row.open) {
    showDrawer(row, snapshot);
  } else {
    audioReadNs_ = 0;
  }

  // Selection is the theme's highlight; a source that cannot show its picture is amber (docs/06 "Edge cases").
  const QString border = row.failed     ? QStringLiteral("2px solid #ffa000")
                         : row.selected ? QStringLiteral("2px solid palette(highlight)")
                                        : QStringLiteral("1px solid palette(mid)");
  const QString style = QStringLiteral("QFrame#rackRow { border: %1; border-radius: 4px; }").arg(border);
  if (style != style_) {
    style_ = style;
    setStyleSheet(style);
  }
  setEnabled(!row.removed); // a ghost: nothing on it can be used
}

void RackRowWidget::updatePicture(bool wanted, int fps, const QWidget* viewport) {
  if (!wanted) {
    dropPicture();
    return;
  }
  if (picture_ != nullptr && pictureFps_ != fps) {
    dropPicture(); // the rate is given when the picture is made
    pictureRetry_.invalidate();
  }
  // Geometry, not visibleRegion(): the picture itself covers the box and would read as "not visible".
  const QRect box(pictureBox_->mapTo(viewport, QPoint(0, 0)), pictureBox_->size());
  const bool seen = pictureBox_->isVisible() && viewport->rect().intersects(box);
  const bool settled = seen && pictureSeen_;
  pictureSeen_ = seen;
  if (seen) {
    pictureUnseen_.invalidate();
    if (settled && picture_ == nullptr && (!pictureRetry_.isValid() || pictureRetry_.elapsed() >= kPictureRetryMs)) {
      picture_ = rack_.host().createDisplay(pictureBox_, id_, fps);
      if (picture_ != nullptr) {
        pictureFps_ = fps;
        pictureText_->hide();
        pictureBox_->layout()->addWidget(picture_);
        picture_->show();
      } else {
        pictureRetry_.start();
      }
    }
  } else if (picture_ != nullptr) {
    if (!pictureUnseen_.isValid()) {
      pictureUnseen_.start();
    } else if (pictureUnseen_.elapsed() >= kPictureLingerMs) {
      dropPicture();
    }
  }
}

void RackRowWidget::dropPicture() {
  if (picture_ != nullptr) {
    delete picture_; // now, not later: it holds a reference to the source
    picture_ = nullptr;
    pictureText_->show();
  }
  pictureUnseen_.invalidate();
}

void RackRowWidget::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasFormat(QString::fromLatin1(kPresetMimeType))) {
    event->acceptProposedAction();
  }
}

void RackRowWidget::dropEvent(QDropEvent* event) {
  const QByteArray preset = event->mimeData()->data(QString::fromLatin1(kPresetMimeType));
  if (!preset.isEmpty() && rack_.cueOnStrip(id_, preset.toStdString())) {
    event->acceptProposedAction();
  }
}

} // namespace milkdobs::obs
