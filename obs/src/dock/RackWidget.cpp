// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/RackWidget.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <set>

#include "dock/PresetInfoPopover.h"
#include "dock/RackRowWidget.h"

namespace milkdobs::obs {

namespace {

constexpr int kRefreshMs = 33;
constexpr std::int64_t kMessageNs = 6'000'000'000; // then the footer says what the master reaches
constexpr int kMinRackWidth = 380; // one column of rows, and the bar's controls side by side
constexpr int kGroupWidth = 400;   // the master's groups grow no wider than this
constexpr int kGroupGap = 20;
constexpr int kIconWidth = 38; // seven of them fit in kMinRackWidth
constexpr int kIconSize = 20;
constexpr core::Quantize kQuantize[] = {core::Quantize::Now,
                                        core::Quantize::Beat,
                                        core::Quantize::Bar,
                                        core::Quantize::Bars2,
                                        core::Quantize::Bars4,
                                        core::Quantize::Bars8,
                                        core::Quantize::Drop};
constexpr int kThumbnailChoices[] = {5, 10, 15, 20, 30};

const char* actionKey(core::RackAction action) {
  switch (action) {
    case core::RackAction::Prev:
      return "Prev";
    case core::RackAction::Next:
      return "Next";
    case core::RackAction::Random:
      return "Random";
    case core::RackAction::Back:
      return "Back";
    case core::RackAction::Take:
      return "Take";
    case core::RackAction::Cut:
      return "Cut";
    case core::RackAction::TakeAll:
      return "TakeAll";
    case core::RackAction::Hold:
      return "Hold";
    case core::RackAction::Blackout:
      return "Blackout";
    case core::RackAction::Panic:
      return "Panic";
    case core::RackAction::Cancel:
      return "Cancel";
    default:
      return "Shuffle";
  }
}

QHBoxLayout* groupLine(QWidget* group) {
  auto* layout = new QHBoxLayout(group);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  return layout;
}

/// The buttons of one choice, in a groove.
QHBoxLayout* groove(QHBoxLayout* in, int spacing = 0) {
  auto* box = new Card(in->parentWidget(), Card::Fill::Groove);
  auto* layout = new QHBoxLayout(box);
  layout->setContentsMargins(2, 2, 2, 2);
  layout->setSpacing(spacing);
  in->addWidget(box, 0, Qt::AlignVCenter);
  return layout;
}

} // namespace

std::string_view viewFilterName(core::ViewFilter filter) noexcept {
  switch (filter) {
    case core::ViewFilter::Program:
      return "program";
    case core::ViewFilter::ProgramOrPreview:
      return "program_preview";
    case core::ViewFilter::Showing:
      return "showing";
    case core::ViewFilter::All:
      break;
  }
  return "all";
}

core::ViewFilter parseViewFilter(std::string_view name) noexcept {
  for (const auto filter : {core::ViewFilter::Program, core::ViewFilter::ProgramOrPreview, core::ViewFilter::Showing}) {
    if (viewFilterName(filter) == name) {
      return filter;
    }
  }
  return core::ViewFilter::All;
}

core::KeyPress keyPressOf(int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat) noexcept {
  core::KeyPress press;
  press.ctrl = modifiers.testFlag(Qt::ControlModifier);
  press.shift = modifiers.testFlag(Qt::ShiftModifier);
  press.alt = modifiers.testFlag(Qt::AltModifier) || modifiers.testFlag(Qt::MetaModifier);
  press.autoRepeat = autoRepeat;
  if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) {
    press.key = core::Key::Digit;
    press.digit = static_cast<std::uint8_t>(qtKey - Qt::Key_0);
    return press;
  }
  switch (qtKey) {
    case Qt::Key_Space:
      press.key = core::Key::Space;
      break;
    case Qt::Key_Left:
      press.key = core::Key::Left;
      break;
    case Qt::Key_Right:
      press.key = core::Key::Right;
      break;
    case Qt::Key_Backspace:
      press.key = core::Key::Backspace;
      break;
    case Qt::Key_R:
      press.key = core::Key::R;
      break;
    case Qt::Key_H:
      press.key = core::Key::H;
      break;
    case Qt::Key_B:
      press.key = core::Key::B;
      break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      press.key = core::Key::Enter;
      break;
    case Qt::Key_Escape:
      press.key = core::Key::Escape;
      break;
    case Qt::Key_Slash:
      press.key = core::Key::Slash;
      break;
    default:
      break;
  }
  return press;
}

std::optional<core::KeyPress> parseKeyName(std::string_view name) {
  Qt::KeyboardModifiers modifiers;
  while (true) {
    const auto plus = name.find('+');
    if (plus == std::string_view::npos) {
      break;
    }
    const auto word = name.substr(0, plus);
    if (word == "ctrl") {
      modifiers |= Qt::ControlModifier;
    } else if (word == "shift") {
      modifiers |= Qt::ShiftModifier;
    } else if (word == "alt") {
      modifiers |= Qt::AltModifier;
    } else {
      return std::nullopt;
    }
    name.remove_prefix(plus + 1);
  }
  static constexpr std::pair<std::string_view, int> kKeys[] = {{"space", Qt::Key_Space},
                                                               {"left", Qt::Key_Left},
                                                               {"right", Qt::Key_Right},
                                                               {"backspace", Qt::Key_Backspace},
                                                               {"r", Qt::Key_R},
                                                               {"h", Qt::Key_H},
                                                               {"b", Qt::Key_B},
                                                               {"enter", Qt::Key_Return},
                                                               {"esc", Qt::Key_Escape},
                                                               {"slash", Qt::Key_Slash}};
  for (const auto& [word, key] : kKeys) {
    if (name == word) {
      return keyPressOf(key, modifiers, false);
    }
  }
  if (name.size() == 1 && name[0] >= '0' && name[0] <= '9') {
    return keyPressOf(Qt::Key_0 + (name[0] - '0'), modifiers, false);
  }
  return std::nullopt;
}

