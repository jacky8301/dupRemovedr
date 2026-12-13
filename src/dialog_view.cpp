#include "dialog.h"
#include <algorithm>

int scaled(HWND window, int value) {
    return MulDiv(value, static_cast<int>(GetDpiForWindow(window)), 96);
}

void updateFonts(HWND hDlg, DlgData& d) {
    const auto makeFont = [hDlg](int size, int weight, const wchar_t* face = L"Microsoft YaHei UI") {
        return CreateFontW(-scaled(hDlg, size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, face);
    };
    HFONT previous[] = {d.bodyFont, d.titleFont, d.numberFont, d.headingFont, d.captionFont,
                        d.iconFont, d.smallIconFont, d.largeIconFont};
    d.bodyFont = makeFont(14, FW_NORMAL);
    d.titleFont = makeFont(20, FW_BOLD);
    d.numberFont = makeFont(23, FW_SEMIBOLD, L"Segoe UI");
    d.headingFont = makeFont(16, FW_BOLD);
    d.captionFont = makeFont(13, FW_NORMAL);
    d.smallIconFont = makeFont(15, FW_NORMAL, L"Segoe MDL2 Assets");
    d.iconFont = makeFont(21, FW_NORMAL, L"Segoe MDL2 Assets");
    d.largeIconFont = makeFont(36, FW_NORMAL, L"Segoe MDL2 Assets");
    for (HWND child = GetWindow(hDlg, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        const int id = GetDlgCtrlID(child);
        HFONT font = d.bodyFont;
        switch (id) {
        case IDC_TITLE: font = d.titleFont; break;
        case IDC_RESULTS_LABEL: case IDC_PREVIEW_TITLE: case IDC_FOLDER_PATH:
        case IDC_PREVIEW_NAME: font = d.headingFont; break;
        case IDC_FILES_VALUE: case IDC_DUP_VALUE: case IDC_SPACE_VALUE: font = d.numberFont; break;
        case IDC_FILES_LABEL: case IDC_DUP_LABEL: case IDC_SPACE_LABEL: case IDC_HINT:
        case IDC_PREVIEW_NOTE: case IDC_MENU_STATUS: case IDC_STATUS: case IDC_PREVIEW_PATH:
        case IDC_PREVIEW_INFO: case IDC_CLEANUP_HINT: case IDC_SUBTITLE: font = d.captionFont; break;
        }
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    for (auto font : previous) DeleteObject(font);
    HIMAGELIST spacing = ImageList_Create(1, scaled(hDlg, 37), ILC_COLOR32, 1, 1);
    ListView_SetImageList(GetDlgItem(hDlg, IDC_LIST), spacing, LVSIL_SMALL);
    if (d.rowHeightImages) ImageList_Destroy(d.rowHeightImages);
    d.rowHeightImages = spacing;
}

// 用同一组逻辑坐标布局控件和绘制背景，最后再换算到当前显示器的像素。
struct Layout {
    HWND window;
    int dpi, w, h, margin, header, scan, divider, results, bottom, side, search;
    bool compact;

    explicit Layout(HWND dialog) : window(dialog), dpi(GetDpiForWindow(dialog)) {
        RECT client{};
        GetClientRect(window, &client);
        w = MulDiv(client.right, 96, dpi);
        h = MulDiv(client.bottom, 96, dpi);
        compact = h < 720;
        margin = w < 960 ? 16 : 24;
        header = compact ? 56 : 66;
        scan = header + (compact ? 12 : 18);
        divider = scan + (compact ? 68 : 80);
        results = divider + (compact ? 78 : 100);
        bottom = h - (compact ? 76 : 86);
        side = w - margin - std::clamp(w * 30 / 100, 266, 400);
        search = side - 32 - std::clamp(w / 4, 206, 316);
    }

    int px(int v) const { return MulDiv(v, dpi, 96); }
    RECT rect(int x, int y, int width, int height) const {
        return {px(x), px(y), px(x + width), px(y + height)};
    }
    void place(int id, int x, int y, int width, int height) const {
        const RECT r = rect(x, y, width, height);
        MoveWindow(GetDlgItem(window, id), r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
    }
    void show(int id, bool visible) const {
        ShowWindow(GetDlgItem(window, id), visible ? SW_SHOWNA : SW_HIDE);
    }
    int metricX(int i) const { return margin + 22 + i * ((w - 2 * margin) / 3); }
    int metricY() const { return divider + (compact ? 34 : 42); }
};

void layoutPreview(HWND hDlg, bool selected) {
    const Layout l(hDlg);
    const int x = l.side + 16, width = l.w - l.margin - l.side - 32;
    const int top = l.results + 58, end = l.bottom - 16;
    const int details = end - (l.compact ? 116 : 148);
    l.place(IDC_PREVIEW_IMAGE, x, top, width, (selected ? details - 12 : end) - top);
    l.place(IDC_PREVIEW_NAME, x, details, width, 24);
    l.place(IDC_PREVIEW_INFO, x, details + 26, width, 20);
    l.place(IDC_PREVIEW_PATH, x, details + 49, width, 20);
    l.place(IDC_REVEAL_BTN, x, details + 81, width, 35);
    l.place(IDC_PREVIEW_NOTE, x, end - 20, width, 20);
    for (int id : {IDC_PREVIEW_NAME, IDC_PREVIEW_INFO, IDC_PREVIEW_PATH, IDC_REVEAL_BTN})
        l.show(id, selected);
    l.show(IDC_PREVIEW_NOTE, selected && !l.compact);
}

void layoutDialog(HWND hDlg) {
    const auto* state = reinterpret_cast<DlgData*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    const Layout l(hDlg);
    const int x = l.margin, right = l.w - x;
    l.place(IDC_TITLE, x + 48, 1, 130, l.header - 2);
    l.place(IDC_SUBTITLE, x + 198, 1, 206, l.header - 2);
    l.place(IDC_MENU_STATUS, right - 350, 1, 204, l.header - 2);
    for (int id : {IDC_INSTALL_BTN, IDC_UNINSTALL_BTN})
        l.place(id, right - 132, l.header / 2 - 17, 132, 34);

    const bool ready = state && !state->folder.empty();
    const int center = (l.scan + l.divider) / 2;
    const int browse = right - (ready ? 278 : 156);
    l.place(IDC_FOLDER_PATH, x + 78, center - 24, browse - x - 94, 25);
    l.place(IDC_STATUS, x + 78, center + 3, browse - x - 94, 22);
    l.place(IDC_BROWSE_BTN, browse, center - 19, 136, 38);
    l.place(IDC_SCAN_BTN, right - 132, center - 19, 112, 38);
    l.show(IDC_SCAN_BTN, ready);
    l.place(IDC_PROGRESS, x + 20, l.divider - 2, right - x - 40, 4);
    const int labels[] = {IDC_FILES_LABEL, IDC_DUP_LABEL, IDC_SPACE_LABEL};
    const int values[] = {IDC_FILES_VALUE, IDC_DUP_VALUE, IDC_SPACE_VALUE};
    for (int i = 0; i < 3; ++i) {
        const int left = l.metricX(i) + 54, width = l.metricX(i + 1) - left - 32;
        l.place(labels[i], left, l.metricY() - 25, width, 20);
        l.place(values[i], left, l.metricY() - 5, width, 31);
    }
    l.place(IDC_RESULTS_LABEL, x + 18, l.results + 2, 72, 54);
    l.place(IDC_HINT, x + 98, l.results + 2, l.search - x - 106, 54);
    l.place(IDC_SEARCH_EDIT, l.search + 34, l.results + 18, l.side - 100 - l.search, 23);
    l.place(IDC_SEARCH_CLEAR, l.side - 64, l.results + 14, 30, 30);
    l.place(IDC_LIST, x + 1, l.results + 58, l.side - x - 18, l.bottom - l.results - 68);
    l.place(IDC_PREVIEW_TITLE, l.side + 18, l.results + 2, right - l.side - 36, 54);
    layoutPreview(hDlg, state && state->previewRow >= 0);

    const int footer = (l.bottom + l.h + (l.compact ? 12 : 18)) / 2;
    l.place(IDC_CLEANUP_HINT, x + 28, footer - 16, right - x - 328, 32);
    l.place(IDC_CLOSE_BTN, right - 282, footer - 19, 92, 38);
    l.place(IDC_DELETE_BTN, right - 178, footer - 19, 178, 38);
    HWND list = GetDlgItem(hDlg, IDC_LIST);
    const int width = l.side - x - 18;
    const int nameWidth = std::clamp(width / 3, 140, 300);
    ListView_SetColumnWidth(list, 0, l.px(100));
    ListView_SetColumnWidth(list, 1, l.px(nameWidth));
    ListView_SetColumnWidth(list, 2, l.px(width - nameWidth - 216));
    ListView_SetColumnWidth(list, 3, l.px(96));
    InvalidateRect(hDlg, nullptr, FALSE);
}

void paintDialog(HWND hDlg, DlgData& d, HDC printDC) {
    PAINTSTRUCT ps{};
    HDC dc = printDC ? printDC : BeginPaint(hDlg, &ps);
    RECT client{};
    GetClientRect(hDlg, &client);
    const Layout l(hDlg);
    const int x = l.margin, right = l.w - x, footer = l.h - (l.compact ? 64 : 68);
    FillRect(dc, &client, d.background);
    ui::fill(dc, {0, 0, client.right, l.px(l.header)}, ui::surface);
    ui::fill(dc, {0, l.px(l.header), client.right, l.px(l.header) + 1}, ui::line);
    ui::fill(dc, {0, l.px(footer), client.right, client.bottom}, ui::surface);
    ui::fill(dc, {0, l.px(footer), client.right, l.px(footer) + 1}, ui::line);
    const auto tile = [&](int left, int cy, int size, COLORREF fill, wchar_t glyph, COLORREF ink) {
        RECT r = l.rect(left, cy - size / 2, size, size);
        ui::box(dc, r, fill, fill, l.px(10));
        ui::symbol(dc, r, d.iconFont, glyph, ink);
    };
    tile(x, l.header / 2, 36, ui::accent, L'\uE8C8', ui::surface);
    ui::fill(dc, l.rect(x + 182, l.header / 2 - 9, 1, 18), ui::line);
    const bool filtered = !d.searchQuery.empty();
    ui::symbol(dc, l.rect(x, footer, 19, l.h - footer), d.smallIconFont,
               filtered ? L'\uE7BA' : L'\uEA18', filtered ? ui::danger : ui::accent);

    const auto panel = [&](int left, int top, int end, int bottom) {
        ui::box(dc, l.rect(left, top, end - left, bottom - top), ui::surface, ui::line, l.px(12));
    };
    panel(x, l.scan, right, l.results - (l.compact ? 12 : 16));
    tile(x + 20, (l.scan + l.divider) / 2, 44, ui::mint, L'\uED25', ui::accent);
    for (int i : {1, 2})
        ui::fill(dc, l.rect(l.metricX(i) - 22, l.metricY() - 18, 1, 36), ui::line);
    tile(l.metricX(0), l.metricY(), 40, RGB(231, 241, 255), L'\uE7C3', RGB(49, 99, 182));
    tile(l.metricX(1), l.metricY(), 40, RGB(255, 241, 222), L'\uE8C8', RGB(176, 94, 18));
    tile(l.metricX(2), l.metricY(), 40, ui::mint, L'\uE8C7', ui::accent);

    panel(x, l.results, l.side - 16, l.bottom);
    panel(l.side, l.results, right, l.bottom);
    if (!d.result.groups.empty()) {
        const bool focus = GetFocus() == GetDlgItem(hDlg, IDC_SEARCH_EDIT);
        ui::box(dc, l.rect(l.search, l.results + 12, l.side - 32 - l.search, 34),
                ui::surface, focus ? ui::accent : ui::line, l.px(7));
        ui::symbol(dc, l.rect(l.search + 8, l.results + 12, 20, 34),
                   d.smallIconFont, L'\uE721', focus ? ui::accent : ui::muted);
    }
    if (!printDC) EndPaint(hDlg, &ps);
}

// 自绘按钮仍由系统处理键盘焦点、点击和捕获，仅补充悬停反馈。
static LRESULT CALLBACK buttonFeedback(HWND button, UINT msg, WPARAM wp, LPARAM lp,
                                       UINT_PTR id, DWORD_PTR hot) {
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

void initButtonFeedback(HWND hDlg) {
    for (int id : {IDC_BROWSE_BTN, IDC_SCAN_BTN, IDC_REVEAL_BTN, IDC_DELETE_BTN,
                   IDC_CLOSE_BTN, IDC_INSTALL_BTN, IDC_UNINSTALL_BTN, IDC_SEARCH_CLEAR})
        SetWindowSubclass(GetDlgItem(hDlg, id), buttonFeedback, 1, 0);
}

void drawButton(const DRAWITEMSTRUCT& item, DlgData& d) {
    DWORD_PTR hot = 0;
    GetWindowSubclass(item.hwndItem, buttonFeedback, 1, &hot);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const int id = item.CtlID;
    const bool primary = id == IDC_SCAN_BTN || (id == IDC_BROWSE_BTN && d.folder.empty());
    const bool danger = id == IDC_DELETE_BTN;
    const bool clear = id == IDC_SEARCH_CLEAR;
    HDC dc = item.hDC;
    const int saved = SaveDC(dc);
    const auto px = [&](int n) { return scaled(item.hwndItem, n); };
    FillRect(dc, &item.rcItem, d.card);
    COLORREF fill = pressed ? ui::mint : hot ? ui::canvas : ui::surface;
    COLORREF color = hot ? ui::accent : ui::ink;
    COLORREF border = hot ? ui::accent : RGB(203, 215, 224);
    if (primary || danger) {
        fill = primary ? (pressed ? RGB(0, 84, 80) : hot ? RGB(0, 100, 94) : ui::accent)
                      : (pressed ? RGB(152, 34, 46) : hot ? RGB(173, 42, 55) : ui::danger);
        border = fill;
        color = ui::surface;
    }
    if (disabled) {
        fill = border = RGB(235, 240, 244);
        color = RGB(128, 145, 159);
    }
    if (clear) {
        if (disabled) { RestoreDC(dc, saved); return; }
        border = fill;
        color = hot ? ui::accent : ui::muted;
    }
    ui::box(dc, item.rcItem, fill, border, px(7));
    wchar_t glyph = 0;
    switch (id) {
    case IDC_BROWSE_BTN: glyph = L'\uED25'; break;
    case IDC_SCAN_BTN: glyph = d.scanning ? L'\uE71A' : L'\uE72C'; break;
    case IDC_REVEAL_BTN: glyph = L'\uE8A7'; break;
    case IDC_DELETE_BTN: glyph = d.cleaning ? L'\uE71A' : L'\uE74D'; break;
    case IDC_SEARCH_CLEAR: glyph = L'\uE711'; break;
    }
    RECT textRect = item.rcItem;
    SelectObject(dc, d.bodyFont);
    wchar_t text[80]{};
    if (!clear) GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    if (glyph) {
        SIZE extent{};
        GetTextExtentPoint32W(dc, text, lstrlenW(text), &extent);
        RECT icon = item.rcItem;
        icon.left = (icon.right - extent.cx - px(clear ? 16 : 24)) / 2;
        icon.right = icon.left + px(16);
        ui::symbol(dc, icon, d.smallIconFont, glyph, color);
        textRect.left += px(24);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -px(4), -px(4));
        DrawFocusRect(dc, &focus);
    }
    RestoreDC(dc, saved);
}

void setSummary(HWND hDlg, int files, int duplicates, uint64_t bytes) {
    SetDlgItemTextW(hDlg, IDC_FILES_VALUE, std::to_wstring(files).c_str());
    SetDlgItemTextW(hDlg, IDC_DUP_VALUE, std::to_wstring(duplicates).c_str());
    SetDlgItemTextW(hDlg, IDC_SPACE_VALUE, fmtSize(bytes).c_str());
}

void setProgressMarquee(HWND hDlg, bool enabled) {
    HWND progress = GetDlgItem(hDlg, IDC_PROGRESS);
    LONG_PTR style = GetWindowLongPtrW(progress, GWL_STYLE);
    SetWindowLongPtrW(progress, GWL_STYLE, enabled ? style | PBS_MARQUEE : style & ~PBS_MARQUEE);
    SendMessageW(progress, PBM_SETMARQUEE, enabled, 30);
}

// 文件大小的统一显示格式。

std::wstring fmtSize(uint64_t bytes) {
    wchar_t buf[64];
    if      (bytes < 1024ULL)           swprintf_s(buf, L"%llu B",   bytes);
    else if (bytes < 1024ULL * 1024)    swprintf_s(buf, L"%.1f KB", bytes / 1024.0);
    else if (bytes < 1024ULL * 1024*1024) swprintf_s(buf, L"%.1f MB", bytes / (1024.0*1024.0));
    else                                 swprintf_s(buf, L"%.2f GB", bytes / (1024.0*1024.0*1024.0));
    return buf;
}

static INT_PTR colorDialogControl(DlgData* d, WPARAM wp, LPARAM lp) {
    if (!d) return FALSE;
    HDC dc = reinterpret_cast<HDC>(wp);
    int id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
    COLORREF color = ui::ink;
    switch (id) {
    case IDC_SUBTITLE: case IDC_HINT: case IDC_STATUS: case IDC_MENU_STATUS:
    case IDC_PREVIEW_NOTE: case IDC_PREVIEW_INFO: case IDC_PREVIEW_PATH:
    case IDC_FILES_LABEL: case IDC_DUP_LABEL: case IDC_SPACE_LABEL:
        color = ui::muted;
        break;
    case IDC_SPACE_VALUE: color = ui::accent; break;
    case IDC_CLEANUP_HINT: color = d->searchQuery.empty() ? ui::muted : ui::danger; break;
    }
    SetTextColor(dc, color);
    SetBkColor(dc, ui::surface);
    return reinterpret_cast<INT_PTR>(d->card);
}

INT_PTR handleDialogAppearance(HWND hDlg, DlgData* d, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE:
        if (d && wp != SIZE_MINIMIZED) layoutDialog(hDlg);
        return TRUE;

    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lp);
        info->ptMinTrackSize = {scaled(hDlg, 860), scaled(hDlg, 680)};
        return TRUE;
    }

    case WM_DPICHANGED: {
        auto* bounds = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hDlg, nullptr, bounds->left, bounds->top,
            bounds->right - bounds->left, bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
        if (d) { updateFonts(hDlg, *d); layoutDialog(hDlg); }
        return TRUE;
    }

    case WM_PAINT:
        if (d) { paintDialog(hDlg, *d); return TRUE; }
        break;

    case WM_PRINTCLIENT:
        if (d) { paintDialog(hDlg, *d, reinterpret_cast<HDC>(wp)); return TRUE; }
        break;

    case WM_CTLCOLORDLG:
        if (d) return reinterpret_cast<INT_PTR>(d->background);
        break;

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        return colorDialogControl(d, wp, lp);

    case WM_DRAWITEM:
        if (d && wp == IDC_PREVIEW_IMAGE) { drawPreview(*reinterpret_cast<DRAWITEMSTRUCT*>(lp), *d); return TRUE; }
        if (d && wp) { drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp), *d); return TRUE; }
        break;
    }
    return FALSE;
}
