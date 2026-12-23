// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Linux and macOS. The same card as StatusImage.cpp, drawn by Qt: painting on a QImage is allowed on any thread.

#include "StatusImage.h"

#include <QFont>
#include <QImage>
#include <QPainter>
#include <QString>
#include <QTextOption>

#include <cstddef>
#include <utility>

namespace milkdobs::obs {

namespace {

void drawText(QPainter& painter, const QRectF& where, const std::string& text, int pixels, bool bold, const QColor& color) {
  QFont font; // the application's: OBS's own
  font.setPixelSize(pixels);
  font.setWeight(bold ? QFont::DemiBold : QFont::Normal);
  painter.setFont(font);
  painter.setPen(color);
  QTextOption option(Qt::AlignHCenter | Qt::AlignTop);
  option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere); // a path has no spaces
  painter.save();
  painter.setClipRect(where);
  painter.drawText(where, QString::fromStdString(text), option);
  painter.restore();
}

} // namespace

bool renderStatusImage(const std::string& title, const std::string& detail, std::vector<std::uint8_t>& bgra) {
  bgra.clear();
  const std::size_t stride = static_cast<std::size_t>(kStatusWidth) * 4;
  std::vector<std::uint8_t> pixels(stride * kStatusHeight);
  // RGB32 is B, G, R, 255 in memory on a little-endian machine: what OBS's BGRA wants.
  QImage image(pixels.data(), kStatusWidth, kStatusHeight, static_cast<qsizetype>(stride), QImage::Format_RGB32);
  image.fill(QColor(24, 20, 32));
  QPainter painter;
  if (!painter.begin(&image)) {
    return false;
  }
  painter.setRenderHint(QPainter::TextAntialiasing);
  drawText(painter, QRectF(24, 40, kStatusWidth - 48, 100), "MilkDOBS: " + title, 40, true, QColor(240, 236, 255));
  drawText(painter, QRectF(32, 150, kStatusWidth - 64, kStatusHeight - 174), detail, 20, false, QColor(200, 192, 220));
  painter.end();
  bgra = std::move(pixels);
  return true;
}

} // namespace milkdobs::obs