// ---- Construction -----------------------------------------------------------------------------------------------

RackWidget::RackWidget(DockHost& host, QWidget* parent) : QWidget(parent), host_(host) {
  setObjectName(QStringLiteral("milkdobs.rack"));
  setFocusPolicy(Qt::StrongFocus); // the dock's keys work while it, or anything in it, has the focus
  setMinimumWidth(kMinRackWidth);
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(4, 4, 4, 4);
  all->setSpacing(4);
  buildHeader(all);

  scroll_ = new PassingScrollArea(this);
  rowsBox_ = new QWidget(scroll_);
  auto* box = new QVBoxLayout(rowsBox_);
  box->setContentsMargins(0, 0, 0, 0);
  empty_ = new QLabel(t("Empty"), rowsBox_);
  empty_->setWordWrap(true);
  empty_->setAlignment(Qt::AlignCenter);
  empty_->setContentsMargins(8, 16, 8, 4);
  box->addWidget(empty_);
  showAll_ = makeButton(rowsBox_, QStringLiteral("master.showall"), t("ShowAll"), t("ShowAll"));
  setLook(showAll_, {.height = kMinTarget + 2, .pad = 12});
  showAll_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  showAll_->hide();
  connect(showAll_, &QPushButton::clicked, this, [this] { clearFilters(); });
  box->addWidget(showAll_, 0, Qt::AlignHCenter);
  grid_ = new QGridLayout;
  grid_->setSpacing(6);
  box->addLayout(grid_);
  box->addStretch(1);
  scroll_->setWidget(rowsBox_);
  all->addWidget(scroll_, 1);

  buildBar(all);
  for (auto* button : findChildren<QAbstractButton*>()) {
    if (!tempoBox_->isAncestorOf(button)) { // in its popover the arrows move between its three buttons
      button->installEventFilter(this);
    }
  }
  arrange();

  timer_.setInterval(kRefreshMs);
  connect(&timer_, &QTimer::timeout, this, [this] {
    if (isVisible()) { // a closed dock costs nothing
      refresh();
    }
  });
  timer_.start();
}

RackWidget::~RackWidget() {
  stop();
}

QString RackWidget::t(const char* key) const {
  return host_.text((std::string("MilkDOBS.Dock.") + key).c_str());
}

QPushButton* RackWidget::masterButton(QBoxLayout* to,
                                      const char* name,
                                      const QString& text,
                                      const QString& label,
                                      core::RackAction action,
                                      bool lights) {
  auto* b = makeButton(this, QStringLiteral("master.") + QString::fromUtf8(name), text, label, lights);
  connect(b, &QPushButton::clicked, this, [this, b, action, label, lights] {
    if (lights) {
      b->setChecked(!b->isChecked());
    }
    send(action, core::TargetMaster{}, {}, label);
  });
  to->addWidget(b);
  return b;
}

/// The logo's word, then one line over the rows: which of them are shown and controlled, and what happened last.
void RackWidget::buildHeader(QVBoxLayout* into) {
  auto* logo = new LogoBanner(this);
  logo->setObjectName(QStringLiteral("master.logo"));
  logo->setAccessibleName(t("Header"));
  into->addWidget(logo);

  auto* card = new Card(this, Card::Fill::Open);
  into->addWidget(card);
  auto* line = new QHBoxLayout(card);
  line->setContentsMargins(4, 4, 4, 4);
  line->setSpacing(6);

  // As the crossfader is: A on the left, B on the right, and the middle is both.
  auto* sides = groove(line);
  constexpr std::array<const char*, 3> kSides{"a", "any", "b"};
  for (std::size_t i = 0; i < kSides.size(); ++i) {
    const std::string side = kSides[i];
    const QString label = t(("Side." + side).c_str());
    const QString text = i == 0 ? QStringLiteral("A") : i == 1 ? t("Side.both") : QStringLiteral("B");
    auto* b = makeButton(this, QStringLiteral("master.side.") + qs(side), text, label, true);
    connect(b, &QPushButton::clicked, this, [this, b, side](bool on) {
      b->setChecked(!on); // it shows what the bus says, on the next tick
      send(core::RackAction::ReachSide, core::TargetMaster{}, {.text = side}, {});
      messageNs_ = 0; // "Showing 2 of 4" says it better than the name of the button
    });
    sides->addWidget(b);
    sides_[i] = b;
  }
  auto* air = groove(line);
  reachProgram_ = makeButton(this, QStringLiteral("master.reach.program"), t("OnAir"), t("OnAir.name"), true);
  connect(reachProgram_, &QPushButton::clicked, this, [this](bool on) {
    reachProgram_->setChecked(!on);
    send(on ? core::RackAction::ReachOnAir : core::RackAction::ReachAll,
         core::TargetMaster{},
         {},
         {});
    messageNs_ = 0;
  });
  air->addWidget(reachProgram_);
  setGlyph(reachProgram_, Glyph::OnAir, 11);
  for (auto* b : {sides_[0], sides_[1], sides_[2], reachProgram_}) {
    setLook(b, {.height = kMinTarget, .flat = true, .pad = 7});
  }
  // Both is where it rests: only a filter that is on has the colour.
  sides_[1]->setStyleSheet(sides_[1]->styleSheet() +
                           QStringLiteral(" QPushButton:checked { background-color: palette(button); border-color: "
                                          "palette(button); color: palette(window-text); }"
                                          " QPushButton:checked:focus { border-color: palette(text); }"));

  message_ = new ElidedLabel(this);
  message_->setAccessibleName(t("Message"));
  message_->setRight();
  line->addWidget(message_, 1);

  auto* ends = new QHBoxLayout;
  ends->setSpacing(0);
  line->addLayout(ends);
  auto* more = makeMenuButton(this, QStringLiteral("master.more"), t("Menu"));
  buildMenu(more);
  more->setMenu(menu_);
  ends->addWidget(more);
  close_ = makeCloseButton(this, QStringLiteral("master.close"), t("Close"));
  close_->setToolTip(t("Close.Help"));
  close_->setVisible(host_.floating());
  connect(close_, &QPushButton::clicked, this, [this] { host_.closeDock(); });
  ends->addWidget(close_);
}

