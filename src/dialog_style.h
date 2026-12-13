#pragma once

#include <windows.h>

namespace ui {
inline constexpr COLORREF canvas = RGB(242, 246, 249);
inline constexpr COLORREF surface = RGB(255, 255, 255);
inline constexpr COLORREF line = RGB(220, 229, 235);
inline constexpr COLORREF ink = RGB(24, 43, 59);
inline constexpr COLORREF muted = RGB(88, 108, 126);
inline constexpr COLORREF accent = RGB(0, 119, 111);
inline constexpr COLORREF mint = RGB(222, 246, 240);
inline constexpr COLORREF danger = RGB(184, 50, 62);
inline constexpr COLORREF rose = RGB(255, 237, 239);

// 使用设备像素，便于对话框、列表和预览复用同一套绘制逻辑。
inline void box(HDC dc, RECT rect, COLORREF fill, COLORREF border, int radius) {
    auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, border);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, 2 * radius, 2 * radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

inline void fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

inline void symbol(HDC dc, RECT rect, HFONT font, wchar_t glyph, COLORREF color) {
    const int saved = SaveDC(dc);
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, &glyph, 1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RestoreDC(dc, saved);
}
}
