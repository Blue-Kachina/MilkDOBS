// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dock/PresetInfoPopover.h"

#include <QDir>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QScreen>
#include <QShortcut>
#include <QStringList>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "dock/RackWidget.h"
#include "milkdobs/core/LibraryModel.h"
#include "milkdobs/core/PresetFile.h"

namespace milkdobs::obs {

namespace {

constexpr int kWidth = 380;

QString joined(const std::vector<std::string>& words) {
  QStringList out;
  for (const auto& word : words) {
    out << qs(word);
  }
  return out.join(QStringLiteral(", "));
}

} // namespace

PresetInfoPopover::PresetInfoPopover(RackWidget& rack) : Card(&rack, Fill::Open), rack_(rack) {
  setObjectName(QStringLiteral("info.popover"));
  setWindowFlags(Qt::Popup);
  setAttribute(Qt::WA_NoMouseReplay); // the click on the button that closes it must not open it again
  setAccessibleName(rack_.t("Info"));
  setFixedWidth(kWidth);
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(12, 10, 12, 10);
  all->setSpacing(8);

  title_ = new QLabel(this);
  title_->setObjectName(QStringLiteral("info.title"));
  title_->setTextFormat(Qt::PlainText);
  title_->setWordWrap(true);
  QFont bold = title_->font();
  bold.setBold(true);
  title_->setFont(bold);
  all->addWidget(title_);
  gone_ = new QLabel(rack_.t("Info.gone"), this);
  gone_->setObjectName(QStringLiteral("info.gone"));
  gone_->setWordWrap(true);
  gone_->hide();
  all->addWidget(gone_);

  auto* marks = new QHBoxLayout;
  marks->setSpacing(2);
  heart_ = makeButton(this, QStringLiteral("info.favourite"), {}, rack_.t("Favourite"), true);
  heart_->setToolTip(rack_.t("Favourite.Help"));
  setGlyph(heart_, Glyph::Heart);
  setLook(heart_, {.height = kButtonHeight, .width = kButtonHeight, .plain = true});
  marks->addWidget(heart_);
  marks->addSpacing(8);
  connect(heart_, &QPushButton::clicked, this, [this] {
    heart_->setChecked(favourite_); // it shows what is stored, not what was pressed
    if (const auto command = core::libraryFavourite(preset_, !favourite_)) {
      rack_.edit(*command, rack_.t("Favourite"));
    }
  });
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    const int number = static_cast<int>(i) + 1;
    auto* star =
        makeButton(this, QStringLiteral("info.rate%1").arg(number), {}, rack_.t("Rate").arg(number), true);
    setGlyph(star, Glyph::Star);
    setLook(star, {.height = kButtonHeight, .width = kButtonHeight, .plain = true, .flat = true});
    connect(star, &QPushButton::clicked, this, [this, star, number] {
      star->setChecked(number <= rating_);
      if (const auto command = core::libraryRate(preset_, number == rating_ ? 0 : number)) { // the same one clears them
        rack_.edit(*command, rack_.t("Rating"));
      }
    });
    marks->addWidget(star);
    stars_[i] = star;
  }
  marks->addStretch(1);
  all->addLayout(marks);

  tags_ = new QLineEdit(this);
  nameControl(tags_, QStringLiteral("info.tags"), rack_.host().text("MilkDOBS.Library.TagEdit"));
  tags_->setPlaceholderText(rack_.host().text("MilkDOBS.Library.TagEdit"));
  tags_->setToolTip(rack_.host().text("MilkDOBS.Library.TagEdit.Help"));
  tags_->setFocusPolicy(Qt::StrongFocus);
  connect(tags_, &QLineEdit::editingFinished, this, [this] { commitTags(); }); // Enter, or leaving the box
  auto* undo = new QShortcut(QKeySequence(Qt::Key_Escape), tags_);
  undo->setContext(Qt::WidgetShortcut);
  connect(undo, &QShortcut::activated, this, [this] {
    if (tags_->isModified()) {
      tags_->setText(joined(tagsBefore_)); // which also clears "modified"
    } else {
      dismiss();
    }
  });
  all->addWidget(tags_);

  auto* facts = new QGridLayout;
  facts->setHorizontalSpacing(10);
  facts->setVerticalSpacing(4);
  facts->setColumnStretch(1, 1);
  const auto fact = [&](const char* key, const char* name) {
    const int row = facts->rowCount();
    auto* caption = new QLabel(rack_.t(key), this);
    auto* value = new ElidedLabel(this);
    value->setObjectName(QString::fromLatin1(name));
    facts->addWidget(caption, row, 0);
    facts->addWidget(value, row, 1);
    return value;
  };
  author_ = fact("Info.author", "info.author");
  folder_ = fact("Info.folder", "info.folder");
  folderTags_ = fact("Info.foldertags", "info.foldertags");
  type_ = fact("Info.type", "info.type");
  macros_ = new QLabel(this); // up to eight names: they may take a second line
  macros_->setObjectName(QStringLiteral("info.macros"));
  macros_->setTextFormat(Qt::PlainText);
  macros_->setWordWrap(true);
  const int macroRow = facts->rowCount();
  facts->addWidget(new QLabel(rack_.t("Info.macros"), this), macroRow, 0, Qt::AlignTop);
  facts->addWidget(macros_, macroRow, 1, 1, 2);
  prepared_ = fact("Info.prepared", "info.prepared");
  path_ = fact("Info.file", "info.path");
  auto* copy = makeButton(this, QStringLiteral("info.copy"), rack_.t("Info.copy"), rack_.t("Info.copy.Help"));
  setLook(copy, {.height = kMinTarget});
  copy->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  connect(copy, &QPushButton::clicked, this, [this] {
    rack_.host().copyText(QDir::toNativeSeparators(qs(preset_)));
    rack_.say(rack_.t("Info.copied"));
  });
  facts->addWidget(copy, facts->rowCount() - 1, 2);
  all->addLayout(facts);
}

