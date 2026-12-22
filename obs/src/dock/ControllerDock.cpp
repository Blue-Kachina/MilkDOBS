// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/ControllerDock.h"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>

#include <QAbstractItemView>
#include <QComboBox>
#include <QDial>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Runtime.h"
#include "logic/AdapterLogic.h"
#include "milkdobs/core/RackModel.h"

namespace milkdobs::obs {

namespace {

constexpr int kSteps = 1000;       // sliders and dials: 0-1 in this many steps
constexpr int kMinTarget = 28;     // docs/06 "Minimum hit target"
constexpr int kEchoMs = 600;       // how long a moved control ignores the source's older value
constexpr int kRefreshMs = 33;

/// Not called `tr`: inside a widget that would be Qt's own, which knows nothing of OBS's locale files.
QString dockText(const char* key) { return QString::fromUtf8(obs_module_text((std::string("MilkDOBS.Dock.") + key).c_str())); }
QString qs(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

/// One line of text that gives way: a long preset name must not widen the dock.
class ElidedLabel final : public QLabel {
public:
  explicit ElidedLabel(QWidget* parent) : QLabel(parent) { setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); }
  void setLine(const QString& text) {
    if (text != QLabel::text()) {
      setText(text);
      setToolTip(text);
    }
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    style()->drawItemText(&painter, rect(), Qt::AlignLeft | Qt::AlignVCenter, palette(), isEnabled(),
                          fontMetrics().elidedText(text(), Qt::ElideRight, width()), foregroundRole());
  }
};

QPushButton* makeButton(QWidget* parent, const QString& name, const QString& text, const QString& accessible,
                        bool lights = false) {
  auto* button = new QPushButton(text, parent);
  button->setObjectName(name);
  button->setAccessibleName(accessible);
  button->setToolTip(accessible);
  button->setMinimumSize(kMinTarget, kMinTarget);
  button->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
  button->setCheckable(lights);
  // The themes pad buttons for dialogs; six of them have to fit in 400 px.
  button->setStyleSheet(QStringLiteral("padding-left: 4px; padding-right: 4px; min-width: 20px;"));
  return button;
}

/// A slider or dial for a 0-1 setting. A moved control sends its newest value on the next refresh (at most 30 a
/// second), and does not jump back to the older value the source still reports.
struct Knob {
  QAbstractSlider* widget = nullptr;
  std::function<void(double)> send;
  bool pending = false;
  QElapsedTimer moved;

  void bind(QAbstractSlider* w, std::function<void(double)> fn) {
    widget = w;
    send = std::move(fn);
    widget->setRange(0, kSteps);
    QObject::connect(widget, &QAbstractSlider::valueChanged, widget, [this] {
      pending = true;
      moved.start();
    });
  }
  void refresh(double current) {
    if (pending) {
      pending = false;
      send(static_cast<double>(widget->value()) / kSteps);
    } else if (!widget->isSliderDown() && (!moved.isValid() || moved.elapsed() > kEchoMs)) {
      const QSignalBlocker quiet(widget);
      widget->setValue(static_cast<int>(std::lround(current * kSteps)));
    }
  }
};

class Rack;

class Row final : public QFrame {
public:
  Row(Rack& rack, const core::StripId& id, std::uint32_t position);
  ~Row() override { obs_weak_source_release(source_); }
  Row(const Row&) = delete;
  Row& operator=(const Row&) = delete;

  void refresh(const core::StripInfo& info, const StripEndpoint* endpoint, std::int64_t nowNs);
  void setOpen(bool open);
  [[nodiscard]] std::uint32_t position() const noexcept { return position_; }

private:
  void showTally(bool active, bool showing);
  [[nodiscard]] QString cueLine(const core::StripSnapshot& s, std::int64_t nowNs) const;

