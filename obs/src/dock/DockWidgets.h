// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Small pieces the rack is built from. Colours come from OBS's theme (palette roles); the only fixed ones are those
// docs/06 "Accessibility" lists: tally, a failed source, and the state colours of D40.

#pragma once

#include <QAbstractSlider>
#include <QComboBox>
#include <QDial>
#include <QElapsedTimer>
#include <QFrame>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QString>
#include <functional>
#include <string_view>

class QPainter;
class QRectF;

namespace milkdobs::obs {

inline constexpr int kSteps = 1000;   ///< Sliders and dials: 0-1 in this many steps.
inline constexpr int kMinTarget = 28; ///< docs/06 "Minimum hit target", pixels, as drawn: without a theme's margins.
inline constexpr int kButtonHeight = 32;
inline constexpr int kStageHeight = 36; ///< What is pressed in a hurry: a row's transport, Take, Cut, Hold...
inline constexpr int kMasterHeight = 40; ///< The transport bar's buttons.

// State colours that OBS's themes have no role for (D40). The text says the same each time.
inline constexpr const char* kAmber = "#f2b544";  ///< On hold; a take that is armed.
inline constexpr const char* kWhite = "#f2f3f6";  ///< Blacked out.
inline constexpr const char* kInk = "#15161b";    ///< Text on amber and white.
inline constexpr const char* kReady = "#8fd6a6";  ///< The library's badge of a cue.
inline constexpr const char* kMeter = "#5fc98a";

inline constexpr const char* kTally = "#c62828";  ///< On Program, or live.
inline constexpr const char* kTallyPreview = "#2e7d32"; ///< In Studio Mode's preview.

[[nodiscard]] QString qs(std::string_view text);
/// `share` of the way from `a` to `b`.
[[nodiscard]] QColor mix(const QColor& a, const QColor& b, double share);
/// The theme's text, quieter: for what may be read but asks for nothing. Still 4.5:1 or better on OBS's themes.
[[nodiscard]] QColor mutedText(const QPalette& palette);

/// One line of text that gives way: a long preset name must not widen the dock. The whole text is its tooltip.
class ElidedLabel final : public QLabel {
public:
  explicit ElidedLabel(QWidget* parent);
  void setLine(const QString& text);
  enum class Tone { Plain, Muted };
  void setTone(Tone tone);
  void setCentred(bool on);
  void setRight() { side_ = Qt::AlignRight; }
  /// One line, whatever it says and when it says nothing: rows must not jump.
  [[nodiscard]] QSize sizeHint() const override { return {QLabel::sizeHint().width(), fontMetrics().height()}; }
  [[nodiscard]] QSize minimumSizeHint() const override { return {0, fontMetrics().height()}; }

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  Tone tone_ = Tone::Plain;
  Qt::Alignment side_ = Qt::AlignLeft; // while the line fits; one that is cut starts at the left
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

/// On Program (red), in the preview (green), or nothing. The words are its owner's: its tooltip and the row's name.
class TallyDot final : public QWidget {
public:
  enum class State { Off, Program, Preview };
  explicit TallyDot(QWidget* parent);
  void setState(State state);
  [[nodiscard]] State state() const noexcept { return state_; }

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  State state_ = State::Off;
};

/// A button whose text gives way, for a row's header (a source name can be anything).
class ElidedButton : public QPushButton {
public:
  explicit ElidedButton(QWidget* parent);
  [[nodiscard]] QSize sizeHint() const override;
  [[nodiscard]] QSize minimumSizeHint() const override { return {kMinTarget, kMinTarget}; }

protected:
  void paintEvent(QPaintEvent* event) override;
};

/// Where a preset can be dropped: quiet until the mouse, the keyboard or a preset is on it. It draws itself, because a
/// style sheet cannot set the gap between the dots of a border.
class DropZone final : public ElidedButton {
public:
  explicit DropZone(QWidget* parent);
  /// A preset is being dragged over the row.
  void setUnder(bool on);
  [[nodiscard]] bool isUnder() const noexcept { return under_; }

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  bool under_ = false;
};

/// The rows scroll; keys that a row does not use go on to the rack instead of scrolling.
class PassingScrollArea final : public QScrollArea {
public:
  explicit PassingScrollArea(QWidget* parent);

protected:
  void keyPressEvent(QKeyEvent* event) override;
};

/// A dial that works like the ones in a DAW: hold it and drag up or down, slower with Shift. A click alone changes
/// nothing. Ctrl+click, a double-click and Delete go back to the default. It draws its value as an arc.
class ResetDial final : public QDial {
public:
  ResetDial(QWidget* parent, double fallback);
  void setFallback(double fallback); ///< The default.

protected:
  bool event(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
  int fallback_;
  double dragged_ = 0.0; ///< The value under the drag, unrounded.
  double lastY_ = 0.0;
};

/// A slider that Ctrl+click, and Delete on the keyboard, put back to `fallback` (0-1).
class ResetSlider final : public QSlider {
public:
  ResetSlider(QWidget* parent, double fallback, bool centreMark = false);

protected:
  bool event(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void paintEvent(QPaintEvent* event) override;

private:
  int fallback_;
  bool centreMark_; ///< A line behind the handle where the middle is.
};

/// The logo, cropped to its word: the disc is a little wider than the dock, and all but the band around the word is cut
/// off. White on black in every theme. Its accessible name is the owner's.
class LogoBanner final : public QWidget {
public:
  explicit LogoBanner(QWidget* parent);

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  QPixmap picture_; // made once for each width and scale of the screen
  int size_ = 0;
  double scale_ = 0.0;
};

/// A drop-down whose list gets shorter while one types: what is left has the typed letters anywhere in it. Its first
/// item, with empty data, is "any". Enter or a click chooses, Esc goes back, and so does leaving it half typed.
class PickBox final : public QComboBox {
public:
  explicit PickBox(QWidget* parent);
  /// Somebody is typing or has the list open: its items and its text must stay as they are.
  [[nodiscard]] bool choosing() const;
  void showPopup() override; ///< The whole list, in the same place as the shortened one.
  void settle(); ///< Drops what is half typed: back to showing the current item.

protected:
  bool event(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void focusInEvent(QFocusEvent* event) override;
  void focusOutEvent(QFocusEvent* event) override;

private:
  void choose(int index);
  void fitList();
  [[nodiscard]] int typedItem() const;

  bool typing_ = false;
  bool byMouse_ = false; ///< The focus came with a click, so it goes back to the dock's keys afterwards.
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
  bool primary = false;       ///< The main action: filled with the theme's highlight.
  bool plain = false;         ///< Its icon alone says that it is on (a heart, a star): the face stays as it is.
  bool flat = false;          ///< No face of its own until it is on: part of a groove.
  bool quiet = false;         ///< Only its icon, in the muted colour until the mouse or the keyboard is on it.
  int pad = 4;                ///< Beside its text. A row of words needs more, or they read as one line.
};
/// Cheap when nothing changed: the refresh timer calls it.
void setLook(QPushButton* button, const ButtonLook& look);
/// The two at the end of a dock's header: what has no place of its own, and the close button of a dock that floats.
[[nodiscard]] QPushButton* makeMenuButton(QWidget* parent, const QString& objectName, const QString& text);
[[nodiscard]] QPushButton* makeCloseButton(QWidget* parent, const QString& objectName, const QString& text);
/// Icons are drawn, not files: they take the colour of the button's text.
enum class Glyph {
  Previous, Next, Shuffle, Dice, Back, Blackout, Pause, TakeAll, Metronome,
  Heart, Star, Folder, CloseAll, OpenAll, Search, ArrowDown, ArrowRight, Funnel, Info,
  More, GoTo, OnAir, ArrowUp, Close,
};
/// Fills the height of `rect`. `filled`: Heart and Star only.
void drawGlyph(QPainter* painter, Glyph glyph, const QRectF& rect, const QColor& colour, bool filled = false);
void setGlyph(QPushButton* button, Glyph glyph, int size = 16);
/// A number in a pill after the button's text, in place of an icon. Cheap when nothing changed.
void setBadge(QAbstractButton* button, int count);

/// A side of the crossfader as a small charcoal tag, for a thumbnail's corner. `scale`: the screen's.
[[nodiscard]] QImage sideTag(QChar side, double scale);

/// A small picture beside a line of text.
class GlyphLabel final : public QWidget {
public:
  GlyphLabel(QWidget* parent, Glyph glyph);
  void setWarning(bool on); ///< Amber.

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  Glyph glyph_;
  bool warning_ = false;
};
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