void RackWidget::clearFilters() {
  send(core::RackAction::ReachAll, core::TargetMaster{}, {}, {});
  send(core::RackAction::ReachSide, core::TargetMaster{}, {.text = "any"}, {});
  ViewPrefs prefs = prefs_;
  prefs.filter = core::ViewFilter::All;
  setViewPrefs(prefs);
}

/// What the hands are on, below the rows as in a DAW: a display (tempo, when changes land, the crossfader) and one line
/// of icon buttons. PANIC has no button (D56): Shift+Esc, a hotkey or a remote.
void RackWidget::buildBar(QVBoxLayout* into) {
  auto* card = new Card(this, Card::Fill::Open);
  into->addWidget(card);
  auto* around = new QHBoxLayout(card);
  around->setContentsMargins(6, 6, 6, 6);
  bar_ = new QWidget(card); // no wider than its groups, so in a wide dock it stays together in the middle
  around->addWidget(bar_);
  barGrid_ = new QGridLayout(bar_);
  barGrid_->setContentsMargins(0, 0, 0, 0);
  barGrid_->setHorizontalSpacing(kGroupGap);
  barGrid_->setVerticalSpacing(6);
  for (auto*& group : barGroups_) {
    group = new QWidget(bar_);
    group->setMaximumWidth(kGroupWidth);
  }

  auto* display = groupLine(barGroups_[0]);
  tempo_ = makeButton(this, QStringLiteral("master.tempo"), t("NoBeat"), t("Tempo"));
  tempo_->setToolTip(t("Tempo.Help"));
  setLook(tempo_, {.height = kMinTarget + 2, .width = 92});
  setGlyph(tempo_, Glyph::Metronome);
  buildTempo();
  info_ = new PresetInfoPopover(*this);
  connect(tempo_, &QPushButton::clicked, this, [this] { openTempo(); });
  display->addWidget(tempo_);

  quantize_ = new QComboBox(this);
  nameControl(quantize_, QStringLiteral("master.quantize"), host_.text("MilkDOBS.Quantize"));
  quantize_->setToolTip(t("Quantize.Help"));
  for (const auto q : kQuantize) {
    const std::string name(core::quantizeName(q));
    quantize_->addItem(host_.text(("MilkDOBS.Quantize." + name).c_str()), qs(name));
  }
  connect(quantize_, &QComboBox::activated, this, [this] {
    send(core::RackAction::Quantize,
         core::TargetMaster{},
         {.text = quantize_->currentData().toString().toStdString()},
         host_.text("MilkDOBS.Quantize") + QStringLiteral(": ") + quantize_->currentText());
  });
  display->addWidget(quantize_);

  auto* cross = new ResetSlider(this, 0.5, true);
  nameControl(cross, QStringLiteral("master.crossfade"), t("Crossfade"));
  cross->setToolTip(t("Crossfade.Help"));
  cross->setAccessibleDescription(t("Crossfade.Help"));
  crossfade_.bind(cross, [this](double v) {
    send(core::RackAction::Crossfade, core::TargetAll{}, {.number = v}, {}); // no message: it would only flicker
  });
  display->addSpacing(4);
  display->addWidget(new QLabel(QStringLiteral("A"), this));
  display->addWidget(cross, 1);
  display->addWidget(new QLabel(QStringLiteral("B"), this));

  // Icons only; the tooltip says what each one is and does.
  auto* buttons = groupLine(barGroups_[1]);
  buttons->setSpacing(6);
  buttons->addStretch(1); // in the middle, under the display
  auto* transport = groove(buttons, 2);
  auto* prev = masterButton(transport, "prev", {}, t("PrevAll"), core::RackAction::Prev, false);
  auto* next = masterButton(transport, "next", {}, t("NextAll"), core::RackAction::Next, false);
  auto* random = masterButton(transport, "random", {}, t("RandomAll"), core::RackAction::Random, false);
  auto* takeAll = masterButton(transport, "takeall", {}, t("TakeAll"), core::RackAction::TakeAll, false);
  auto* states = groove(buttons, 2);
  shuffle_ = masterButton(states, "shuffle", {}, t("Shuffle"), core::RackAction::Shuffle, true);
  hold_ = masterButton(states, "hold", {}, t("Hold"), core::RackAction::Hold, true);
  blackout_ = masterButton(states, "blackout", {}, t("Blackout"), core::RackAction::Blackout, true);
  prev->setToolTip(t("PrevAll.Help"));
  next->setToolTip(t("NextAll.Help"));
  random->setToolTip(t("RandomAll.Help"));
  takeAll->setToolTip(t("TakeAll.Help"));
  for (const auto& [b, glyph] : {std::pair{prev, Glyph::Previous},
                                 {next, Glyph::Next},
                                 {random, Glyph::Dice},
                                 {takeAll, Glyph::TakeAll},
                                 {shuffle_, Glyph::Shuffle},
                                 {hold_, Glyph::Pause},
                                 {blackout_, Glyph::Blackout}}) {
    setLook(b, {.height = kMasterHeight, .width = kIconWidth});
    setGlyph(b, glyph, kIconSize);
  }
  buttons->addStretch(1);
}

