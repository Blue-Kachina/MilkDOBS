// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Which folder names the library uses as tags (docs/06 "The library"). Qt only, no OBS. UI thread.

#pragma once

#include <QWidget>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "milkdobs/core/LibraryModel.h"

class QLabel;
class QListWidget;
class QListWidgetItem;

namespace milkdobs::obs {

class FolderTagsPanel final : public QWidget {
public:
  struct Hooks {
    std::function<QString(const char* key)> text;
    std::function<void(std::set<std::string> off)> changed;
    std::function<void()> done;
  };
  FolderTagsPanel(QWidget* parent, Hooks hooks);

  /// The library's folders, and the names (lower case) that are off. A name under several folders is one tag, so its
  /// marks go together.
  void fill(const std::vector<core::LibraryBranch>& folders, std::set<std::string> off);
  /// As a click on its row does. False when there is no such folder.
  bool toggle(const std::string& name);
  void takeFocus();

private:
  void flip(QListWidgetItem* item);
  void setOff(std::set<std::string> off);
  void refresh();

  Hooks hooks_;
  QLabel* count_;
  QListWidget* list_;
  std::set<std::string> off_;
};

} // namespace milkdobs::obs
