// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/DockWidgets.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QKeyEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <cmath>
#include <utility>

namespace milkdobs::obs {

namespace {
constexpr int kEchoMs = 600; // how long a moved control ignores the source's older value
}

QString qs(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// ---- ElidedLabel, ElidedButton --------------------------------------------------------------------------------

ElidedLabel::ElidedLabel(QWidget* parent) : QLabel(parent) {
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  setTextFormat(Qt::PlainText); // a preset name is never markup
}

void ElidedLabel::setLine(const QString& text) {
  if (text != QLabel::text()) {
    setText(text);
    setToolTip(text);
  }
}

void ElidedLabel::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  style()->drawItemText(&painter,
                        rect(),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        palette(),
                        isEnabled(),
                        fontMetrics().elidedText(text(), Qt::ElideRight, width()),
                        foregroundRole());
}

ElidedButton::ElidedButton(QWidget* parent) : QPushButton(parent) {
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

QSize ElidedButton::sizeHint() const {
  return {kMinTarget, std::max(kMinTarget, QPushButton::sizeHint().height())};
}

void ElidedButton::paintEvent(QPaintEvent*) {
  QStylePainter painter(this);
  QStyleOptionButton option;
  initStyleOption(&option);
  const int room = style()->subElementRect(QStyle::SE_PushButtonContents, &option, this).width() - 4;
  option.text = fontMetrics().elidedText(option.text, Qt::ElideRight, std::max(0, room));
  painter.drawControl(QStyle::CE_PushButton, option);
}

// ---- PassingScrollArea, ResetDial -----------------------------------------------------------------------------

PassingScrollArea::PassingScrollArea(QWidget* parent) : QScrollArea(parent) {
  setWidgetResizable(true);
  setFrameShape(QFrame::NoFrame);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setFocusPolicy(Qt::NoFocus);
}

void PassingScrollArea::keyPressEvent(QKeyEvent* event) {
  event->ignore();
}

ResetDial::ResetDial(QWidget* parent, double fallback)
    : QDial(parent), fallback_(static_cast<int>(std::lround(fallback * kSteps))) {}

void ResetDial::mouseDoubleClickEvent(QMouseEvent*) {
  setValue(fallback_);
}

// ---- Controls -------------------------------------------------------------------------------------------------

QPushButton*
makeButton(QWidget* parent, const QString& objectName, const QString& text, const QString& accessible, bool lights) {
  auto* button = new QPushButton(text, parent);
  button->setObjectName(objectName);
  button->setAccessibleName(accessible);
  button->setToolTip(accessible);
  button->setMinimumSize(kMinTarget, kMinTarget);
  button->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
  button->setCheckable(lights);
  button->setAutoDefault(false); // Enter is TAKE ALL, not "press the focused button"
  button->setFocusPolicy(Qt::TabFocus);
  // The themes pad buttons for dialogs; six of them have to fit in 400 px.
  button->setStyleSheet(QStringLiteral("QPushButton { padding-left: 4px; padding-right: 4px; min-width: 20px; }"));
  return button;
}

void nameControl(QWidget* control, const QString& objectName, const QString& accessible) {
  control->setObjectName(objectName);
  control->setAccessibleName(accessible);
  control->setToolTip(accessible);
  control->setMinimumHeight(kMinTarget);
  control->setFocusPolicy(Qt::TabFocus);
}

void Knob::bind(QAbstractSlider* w, std::function<void(double)> fn) {
  widget = w;
  send = std::move(fn);
  widget->setRange(0, kSteps);
  QObject::connect(widget, &QAbstractSlider::valueChanged, widget, [this] {
    pending = true;
    moved.start();
  });
}

void Knob::refresh(double current) {
  if (pending) {
    pending = false;
    send(static_cast<double>(widget->value()) / kSteps);
  } else if (!widget->isSliderDown() && (!moved.isValid() || moved.elapsed() > kEchoMs)) {
    const QSignalBlocker quiet(widget);
    widget->setValue(static_cast<int>(std::lround(current * kSteps)));
  }
}

void refreshCombo(QComboBox* combo, const std::vector<std::pair<QString, QString>>& items, const QString& current) {
  if (combo->view()->isVisible()) {
    return; // somebody is choosing
  }
  bool same = combo->count() == static_cast<int>(items.size());
  for (int i = 0; same && i < combo->count(); ++i) {
    const auto& item = items[static_cast<std::size_t>(i)];
    same = combo->itemText(i) == item.first && combo->itemData(i).toString() == item.second;
  }
  if (!same) {
    combo->clear();
    for (const auto& [text, data] : items) {
      combo->addItem(text, data);
    }
  }
  const int at = combo->findData(current);
  if (combo->currentIndex() != at) {
    combo->setCurrentIndex(at);
  }
}

} // namespace milkdobs::obs