/// Behind the tempo: set once, or when the tracker is wrong, and then out of the way.
void RackWidget::buildTempo() {
  tempoBox_ = new Card(this, Card::Fill::Open);
  tempoBox_->setObjectName(QStringLiteral("master.tempo.popover"));
  tempoBox_->setWindowFlags(Qt::Popup);
  tempoBox_->setAttribute(Qt::WA_NoMouseReplay); // the click on the tempo that closes it must not open it again
  auto* box = new QVBoxLayout(tempoBox_);
  box->setContentsMargins(10, 10, 10, 10);
  box->setSpacing(8);

  auto* beat = new QHBoxLayout;
  beat->setSpacing(4);
  for (auto*& lamp : beats_) {
    lamp = new BeatLamp(tempoBox_);
    lamp->setAccessibleName(t("Beat"));
    beat->addWidget(lamp);
  }
  position_ = new QLabel(tempoBox_);
  beat->addSpacing(4);
  beat->addWidget(position_, 1);
  box->addLayout(beat);

  leader_ = new QComboBox(tempoBox_);
  nameControl(leader_, QStringLiteral("master.leader"), t("Leader"));
  leader_->setToolTip(t("Leader.Help"));
  leader_->setMinimumWidth(200);
  leader_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  leader_->setPlaceholderText(t("Leader.none"));
  connect(leader_, &QComboBox::activated, this, [this] {
    send(core::RackAction::Leader,
         core::TargetAll{},
         {.text = leader_->currentData().toString().toStdString()},
         t("Leader") + QStringLiteral(": ") + leader_->currentText());
  });
  box->addWidget(leader_);

  auto* line = new QHBoxLayout;
  line->setSpacing(4);
  auto* tap = masterButton(line, "tap", t("Tap"), t("Tap"), core::RackAction::Tap, false);
  auto* half = masterButton(line, "half", QStringLiteral("\u00BD"), t("Half"), core::RackAction::HalfTempo, false);
  auto* twice =
      masterButton(line, "double", QStringLiteral("\u00D72"), t("Double"), core::RackAction::DoubleTempo, false);
  tap->setToolTip(t("Tap.Help"));
  for (auto* b : {tap, half, twice}) {
    setLook(b, {.height = kStageHeight});
  }
  line->setStretchFactor(tap, 3); // the one to hit in time
  box->addLayout(line);
}

/// Above the tempo, and on its screen.
void RackWidget::openTempo() {
  tempoBox_->adjustSize();
  const QPoint corner = tempo_->mapToGlobal(QPoint(0, 0));
  const QRect room = screen()->availableGeometry();
  int y = corner.y() - tempoBox_->height() - 4;
  if (y < room.top()) {
    y = corner.y() + tempo_->height() + 4;
  }
  const int x = std::max(room.left(), std::min(corner.x(), room.right() - tempoBox_->width()));
  tempoBox_->move(x, y);
  tempoBox_->show();
}

/// Puts the bar's groups in as many columns as fit.
void RackWidget::arrange() {
  const int columns = width() >= 2 * kGroupWidth ? 2 : 1;
  if (columns == barColumns_) {
    return;
  }
  barColumns_ = columns;
  for (auto* group : barGroups_) {
    barGrid_->removeWidget(group);
  }
  auto [display, buttons] = barGroups_;
  barGrid_->addWidget(columns == 2 ? buttons : display, 0, 0); // in one line the buttons lead, as in a DAW
  barGrid_->addWidget(columns == 2 ? display : buttons, 2 - columns, columns - 1);
  barGrid_->setColumnStretch(0, columns == 2 ? 0 : 1); // in one line the buttons take no more than they need
  barGrid_->setColumnStretch(1, columns == 2 ? 1 : 0);
  bar_->setMaximumWidth(kGroupWidth + (columns == 2 ? kGroupGap + buttons->sizeHint().width() : 0));
  orderTabs();
}

