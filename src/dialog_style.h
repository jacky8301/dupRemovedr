#pragma once

#include "scanner.h"
#include <windows.h>

namespace ui {
inline constexpr COLORREF canvas = RGB(243, 246, 252);
inline constexpr COLORREF surface = RGB(255, 255, 255);
inline constexpr COLORREF subtle = RGB(247, 249, 253);
inline constexpr COLORREF line = RGB(220, 226, 238);
inline constexpr COLORREF border = RGB(204, 213, 231);
inline constexpr COLORREF ink = RGB(23, 36, 64);
inline constexpr COLORREF muted = RGB(91, 108, 137);
inline constexpr COLORREF faint = RGB(138, 154, 181);
inline constexpr COLORREF accent = RGB(49, 92, 225);
inline constexpr COLORREF hover = RGB(37, 77, 207);
inline constexpr COLORREF soft = RGB(233, 239, 255);
inline constexpr COLORREF selected = RGB(231, 239, 255);
inline constexpr COLORREF teal = RGB(0, 125, 107);
inline constexpr COLORREF mint = RGB(223, 247, 239);
inline constexpr COLORREF amber = RGB(180, 100, 12);
inline constexpr COLORREF sand = RGB(255, 243, 224);
inline constexpr COLORREF violet = RGB(124, 77, 212);
inline constexpr COLORREF lilac = RGB(242, 235, 255);
inline constexpr COLORREF danger = RGB(198, 53, 73);
inline constexpr COLORREF rose = RGB(255, 235, 239);
inline constexpr COLORREF preview = RGB(241, 245, 249);

struct FileStyle { wchar_t glyph; COLORREF color; COLORREF tint; };
inline FileStyle fileStyle(FileKind type) {
    switch (type) {
    case FileKind::Picture: return {L'\uEB9F', teal, mint};
    case FileKind::Video: return {L'\uE714', violet, lilac};
    case FileKind::Audio: return {L'\uE8D6', danger, rose};
    case FileKind::Document: return {L'\uE8A5', accent, soft};
    case FileKind::Archive: return {L'\uE7B8', amber, sand};
    default: return {L'\uE7C3', muted, canvas};
    }
}

inline void box(HDC dc, RECT rect, COLORREF fill, COLORREF stroke, int radius) {
    auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, stroke);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, 2 * radius, 2 * radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

inline void fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

inline void text(HDC dc, RECT rect, HFONT font, std::wstring_view value, COLORREF color, UINT align = DT_CENTER) {
    const int saved = SaveDC(dc);
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &rect,
              align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    RestoreDC(dc, saved);
}

inline void symbol(HDC dc, RECT rect, HFONT font, wchar_t glyph, COLORREF color) {
    text(dc, rect, font, std::wstring_view(&glyph, 1), color);
}

inline void check(HDC dc, RECT rect, HFONT font, bool checked, bool mixed, bool disabled = false) {
    const COLORREF active = disabled ? faint : accent;
    box(dc, rect, checked || mixed ? active : surface, checked || mixed ? active : faint,
        (rect.right - rect.left) / 4);
    if (mixed) {
        const int inset = (rect.right - rect.left) / 5, mid = (rect.bottom + rect.top) / 2;
        fill(dc, {rect.left + inset, mid - 1, rect.right - inset, mid + 1}, surface);
    } else if (checked) symbol(dc, rect, font, L'\uE73E', surface);
}

// 装饰图形使用矢量绘制，随窗口和显示器缩放。
void drawWindowBorder(HDC dc, RECT rect, UINT dpi, bool active, bool roundCorners);
void drawLogo(HDC dc, RECT rect);
void drawFolderArt(HDC dc, RECT rect);
void dropBorder(HDC dc, RECT rect, bool hot, int radius);
void drawSwitch(HDC dc, RECT rect, bool on, bool disabled, bool hot);

} // 命名空间 ui
