// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/DockWidgets.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QIconEngine>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <algorithm>
#include <cmath>
#include <utility>

namespace milkdobs::obs {

QColor mix(const QColor& a, const QColor& b, double share) {
  const auto part = [share](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * share)); };
  return {part(a.red(), b.red()), part(a.green(), b.green()), part(a.blue(), b.blue())};
}

QColor mutedText(const QPalette& palette) {
  return mix(palette.color(QPalette::WindowText), palette.color(QPalette::Base), 0.35);
}

namespace {
constexpr int kEchoMs = 600; // how long a moved control ignores the source's older value
constexpr const char* kInkWhenOn = "milkdobsInkWhenOn";

class GlyphEngine final : public QIconEngine {
public:
  GlyphEngine(QPushButton* button, Glyph glyph) : button_(button), glyph_(glyph) {}
  [[nodiscard]] QIconEngine* clone() const override { return new GlyphEngine(button_, glyph_); }
  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
    QPixmap out(size);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    paint(&painter, QRect(QPoint(0, 0), size), mode, state);
    return out;
  }
  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
    const QPalette palette = QApplication::palette();
    QColor colour = palette.color(QPalette::ButtonText);
    if (mode == QIcon::Disabled) {
      colour = mix(palette.color(QPalette::Button), colour, 0.4);
    } else if (state == QIcon::On && button_ != nullptr && button_->property(kInkWhenOn).toBool()) {
      colour = QColor(QLatin1String(kInk));
    }
    drawGlyph(painter, glyph_, rect, colour, state == QIcon::On);
  }

private:
  QPointer<QPushButton> button_;
  Glyph glyph_;
};
}