/// What has no place in the rack: the view filter, the floating switch and the thumbnail rate.
void RackWidget::buildMenu(QWidget* owner) {
  menu_ = new QMenu(owner);
  const auto add = [](QMenu* to, const QString& name, const QString& text) {
    QAction* action = to->addAction(text);
    action->setObjectName(name);
    action->setCheckable(true);
    return action;
  };
  QMenu* view = menu_->addMenu(t("View"));
  for (const auto filter : {core::ViewFilter::All,
                            core::ViewFilter::Program,
                            core::ViewFilter::ProgramOrPreview,
                            core::ViewFilter::Showing}) {
    const QString name = qs(viewFilterName(filter));
    QAction* action = add(view, QStringLiteral("menu.view.") + name, t(("View." + name.toStdString()).c_str()));
    connect(action, &QAction::triggered, this, [this, filter] {
      ViewPrefs prefs = prefs_;
      prefs.filter = filter;
      setViewPrefs(prefs);
    });
    menuFilter_.emplace_back(filter, action);
  }
  view->addSeparator();
  menuProgramFirst_ = add(view, QStringLiteral("menu.programfirst"), t("ProgramFirst"));
  connect(menuProgramFirst_, &QAction::triggered, this, [this] {
    ViewPrefs prefs = prefs_;
    prefs.programFirst = !prefs.programFirst;
    setViewPrefs(prefs);
  });
  menuFloating_ = add(menu_, QStringLiteral("menu.floating"), t("Floating"));
  menuFloating_->setToolTip(t("Floating.Help"));
  connect(menuFloating_, &QAction::triggered, this, [this] { host_.setFloating(!host_.floating()); });
  menu_->setToolTipsVisible(true);
  QMenu* rate = menu_->addMenu(t("ThumbnailRate"));
  for (const int fps : kThumbnailChoices) {
    QAction* action = add(rate, QStringLiteral("menu.fps.%1").arg(fps), t("Fps").arg(fps));
    connect(action, &QAction::triggered, this, [this, fps] {
      ViewPrefs prefs = prefs_;
      prefs.thumbnailFps = fps;
      setViewPrefs(prefs);
    });
    menuFps_.emplace_back(fps, action);
  }
}

// ---- The tick ---------------------------------------------------------------------------------------------------

void RackWidget::refresh() {
  const std::int64_t nowNs = host_.nowNs();
  const core::MasterState master = host_.master();
  strips_ = host_.strips(prefs_.filter == core::ViewFilter::ProgramOrPreview);
  list_.setMaster(master.reach, master.side);
  list_.update(strips_, nowNs);
  refreshRows(nowNs);
  refreshMaster(master, nowNs);
  info_->refresh();
  ++ticks_;
}

void RackWidget::refreshRows(std::int64_t nowNs) {
  const core::RackView view = list_.view(nowNs);
  shown_ = view.visible;
  inRack_ = view.strips;
  std::set<core::StripId> present;
  std::vector<core::StripId> order;
  for (const auto& row : view.rows) {
    present.insert(row.id);
    order.push_back(row.id);
  }
  for (auto it = rows_.begin(); it != rows_.end();) {
    const auto entry =
        std::find_if(view.rows.begin(), view.rows.end(), [&](const core::RackRow& row) { return row.id == it->first; });
    if (entry != view.rows.end() && entry->position == it->second->position()) {
      ++it;
      continue;
    }
    RackRowWidget* gone = it->second;
    gone->dropPictures();
    grid_->removeWidget(gone);
    gone->hide();
    gone->setObjectName({});
    for (QWidget* child : gone->findChildren<QWidget*>()) {
      child->setObjectName({}); // the test hook must not find a control of a row that is on its way out
    }
    gone->deleteLater(); // a press on this very row may be why it goes
    it = rows_.erase(it);
    order_.clear(); // lay out again
  }
  for (const auto& row : view.rows) {
    auto it = rows_.find(row.id);
    if (it == rows_.end()) {
      auto* widget = new RackRowWidget(*this, row.id, row.position);
      widget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Maximum);
      it = rows_.emplace(row.id, widget).first;
    }
  }
  layoutRows(order);
  for (const auto& row : view.rows) {
    core::StripSnapshot snapshot; // a ghost has none left
    for (const auto& strip : strips_) {
      if (strip.info.id == row.id) {
        snapshot = strip.snapshot;
        break;
      }
    }
    RackRowWidget* widget = rows_.at(row.id);
    widget->present(row, snapshot, nowNs);
    widget->updatePictures(row.thumbnail && isVisible(), row.cuePreview && isVisible(), view.thumbnailFps, scroll_->viewport());
  }
  empty_->setVisible(view.rows.empty());
  empty_->setText(view.strips == 0 ? t("Empty") : t("Filtered"));
  showAll_->setVisible(view.rows.empty() && view.strips > 0);
}

void RackWidget::layoutRows(const std::vector<core::StripId>& order) {
  // Wider docks keep the same rack, in as many columns of 380 px as fit (D23).
  const std::uint32_t columns =
      core::rackColumns(static_cast<std::uint32_t>(std::max(0, scroll_->viewport()->width())));
  if (order == order_ && columns == columns_) {
    return;
  }
  for (const auto& [id, row] : rows_) {
    grid_->removeWidget(row);
  }
  for (std::size_t i = 0; i < order.size(); ++i) {
    RackRowWidget* row = rows_.at(order[i]);
    const auto at = static_cast<int>(i);
    grid_->addWidget(row, at / static_cast<int>(columns), at % static_cast<int>(columns), Qt::AlignTop);
    row->show();
  }
  for (std::uint32_t c = 0; c < std::max(columns, columns_); ++c) {
    grid_->setColumnStretch(static_cast<int>(c), c < columns ? 1 : 0);
  }
  order_ = order;
  columns_ = columns;
  orderTabs();
}

