// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Small pieces the rack is built from. Colours come from OBS's theme (palette roles); the only fixed ones are the
// tally red and green of docs/06 "Accessibility" and the amber of a source that failed.

#pragma once

#include <QAbstractSlider>
#include <QDial>
#include <QElapsedTimer>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QString>

#include <functional>
#include <string_view>

class QComboBox;

namespace milkdobs::obs {

inline constexpr int kSteps = 1000;  ///< Sliders and dials: 0-1 in this many steps.
inline constexpr int kMinTarget = 28; ///< docs/06 "Minimum hit target", pixels.

[[nodiscard]] QString qs(std::string_view text);

/// One line of text that gives way: a long preset name must not widen the dock. The whole text is its tooltip.
class ElidedLabel final : public QLabel {
public:
  explicit ElidedLabel(QWidget* parent);
  void setLine(const QString& text);
  [[nodiscard]] QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }

protected:
  void paintEvent(QPaintEvent* event) override;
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

/// A dial that goes back to its default on a double-click.
class ResetDial final : public QDial {
public:
  ResetDial(QWidget* parent, double fallback);

protected:
  void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
  int fallback_;
};

/// A button of at least 28 pixels with a name for screen readers. `lights`: it stays lit while what it controls is on.
/// It takes the focus from Tab only, so that after a click the dock's keys still mean what docs/06 says.
[[nodiscard]] QPushButton* makeButton(QWidget* parent, const QString& objectName, const QString& text,
                                      const QString& accessible, bool lights = false);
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