void PresetInfoPopover::openFor(const core::StripId& strip,
                                const PresetFacts& facts,
                                const std::array<std::string, 8>& macros,
                                const QWidget& beside,
                                bool quiet) {
  dismiss(); // what was typed for the last one is kept there
  strip_ = strip;
  preset_ = facts.id;
  tags_->setModified(false);
  tagsBefore_.clear();
  tags_->clear();
  const core::PresetName name = core::splitPresetName(core::presetTitle(facts.id));
  title_->setText(qs(name.title));
  author_->setLine(name.author.empty() ? rack_.t("Info.noauthor") : qs(name.author));
  folder_->setLine(qs(core::nearestFolders(core::folderPathOf(facts.id))).replace(QLatin1Char('/'), QStringLiteral(" \u203A ")));
  switch (core::presetFileKind(facts.id)) {
    case core::PresetFileKind::Milkdobs:
      type_->setLine(rack_.t("Info.type.milkdobs"));
      break;
    case core::PresetFileKind::Milkdawp:
      type_->setLine(rack_.t("Info.type.milkdawp"));
      break;
    case core::PresetFileKind::Milk:
    case core::PresetFileKind::None:
      type_->setLine(rack_.t("Info.type.milk"));
      break;
  }
  QStringList knobs;
  for (const auto& macro : macros) {
    if (!macro.empty()) {
      knobs << qs(macro);
    }
  }
  macros_->setText(knobs.isEmpty() ? rack_.t("Info.nomacros") : knobs.join(QStringLiteral(", ")));
  path_->setLine(QDir::toNativeSeparators(qs(facts.id)));
  show(facts);
  gone_->hide();
  quiet_ = quiet;
  if (quiet) {
    return;
  }
  adjustSize();
  const QPoint corner = beside.mapToGlobal(QPoint(beside.width(), beside.height() + 4));
  const QRect room = beside.screen()->availableGeometry();
  const int x = std::clamp(corner.x() - width(), room.left(), std::max(room.left(), room.right() - width()));
  int y = corner.y();
  if (y + height() > room.bottom()) {
    y = std::max(room.top(), corner.y() - beside.height() - 8 - height()); // above the button instead
  }
  move(x, y);
  Card::show();
  heart_->setFocus(Qt::PopupFocusReason);
}

void PresetInfoPopover::show(const PresetFacts& facts) {
  favourite_ = facts.info.favourite;
  rating_ = facts.info.rating;
  heart_->setChecked(favourite_);
  for (std::size_t i = 0; i < stars_.size(); ++i) {
    stars_[i]->setChecked(static_cast<int>(i) < rating_);
  }
  if (!tags_->isModified() && facts.info.tags != tagsBefore_) { // never under somebody's typing
    tagsBefore_ = facts.info.tags;
    tags_->setText(joined(tagsBefore_));
  }
  folderTags_->setLine(facts.folderTags.empty() ? rack_.t("Info.none") : joined(facts.folderTags));
  prepared_->setLine(facts.lastPrepareMs > 0.0 ? rack_.t("Info.ms").arg(std::lround(facts.lastPrepareMs))
                                               : rack_.t("Info.notyet"));
}

void PresetInfoPopover::refresh() {
  if (!isOpen()) {
    return;
  }
  show(rack_.host().presetFacts(preset_));
  const bool gone = rack_.host().livePresetOf(strip_) != preset_;
  if (gone_->isHidden() == gone) {
    gone_->setVisible(gone);
    adjustSize();
  }
}

/// Only what was added or taken away is sent, so a tag that somebody else has added meanwhile is kept.
void PresetInfoPopover::commitTags() {
  if (!tags_->isModified()) {
    return;
  }
  tags_->setModified(false);
  for (const auto& command : core::libraryTags(preset_, tagsBefore_, tags_->text().toStdString())) {
    rack_.edit(command, rack_.host().text("MilkDOBS.Library.TagEdit"));
  }
}

void PresetInfoPopover::dismiss() {
  if (quiet_) {
    commitTags();
    quiet_ = false;
  }
  hide();
}

void PresetInfoPopover::hideEvent(QHideEvent* event) {
  commitTags(); // a click outside closes it: what was typed counts, as when leaving the box
  Card::hideEvent(event);
}

} // namespace milkdobs::obs