void RackWidget::orderTabs() {
  if (bar_ == nullptr || rowsBox_ == nullptr) {
    return;
  }
  const QWidget* card = bar_->parentWidget();
  const bool buttonsLead = barColumns_ == 2; // see arrange()
  std::vector<QWidget*> head;
  std::map<const QWidget*, std::vector<QWidget*>> byRow;
  std::array<std::vector<QWidget*>, 2> transport;
  for (QWidget* w = nextInFocusChain(); w != this; w = w->nextInFocusChain()) {
    if ((w->focusPolicy() & Qt::TabFocus) == 0 || w->focusProxy() != nullptr) {
      continue;
    }
    if (card->isAncestorOf(w)) {
      transport[barGroups_[1]->isAncestorOf(w) == buttonsLead ? 0 : 1].push_back(w);
    } else if (rowsBox_->isAncestorOf(w)) {
      for (const auto& [id, row] : rows_) {
        if (row->isAncestorOf(w)) {
          byRow[row].push_back(w);
          break;
        }
      }
    } else if (isAncestorOf(w)) { // docked, the chain is all of OBS's window: its widgets stay where they are
      head.push_back(w);
    }
  }
  std::vector<QWidget*> all = std::move(head);
  for (const auto& id : order_) {
    if (const auto it = rows_.find(id); it != rows_.end()) {
      const auto& stops = byRow[it->second];
      all.insert(all.end(), stops.begin(), stops.end());
    }
  }
  for (const auto& group : transport) {
    all.insert(all.end(), group.begin(), group.end());
  }
  for (std::size_t i = 1; i < all.size(); ++i) {
    setTabOrder(all[i - 1], all[i]);
  }
}

void RackWidget::refreshMaster(const core::MasterState& m, std::int64_t nowNs) {
  std::vector<std::pair<QString, QString>> leaders{{t("Leader.tap"), QStringLiteral("tap")}};
  for (const auto& strip : strips_) {
    leaders.emplace_back(QString::fromUtf8(strip.snapshot.name), qs(strip.info.id));
  }
  const QString leader = !m.leader ? QString() : m.leader->empty() ? QStringLiteral("tap") : qs(*m.leader);
  refreshCombo(leader_, leaders, leader);

  const core::MasterSnapshot clock = core::masterSnapshot(m, host_.leaderClock(nowNs), nowNs);
  tempo_->setText(clock.beat ? QString::number(clock.bpm, 'f', 1) : t("NoBeat"));
  position_->setText(clock.beat ? t("Position").arg(clock.bar + 1).arg(clock.beatInBar + 1) : t("NoBeat"));
  for (std::size_t i = 0; i < beats_.size(); ++i) {
    beats_[i]->setOn(clock.beat && clock.beatInBar == i);
  }

  const auto toggle = [&](QPushButton* button, const char* key, std::uint32_t on, Lamp lamp) {
    const QString count = t("OnFor").arg(on).arg(m.reached);
    button->setToolTip(t((std::string(key) + ".Help").c_str()) + QLatin1Char('\n') + count);
    button->setAccessibleDescription(count);
    button->setChecked(m.reached > 0 && on == m.reached);
    setLook(button,
            {.height = kMasterHeight, .width = kIconWidth, .lamp = lamp, .some = on > 0 && on < m.reached});
  };
  toggle(shuffle_, "Shuffle", m.shuffleOn, Lamp::Lit);
  toggle(hold_, "Hold", m.holdOn, Lamp::Amber);
  toggle(blackout_, "Blackout", m.blackoutOn, Lamp::White);
  const auto choice = [&](QPushButton* button, const char* help, bool on, std::uint32_t count) {
    button->setChecked(on);
    const QString words = t(count == 1 ? "Sources.one" : "Sources").arg(count);
    if (button->accessibleDescription() != words) {
      button->setAccessibleDescription(words);
      button->setToolTip(t(help) + QLatin1Char('\n') + words);
    }
  };
  choice(reachProgram_, "OnAir.Help", m.reach == core::MasterReach::Program, m.onProgram);
  const auto bothSides = static_cast<std::uint32_t>(std::count_if(strips_.begin(), strips_.end(), [&](const auto& strip) {
    return !strip.info.ignoreMaster && (m.reach == core::MasterReach::All || strip.info.onProgram);
  }));
  choice(sides_[0], "Side.a.Help", m.side == core::CrossfadeGroup::A, m.onSideA);
  choice(sides_[1], "Side.any.Help", m.side == core::CrossfadeGroup::None, bothSides);
  choice(sides_[2], "Side.b.Help", m.side == core::CrossfadeGroup::B, m.onSideB);

  std::vector<core::StripInfo> infos;
  infos.reserve(strips_.size());
  for (const auto& strip : strips_) {
    infos.push_back(strip.info);
  }
  const auto common = core::commonQuantize(infos, m.reach, m.side);
  if (!quantize_->view()->isVisible()) { // nobody is choosing
    quantize_->setPlaceholderText(m.reached > 0 ? t("Mixed") : QStringLiteral("\u2013"));
    quantize_->setCurrentIndex(common ? quantize_->findData(qs(core::quantizeName(*common))) : -1);
  }
  for (const auto& [filter, action] : menuFilter_) {
    action->setChecked(prefs_.filter == filter);
  }
  menuProgramFirst_->setChecked(prefs_.programFirst);
  const bool floats = host_.floating();
  menuFloating_->setChecked(floats);
  close_->setVisible(floats);
  for (const auto& [fps, action] : menuFps_) {
    action->setChecked(prefs_.thumbnailFps == fps);
  }
  crossfade_.refresh(m.crossfade);
  if (messageNs_ == 0 || nowNs - messageNs_ > kMessageNs) {
    messageNs_ = 0;
    message_->setLine(inRack_ == 0 ? QString() : t("Showing").arg(shown_).arg(inRack_));
    message_->setTone(shown_ < inRack_ ? ElidedLabel::Tone::Plain : ElidedLabel::Tone::Muted);
  }
}