void drawGlyph(QPainter* painter, Glyph glyph, const QRectF& rect, const QColor& colour, bool filled) {
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  painter->translate(rect.topLeft());
  painter->scale(rect.height() / 16.0, rect.height() / 16.0); // a wider icon has its gap to the text on the right
  painter->setPen(QPen(colour, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath path;
  switch (glyph) {
    case Glyph::Previous:
    case Glyph::Next:
      if (glyph == Glyph::Previous) {
        painter->translate(16, 0);
        painter->scale(-1, 1);
      }
      painter->setBrush(colour);
      painter->drawPolygon(QPolygonF({{3.5, 3.5}, {3.5, 12.5}, {10.0, 8.0}}));
      painter->drawLine(QPointF(13, 3.5), QPointF(13, 12.5));
      break;
    case Glyph::Shuffle:
      for (const auto& [from, to] : {std::pair{4.0, 12.0}, {12.0, 4.0}}) {
        path.moveTo(1.5, from);
        path.lineTo(4.5, from);
        path.lineTo(9.5, to);
        path.lineTo(14, to);
        path.moveTo(12, to - 2);
        path.lineTo(14.2, to);
        path.lineTo(12, to + 2);
      }
      painter->drawPath(path);
      break;
    case Glyph::Dice:
      painter->drawRoundedRect(QRectF(2, 2, 12, 12), 2, 2);
      painter->setPen(Qt::NoPen);
      painter->setBrush(colour);
      for (const double at : {5.2, 8.0, 10.8}) {
        painter->drawEllipse(QPointF(at, at), 1.2, 1.2);
      }
      break;
    case Glyph::Back:
      path.moveTo(5, 2.5);
      path.lineTo(2, 5.5);
      path.lineTo(5, 8.5);
      path.moveTo(2, 5.5);
      path.lineTo(10, 5.5);
      path.arcTo(QRectF(6.5, 5.5, 7, 7), 90, -180);
      path.lineTo(6, 12.5);
      painter->drawPath(path);
      break;
    case Glyph::Blackout:
      painter->drawEllipse(QRectF(2, 2, 12, 12));
      painter->drawLine(QPointF(3.8, 3.8), QPointF(12.2, 12.2));
      break;
    case Glyph::Pause:
      painter->setPen(Qt::NoPen);
      painter->setBrush(colour);
      painter->drawRoundedRect(QRectF(3.5, 3, 3.2, 10), 0.8, 0.8);
      painter->drawRoundedRect(QRectF(9.3, 3, 3.2, 10), 0.8, 0.8);
      break;
    case Glyph::TakeAll: // several, on one line
      painter->setPen(QPen(colour, 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      painter->setBrush(colour);
      for (const double top : {2.0, 9.0}) {
        painter->drawPolygon(QPolygonF({{3.5, top}, {3.5, top + 5}, {9.0, top + 2.5}}));
      }
      painter->setPen(QPen(colour, 1.6, Qt::SolidLine, Qt::RoundCap));
      painter->drawLine(QPointF(12.5, 2), QPointF(12.5, 14));
      break;
    case Glyph::Metronome:
      painter->drawPolygon(QPolygonF({{6.0, 2.0}, {10.0, 2.0}, {13.0, 14.0}, {3.0, 14.0}}));
      painter->drawLine(QPointF(8, 11), QPointF(12.8, 4));
      break;
    case Glyph::Heart:
      path.moveTo(8, 13.4);
      path.cubicTo(3.2, 10, 1.8, 7.8, 1.8, 5.7);
      path.cubicTo(1.8, 3.9, 3.2, 2.6, 4.9, 2.6);
      path.cubicTo(6.2, 2.6, 7.4, 3.4, 8, 4.6);
      path.cubicTo(8.6, 3.4, 9.8, 2.6, 11.1, 2.6);
      path.cubicTo(12.8, 2.6, 14.2, 3.9, 14.2, 5.7);
      path.cubicTo(14.2, 7.8, 12.8, 10, 8, 13.4);
      painter->setBrush(filled ? QBrush(colour) : QBrush(Qt::NoBrush));
      painter->drawPath(path);
      break;
    case Glyph::Star:
      painter->setBrush(filled ? QBrush(colour) : QBrush(Qt::NoBrush));
      painter->setPen(QPen(colour, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      painter->drawPolygon(QPolygonF({{8, 1.8}, {9.9, 5.8}, {14.3, 6.3}, {11, 9.3}, {11.9, 13.6}, {8, 11.4}, {4.1, 13.6},
                                      {5, 9.3}, {1.7, 6.3}, {6.1, 5.8}}));
      break;
    case Glyph::Folder:
      painter->setPen(QPen(colour, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      painter->drawPolygon(QPolygonF({{1.8, 3}, {6, 3}, {7.6, 4.8}, {14.2, 4.8}, {14.2, 13}, {1.8, 13}}));
      break;
    case Glyph::CloseAll: // two arrows that meet, or part
    case Glyph::OpenAll:
      for (const auto& [from, to] : glyph == Glyph::CloseAll ? std::array{std::pair{2.6, 6.2}, std::pair{13.4, 9.8}}
                                                             : std::array{std::pair{6.2, 2.6}, std::pair{9.8, 13.4}}) {
        path.moveTo(4, from);
        path.lineTo(8, to);
        path.lineTo(12, from);
      }
      painter->drawPath(path);
      break;
    case Glyph::Search:
      painter->drawEllipse(QRectF(2.2, 2.2, 9.2, 9.2));
      painter->drawLine(QPointF(10.4, 10.4), QPointF(14, 14));
      break;
    case Glyph::Info:
      painter->setPen(QPen(colour, 1.3, Qt::SolidLine, Qt::RoundCap));
      painter->drawEllipse(QRectF(1.8, 1.8, 12.4, 12.4));
      painter->setPen(QPen(colour, 1.7, Qt::SolidLine, Qt::RoundCap));
      painter->drawLine(QPointF(8, 7.6), QPointF(8, 11.2));
      painter->drawPoint(QPointF(8, 4.9));
      break;
    case Glyph::Funnel:
      painter->setPen(QPen(colour, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      painter->drawPolygon(QPolygonF({{2, 3}, {14, 3}, {9.6, 8.4}, {9.6, 12}, {6.4, 13.8}, {6.4, 8.4}}));
      break;
    case Glyph::ArrowDown:
    case Glyph::ArrowRight:
      if (glyph == Glyph::ArrowRight) {
        painter->translate(0, 16);
        painter->rotate(-90);
      }
      path.moveTo(4, 6);
      path.lineTo(8, 10);
      path.lineTo(12, 6);
      painter->drawPath(path);
      break;
  }
  painter->restore();
}

GlyphLabel::GlyphLabel(QWidget* parent, Glyph glyph) : QWidget(parent), glyph_(glyph) {
  setFixedSize(14, 14);
}

void GlyphLabel::setWarning(bool on) {
  if (on != warning_) {
    warning_ = on;
    update();
  }
}

void GlyphLabel::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  drawGlyph(&painter, glyph_, rect(), warning_ ? QColor(QLatin1String(kAmber)) : palette().color(QPalette::WindowText));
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

void ElidedLabel::setTone(Tone tone) {
  if (tone != tone_) {
    tone_ = tone;
    update();
  }
}

void ElidedLabel::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, width());
  if (tone_ == Tone::Muted && isEnabled()) {
    painter.setPen(mutedText(palette()));
    painter.drawText(rect(), static_cast<int>(side_ | Qt::AlignVCenter), shown);
    return;
  }
  style()->drawItemText(
      &painter, rect(), static_cast<int>(side_ | Qt::AlignVCenter), palette(), isEnabled(), shown, foregroundRole());
}

void ElidedLabel::setCentred(bool on) { side_ = on ? Qt::AlignHCenter : Qt::AlignLeft; }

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

DropZone::DropZone(QWidget* parent) : ElidedButton(parent) {
  setAutoDefault(false);
  setFocusPolicy(Qt::TabFocus);
  setAttribute(Qt::WA_Hover); // drawn again when the mouse comes and goes
  setStyleSheet(QStringLiteral("QPushButton { margin: 0px; padding: 0px 8px; height: %1px; min-height: %1px; "
                               "max-height: %1px; background: transparent; border: none; }")
                    .arg(kStageHeight));
}

void DropZone::setUnder(bool on) {
  if (on != under_) {
    under_ = on;
    update();
  }
}

void DropZone::paintEvent(QPaintEvent*) {
  const bool lit = under_ || underMouse() || hasFocus();
  const QColor base = palette().color(QPalette::Base);
  const QColor ink = palette().color(QPalette::WindowText);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  constexpr double kDot = 2.0;
  QPen dots(under_ || hasFocus() ? palette().color(QPalette::Link) : mix(base, ink, lit ? 0.7 : 0.4), kDot);
  dots.setCapStyle(Qt::RoundCap);
  dots.setDashPattern({0.01, 3.5}); // in pen widths, and the round caps add one: dots of 2 px, 5 px apart
  painter.setPen(dots);
  painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
  painter.setPen(lit ? ink : mutedText(palette()));
  painter.drawText(
      rect().adjusted(8, 0, -8, 0), Qt::AlignCenter, fontMetrics().elidedText(text(), Qt::ElideRight, width() - 16));
}

// ---- Card, BeatLamp, TallyDot ---------------------------------------------------------------------------------------------

Card::Card(QWidget* parent, Fill fill) : QFrame(parent), fill_(fill) {}

void Card::setFace(Fill fill, Edge edge) {
  if (fill != fill_ || edge != edge_) {
    fill_ = fill;
    edge_ = edge;
    update();
  }
}

void Card::paintEvent(QPaintEvent*) {
  const QColor base = palette().color(QPalette::Base);
  const QColor fill = fill_ == Fill::Groove ? palette().color(QPalette::Window)
                      : fill_ == Fill::Open ? mix(base, palette().color(QPalette::Button), 0.5)
                                            : base;
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(edge_ == Edge::None ? QPen(Qt::NoPen)
                                     : QPen(edge_ == Edge::Failed ? QColor(QStringLiteral("#ffa000"))
                                                                  : palette().color(QPalette::Highlight),
                                            2));
  painter.setBrush(fill);
  const double inset = edge_ == Edge::None ? 0.0 : 1.0;
  painter.drawRoundedRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset), 5, 5);
}

BeatLamp::BeatLamp(QWidget* parent) : QWidget(parent) {
  setFixedSize(10, 10);
}

void BeatLamp::setOn(bool on) {
  if (on != on_) {
    on_ = on;
    update();
  }
}

void BeatLamp::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(on_ ? QColor(QLatin1String(kAmber))
                       : mix(palette().color(QPalette::Base), palette().color(QPalette::WindowText), 0.2));
  painter.drawRoundedRect(rect(), 2, 2);
}

TallyDot::TallyDot(QWidget* parent) : QWidget(parent) {
  setFixedSize(14, 14);
}

void TallyDot::setState(State state) {
  if (state != state_) {
    state_ = state;
    update();
  }
}

void TallyDot::paintEvent(QPaintEvent*) {
  if (state_ == State::Off) {
    return;
  }
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(QLatin1String(state_ == State::Program ? kTally : kTallyPreview)));
  painter.drawEllipse(QRectF(rect()).adjusted(2, 2, -2, -2));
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

void ResetDial::setFallback(double fallback) { fallback_ = static_cast<int>(std::lround(fallback * kSteps)); }

void ResetDial::paintEvent(QPaintEvent*) {
  const QColor base = palette().color(QPalette::Base);
  const QColor ink = palette().color(QPalette::WindowText);
  const double side = std::min(width(), height());
  const QRectF ring(width() / 2.0 - side / 2 + 3, height() / 2.0 - side / 2 + 3, side - 6, side - 6);
  const double share = static_cast<double>(value() - minimum()) / std::max(1, maximum() - minimum());
  constexpr double kStart = 225.0; // from lower left, clockwise, 270 degrees
  constexpr double kSpan = 270.0;
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(mix(base, ink, 0.25), 4, Qt::SolidLine, Qt::FlatCap));
  painter.drawArc(ring, static_cast<int>(kStart * 16), static_cast<int>(-kSpan * 16));
  painter.setPen(QPen(palette().color(isEnabled() ? QPalette::Link : QPalette::Mid), 4, Qt::SolidLine, Qt::FlatCap));
  painter.drawArc(ring, static_cast<int>(kStart * 16), static_cast<int>(std::lround(-kSpan * share * 16)));
  const double angle = (kStart - kSpan * share) * 3.14159265358979 / 180.0;
  const QPointF out(std::cos(angle), -std::sin(angle));
  painter.setPen(QPen(ink, 2, Qt::SolidLine, Qt::RoundCap));
  painter.drawLine(ring.center() + out * (ring.width() * 0.16), ring.center() + out * (ring.width() * 0.34));
  if (hasFocus()) {
    painter.setPen(QPen(ink, 1));
    painter.drawEllipse(ring.adjusted(-2.5, -2.5, 2.5, 2.5));
  }
}

void ResetDial::mouseDoubleClickEvent(QMouseEvent*) {
  setValue(fallback_);
}

bool ResetDial::event(QEvent* event) {
  // OBS has Delete as a window shortcut ("remove source"), which must not have it while a dial has the focus.
  if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Delete) {
    event->accept();
    return true;
  }
  return QDial::event(event);
}

void ResetDial::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Delete) {
    setValue(fallback_);
    return;
  }
  QDial::keyPressEvent(event);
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
  setLook(button, {});
  return button;
}

void setLook(QPushButton* button, const ButtonLook& look) {
  const QString lamp = look.lamp == Lamp::Amber   ? QLatin1String(kAmber)
                       : look.lamp == Lamp::White ? QLatin1String(kWhite)
                                                  : QStringLiteral("palette(highlight)");
  const int border = look.some ? 2 : 1;
  // The themes pad buttons for dialogs; six of them have to fit in 400 px. Their margins are part of the widget and
  // their height is only a wish, so without this a button is drawn 24 px high as soon as the rows overflow.
  const int inside = look.height - 2 * border;
  QString sheet = QStringLiteral("QPushButton { margin: 0px; padding: 0px 4px; min-width: 20px; height: %1px; "
                                 "min-height: %1px; max-height: %1px; border-width: %2px; border-style: solid; }")
                      .arg(inside)
                      .arg(border);
  if (look.width > 0) {
    sheet += QStringLiteral(" QPushButton { min-width: %1px; max-width: %1px; }").arg(look.width - 2 * border - 8);
  }
  if (look.some) {
    sheet += QStringLiteral(" QPushButton { border-color: %1; }").arg(lamp);
  }
  if (look.lamp != Lamp::Lit) {
    sheet += QStringLiteral(" QPushButton:checked { background-color: %1; border-color: %1; color: %2; }")
                 .arg(lamp, QLatin1String(kInk));
  }
  if (look.flat) {
    sheet += QStringLiteral(" QPushButton { background-color: transparent; border-color: transparent; "
                            "color: palette(window-text); }"
                            " QPushButton:hover { border-color: palette(light); }"
                            " QPushButton:checked { background-color: palette(highlight); border-color: "
                            "palette(highlight); color: palette(highlighted-text); }");
  }
  if (look.plain) {
    sheet += QStringLiteral(" QPushButton:checked { background-color: %1; border-color: %1; }")
                 .arg(look.flat ? QStringLiteral("transparent") : QStringLiteral("palette(button)"));
  }
  if (look.primary) {
    sheet += QStringLiteral(" QPushButton { background-color: palette(highlight); border-color: palette(highlight); "
                            "color: palette(highlighted-text); font-weight: bold; }"
                            " QPushButton:hover { border-color: palette(link); }"
                            " QPushButton:pressed { background-color: palette(dark); }"
                            " QPushButton:disabled { background-color: transparent; border-color: palette(button); "
                            "color: palette(light); }");
  }
  if (look.armed) {
    sheet += QStringLiteral(" QPushButton { background-color: %1; border-color: %1; color: %2; }")
                 .arg(QLatin1String(kAmber), QLatin1String(kInk));
  }
  if (look.danger) {
    sheet += QStringLiteral(" QPushButton { background-color: %1; border-color: %1; color: white; font-weight: bold; }"
                            " QPushButton:hover { border-color: white; }")
                 .arg(QLatin1String(kDanger));
  }
  sheet += QStringLiteral(" QPushButton:focus { border-color: palette(text); }"); // the keyboard's, whatever the look
  if (button->styleSheet() != sheet) {
    button->setProperty(kInkWhenOn, look.lamp != Lamp::Lit);
    button->setStyleSheet(sheet);
  }
}

void setGlyph(QPushButton* button, Glyph glyph, int size) {
  button->setIcon(QIcon(new GlyphEngine(button, glyph)));
  button->setIconSize({button->text().isEmpty() ? size : size + 5, size});
}

void nameControl(QWidget* control, const QString& objectName, const QString& accessible) {
  control->setObjectName(objectName);
  control->setAccessibleName(accessible);
  control->setToolTip(accessible);
  control->setMinimumHeight(kMinTarget);
  control->setStyleSheet(QStringLiteral("QComboBox, QSpinBox { margin-top: 0px; margin-bottom: 0px; "
                                        "padding-top: 0px; padding-bottom: 0px; min-height: %1px; }")
                             .arg(kMinTarget)); // as drawn: a theme's margins would be taken from it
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
