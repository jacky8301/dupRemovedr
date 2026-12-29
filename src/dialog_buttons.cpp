#include "dialog.h"
#include <algorithm>

namespace {

// 普通按钮保留系统的焦点和鼠标捕获行为，标题栏的命中测试由父窗口处理。
LRESULT CALLBACK buttonFeedback(HWND button, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot) {
    if (msg == WM_NCHITTEST) {
        const int control = GetDlgCtrlID(button);
        if (control == IDC_TITLE_MINIMIZE || control == IDC_TITLE_MAXIMIZE || control == IDC_TITLE_CLOSE)
            return HTTRANSPARENT;
    }
    // 自绘按钮默认只报告 DLGC_BUTTON。按 Tab 明确选中弹框操作后，回车应激活该按钮。
    if (msg == WM_GETDLGCODE && GetFocus() == button &&
        (GetDlgCtrlID(button) == IDC_POPUP_TOGGLE || GetDlgCtrlID(button) == IDC_POPUP_CONFIRM))
        return DefSubclassProc(button, msg, wp, lp) | DLGC_DEFPUSHBUTTON;
    if (msg == WM_SETCURSOR && IsWindowEnabled(button)) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
    }
    if (msg == WM_MOUSEMOVE && !hot) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, button, 0};
        if (TrackMouseEvent(&track)) {
            SetWindowSubclass(button, buttonFeedback, id, 1);
            InvalidateRect(button, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE || msg == WM_ENABLE) {
        SetWindowSubclass(button, buttonFeedback, id, 0);
        InvalidateRect(button, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(button, buttonFeedback, id);
    }
    return DefSubclassProc(button, msg, wp, lp);
}

void drawOption(const DRAWITEMSTRUCT& item, const DlgData& d, const wchar_t* text, bool hot, bool pressed) {
    const auto px = [&](int v) { return scaled(item.hwndItem, v); };
    const int right = item.rcItem.right, cy = item.rcItem.bottom / 2;
    const int padding = (std::min)(px(28), right / 14);
    const int left = padding + px(56);
    HDC dc = item.hDC;
    if (hot || pressed) {
        const auto bg = pressed ? ui::soft : ui::subtle;
        ui::box(dc, item.rcItem, bg, bg, px(9));
    }
    const bool scope = item.CtlID == IDC_SCOPE_BTN, type = item.CtlID == IDC_TYPE_BTN;
    const COLORREF color = scope ? ui::accent : type ? ui::violet : ui::teal;
    const COLORREF tint = scope ? ui::soft : type ? ui::lilac : ui::mint;
    RECT icon{padding, cy - px(21), padding + px(42), cy + px(21)};
    ui::box(dc, icon, tint, tint, px(10));
    ui::symbol(dc, icon, d.iconFont, scope ? L'\uED25' : type ? L'\uE8FD' : L'\uE8C7', color);
    ui::text(dc, {left, cy - px(23), right - px(36), cy - px(2)}, d.captionFont,
             scope ? L"扫描范围" : type ? L"文件类型" : L"最小文件大小", ui::muted, DT_LEFT);
    ui::text(dc, {left, cy, right - px(36), cy + px(24)}, d.headingFont, text, hot ? ui::accent : ui::ink, DT_LEFT);
    ui::symbol(dc, {right - padding - px(18), 0, right - padding, item.rcItem.bottom},
               d.smallIconFont, L'\uE70D', hot ? ui::accent : ui::muted);
}

wchar_t buttonIcon(int id, const DlgData& d) {
    switch (id) {
    case IDC_BROWSE_BTN: return L'\uED25';
    case IDC_SCAN_BTN: return d.scanning ? L'\uE71A' : L'\uE72C';
    case IDC_OPTIONS_BTN: return L'\uE713';
    case IDC_SORT_BTN: return L'\uE8CB';
    case IDC_REVEAL_BTN: return L'\uE8A7';
    case IDC_COPY_BTN: return d.copied ? L'\uE73E' : L'\uE8C8';
    case IDC_KEEP_BTN: return L'\uEA18';
    case IDC_DELETE_BTN: return d.cleaning ? L'\uE71A' : L'\uE74D';
    case IDC_SEARCH_CLEAR: return L'\uE711';
    case IDC_HELP_BTN: return L'\uE765';
    case IDC_PREVIOUS_BTN: return L'\uE76B';
    case IDC_NEXT_BTN: return L'\uE76C';
    default: return 0;
    }
}

void drawAction(const DRAWITEMSTRUCT& item, const DlgData& d, const wchar_t* text, bool hot, bool pressed, bool disabled) {
    const int id = item.CtlID;
    const bool welcome = id == IDC_BROWSE_BTN && d.folder.empty();
    const bool primary = welcome || id == IDC_SCAN_BTN;
    const bool danger = id == IDC_DELETE_BTN;
    const bool iconOnly = id == IDC_SEARCH_CLEAR || id == IDC_PREVIOUS_BTN || id == IDC_NEXT_BTN;
    const bool plain = iconOnly || id == IDC_HELP_BTN || id == IDC_CHECK_ALL;
    const bool kept = id == IDC_KEEP_BTN && d.previewId >= 0 && d.results.kept(d.previewId);
    const auto px = [&](int n) { return scaled(item.hwndItem, n); };
    HDC dc = item.hDC;
    COLORREF fill = pressed ? ui::soft : hot ? ui::subtle : ui::surface;
    COLORREF color = hot ? ui::accent : ui::ink;
    COLORREF border = plain ? fill : hot ? ui::accent : ui::border;
    if (primary || danger) {
        fill = primary ? (pressed ? RGB(30, 62, 173) : hot ? ui::hover : ui::accent)
                       : (pressed ? RGB(151, 32, 49) : hot ? RGB(177, 37, 59) : ui::danger);
        border = fill;
        color = ui::surface;
    } else if (id == IDC_KEEP_BTN) {
        fill = border = pressed ? RGB(199, 215, 255) : hot ? RGB(216, 228, 255) : ui::soft;
        color = ui::accent;
    } else if (id == IDC_COPY_BTN && d.copied) {
        color = ui::teal;
        border = ui::teal;
    }
    if (disabled) {
        fill = border = plain ? ui::surface : RGB(236, 240, 247);
        color = ui::faint;
    }
    if (kept) {
        fill = border = ui::mint;
        color = ui::teal;
    }
    ui::box(dc, item.rcItem, fill, border, px(welcome ? 9 : 7));
    if (id == IDC_SEARCH_CLEAR && disabled) return;
    RECT label = item.rcItem;
    if (id == IDC_CHECK_ALL) {
        const int cy = label.bottom / 2;
        const auto& s = d.results.selection();
        ui::check(dc, {px(5), cy - px(8), px(21), cy + px(8)}, d.smallIconFont,
                  s.count > 0 && s.count == s.available, s.count > 0 && s.count < s.available, disabled);
        label.left += px(30);
        ui::text(dc, label, d.bodyFont, text, color, DT_LEFT);
        return;
    }
    const wchar_t glyph = buttonIcon(id, d);
    if (iconOnly) {
        ui::symbol(dc, label, d.smallIconFont, glyph, color);
        return;
    }
    const HFONT font = welcome ? d.headingFont : d.bodyFont;
    if (glyph) {
        SIZE extent{};
        SelectObject(dc, font);
        GetTextExtentPoint32W(dc, text, lstrlenW(text), &extent);
        const int width = px(welcome ? 23 : 17);
        const int gap = px(welcome ? 10 : 7);
        RECT icon = label;
        icon.left = (icon.right - extent.cx - width - gap) / 2;
        icon.right = icon.left + width;
        ui::symbol(dc, icon, welcome ? d.iconFont : d.smallIconFont, glyph, color);
        label.left += width + gap;
    }
    ui::text(dc, label, font, text, color);
}

} // 匿名命名空间