void RackWidget::setViewPrefs(const ViewPrefs& prefs) {
  const auto before = prefs_.noCuePreview;
  prefs_ = prefs;
  prefs_.thumbnailFps = std::clamp(prefs_.thumbnailFps, core::kMinThumbnailFps, core::kMaxThumbnailFps);
  for (const auto& id : before) {
    list_.setCuePreview(id, true);
  }
  applyViewPrefs();
  refresh();
}

void RackWidget::applyViewPrefs() {
  for (const auto& id : prefs_.noCuePreview) {
    list_.setCuePreview(id, false);
  }
  list_.setFilter(prefs_.filter);
  list_.setProgramFirst(prefs_.programFirst);
  list_.setThumbnailSetting(prefs_.thumbnailFps);
}

void RackWidget::dropRows() {
  info_->dismiss();
  for (const auto& [id, row] : rows_) {
    delete row; // releases its pictures, and with them their sources, while the host is still whole
  }
  rows_.clear();
  order_.clear();
}

void RackWidget::stop() {
  timer_.stop();
  dropRows();
}

void RackWidget::reset() {
  dropRows();
  strips_.clear();
  list_.reset();
  applyViewPrefs(); // OBS loads a collection's preferences before it says that the collection has changed
  message_->setLine({});
  messageNs_ = 0;
  empty_->setVisible(true);
}

void RackWidget::forgetCollection() {
  prefs_ = {};
  reset();
}

std::vector<RackWidget::ShownRow> RackWidget::shownRows() const {
  std::vector<ShownRow> out;
  for (const auto& id : order_) {
    if (const auto it = rows_.find(id); it != rows_.end()) {
      out.push_back({id, it->second->position(), it->second->titleText(), it->second->tallyText()});
    }
  }
  return out;
}

// ---- Commands ---------------------------------------------------------------------------------------------------

core::Result RackWidget::send(core::RackAction action,
                              const core::Target& target,
                              const core::RackValue& value,
                              const QString& label) {
  core::Result result;
  for (const auto& command : core::rackCommands(action, target, value)) {
    result = host_.submit(command);
    if (result.outcome == core::Outcome::Rejected) {
      break;
    }
  }
  if (!label.isEmpty()) {
    report(result, label);
  }
  return result;
}

void RackWidget::report(const core::Result& result, const QString& label) {
  if (result.outcome != core::Outcome::Rejected) {
    say(result.targets.empty() ? label : t("Sent").arg(label).arg(result.targets.size()));
  } else if (result.reason == core::Reason::NoLeader) {
    say(t("Rejected.no_leader").arg(label));
  } else if (result.reason == core::Reason::NoTargets) {
    say(t("Rejected.no_targets").arg(label));
  } else {
    say(t("Rejected.other").arg(label, qs(core::reasonName(result.reason))));
  }
}

void RackWidget::say(const QString& message) {
  messageNs_ = host_.nowNs();
  message_->setTone(ElidedLabel::Tone::Plain);
  message_->setLine(message);
}

void RackWidget::openInfo(const core::StripId& id, const QWidget& beside) {
  const std::string preset = host_.livePresetOf(id);
  const auto strip = std::find_if(strips_.begin(), strips_.end(), [&](const auto& s) { return s.info.id == id; });
  if (preset.empty() || strip == strips_.end()) {
    return;
  }
  std::array<std::string, 8> macros;
  for (std::size_t i = 0; i < macros.size(); ++i) {
    macros[i] = strip->snapshot.macroNames[i];
  }
  info_->openFor(id, host_.presetFacts(preset), macros, beside, pressedByHook_ || testAttribute(Qt::WA_DontShowOnScreen));
}

void RackWidget::edit(const core::Command& command, const QString& label) {
  report(host_.submit(command), label);
}

void RackWidget::rowAct(const core::StripId& id,
                        core::RackAction action,
                        const core::RackValue& value,
                        const QString& label) {
  send(action, list_.rowTarget(id, action), value, label);
}

void RackWidget::clickHeader(const core::StripId& id, core::SelectMode mode) {
  list_.click(id, mode);
  refresh();
}

void RackWidget::useRow(const core::StripId& id) {
  const auto selected = list_.selection();
  if (std::find(selected.begin(), selected.end(), id) == selected.end()) {
    clickHeader(id, core::SelectMode::Replace);
  }
}

void RackWidget::toggleOpen(const core::StripId& id) {
  list_.toggleOpen(id);
  refresh();
}

void RackWidget::toggleSetup() {
  setupOpen_ = !setupOpen_;
  refresh();
}