  std::uint32_t position_;
  obs_weak_source_t* source_ = nullptr;
  int tally_ = -1;
  QLabel* tallyLabel_;
  ElidedLabel* name_;
  ElidedLabel* preset_;
  ElidedLabel* cue_;
  QProgressBar* level_;
  QPushButton* shuffle_;
  QPushButton* hold_;
  QPushButton* blackout_;
  QPushButton* take_;
  QPushButton* cut_;
  QPushButton* more_;
  QComboBox* side_;
  QWidget* drawer_;
  Knob fade_;
  std::array<Knob, 8> macros_;
};

class Rack final : public QWidget {
public:
  Rack();
  [[nodiscard]] QSize sizeHint() const override { return {400, 640}; } // docs/06: opens narrow, at the side
  void stop();
  void act(core::RackAction action, const core::Target& target, const QString& label);
  void set(const core::StripId& id, const std::string& key, double value);
  void submit(const core::Command& command, const QString& label);
  void open(Row* row);

private:
  void buildMaster(QVBoxLayout* into);
  void refresh();
  void refreshRows(const std::vector<core::StripInfo>& strips, std::int64_t nowNs);
  void refreshMaster(const std::vector<core::StripInfo>& strips, std::int64_t nowNs);
  void refreshLeaders(const std::vector<core::StripInfo>& strips);
  void report(const core::Result& result, const QString& label);