void initButtonFeedback(HWND hDlg) {
    for (HWND child = GetWindow(hDlg, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        wchar_t type[32]{};
        GetClassNameW(child, type, static_cast<int>(std::size(type)));
        if (CompareStringOrdinal(type, -1, L"Button", -1, TRUE) == CSTR_EQUAL)
            SetWindowSubclass(child, buttonFeedback, 1, 0);
    }
}

bool isButtonHot(HWND button) {
    DWORD_PTR hot = 0;
    return GetWindowSubclass(button, buttonFeedback, 1, &hot) && hot != 0;
}

void drawButton(const DRAWITEMSTRUCT& item, DlgData& d) {
    const bool hot = isButtonHot(item.hwndItem);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const int id = item.CtlID;
    const int saved = SaveDC(item.hDC);
    FillRect(item.hDC, &item.rcItem, d.card);
    wchar_t text[80]{};
    GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    if (id == IDC_INSTALL_BTN || id == IDC_UNINSTALL_BTN) {
        RECT track = item.rcItem;
        InflateRect(&track, -scaled(item.hwndItem, 1), -scaled(item.hwndItem, 5));
        ui::drawSwitch(item.hDC, track, id == IDC_UNINSTALL_BTN, disabled, hot);
    } else if (id == IDC_SCOPE_BTN || id == IDC_TYPE_BTN || id == IDC_MINIMUM_BTN) {
        drawOption(item, d, text, hot, pressed);
    } else {
        drawAction(item, d, text, hot, pressed, disabled);
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -scaled(item.hwndItem, 3), -scaled(item.hwndItem, 3));
        DrawFocusRect(item.hDC, &focus);
    }
    RestoreDC(item.hDC, saved);
}