void RackWidget::toggleCuePreview(const core::StripId& id) {
  if (prefs_.noCuePreview.erase(id) == 0) {
    prefs_.noCuePreview.insert(id);
  }
  list_.setCuePreview(id, !prefs_.noCuePreview.contains(id));
  refresh();
}

bool RackWidget::cueOnStrip(const core::StripId& id, const std::string& presetId) {
  core::Command command;
  command.verb = core::Verb::Cue;
  command.target = core::TargetStrip{id};
  command.args.text = presetId;
  command.origin = core::Origin::Dock;
  const core::Result result = host_.submit(command);
  report(result, t("Cue"));
  return result.outcome != core::Outcome::Rejected;
}

bool RackWidget::handleKey(const core::KeyPress& press) {
  const auto action = core::mapKey(press);
  if (!action) {
    return false;
  }
  if (action->kind == core::KeyAction::Kind::FocusSearch) {
    host_.focusLibrary();
    return true;
  }
  const auto commands = core::applyKey(*action, list_);
  if (action->kind == core::KeyAction::Kind::Select) {
    refresh();
    return true;
  }
  if (commands.empty()) {
    say(t("NoSelection"));
    return true;
  }
  core::Result result;
  for (const auto& command : commands) {
    result = host_.submit(command);
    if (result.outcome == core::Outcome::Rejected) {
      break;
    }
  }
  report(result, t(actionKey(action->action)));
  return true;
}

// ---- Events -----------------------------------------------------------------------------------------------------

bool RackWidget::event(QEvent* event) {
  // Keep the dock's keys from a window-wide shortcut of OBS while the dock has the focus.
  if (event->type() == QEvent::ShortcutOverride) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (core::mapKey(keyPressOf(key->key(), key->modifiers(), false))) {
      event->accept();
      return true;
    }
  }
  return QWidget::event(event);
}

void RackWidget::keyPressEvent(QKeyEvent* event) {
  if (handleKey(keyPressOf(event->key(), event->modifiers(), event->isAutoRepeat()))) {
    event->accept();
  } else {
    QWidget::keyPressEvent(event);
  }
}

bool RackWidget::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::KeyPress) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if ((key->key() == Qt::Key_Left || key->key() == Qt::Key_Right) &&
        handleKey(keyPressOf(key->key(), key->modifiers(), key->isAutoRepeat()))) {
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void RackWidget::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  if (onShow) {
    onShow();
  }
}

void RackWidget::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  arrange();
}

void RackWidget::hideEvent(QHideEvent* event) {
  for (const auto& [id, row] : rows_) {
    row->dropPictures(); // nothing is drawn for a dock nobody can see
  }
  QWidget::hideEvent(event);
}

// ---- Test hook --------------------------------------------------------------------------------------------------

bool RackWidget::usable(const QWidget& control) const {
  return control.isEnabled() && (tempoBox_->isAncestorOf(&control) ||
                                 (info_->isAncestorOf(&control) ? info_->isOpen() : control.isVisibleTo(this)));
}

bool RackWidget::press(const std::string& control) {
  const std::string_view name(control);
  if (name.starts_with("key.")) {
    const auto key = parseKeyName(name.substr(4));
    return key && handleKey(*key);
  }
  if (name.starts_with("select.")) {
    auto rest = name.substr(7);
    core::SelectMode mode = core::SelectMode::Replace;
    if (const auto dot = rest.find('.'); dot != std::string_view::npos) {
      const auto word = rest.substr(dot + 1);
      if (word != "toggle" && word != "range") {
        return false;
      }
      mode = word == "toggle" ? core::SelectMode::Toggle : core::SelectMode::Range;
      rest = rest.substr(0, dot);
    }
    for (const auto& strip : strips_) {
      if (std::to_string(strip.info.position) == rest) {
        clickHeader(strip.info.id, mode);
        return true;
      }
    }
    return false;
  }
  if (name.starts_with("menu.")) {
    auto* action = menu_->findChild<QAction*>(qs(name)); // submenus are its children
    if (action == nullptr || !action->isEnabled()) {
      return false;
    }
    action->trigger();
    return true;
  }
  for (auto* button : findChildren<QPushButton*>(qs(name))) {
    // What a user could not press, the hook does not press either; a button with a menu would block.
    if (usable(*button) && button->menu() == nullptr) {
      pressedByHook_ = true;
      button->click();
      pressedByHook_ = false;
      return true;
    }
  }
  return false;
}

bool RackWidget::set(const std::string& control, double value) {
  for (QWidget* widget : findChildren<QWidget*>(qs(control))) {
    if (!usable(*widget)) {
      continue;
    }
    if (auto* slider = qobject_cast<QAbstractSlider*>(widget)) {
      slider->setValue(static_cast<int>(std::lround(std::clamp(value, 0.0, 1.0) * kSteps)));
      return true;
    }
    if (auto* combo = qobject_cast<QComboBox*>(widget)) {
      const int index = static_cast<int>(value);
      if (index < 0 || index >= combo->count()) {
        return false;
      }
      combo->setCurrentIndex(index);
      emit combo->activated(index); // what choosing it says
      return true;
    }
    if (auto* spin = qobject_cast<QSpinBox*>(widget)) {
      spin->setValue(static_cast<int>(value));
      return true;
    }
    if (auto* spin = qobject_cast<QDoubleSpinBox*>(widget)) {
      spin->setValue(value);
      return true;
    }
  }
  return false;
}

} // namespace milkdobs::obs
