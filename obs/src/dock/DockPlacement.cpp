// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/DockPlacement.h"

#include <QDockWidget>
#include <QMainWindow>
#include <QScreen>
#include <algorithm>
#include <obs-frontend-api.h>

namespace milkdobs::obs {

QDockWidget* dockOf(const QWidget* content) {
  for (QWidget* w = content != nullptr ? content->parentWidget() : nullptr; w != nullptr; w = w->parentWidget()) {
    if (auto* dock = qobject_cast<QDockWidget*>(w)) {
      return dock;
    }
  }
  return nullptr;
}

bool dockFloats(const QWidget* content) {
  const auto* dock = dockOf(content);
  return dock != nullptr && dock->isFloating();
}

void floatBesideWindow(QDockWidget* dock, const FloatPlace& place) {
  auto* window = static_cast<QWidget*>(obs_frontend_get_main_window());
  if (window == nullptr) {
    return;
  }
  constexpr int kGap = 16;
  constexpr int kTitle = 40; // the window's own title bar, which is not part of the dock's size
  const QRect screen = window->screen()->availableGeometry();
  const QRect owner = window->frameGeometry().intersected(screen);
  const QRect around = owner.isEmpty() ? screen : owner;
  const int height = std::min(place.height, screen.height() - kTitle - 2 * kGap);
  const int right = around.right() - place.fromRight * (place.width + kGap);
  const int x = std::clamp(right - place.width - kGap, screen.left(), screen.right() - place.width);
  const int y = std::clamp(around.top() + 3 * kTitle, screen.top(), screen.bottom() - height - kTitle);
  dock->setFloating(true);
  dock->resize(place.width, height);
  dock->move(x, y);
}

void setDockFloating(const QWidget* content, bool on, const FloatPlace& place) {
  auto* dock = dockOf(content);
  auto* window = qobject_cast<QMainWindow*>(static_cast<QWidget*>(obs_frontend_get_main_window()));
  if (dock == nullptr || window == nullptr || dock->isFloating() == on) {
    return;
  }
  if (on) {
    floatBesideWindow(dock, place);
    return;
  }
  if (window->dockWidgetArea(dock) == Qt::NoDockWidgetArea) {
    window->addDockWidget(Qt::RightDockWidgetArea, dock);
  }
  dock->setFloating(false);
  window->resizeDocks({dock}, {place.width}, Qt::Horizontal);
}

void closeDockOf(const QWidget* content) {
  if (auto* dock = dockOf(content)) {
    dock->close();
  }
}

} // namespace milkdobs::obs
