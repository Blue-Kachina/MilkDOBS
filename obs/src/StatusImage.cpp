// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "StatusImage.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>

namespace milkdobs::obs {

namespace {

std::wstring widen(const std::string& text) {
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  std::wstring out(static_cast<std::size_t>(size > 0 ? size - 1 : 0), L'\0');
  if (size > 1) {
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
  }
  return out;
}

} // namespace

bool renderStatusImage(const std::string& title, const std::string& detail, std::vector<std::uint8_t>& bgra) {
  bgra.clear();
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(info.bmiHeader);
  info.bmiHeader.biWidth = kStatusWidth;
  info.bmiHeader.biHeight = -kStatusHeight; // top-down
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  if (dc == nullptr) {
    return false;
  }
  HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bitmap == nullptr || bits == nullptr) {
    DeleteDC(dc);
    return false;
  }
  HGDIOBJ oldBitmap = SelectObject(dc, bitmap);

  RECT all{0, 0, kStatusWidth, kStatusHeight};
  HBRUSH background = CreateSolidBrush(RGB(24, 20, 32));
  FillRect(dc, &all, background);
  DeleteObject(background);
  SetBkMode(dc, TRANSPARENT);

  HFONT big = CreateFontW(-40, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
  HFONT small = CreateFontW(-20, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
  HGDIOBJ oldFont = SelectObject(dc, big);
  SetTextColor(dc, RGB(240, 236, 255));
  RECT titleRect{24, 40, kStatusWidth - 24, 140};
  const std::wstring titleText = L"MilkDOBS: " + widen(title);
  DrawTextW(dc, titleText.c_str(), -1, &titleRect, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
  SelectObject(dc, small);
  SetTextColor(dc, RGB(200, 192, 220));
  RECT detailRect{32, 150, kStatusWidth - 32, kStatusHeight - 24};
  const std::wstring detailText = widen(detail);
  DrawTextW(dc, detailText.c_str(), -1, &detailRect, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
  SelectObject(dc, oldFont);
  DeleteObject(big);
  DeleteObject(small);
  GdiFlush();

  const std::size_t bytes = static_cast<std::size_t>(kStatusWidth) * kStatusHeight * 4;
  bgra.resize(bytes);
  std::memcpy(bgra.data(), bits, bytes);
  for (std::size_t i = 3; i < bytes; i += 4) {
    bgra[i] = 255; // GDI leaves alpha at 0
  }
  SelectObject(dc, oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
  return true;
}

} // namespace milkdobs::obs
