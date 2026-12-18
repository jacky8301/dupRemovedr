#include "dialog.h"
#include "dialog_popup.h"
#include <algorithm>

namespace {

struct Popup {
    const PopupContent& content;
    bool expanded = false;
    HFONT titleFont = nullptr, bodyFont = nullptr, iconFont = nullptr;
    RECT badge{}, pathFrame{};

    bool cleanup() const { return content.kind == PopupKind::Cleanup; }
    bool shortcuts() const { return content.kind == PopupKind::Shortcuts; }

    void updateFonts(HWND window) {
        const HFONT previous[] = {titleFont, bodyFont, iconFont};
        titleFont = makeUiFont(window, 16, FW_BOLD);
        bodyFont = makeUiFont(window, 14, FW_NORMAL);
        iconFont = makeUiFont(window, 20, FW_NORMAL, L"Segoe MDL2 Assets");
        for (int id : {IDC_POPUP_HEADING, IDC_POPUP_BODY, IDC_POPUP_PATHS})
            SendDlgItemMessageW(window, id, WM_SETFONT,
                reinterpret_cast<WPARAM>(id == IDC_POPUP_HEADING ? titleFont : bodyFont), FALSE);
        for (auto font : previous) DeleteObject(font);
    }

    ~Popup() {
        DeleteObject(titleFont);
        DeleteObject(bodyFont);
        DeleteObject(iconFont);
    }
};

// 首次显示时相对主窗口居中，切换显示器或展开路径时保留用户拖动后的位置。
void layoutPopup(HWND window, Popup& p, RECT anchor, bool center = false) {
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &monitor.rcWork, 0);
    const RECT work = monitor.rcWork;
    const auto px = [&](int n) { return scaled(window, n); };
    const auto place = [&](int id, int x, int y, int w, int h) {
        SetWindowPos(GetDlgItem(window, id), nullptr, x, y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
    };
    const int maxHeight = work.bottom - work.top;
    // 工作区较矮时减少换行和留白，给可滚动的路径区留出空间。
    const bool compact = maxHeight < px(390);
    const int desired = p.cleanup() ? (compact ? 620 : 520) : p.shortcuts() ? 456 : 420;
    const int width = (std::min)(px(desired), int(work.right - work.left));
    const int pad = px(compact ? 14 : 24), right = width - pad, top = px(popupTitleBarHeight) + 1 + pad;
    const int gap = px(compact ? 10 : 20), button = px(36);
    int y = top;
    if (p.shortcuts()) {
        const int height = std::clamp(maxHeight - y - button - 2 * gap, 1, px(364));
        place(IDC_POPUP_BODY, pad, y, right - pad, height);
        y += height;
    } else {
        p.badge = {pad, y, pad + px(36), y + px(36)};
        const int left = p.badge.right + px(14);
        if (p.cleanup()) {
            place(IDC_POPUP_HEADING, left, y, right - left, px(26));
            y += px(32);
        }
        HDC dc = GetDC(window);
        auto old = SelectObject(dc, p.bodyFont);
        RECT text{0, 0, right - left, 0};
        DrawTextW(dc, p.content.body, -1, &text, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(window, dc);
        if (!p.cleanup()) y += (std::max)(0, int(p.badge.bottom - y - text.bottom) / 2);
        place(IDC_POPUP_BODY, left, y, right - left, text.bottom);
        y = (std::max)(y + int(text.bottom), int(p.badge.bottom));
    }

    y += gap;
    const int cancelX = right - px(88);
    place(IDCANCEL, cancelX, y, px(88), button);
    if (p.cleanup()) {
        const int confirmX = cancelX - px(126);
        place(IDC_POPUP_CONFIRM, confirmX, y, px(114), button);
        place(IDC_POPUP_TOGGLE, pad, y, (std::min)(px(180), confirmX - pad - px(8)), button);
    }
    int height = y + button + gap;
    if (p.expanded) {
        // 只读编辑框允许换行、滚动和复制，长路径不改变窗口宽度。
        const int inset = px(compact ? 5 : 10);
        const int pathTop = height - px(4);
        const int pathHeight = std::clamp(maxHeight - pathTop - gap - 2 * inset, px(22), px(122));
        p.pathFrame = {pad, pathTop, right, pathTop + 2 * inset + pathHeight};
        place(IDC_POPUP_PATHS, pad + inset, pathTop + inset, right - pad - 2 * inset, pathHeight);
        height = p.pathFrame.bottom + gap;
    }
    ShowWindow(GetDlgItem(window, IDC_POPUP_PATHS), p.expanded ? SW_SHOWNA : SW_HIDE);
    int x = anchor.left, topY = anchor.top;
    if (center) {
        x += (anchor.right - anchor.left - width) / 2;
        topY += (anchor.bottom - anchor.top - height) / 2;
    }
    x = std::clamp<int>(x, work.left, work.right - width);
    topY = std::clamp<int>(topY, work.top, (std::max)(work.top, work.bottom - height));
    SetWindowPos(window, nullptr, x, topY, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
    InvalidateRect(window, nullptr, FALSE);
}

void paintPopup(HWND window, HDC dc, const Popup& p) {
    RECT client{};
    GetClientRect(window, &client);
    ui::fill(dc, client, ui::surface);
    paintWindowFrame(window, dc, p.titleFont);
    if (p.shortcuts()) return;
    const bool info = p.content.kind == PopupKind::Information;
    const bool error = p.content.kind == PopupKind::Error;
    const COLORREF tint = info ? ui::soft : error ? ui::rose : ui::sand;
    ui::box(dc, p.badge, tint, tint, scaled(window, 18));
    ui::symbol(dc, p.badge, p.iconFont, info ? L'\uE946' : error ? L'\uEA39' : L'\uE7BA',
               info ? ui::accent : error ? ui::danger : ui::amber);
    if (p.expanded) ui::box(dc, p.pathFrame, ui::surface, ui::line, scaled(window, 7));
}

// 从同一份可访问的帮助文本绘制两列，避免制表符宽度受字体影响。
void drawShortcuts(const DRAWITEMSTRUCT& item, const Popup& p) {
    const auto px = [&](int n) { return scaled(item.hwndItem, n); };
    ui::fill(item.hDC, item.rcItem, ui::surface);
    std::wstring_view lines = p.content.body;
    const int rows = static_cast<int>(std::count(lines.begin(), lines.end(), L'\n')) + 1;
    const int height = item.rcItem.bottom / rows;
    int y = 0;
    while (!lines.empty()) {
        const auto end = lines.find(L'\n');
        const auto line = lines.substr(0, end);
        const auto tab = line.find(L'\t');
        if (tab == line.npos) {
            ui::text(item.hDC, {0, y, item.rcItem.right, item.rcItem.bottom},
                     p.bodyFont, line, ui::muted, DT_LEFT);
        } else {
            const int gap = (std::max)(1, (height - px(24)) / 2);
            RECT key{0, y + gap, px(86), y + height - gap};
            ui::box(item.hDC, key, ui::soft, ui::soft, px(6));
            ui::text(item.hDC, key, p.bodyFont, line.substr(0, tab), ui::accent);
            ui::text(item.hDC, {px(104), y, item.rcItem.right, y + height}, p.bodyFont,
                     line.substr(tab + 1), ui::ink, DT_LEFT);
        }
        if (end == lines.npos) break;
        lines.remove_prefix(end + 1);
        y += height;
    }
}

void drawPopupButton(const DRAWITEMSTRUCT& item, const Popup& p) {
    const auto px = [&](int n) { return scaled(item.hwndItem, n); };
    const bool toggle = item.CtlID == IDC_POPUP_TOGGLE;
    const bool confirm = item.CtlID == IDC_POPUP_CONFIRM;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool hot = isButtonHot(item.hwndItem);
    HDC dc = item.hDC;
    ui::fill(dc, item.rcItem, ui::surface);
    COLORREF fill = pressed ? ui::soft : hot ? ui::subtle : ui::surface;
    COLORREF ink = toggle || hot ? ui::accent : ui::ink;
    if (confirm || !p.cleanup()) {
        fill = confirm ? (pressed ? RGB(151, 32, 49) : hot ? RGB(177, 37, 59) : ui::danger)
                       : (pressed ? RGB(30, 62, 173) : hot ? ui::hover : ui::accent);
        ink = ui::surface;
    }
    ui::box(dc, item.rcItem, fill, item.CtlID == IDCANCEL && p.cleanup() ? ui::border : fill, px(7));
    RECT label = item.rcItem;
    if (toggle) {
        ui::symbol(dc, {0, 0, px(28), label.bottom}, p.iconFont, p.expanded ? L'\uE70E' : L'\uE70D', ink);
        label.left += px(32);
    }
    wchar_t text[40]{};
    GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    ui::text(dc, label, p.bodyFont, text, ink, toggle ? DT_LEFT : DT_CENTER);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -px(3), -px(3));
        DrawFocusRect(dc, &focus);
    }
}

INT_PTR CALLBACK popupProc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* p = reinterpret_cast<Popup*>(GetWindowLongPtrW(window, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        p = reinterpret_cast<Popup*>(lp);
        SetWindowLongPtrW(window, DWLP_USER, lp);
        SetWindowTextW(window, p->content.title);
        initTitleBar(window);
        initButtonFeedback(window);
        p->updateFonts(window);
        SetDlgItemTextW(window, IDC_POPUP_BODY, p->content.body);
        for (int id : {IDC_POPUP_HEADING, IDC_POPUP_TOGGLE, IDC_POPUP_CONFIRM})
            ShowWindow(GetDlgItem(window, id), p->cleanup() ? SW_SHOWNA : SW_HIDE);
        if (p->cleanup()) {
            SetDlgItemTextW(window, IDC_POPUP_HEADING, p->content.heading);
            SetDlgItemTextW(window, IDC_POPUP_PATHS, p->content.paths);
            SetDlgItemTextW(window, IDC_POPUP_TOGGLE, p->content.showPaths);
        } else {
            SetDlgItemTextW(window, IDCANCEL, p->shortcuts() ? L"关闭" : L"确定");
            if (p->shortcuts()) {
                HWND body = GetDlgItem(window, IDC_POPUP_BODY);
                SetWindowLongPtrW(body, GWL_STYLE, (GetWindowLongPtrW(body, GWL_STYLE) & ~SS_TYPEMASK) | SS_OWNERDRAW);
            }
        }
        RECT owner{};
        GetWindowRect(GetWindow(window, GW_OWNER), &owner);
        layoutPopup(window, *p, owner, true);
        SendMessageW(window, DM_SETDEFID, IDCANCEL, 0);
        SetFocus(GetDlgItem(window, IDCANCEL));
        return FALSE;
    }
    if (!p) return FALSE;
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL || LOWORD(wp) == IDOK) {
            EndDialog(window, IDCANCEL);
            return TRUE;
        }
        if (!p->cleanup() || HIWORD(wp) != BN_CLICKED) break;
        if (LOWORD(wp) == IDC_POPUP_TOGGLE) {
            p->expanded = !p->expanded;
            SetDlgItemTextW(window, IDC_POPUP_TOGGLE, p->expanded ? L"收起路径" : p->content.showPaths);
            RECT bounds{};
            GetWindowRect(window, &bounds);
            layoutPopup(window, *p, bounds);
            return TRUE;
        }
        if (LOWORD(wp) == IDC_POPUP_CONFIRM && reinterpret_cast<HWND>(lp) == GetDlgItem(window, IDC_POPUP_CONFIRM)) {
            EndDialog(window, IDC_POPUP_CONFIRM);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        EndDialog(window, IDCANCEL);
        return TRUE;
    case WM_DPICHANGED:
        p->updateFonts(window);
        layoutPopup(window, *p, *reinterpret_cast<RECT*>(lp));
        return TRUE;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        paintPopup(window, BeginPaint(window, &ps), *p);
        EndPaint(window, &ps);
        return TRUE;
    }
    case WM_PRINTCLIENT:
        paintPopup(window, reinterpret_cast<HDC>(wp), *p);
        return TRUE;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), GetDlgCtrlID(reinterpret_cast<HWND>(lp)) == IDC_POPUP_HEADING
                     ? ui::ink : ui::muted);
        SetBkColor(reinterpret_cast<HDC>(wp), ui::surface);
        return reinterpret_cast<INT_PTR>(GetStockObject(WHITE_BRUSH));
    case WM_DRAWITEM:
        if (wp == IDC_POPUP_BODY) drawShortcuts(*reinterpret_cast<DRAWITEMSTRUCT*>(lp), *p);
        else drawPopupButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp), *p);
        return TRUE;
    }
    return FALSE;
}

} // 匿名命名空间

bool showPopup(HWND owner, const PopupContent& content) {
    Popup popup{content};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_POPUP_DLG),
                           owner, popupProc, reinterpret_cast<LPARAM>(&popup)) == IDC_POPUP_CONFIRM;
}