  QTimer timer_;
  std::map<core::StripId, Row*> rows_;
  std::vector<std::pair<core::StripId, std::uint32_t>> shown_; // the rows' order, to notice a change
  std::vector<std::pair<std::string, std::string>> leaders_;   // what the leader list holds: id, name
  QVBoxLayout* rowLayout_ = nullptr;
  QLabel* empty_ = nullptr;
  ElidedLabel* message_ = nullptr;
  QLabel* bpm_ = nullptr;
  std::array<QLabel*, 4> beats_{};
  QComboBox* leader_ = nullptr;
  QPushButton* shuffle_ = nullptr;
  QPushButton* hold_ = nullptr;
  QPushButton* blackout_ = nullptr;
  QPushButton* reachAll_ = nullptr;
  QPushButton* reachProgram_ = nullptr;
  std::vector<std::pair<core::Quantize, QPushButton*>> quantize_;
  Knob crossfade_;
};

QPointer<Rack> gRack; // OBS's window owns the widget

// ---- Row ------------------------------------------------------------------------------------------------

Row::Row(Rack& rack, const core::StripId& id, std::uint32_t position) : position_(position) {
  setFrameShape(QFrame::StyledPanel);
  if (obs_source_t* source = obs_get_source_by_uuid(id.c_str())) {
    source_ = obs_source_get_weak_source(source);
    obs_source_release(source);
  }
  const QString prefix = QStringLiteral("strip%1.").arg(position);
  const core::Target target = core::TargetStrip{id};
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(6, 6, 6, 6);
  all->setSpacing(4);

  auto* head = new QHBoxLayout;
  name_ = new ElidedLabel(this);
  QFont bold = name_->font();
  bold.setBold(true);
  name_->setFont(bold);
  tallyLabel_ = new QLabel(this);
  tallyLabel_->setAlignment(Qt::AlignCenter);
  tallyLabel_->setMinimumWidth(40);
  head->addWidget(name_, 1);
  head->addWidget(tallyLabel_);
  all->addLayout(head);

  preset_ = new ElidedLabel(this);
  cue_ = new ElidedLabel(this);
  level_ = new QProgressBar(this);
  level_->setRange(0, kSteps);
  level_->setTextVisible(false);
  level_->setFixedHeight(4);
  level_->setAccessibleName(dockText("Level"));
  all->addWidget(preset_);
  all->addWidget(cue_);
  all->addWidget(level_);

  const auto button = [&](QWidget* parent, const char* key, const QString& text, core::RackAction action, bool lights) {
    const QString label = dockText(key);
    auto* b = makeButton(parent, prefix + QString::fromUtf8(key).toLower(), text, label, lights);
    connect(b, &QPushButton::clicked, this, [&rack, b, action, target, label, lights] {
      if (lights) {
        b->setChecked(!b->isChecked()); // the lamp shows what the source does, not what was pressed
      }
      rack.act(action, target, label);
    });
    return b;
  };
  auto* transport = new QHBoxLayout;
  transport->setSpacing(4);
  transport->addWidget(button(this, "Prev", QStringLiteral("\u25C0"), core::RackAction::Prev, false));
  transport->addWidget(button(this, "Next", QStringLiteral("\u25B6"), core::RackAction::Next, false));
  shuffle_ = button(this, "Shuffle", dockText("Shuffle"), core::RackAction::Shuffle, true);
  hold_ = button(this, "Hold", dockText("Hold"), core::RackAction::Hold, true);
  blackout_ = button(this, "Blackout", dockText("BO"), core::RackAction::Blackout, true);
  more_ = makeButton(this, prefix + QStringLiteral("more"), dockText("More"), dockText("More"), true);
  connect(more_, &QPushButton::clicked, this, [this, &rack] { rack.open(more_->isChecked() ? this : nullptr); });
  for (auto* b : {shuffle_, hold_, blackout_, more_}) {
    transport->addWidget(b);
  }
  all->addLayout(transport);

  drawer_ = new QWidget(this);
  auto* drawer = new QVBoxLayout(drawer_);
  drawer->setContentsMargins(0, 4, 0, 0);
  drawer->setSpacing(4);
  auto* fadeLine = new QHBoxLayout;
  auto* fade = new QSlider(Qt::Horizontal, drawer_);
  fade->setObjectName(prefix + QStringLiteral("fade"));
  const QString fadeText = QString::fromUtf8(obs_module_text("MilkDOBS.Fade"));
  fade->setAccessibleName(fadeText);
  fade->setMinimumHeight(kMinTarget);
  fade_.bind(fade, [&rack, id](double v) { rack.set(id, "fade", v); });
  fadeLine->addWidget(new QLabel(fadeText, drawer_));
  fadeLine->addWidget(fade, 1);
  drawer->addLayout(fadeLine);

  auto* takes = new QHBoxLayout;
  takes->setSpacing(4);
  takes->addWidget(button(drawer_, "Back", dockText("Back"), core::RackAction::Back, false));
  takes->addWidget(button(drawer_, "Random", dockText("Random"), core::RackAction::Random, false));
  take_ = button(drawer_, "Take", dockText("Take"), core::RackAction::Take, false);
  cut_ = button(drawer_, "Cut", dockText("Cut"), core::RackAction::Cut, false);
  takes->addWidget(take_);
  takes->addWidget(cut_);
  side_ = new QComboBox(drawer_);
  side_->setObjectName(prefix + QStringLiteral("side"));
  side_->setAccessibleName(dockText("Side"));
  side_->setToolTip(dockText("Side"));
  side_->setMinimumHeight(kMinTarget);
  side_->addItem(dockText("Side.none"), QStringLiteral("none"));
  side_->addItem(QStringLiteral("A"), QStringLiteral("a"));
  side_->addItem(QStringLiteral("B"), QStringLiteral("b"));
  connect(side_, &QComboBox::activated, this, [this, &rack, target] {
    core::Command command;
    command.verb = core::Verb::Group;
    command.target = target;
    command.args.text = side_->currentData().toString().toStdString();
    rack.submit(command, dockText("Side"));
  });
  takes->addWidget(side_);
  drawer->addLayout(takes);

  auto* macros = new QHBoxLayout;
  macros->setSpacing(2);
  for (std::size_t i = 0; i < macros_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* cell = new QVBoxLayout;
    auto* dial = new QDial(drawer_);
    dial->setObjectName(prefix + QStringLiteral("macro%1").arg(number));
    dial->setFixedSize(34, 34);
    dial->setAccessibleName(QStringLiteral("%1 %2").arg(QString::fromUtf8(obs_module_text("MilkDOBS.Macro"))).arg(number));
    dial->setToolTip(dial->accessibleName());
    macros_[i].bind(dial, [&rack, id, key = "macro_" + std::to_string(number)](double v) { rack.set(id, key, v); });
    auto* caption = new QLabel(QStringLiteral("M%1").arg(number), drawer_);
    caption->setAlignment(Qt::AlignCenter);
    cell->addWidget(dial, 0, Qt::AlignCenter);
    cell->addWidget(caption);
    macros->addLayout(cell);
  }
  drawer->addLayout(macros);
  drawer_->hide();
  all->addWidget(drawer_);
}

void Row::setOpen(bool open) {
  more_->setChecked(open);
  drawer_->setVisible(open);
}

void Row::showTally(bool active, bool showing) {
  const int tally = active ? 2 : showing ? 1 : 0;
  if (tally == tally_) {
    return;
  }
  tally_ = tally;
  tallyLabel_->setText(dockText(tally == 2 ? "Program" : tally == 1 ? "Preview" : "Off"));
  // The only fixed colours in the dock (docs/06 "Accessibility"); the text says the same.
  tallyLabel_->setStyleSheet(tally == 2   ? QStringLiteral("background: #c62828; color: white; font-weight: bold;")
                             : tally == 1 ? QStringLiteral("background: #2e7d32; color: white; font-weight: bold;")
                                          : QString());
}

QString Row::cueLine(const core::StripSnapshot& s, std::int64_t nowNs) const {
  const QString cue = QString::fromUtf8(s.cuePreset);
  switch (s.cueState) {
  case core::CueStateKind::Preparing:
    return dockText(s.armed ? "Cue.preparing_armed" : "Cue.preparing").arg(cue);
  case core::CueStateKind::Ready:
    return dockText("Cue.ready").arg(cue);
  case core::CueStateKind::Armed:
    return dockText("Cue.armed").arg(cue, QString::number(static_cast<double>(std::max<std::int64_t>(0, s.armedBoundaryNs - nowNs)) * 1e-9, 'f', 1));
  case core::CueStateKind::Failed:
    return dockText("Cue.failed").arg(cue);
  case core::CueStateKind::Empty:
    break;
  }
  return dockText("Cue.none");
}

void Row::refresh(const core::StripInfo& info, const StripEndpoint* endpoint, std::int64_t nowNs) {
  if (obs_source_t* source = obs_weak_source_get_source(source_)) {
    name_->setLine(QStringLiteral("%1  %2").arg(position_).arg(QString::fromUtf8(obs_source_get_name(source))));
    showTally(obs_source_active(source), obs_source_showing(source));
    obs_source_release(source);
  }
  shuffle_->setChecked(info.shuffle);
  hold_->setChecked(info.hold);
  blackout_->setChecked(info.blackout);
  if (!side_->view()->isVisible()) {
    side_->setCurrentIndex(static_cast<int>(info.group));
  }
  if (endpoint == nullptr) {
    return;
  }
  const core::StripSnapshot s = endpoint->snapshot();
  const auto status = static_cast<SourceStatus>(s.status);
  const bool blocked = statusBlocksPicture(status);
  preset_->setLine(QString::fromUtf8(s.livePreset));
  if (status == SourceStatus::Ok || status == SourceStatus::InteropFallback) { // the fallback lasts: keep showing the cue
    cue_->setLine(cueLine(s, nowNs));
  } else {
    const std::string text = endpoint->statusText(); // a broken source says so in words
    cue_->setLine(qs(text.empty() ? statusName(status) : std::string_view(text)));
  }
  const bool cued = !blocked && s.cueState != core::CueStateKind::Empty && s.cueState != core::CueStateKind::Failed;
  take_->setEnabled(cued);
  cut_->setEnabled(cued);
  // RMS on a 60 dB scale; the bar is a "is anything arriving" light more than a measurement.
  const double db = s.audioLevel > 0.0F ? 20.0 * std::log10(static_cast<double>(s.audioLevel)) : -60.0;
  level_->setValue(static_cast<int>(std::clamp((db + 60.0) / 60.0, 0.0, 1.0) * kSteps));
  fade_.refresh(static_cast<double>(s.fade));
  for (std::size_t i = 0; i < macros_.size(); ++i) {
    macros_[i].refresh(static_cast<double>(s.macros[i]));
  }
}

// ---- Rack -----------------------------------------------------------------------------------------------

Rack::Rack() {
  setObjectName(QStringLiteral("milkdobs.rack"));
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(4, 4, 4, 4);
  buildMaster(all);

  auto* scroll = new QScrollArea(this);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* rows = new QWidget(scroll);
  rowLayout_ = new QVBoxLayout(rows);
  rowLayout_->setContentsMargins(0, 0, 0, 0);
  empty_ = new QLabel(dockText("Empty"), rows);
  empty_->setWordWrap(true);
  rowLayout_->addWidget(empty_);
  rowLayout_->addStretch(1);
  scroll->setWidget(rows);
  all->addWidget(scroll, 1);

  auto* foot = new QHBoxLayout;
  message_ = new ElidedLabel(this);
  auto* panic = makeButton(this, QStringLiteral("master.panic"), dockText("Panic"), dockText("Panic"));
  panic->setToolTip(dockText("PanicHelp"));
  panic->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  panic->setMinimumWidth(80);
  connect(panic, &QPushButton::clicked, this, [this] { act(core::RackAction::Panic, core::TargetAll{}, dockText("Panic")); });
  foot->addWidget(message_, 1);
  foot->addWidget(panic);
  all->addLayout(foot);

  timer_.setInterval(kRefreshMs);
  connect(&timer_, &QTimer::timeout, this, [this] {
    if (isVisible()) { // a closed dock costs nothing
      refresh();
    }
  });
  timer_.start();
}

void Rack::stop() {
  timer_.stop();
  for (const auto& [id, row] : rows_) {
    delete row; // releases its source reference while OBS is still whole
  }
  rows_.clear();
  shown_.clear();
}

void Rack::buildMaster(QVBoxLayout* into) {
  const core::Target master = core::TargetMaster{};
  const auto line = [&] {
    auto* layout = new QHBoxLayout;
    layout->setSpacing(4);
    into->addLayout(layout);
    return layout;
  };
  const auto button = [&](QHBoxLayout* to, const char* name, const QString& text, const QString& label,
                          core::RackAction action, bool lights) {
    auto* b = makeButton(this, QStringLiteral("master.") + QString::fromUtf8(name), text, label, lights);
    connect(b, &QPushButton::clicked, this, [this, b, action, master, label, lights] {
      if (lights) {
        b->setChecked(!b->isChecked());
      }
      act(action, master, label);
    });
    to->addWidget(b);
    return b;
  };

  auto* clock = line();
  leader_ = new QComboBox(this);
  leader_->setObjectName(QStringLiteral("master.leader"));
  leader_->setAccessibleName(dockText("Leader"));
  leader_->setToolTip(dockText("Leader"));
  leader_->setMinimumHeight(kMinTarget);
  leader_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  leader_->setMinimumContentsLength(8);
  leader_->setPlaceholderText(dockText("Leader.none"));
  connect(leader_, &QComboBox::activated, this, [this] {
    core::Command command;
    command.verb = core::Verb::SetLeader;
    command.args.text = leader_->currentData().toString().toStdString();
    submit(command, dockText("Leader"));
  });
  clock->addWidget(leader_, 1);
  for (auto*& lamp : beats_) {
    lamp = new QLabel(QStringLiteral("\u25CB"), this);
    clock->addWidget(lamp);
  }
  bpm_ = new QLabel(this);
  bpm_->setMinimumWidth(48);
  bpm_->setAlignment(Qt::AlignCenter);
  clock->addWidget(bpm_);
  button(clock, "tap", dockText("Tap"), dockText("Tap"), core::RackAction::Tap, false);
  for (const double scale : {0.5, 2.0}) {
    const QString label = dockText(scale < 1.0 ? "Half" : "Double");
    auto* b = makeButton(this, scale < 1.0 ? QStringLiteral("master.half") : QStringLiteral("master.double"),
                         scale < 1.0 ? QStringLiteral("\u00BD") : QStringLiteral("\u00D72"), label);
    connect(b, &QPushButton::clicked, this, [this, scale, label] {
      core::Command command;
      command.verb = core::Verb::TempoScale;
      command.target = core::TargetLeader{};
      command.args.number = scale;
      submit(command, label);
    });
    clock->addWidget(b);
  }

  auto* transport = line();
  button(transport, "prev", QStringLiteral("\u25C0"), dockText("Prev"), core::RackAction::Prev, false);
  button(transport, "next", dockText("NextAll"), dockText("NextAll"), core::RackAction::Next, false);
  button(transport, "takeall", dockText("TakeAll"), dockText("TakeAll"), core::RackAction::TakeAll, false);
  button(transport, "random", dockText("Random"), dockText("Random"), core::RackAction::Random, false);

  auto* toggles = line();
  shuffle_ = button(toggles, "shuffle", dockText("Shuffle"), dockText("Shuffle"), core::RackAction::Shuffle, true);
  hold_ = button(toggles, "hold", dockText("Hold"), dockText("Hold"), core::RackAction::Hold, true);
  blackout_ = button(toggles, "blackout", dockText("Blackout"), dockText("Blackout"), core::RackAction::Blackout, true);

  auto* timing = line();
  for (const auto q : {core::Quantize::Now, core::Quantize::Beat, core::Quantize::Bar, core::Quantize::Bars4}) {
    const std::string name(core::quantizeName(q));
    const QString text = QString::fromUtf8(obs_module_text(("MilkDOBS.Quantize." + name).c_str()));
    const QString label = QString::fromUtf8(obs_module_text("MilkDOBS.Quantize")) + QStringLiteral(": ") + text;
    auto* b = makeButton(this, QStringLiteral("master.quantize.") + qs(name), text, label, true);
    connect(b, &QPushButton::clicked, this, [this, b, name, label] {
      b->setChecked(!b->isChecked());
      core::Command command;
      command.verb = core::Verb::Set;
      command.target = core::TargetMaster{};
      command.args.text = "quantize";
      command.args.value = name;
      submit(command, label);
    });
    timing->addWidget(b);
    quantize_.emplace_back(q, b);
  }
  timing->addSpacing(8);
  const auto reach = [&](const char* name, const char* key) {
    auto* b = makeButton(this, QStringLiteral("master.reach.") + QString::fromUtf8(name), dockText(key), dockText(key), true);
    connect(b, &QPushButton::clicked, this, [this, b, name = std::string(name), key] {
      b->setChecked(!b->isChecked());
      core::Command command;
      command.verb = core::Verb::MasterReach;
      command.args.text = name;
      submit(command, dockText(key));
    });
    timing->addWidget(b);
    return b;
  };
  reachAll_ = reach("all", "All");
  reachProgram_ = reach("program", "OnAir");

  auto* fader = line();
  auto* cross = new QSlider(Qt::Horizontal, this);
  cross->setObjectName(QStringLiteral("master.crossfade"));
  cross->setAccessibleName(dockText("Crossfade"));
  cross->setToolTip(dockText("Crossfade"));
  cross->setMinimumHeight(kMinTarget);
  crossfade_.bind(cross, [this](double v) {
    core::Command command;
    command.verb = core::Verb::Crossfade;
    command.args.number = v;
    (void)Runtime::instance().bus().submit(command); // no message: it would only flicker
  });
  fader->addWidget(new QLabel(QStringLiteral("A"), this));
  fader->addWidget(cross, 1);
  fader->addWidget(new QLabel(QStringLiteral("B"), this));
}

void Rack::act(core::RackAction action, const core::Target& target, const QString& label) {
  core::Result result;
  for (const auto& command : core::rackCommands(action, target)) {
    result = Runtime::instance().bus().submit(command);
    if (result.outcome == core::Outcome::Rejected) {
      break;
    }
  }
  report(result, label);
}

void Rack::set(const core::StripId& id, const std::string& key, double value) {
  core::Command command;
  command.verb = core::Verb::Set;
  command.target = core::TargetStrip{id};
  command.args.text = key;
  command.args.number = value;
  (void)Runtime::instance().bus().submit(command);
}

void Rack::submit(const core::Command& command, const QString& label) {
  report(Runtime::instance().bus().submit(command), label);
}

void Rack::report(const core::Result& result, const QString& label) {
  if (result.outcome != core::Outcome::Rejected) {
    message_->setLine(result.targets.empty() ? label : dockText("Sent").arg(label).arg(result.targets.size()));
  } else if (result.reason == core::Reason::NoLeader) {
    message_->setLine(dockText("Rejected.no_leader").arg(label));
  } else if (result.reason == core::Reason::NoTargets) {
    message_->setLine(dockText("Rejected.no_targets").arg(label));
  } else {
    message_->setLine(dockText("Rejected.other").arg(label, qs(core::reasonName(result.reason))));
  }
}

void Rack::open(Row* row) {
  for (const auto& [id, other] : rows_) {
    other->setOpen(other == row); // one at a time
  }
}

void Rack::refresh() {
  const auto strips = Runtime::instance().bus().strips();
  const auto nowNs = static_cast<std::int64_t>(os_gettime_ns());
  refreshRows(strips, nowNs);
  refreshMaster(strips, nowNs);
}

void Rack::refreshRows(const std::vector<core::StripInfo>& strips, std::int64_t nowNs) {
  std::vector<std::pair<core::StripId, std::uint32_t>> order;
  order.reserve(strips.size());
  for (const auto& strip : strips) {
    order.emplace_back(strip.id, strip.position);
  }
  if (order != shown_) {
    std::map<core::StripId, Row*> kept;
    for (const auto& [id, position] : order) {
      const auto it = rows_.find(id);
      if (it != rows_.end() && it->second->position() == position) {
        kept[id] = it->second;
        rows_.erase(it);
      } else {
        kept[id] = new Row(*this, id, position);
      }
    }
    for (const auto& [id, row] : rows_) {
      delete row;
    }
    rows_ = std::move(kept);
    int at = 0;
    for (const auto& [id, position] : order) {
      rowLayout_->insertWidget(at++, rows_.at(id));
    }
    shown_ = std::move(order);
    empty_->setVisible(shown_.empty());
  }
  const auto endpoints = Runtime::instance().strips();
  for (const auto& strip : strips) {
    const auto it = std::find_if(endpoints.begin(), endpoints.end(), [&](const auto& e) { return e.first == strip.id; });
    rows_.at(strip.id)->refresh(strip, it != endpoints.end() ? it->second.get() : nullptr, nowNs);
  }
}

void Rack::refreshLeaders(const std::vector<core::StripInfo>& strips) {
  if (leader_->view()->isVisible()) {
    return; // somebody is choosing
  }
  std::vector<std::pair<std::string, std::string>> now{{"tap", dockText("Leader.tap").toStdString()}};
  for (const auto& strip : strips) {
    if (obs_source_t* source = obs_get_source_by_uuid(strip.id.c_str())) {
      now.emplace_back(strip.id, obs_source_get_name(source));
      obs_source_release(source);
    }
  }
  if (now != leaders_) {
    leader_->clear();
    for (const auto& [id, name] : now) {
      leader_->addItem(qs(name), qs(id));
    }
    leaders_ = std::move(now);
  }
  const auto owner = Runtime::instance().bus().leaderClock();
  leader_->setCurrentIndex(!owner ? -1 : leader_->findData(owner->empty() ? QStringLiteral("tap") : qs(*owner)));
}

void Rack::refreshMaster(const std::vector<core::StripInfo>& strips, std::int64_t nowNs) {
  refreshLeaders(strips);
  const core::ClockView clock = Runtime::instance().leaderClock(nowNs);
  bpm_->setText(clock.valid ? QString::number(clock.bpm, 'f', 1) : dockText("NoBeat"));
  const auto beat = core::beatInBarAt(clock, nowNs);
  for (std::size_t i = 0; i < beats_.size(); ++i) {
    beats_[i]->setText(beat && *beat == i ? QStringLiteral("\u25CF") : QStringLiteral("\u25CB"));
  }
  const core::MasterState m = Runtime::instance().bus().master();
  const auto toggle = [&](QPushButton* button, const char* key, std::uint32_t on) {
    button->setText(QStringLiteral("%1 %2/%3").arg(dockText(key)).arg(on).arg(m.reached));
    button->setChecked(m.reached > 0 && on == m.reached);
  };
  toggle(shuffle_, "Shuffle", m.shuffleOn);
  toggle(hold_, "Hold", m.holdOn);
  toggle(blackout_, "Blackout", m.blackoutOn);
  reachAll_->setText(QStringLiteral("%1 %2").arg(dockText("All")).arg(m.strips));
  reachAll_->setChecked(m.reach == core::MasterReach::All);
  reachProgram_->setText(QStringLiteral("%1 %2").arg(dockText("OnAir")).arg(m.onProgram));
  reachProgram_->setChecked(m.reach == core::MasterReach::Program);
  const auto common = core::commonQuantize(strips, m.reach);
  for (const auto& [q, button] : quantize_) {
    button->setChecked(common == q);
  }
  crossfade_.refresh(m.crossfade);
}

// ---- Test hook --------------------------------------------------------------------------------------------

void runTest(const std::string& verb, const std::string& text) {
  if (gRack == nullptr) {
    blog(LOG_WARNING, "[milkdobs] test: dock %s FAILED: there is no dock", verb.c_str());
    return;
  }
  bool ok = false;
  if (verb == "show") {
    for (QWidget* w = gRack->parentWidget(); w != nullptr; w = w->parentWidget()) {
      if (auto* dock = qobject_cast<QDockWidget*>(w)) {
        dock->show();
        ok = true;
        break;
      }
    }
  } else if (verb == "shot") {
    const QString folder = qEnvironmentVariable("MILKDOBS_TEST_SHOTS");
    ok = !folder.isEmpty() && gRack->grab().save(folder + QStringLiteral("/%1.png").arg(qs(text)));
  } else if (verb == "press") {
    auto* button = gRack->findChild<QPushButton*>(qs(text));
    ok = button != nullptr && button->isEnabled();
    if (ok) {
      button->click();
    }
  } else if (verb == "set") {
    const auto space = text.find(' ');
    auto* slider = gRack->findChild<QAbstractSlider*>(qs(std::string_view(text).substr(0, space)));
    ok = slider != nullptr && space != std::string::npos;
    if (ok) {
      slider->setValue(static_cast<int>(std::lround(std::strtod(text.c_str() + space, nullptr) * kSteps)));
    }
  }
  blog(ok ? LOG_INFO : LOG_WARNING, "[milkdobs] test: dock %s %s %s (%dx%d)", verb.c_str(), text.c_str(),
       ok ? "done" : "FAILED", gRack->width(), gRack->height());
}

void onFrontendEvent(enum obs_frontend_event event, void*) {
  if (event == OBS_FRONTEND_EVENT_EXIT && gRack != nullptr) {
    gRack->stop();
  }
}

} // namespace

void createControllerDock() {
  if (obs_frontend_get_main_window() == nullptr) {
    return;
  }
  auto* rack = new Rack;
  if (!obs_frontend_add_dock_by_id("milkdobs_controller", obs_module_text("MilkDOBS.Dock.Title"), rack)) { // persisted
    blog(LOG_WARNING, "[milkdobs] the controller dock could not be added");
    delete rack;
    return;
  }
  gRack = rack;
  obs_frontend_add_event_callback(onFrontendEvent, nullptr);
}

void destroyControllerDock() {
  if (gRack != nullptr) {
    gRack->stop(); // OBS closed without its exit event; the code behind the widget is about to go
    delete gRack.data();
  }
}

void testControllerDock(const std::string& verb, const std::string& text) {
  using Job = std::pair<std::string, std::string>;
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const std::unique_ptr<Job> job(static_cast<Job*>(param));
        runTest(job->first, job->second);
      },
      new Job(verb, text), false); // no waiting: the UI thread may be waiting for this one to stop
}

} // namespace milkdobs::obs
