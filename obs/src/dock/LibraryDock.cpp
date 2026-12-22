// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The OBS side of the library dock: the dock itself, which folders to scan, and where a cue goes.

#include "dock/LibraryDock.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QDockWidget>
#include <QLineEdit>
#include <QPointer>
#include <QTabBar>
#include <QTimer>
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <set>
#include <utility>

#include "Runtime.h"
#include "dock/ControllerDock.h"
#include "dock/LibraryDock.Widget.h"
#include "milkdobs/core/LibraryModel.h"

namespace milkdobs::obs {

namespace {

constexpr int kRefreshMs = 200;
constexpr int kFoldersEvery = 5; // refreshes: once a second

QPointer<LibraryWidget> gLibrary; // OBS's window owns the widget
std::vector<core::StripId> gSelected;
core::StripId gCursor;
std::vector<std::string> gFolders; // what the newest scan covered
bool gScanned = false;
int gTicks = 0;

QString libraryText(const char* key) {
  return QString::fromUtf8(obs_module_text((std::string("MilkDOBS.Library.") + key).c_str()));
}

/// The preset folders of every source (docs/05 `preset_folder`), each once.
std::vector<std::string> presetFolders() {
  std::set<std::string> folders;
  for (const auto& strip : Runtime::instance().bus().strips()) {
    if (obs_source_t* source = obs_get_source_by_uuid(strip.id.c_str())) {
      obs_data_t* settings = obs_source_get_settings(source);
      const std::string folder = obs_data_get_string(settings, "preset_folder");
      if (!folder.empty()) {
        folders.insert(folder);
      }
      obs_data_release(settings);
      obs_source_release(source);
    }
  }
  return {folders.begin(), folders.end()};
}

void scan(std::vector<std::string> folders) {
  std::string originals;
  if (char* path =
          obs_module_file("originals")) { // the MilkDOBS Originals, when the package has them
    originals = path;
    bfree(path);
  }
  gFolders = folders;
  gScanned = true;
  LibraryStore::instance().scan(std::move(folders), std::move(originals));
}

QString cue(const std::string& preset, bool underCursor) {
  setLibrarySelection(selectedStrips()); // the rows selected in the rack now; empty without that dock
  const auto strips = Runtime::instance().bus().strips();
  std::vector<core::StripId> targets =
      underCursor
          ? (gCursor.empty() ? std::vector<core::StripId>{} : std::vector<core::StripId>{gCursor})
          : gSelected;
  std::erase_if(targets,
                [&](const core::StripId& id) { // a source that has gone since it was selected
                  return std::none_of(strips.begin(), strips.end(), [&](const core::StripInfo& s) {
                    return s.id == id;
                  });
                });
  if (targets.empty() && strips.size() == 1) {
    targets = {strips.front().id};
  }
  const auto command = core::libraryCue(preset, targets);
  if (!command) {
    return libraryText("NoTarget");
  }
  const core::Result result = Runtime::instance().bus().submit(*command);
  blog(LOG_INFO,
       "[milkdobs] library: cue %s to %zu: %s",
       preset.c_str(),
       targets.size(),
       result.outcome == core::Outcome::Rejected ? "rejected" : "sent");
  if (result.outcome == core::Outcome::Rejected) {
    const std::string_view reason = core::reasonName(result.reason);
    return libraryText("Rejected")
        .arg(QString::fromUtf8(reason.data(), static_cast<qsizetype>(reason.size())));
  }
  return libraryText("Sent").arg(result.targets.size());
}

bool edit(const core::Command& command) {
  return Runtime::instance().bus().submit(command).outcome != core::Outcome::Rejected;
}

void refresh() {
  if (gLibrary == nullptr) {
    return;
  }
  auto changes = LibraryStore::instance().take();
  gLibrary->apply(std::move(changes));
  if (++gTicks >= kFoldersEvery && gLibrary->isVisible()) { // a closed dock scans nothing
    gTicks = 0;
    auto folders = presetFolders();
    if (!gScanned || folders != gFolders) {
      scan(std::move(folders));
    }
  }
}

// ---- Test hook
// --------------------------------------------------------------------------------------------

void runTest(const std::string& verb, const std::string& text) {
  if (gLibrary == nullptr) {
    blog(LOG_WARNING, "[milkdobs] test: library %s FAILED: there is no dock", verb.c_str());
    return;
  }
  const auto space = text.find(' ');
  const std::string name = text.substr(0, space);
  const std::string value = space == std::string::npos ? std::string{} : text.substr(space + 1);
  bool ok = false;
  if (verb == "press" && name == "library.show") {
    for (QWidget* w = gLibrary->parentWidget(); w != nullptr; w = w->parentWidget()) {
      if (auto* dock = qobject_cast<QDockWidget*>(w)) {
        dock->show();
        ok = true;
        break;
      }
    }
  } else if (verb == "press" && name == "library.rescan") {
    scan(presetFolders());
    ok = true;
  } else if (verb == "press" && name == "library.cue") {
    ok = gLibrary->cueCurrent();
  } else if (verb == "press" && (name == "library.favourite" || name.starts_with("library.rate"))) {
    auto* button = gLibrary->findChild<QAbstractButton*>(QString::fromStdString(name));
    ok = button != nullptr && button->isEnabled();
    if (ok) {
      button->click();
    }
  } else if (verb == "press" && name.starts_with("library.row")) {
    const int row = std::atoi(name.c_str() + std::string_view("library.row").size());
    gLibrary->selectRow(row);
    ok = !gLibrary->presetAt(row).empty() && gLibrary->currentPreset() == gLibrary->presetAt(row);
  } else if (verb == "press" && name.starts_with("library.reach.")) {
    auto* button = gLibrary->findChild<QAbstractButton*>(QString::fromStdString(name));
    ok = button != nullptr;
    if (ok) {
      button->click();
    }
  } else if (verb == "set" && name == "library.search") {
    gLibrary->findChild<QLineEdit*>(QStringLiteral("library.search"))
        ->setText(QString::fromStdString(value));
    ok = true;
  } else if (verb == "set" && name == "library.tagedit") {
    auto* box = gLibrary->findChild<QLineEdit*>(QStringLiteral("library.tagedit"));
    ok = box->isEnabled();
    if (ok) {
      box->setText(QString::fromStdString(value));
      box->setModified(true); // as typing does
      ok = gLibrary->commitTags();
    }
  } else if (verb == "set" && name == "library.tab") {
    gLibrary->findChild<QTabBar*>(QStringLiteral("library.tab"))
        ->setCurrentIndex(std::atoi(value.c_str()));
    ok = true;
  } else if (verb == "set" && name == "library.sort") {
    auto* sort = gLibrary->findChild<QComboBox*>(QStringLiteral("library.sort"));
    const int index = sort->findData(QString::fromStdString(value));
    ok = index >= 0;
    if (ok) {
      sort->setCurrentIndex(index);
    }
  } else if (verb == "shot") {
    const QString folder = qEnvironmentVariable("MILKDOBS_TEST_SHOTS");
    ok =
        !folder.isEmpty() &&
        gLibrary->grab().save(folder + QStringLiteral("/%1.png").arg(QString::fromStdString(name)));
  }
  blog(ok ? LOG_INFO : LOG_WARNING,
       "[milkdobs] test: library %s %s %s (%d rows, current '%s')",
       verb.c_str(),
       text.c_str(),
       ok ? "done" : "FAILED",
       gLibrary->rows(),
       gLibrary->currentPreset().c_str());
}

void onFrontendEvent(enum obs_frontend_event event, void*) {
  if (event == OBS_FRONTEND_EVENT_EXIT && gLibrary != nullptr) {
    for (QTimer* timer : gLibrary->findChildren<QTimer*>()) {
      timer->stop(); // it reads sources, which are about to go
    }
  }
}

} // namespace

void createLibraryDock() {
  std::string metadata;
  if (char* path = obs_module_config_path("preset-metadata.txt")) {
    metadata = path;
    bfree(path);
  }
  LibraryStore::instance().open(
      metadata, [](const std::string& line) { blog(LOG_INFO, "[milkdobs] %s", line.c_str()); });
  if (obs_frontend_get_main_window() == nullptr) {
    return;
  }
  auto* library = new LibraryWidget({libraryText, cue, edit});
  if (!obs_frontend_add_dock_by_id(
          "milkdobs_library", obs_module_text("MilkDOBS.Library.Title"), library)) { // persisted
    blog(LOG_WARNING, "[milkdobs] the library dock could not be added");
    delete library;
    return;
  }
  gLibrary = library;
  auto* timer = new QTimer(library);
  timer->setInterval(kRefreshMs);
  QObject::connect(timer, &QTimer::timeout, library, refresh);
  timer->start();
  obs_frontend_add_event_callback(onFrontendEvent, nullptr);
}

void destroyLibraryDock() {
  if (gLibrary != nullptr) {
    delete gLibrary
        .data(); // OBS closed without its exit event; the code behind the widget is about to go
  }
  LibraryStore::instance().close();
}

void setLibrarySelection(std::vector<core::StripId> selected) {
  gSelected = std::move(selected);
}
void setLibraryCursorStrip(core::StripId strip) {
  gCursor = std::move(strip);
}
void focusLibrarySearch() {
  if (gLibrary != nullptr) {
    gLibrary->window()->activateWindow(); // a floating dock is its own window
    gLibrary->focusSearch();
  }
}

void testLibraryDock(const std::string& verb, const std::string& text) {
  using Job = std::pair<std::string, std::string>;
  obs_queue_task(
      OBS_TASK_UI,
      [](void* param) {
        const std::unique_ptr<Job> job(static_cast<Job*>(param));
        runTest(job->first, job->second);
      },
      new Job(verb, text),
      false);
}

} // namespace milkdobs::obs
