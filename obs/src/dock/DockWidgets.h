// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Small pieces the rack is built from. Colours come from OBS's theme (palette roles); the only fixed ones are those
// docs/06 "Accessibility" lists: tally, a failed source, and the state colours of D40.

#pragma once

#include <QAbstractSlider>
#include <QDial>
#include <QElapsedTimer>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QString>
#include <functional>
#include <string_view>

class QComboBox;
class QPainter;
class QRectF;

namespace milkdobs::obs {

inline constexpr int kSteps = 1000;   ///< Sliders and dials: 0-1 in this many steps.
inline constexpr int kMinTarget = 28; ///< docs/06 "Minimum hit target", pixels, as drawn: without a theme's margins.
inline constexpr int kButtonHeight = 32;
inline constexpr int kStageHeight = 36; ///< What is pressed in a hurry: a row's transport, Take, Cut, Hold, Panic...
inline constexpr int kMasterHeight = 40; ///< The transport bar's buttons.

// State colours that OBS's themes have no role for (D40). The text says the same each time.
inline constexpr const char* kAmber = "#f2b544";  ///< On hold; a take that is armed.
inline constexpr const char* kWhite = "#f2f3f6";  ///< Blacked out.
inline constexpr const char* kDanger = "#7d1f27"; ///< PANIC.
inline constexpr const char* kInk = "#15161b";    ///< Text on amber and white.
inline constexpr const char* kReady = "#8fd6a6";  ///< "Up next: ..., ready", on a dark theme.
inline constexpr const char* kReadyOnLight = "#2e7d32";
inline constexpr const char* kMeter = "#5fc98a";

inline constexpr const char* kTally = "#c62828";  ///< On Program, or live.

[[nodiscard]] QString qs(std::string_view text);
/// `share` of the way from `a` to `b`.
[[nodiscard]] QColor mix(const QColor& a, const QColor& b, double share);

/// One line of text that gives way: a long preset name must not widen the dock. The whole text is its tooltip.
class ElidedLabel final : public QLabel {
public:
  explicit ElidedLabel(QWidget* parent);
  void setLine(const QString& text);
  /// Ready: green. Armed: a tag, dark on amber: something is about to happen here.
  enum class Tone { Plain, Ready, Armed };
  void setTone(Tone tone);
  [[nodiscard]] QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  Tone tone_ = Tone::Plain;
};

/// A rounded surface in colours mixed from the theme's palette: a row, the open row, or the groove that holds the
/// buttons of one choice.
class Card : public QFrame {
public:
  enum class Fill { Closed, Open, Groove };
  enum class Edge { None, Selected, Failed };
  Card(QWidget* parent, Fill fill);
  void setFace(Fill fill, Edge edge);

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  Fill fill_;
  Edge edge_ = Edge::None;
};

/// One beat of the bar.
class BeatLamp final : public QWidget {
public:
  explicit BeatLamp(QWidget* parent);
  void setOn(bool on);
  [[nodiscard]] bool isOn() const noexcept { return on_; }

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  bool on_ = false;
};

/// A button whose text gives way, for a row's header (a source name can be anything).
class ElidedButton final : public QPushButton {
public:
  explicit ElidedButton(QWidget* parent);
  [[nodiscard]] QSize sizeHint() const override;
  [[nodiscard]] QSize minimumSizeHint() const override { return {kMinTarget, kMinTarget}; }

protected:
  void paintEvent(QPaintEvent* event) override;
};

/// The rows scroll; keys that a row does not use go on to the rack instead of scrolling.
class PassingScrollArea final : public QScrollArea {
public:
  explicit PassingScrollArea(QWidget* parent);

protected:
  void keyPressEvent(QKeyEvent* event) override;
};

/// A dial that draws its value as an arc and goes back to its default on a double-click, or on Delete.
class ResetDial final : public QDial {
public:
  ResetDial(QWidget* parent, double fallback);

protected:
  bool event(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
  int fallback_;
};

/// A button of kButtonHeight (setLook changes that) with a name for screen readers. `lights`: it stays lit while what it controls is on.
/// It takes the focus from Tab only, so that after a click the dock's keys still mean what docs/06 says.
[[nodiscard]] QPushButton* makeButton(
    QWidget* parent, const QString& objectName, const QString& text, const QString& accessible, bool lights = false);
/// What a button looks like. `Lit` is the theme's own look for a button that is on.
enum class Lamp { Lit, Amber, White };
struct ButtonLook {
  int height = kButtonHeight; ///< As drawn. It does not give way when the rows overflow.
  int width = 0;              ///< As drawn; 0: as wide as its text and the layout make it.
  Lamp lamp = Lamp::Lit;      ///< Its colour while it is checked.
  bool some = false;          ///< On for some of the sources it reaches, not all: an outline in the lamp's colour.
  bool armed = false;         ///< Amber whether checked or not.
  bool danger = false;        ///< PANIC.
  bool primary = false;       ///< The main action: filled with the theme's highlight.
  bool plain = false;         ///< Its icon alone says that it is on (a heart, a star): the face stays as it is.
  bool flat = false;          ///< No face of its own until it is on: part of a groove.
};
/// Cheap when nothing changed: the refresh timer calls it.
void setLook(QPushButton* button, const ButtonLook& look);
/// Icons are drawn, not files: they take the colour of the button's text.
enum class Glyph {
  Previous, Next, Shuffle, Dice, Back, Blackout, Pause, TakeAll, Metronome,
  Heart, Star, Folder, CloseAll, OpenAll, Search, ArrowDown, ArrowRight,
};
/// Fills the height of `rect`. `filled`: Heart and Star only.
void drawGlyph(QPainter* painter, Glyph glyph, const QRectF& rect, const QColor& colour, bool filled = false);
void setGlyph(QPushButton* button, Glyph glyph, int size = 16);
/// Name, tooltip, height and focus for a control that is not a button.
void nameControl(QWidget* control, const QString& objectName, const QString& accessible);

/// A slider or dial for a 0-1 setting. A moved control sends its newest value on the next refresh (at most 30 a
/// second), and does not jump back to the older value the source still reports.
struct Knob {
  QAbstractSlider* widget = nullptr;
  std::function<void(double)> send;
  bool pending = false;
  QElapsedTimer moved;

  void bind(QAbstractSlider* w, std::function<void(double)> fn);
  void refresh(double current);
};

/// Fills a combo with (text, data) pairs when they differ from what it holds, unless somebody is choosing, and shows
/// `current` (no selection when it is not in the list).
void refreshCombo(QComboBox* combo, const std::vector<std::pair<QString, QString>>& items, const QString& current);

} // namespace milkdobs::obs
