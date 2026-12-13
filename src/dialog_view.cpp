#include "dialog.h"
#include <algorithm>
#include <uxtheme.h>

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
                        d.iconFont, d.smallIconFont, d.largeIconFont, d.heroFont};
    d.bodyFont = makeFont(14, FW_NORMAL);
    d.titleFont = makeFont(20, FW_BOLD);
    d.heroFont = makeFont(26, FW_BOLD);
    d.numberFont = makeFont(24, FW_SEMIBOLD, L"Segoe UI");
    d.headingFont = makeFont(16, FW_BOLD);
    d.captionFont = makeFont(13, FW_NORMAL);
    d.smallIconFont = makeFont(15, FW_NORMAL, L"Segoe MDL2 Assets");
    d.iconFont = makeFont(21, FW_NORMAL, L"Segoe MDL2 Assets");
    d.largeIconFont = makeFont(36, FW_NORMAL, L"Segoe MDL2 Assets");
    for (HWND child = GetWindow(hDlg, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        HFONT font = d.bodyFont;
        switch (GetDlgCtrlID(child)) {
        case IDC_TITLE: font = d.titleFont; break;
        case IDC_RESULTS_LABEL: case IDC_PREVIEW_TITLE: case IDC_PREVIEW_NAME: font = d.headingFont; break;
        case IDC_FILES_VALUE: case IDC_GROUPS_VALUE: case IDC_DUP_VALUE: case IDC_SPACE_VALUE:
            font = d.numberFont;
            break;
        case IDC_FILES_LABEL: case IDC_GROUPS_LABEL: case IDC_DUP_LABEL: case IDC_SPACE_LABEL:
        case IDC_HINT: case IDC_PREVIEW_NOTE: case IDC_MENU_STATUS: case IDC_PREVIEW_INFO:
        case IDC_PREVIEW_PATH: case IDC_POSITION: font = d.captionFont; break;
        }
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    for (auto font : previous) DeleteObject(font);
    HIMAGELIST spacing = ImageList_Create(1, scaled(hDlg, 41), ILC_COLOR32, 1, 1);
    ListView_SetImageList(GetDlgItem(hDlg, IDC_LIST), spacing, LVSIL_SMALL);
    if (d.rowHeightImages) ImageList_Destroy(d.rowHeightImages);
    d.rowHeightImages = spacing;
}

namespace {

// 统一使用 96 DPI 下的布局坐标，同一条边只换算一次，避免非整数缩放时产生缝隙。
struct Layout {
    HWND window;
    int dpi, w, h, x, right, header, scan, divider, results, bottom, side, toolbar, search, searchEnd;
    int welcomeX, welcomeY, settingsY, welcomeBottom, heroCenter, artHeight;
    bool compact, tight, shortWindow;

    explicit Layout(HWND dialog) : window(dialog), dpi(GetDpiForWindow(dialog)) {
        RECT client{};
        GetClientRect(window, &client);
        w = MulDiv(client.right, 96, dpi);
        h = MulDiv(client.bottom, 96, dpi);
        compact = h < 720;
        tight = h < 640;
        shortWindow = h < 570;
        x = w < 960 ? 16 : 24;
        right = w - x;
        header = shortWindow ? 48 : tight ? 52 : compact ? 56 : 64;
        scan = header + (shortWindow ? 8 : compact ? 12 : 18);
        divider = scan + (shortWindow ? 60 : compact ? 66 : 76);
        results = divider + (shortWindow ? 48 : compact ? 78 : 96);
        bottom = h - (shortWindow ? 62 : compact ? 74 : 86);
        side = right - std::clamp(w * 29 / 100, w < 800 ? 258 : 270, 408);
        toolbar = shortWindow ? 46 : compact ? 52 : 58;
        searchEnd = side - 132;
        search = searchEnd - std::clamp((side - x) * 37 / 100, 174, 300);

        welcomeX = (std::max)(x, (w - 1160) / 2);
        welcomeY = (std::max)(scan + 4, (h - 680) / 2 + 4);
        welcomeBottom = h - welcomeY + header + 4 - (shortWindow ? 30 : compact ? 36 : 44);
        settingsY = welcomeBottom - (shortWindow ? 76 : compact ? 90 : 106);
        heroCenter = (welcomeY + settingsY) / 2 + 8;
        artHeight = std::clamp((settingsY - welcomeY) * 38 / 100, 78, 213);
    }

    int px(int v) const { return MulDiv(v, dpi, 96); }
    RECT rect(int left, int top, int width, int height) const {
        return {px(left), px(top), px(left + width), px(top + height)};
    }
    void place(int id, int left, int top, int width, int height) const {
        const RECT r = rect(left, top, width, height);
        SetWindowPos(GetDlgItem(window, id), nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void show(int id, bool visible) const {
        HWND control = GetDlgItem(window, id);
        if (((GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0) != visible)
            ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
    }
    int metricX(int i) const { return x + (right - x) * i / 4; }
    int metricY() const { return divider + (shortWindow ? 20 : compact ? 33 : 40); }
    int heroTitle() const { return heroCenter + artHeight / 2 - (compact ? 55 : 60); }
    int heroTop() const { return heroTitle() - artHeight - (compact ? 10 : 16); }
    int settingX(int i) const { return welcomeX + 20 + i * (w - 2 * welcomeX - 40) / 3; }
    int footer() const { return h - (shortWindow ? 54 : compact ? 62 : 70); }
};

void setupScanLabel(HWND hDlg, int id, bool home, HFONT font) {
    HWND label = GetDlgItem(hDlg, id);
    const auto style = GetWindowLongPtrW(label, GWL_STYLE);
    const auto next = (style & ~SS_TYPEMASK) | (home ? SS_CENTER : SS_LEFT);
    if (style != next) SetWindowLongPtrW(label, GWL_STYLE, next);
    if (reinterpret_cast<HFONT>(SendMessageW(label, WM_GETFONT, 0, 0)) != font)
        SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

void layoutWelcome(const Layout& l) {
    const int mid = l.w / 2, title = l.heroTitle();
    l.place(IDC_FOLDER_PATH, mid - 270, title, 540, 40);
    l.place(IDC_STATUS, mid - 270, title + 44, 540, 25);
    l.place(IDC_BROWSE_BTN, mid - 89, title + (l.shortWindow ? 78 : l.compact ? 84 : 94), 178, l.shortWindow ? 40 : 46);
    const int controls[] = {IDC_SCOPE_BTN, IDC_TYPE_BTN, IDC_MINIMUM_BTN};
    for (int i = 0; i < 3; ++i)
        l.place(controls[i], l.settingX(i) + 8, (l.settingsY + l.welcomeBottom) / 2 - 32,
                l.settingX(i + 1) - l.settingX(i) - 16, 64);
}

void layoutScan(const Layout& l, const DlgData& d) {
    const int center = (l.scan + l.divider) / 2;
    const int actions = l.right - 382;
    l.place(IDC_FOLDER_PATH, l.x + 76, center - 24, actions - l.x - 88, 25);
    l.place(IDC_STATUS, l.x + 76, center + 3, actions - l.x - 88, 21);
    l.place(IDC_OPTIONS_BTN, actions, center - 18, 108, 36);
    l.place(IDC_BROWSE_BTN, actions + 118, center - 18, 124, 36);
    l.place(IDC_SCAN_BTN, actions + 252, center - 18, 112, 36);
    l.place(IDC_PROGRESS, l.x + 18, l.divider - 2, l.right - l.x - 36, 4);
    const int labels[] = {IDC_FILES_LABEL, IDC_GROUPS_LABEL, IDC_DUP_LABEL, IDC_SPACE_LABEL};
    const int values[] = {IDC_FILES_VALUE, IDC_GROUPS_VALUE, IDC_DUP_VALUE, IDC_SPACE_VALUE};
    const wchar_t* full[] = {L"已扫描文件", L"重复分组", L"重复副本", L"可释放空间"};
    const wchar_t* compact[] = {L"已扫描", L"重复组", L"副本", L"可释放"};
    for (int i = 0; i < 4; ++i) {
        const auto font = l.shortWindow ? d.headingFont : d.numberFont;
        HWND number = GetDlgItem(l.window, values[i]);
        if (reinterpret_cast<HFONT>(SendMessageW(number, WM_GETFONT, 0, 0)) != font)
            SendMessageW(number, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        wchar_t current[24]{};
        GetDlgItemTextW(l.window, labels[i], current, static_cast<int>(std::size(current)));
        const wchar_t* label = l.shortWindow ? compact[i] : full[i];
        if (wcscmp(label, current) != 0) SetDlgItemTextW(l.window, labels[i], label);
        if (l.shortWindow) {
            l.place(labels[i], l.metricX(i) + 14, l.metricY() - 12, 44, 24);
            l.place(values[i], l.metricX(i) + 62, l.metricY() - 13,
                    l.metricX(i + 1) - l.metricX(i) - 68, 26);
            continue;
        }
        const int left = l.metricX(i) + (l.w < 960 ? 64 : 76);
        const int width = l.metricX(i + 1) - left - 8;
        l.place(labels[i], left, l.metricY() - 26, width, 20);
        l.place(values[i], left, l.metricY() - 6, width, 32);
    }
}

void layoutResults(const Layout& l) {
    const int x = l.x, top = l.results, center = top + l.toolbar / 2;
    l.place(IDC_RESULTS_LABEL, x + 16, top + 1, 72, l.toolbar - 2);
    l.place(IDC_HINT, x + 94, top + 1, l.search - x - 98, l.toolbar - 2);
    l.place(IDC_SEARCH_EDIT, l.search + 32, center - 11, l.searchEnd - l.search - 64, 22);
    l.place(IDC_SEARCH_CLEAR, l.searchEnd - 31, center - 14, 28, 28);
    l.place(IDC_SORT_BTN, l.searchEnd + 10, center - 17, 90, 34);
    const int width = l.side - x - 18;
    l.place(IDC_LIST, x + 1, top + l.toolbar, width, l.bottom - top - l.toolbar - 9);
    l.place(IDC_PREVIEW_TITLE, l.side + 16, top + 1, l.right - l.side - 148, l.toolbar - 2);

    const int footer = (l.footer() + l.h) / 2;
    l.place(IDC_CHECK_ALL, x, footer - 18, 104, 36);
    l.place(IDC_CLEANUP_HINT, x + 128, footer - 16, l.right - x - 404, 32);
    l.place(IDC_CLOSE_BTN, l.right - 258, footer - 20, 88, 40);
    l.place(IDC_DELETE_BTN, l.right - 158, footer - 20, 158, 40);

    HWND list = GetDlgItem(l.window, IDC_LIST);
    const int group = width < 630 ? 46 : 54, action = width < 630 ? 94 : 104;
    const int name = std::clamp(width * (width < 500 ? 30 : 36) / 100, 130, 380);
    const int size = width < 630 ? 80 : 94;
    const int folder = width - name - group - action - size - 20;
    const int widths[] = {group, action, name, (std::max)(folder, 76), size};
    for (int i = 0; i < 5; ++i) {
        if (ListView_GetColumnWidth(list, i) != l.px(widths[i]))
            ListView_SetColumnWidth(list, i, l.px(widths[i]));
    }
}

} // 匿名命名空间

void layoutPreview(HWND hDlg, bool selected) {
    const auto* state = reinterpret_cast<DlgData*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    const Layout l(hDlg);
    const bool visible = state && state->hasGroups();
    l.show(IDC_PREVIEW_IMAGE, visible);
    l.show(IDC_PREVIEW_TITLE, visible);
    for (int id : {IDC_PREVIEW_NAME, IDC_PREVIEW_INFO, IDC_PREVIEW_PATH, IDC_KEEP_BTN, IDC_REVEAL_BTN,
                   IDC_COPY_BTN, IDC_PREVIOUS_BTN, IDC_NEXT_BTN, IDC_POSITION})
        l.show(id, visible && selected);
    l.show(IDC_PREVIEW_NOTE, visible && selected && !l.tight);
    if (!visible) return;
    const int x = l.side + 16, width = l.right - l.side - 32;
    const int top = l.results + l.toolbar, end = l.bottom - (l.compact ? 12 : 16);
    const int center = l.results + l.toolbar / 2;
    l.place(IDC_PREVIOUS_BTN, l.right - 128, center - 14, 28, 28);
    l.place(IDC_POSITION, l.right - 100, center - 14, 56, 28);
    l.place(IDC_NEXT_BTN, l.right - 44, center - 14, 28, 28);
    const int buttonHeight = l.shortWindow ? 31 : l.compact ? 34 : 37;
    if (l.shortWindow && selected) {
        // 低分辨率或较大缩放时，让缩略图与文字并排，始终留出完整的操作区。
        const int height = end - top - 2 * buttonHeight - 18;
        const int thumb = (std::min)(height, width / 3);
        const int details = top + (height - 66) / 2;
        l.place(IDC_PREVIEW_IMAGE, x, top, thumb, height);
        l.place(IDC_PREVIEW_NAME, x + thumb + 10, details, width - thumb - 10, 24);
        l.place(IDC_PREVIEW_INFO, x + thumb + 10, details + 25, width - thumb - 10, 19);
        l.place(IDC_PREVIEW_PATH, x + thumb + 10, details + 46, width - thumb - 10, 19);
    } else {
        const int details = end - (l.tight ? 149 : l.compact ? 174 : 186);
        l.place(IDC_PREVIEW_IMAGE, x, top, width, (selected ? details - 10 : end) - top);
        l.place(IDC_PREVIEW_NAME, x, details, width, 24);
        l.place(IDC_PREVIEW_INFO, x, details + 25, width, 19);
        l.place(IDC_PREVIEW_PATH, x, details + 46, width, 19);
        l.place(IDC_PREVIEW_NOTE, x, details + 67, width, 19);
    }
    l.place(IDC_KEEP_BTN, x, end - 2 * buttonHeight - 8, width, buttonHeight);
    l.place(IDC_REVEAL_BTN, x, end - buttonHeight, (width - 8) / 2, buttonHeight);
    l.place(IDC_COPY_BTN, x + (width - 8) / 2 + 8, end - buttonHeight,
            width - (width - 8) / 2 - 8, buttonHeight);
}

void layoutDialog(HWND hDlg) {
    const auto* d = reinterpret_cast<DlgData*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    if (!d) return;
    const Layout l(hDlg);
    const bool home = d->folder.empty();
    const bool results = d->hasGroups();
    l.place(IDC_TITLE, l.x + 47, 1, 156, l.header - 2);
    l.place(IDC_HELP_BTN, l.right - 304, l.header / 2 - 17, 92, 34);
    l.place(IDC_MENU_STATUS, l.right - 183, 1, 130, l.header - 2);
    for (int id : {IDC_INSTALL_BTN, IDC_UNINSTALL_BTN})
        l.place(id, l.right - 45, l.header / 2 - 17, 45, 34);
    for (int id : {IDC_SCOPE_BTN, IDC_TYPE_BTN, IDC_MINIMUM_BTN}) l.show(id, home);
    for (int id : {IDC_OPTIONS_BTN, IDC_SCAN_BTN, IDC_FILES_LABEL, IDC_GROUPS_LABEL, IDC_DUP_LABEL,
                   IDC_SPACE_LABEL, IDC_FILES_VALUE, IDC_GROUPS_VALUE, IDC_DUP_VALUE, IDC_SPACE_VALUE})
        l.show(id, !home);
    for (int id : {IDC_RESULTS_LABEL, IDC_HINT, IDC_SEARCH_EDIT, IDC_SEARCH_CLEAR, IDC_SORT_BTN, IDC_LIST,
                   IDC_CHECK_ALL, IDC_CLEANUP_HINT, IDC_DELETE_BTN, IDC_CLOSE_BTN}) l.show(id, results);
    l.show(IDC_PROGRESS, !home && (d->scanning || d->cleaning));
    setupScanLabel(hDlg, IDC_FOLDER_PATH, home, home ? d->heroFont : d->headingFont);
    setupScanLabel(hDlg, IDC_STATUS, home, home ? d->bodyFont : d->captionFont);
    if (home) layoutWelcome(l);
    else layoutScan(l, *d);
    if (results) layoutResults(l);
    layoutPreview(hDlg, d->previewId >= 0);
    fitPreviewDetails(hDlg, *d);
    InvalidateRect(hDlg, nullptr, FALSE);
}

namespace {

void drawWelcome(HDC dc, const Layout& l, const DlgData& d) {
    const int x = l.welcomeX, width = l.w - 2 * x;
    ui::box(dc, l.rect(x, l.welcomeY, width, l.welcomeBottom - l.welcomeY),
            ui::surface, ui::line, l.px(16));
    ui::dropBorder(dc, l.rect(x + 18, l.welcomeY + 18, width - 36, l.settingsY - l.welcomeY - 18),
                   d.dragging, l.px(12));
    const int artWidth = l.artHeight * 380 / 210;
    ui::drawFolderArt(dc, l.rect((l.w - artWidth) / 2, l.heroTop(), artWidth, l.artHeight));
    for (int i : {1, 2})
        ui::fill(dc, l.rect(l.settingX(i), (l.settingsY + l.welcomeBottom) / 2 - 20, 1, 40), ui::line);
    const int cy = l.welcomeBottom + (l.shortWindow ? 19 : l.compact ? 26 : 31);
    const wchar_t* hint = L"仅在本机比对，确认前不会移动任何文件";
    SIZE size{};
    const auto old = SelectObject(dc, d.captionFont);
    GetTextExtentPoint32W(dc, hint, lstrlenW(hint), &size);
    SelectObject(dc, old);
    const int left = (l.px(l.w) - size.cx - l.px(26)) / 2;
    ui::symbol(dc, {left, l.px(cy - 14), left + l.px(19), l.px(cy + 14)}, d.smallIconFont, L'\uEA18', ui::teal);
    ui::text(dc, {left + l.px(26), l.px(cy - 14), l.px(l.w), l.px(cy + 14)}, d.captionFont, hint, ui::muted, DT_LEFT);
}

void drawScanPanel(HDC dc, const Layout& l, const DlgData& d) {
    const auto tile = [&](int left, int cy, int size, COLORREF tint, wchar_t glyph, COLORREF ink) {
        RECT r = l.rect(left, cy - size / 2, size, size);
        ui::box(dc, r, tint, tint, l.px(10));
        ui::symbol(dc, r, d.iconFont, glyph, ink);
    };
    const int bottom = l.results - (l.shortWindow ? 8 : l.compact ? 12 : 16);
    ui::box(dc, l.rect(l.x, l.scan, l.right - l.x, bottom - l.scan),
            ui::surface, d.dragging ? ui::accent : ui::line, l.px(13));
    tile(l.x + 18, (l.scan + l.divider) / 2, 44, ui::soft, L'\uED25', ui::accent);
    if (!d.scanning && !d.cleaning)
        ui::fill(dc, l.rect(l.x + 18, l.divider, l.right - l.x - 36, 1), ui::line);
    const int offset = l.w < 960 ? 12 : 22;
    const int half = l.shortWindow ? 9 : 18;
    for (int i : {1, 2, 3})
        ui::fill(dc, l.rect(l.metricX(i), l.metricY() - half, 1, 2 * half), ui::line);
    if (l.shortWindow) return;
    tile(l.metricX(0) + offset, l.metricY(), 40, ui::soft, L'\uE7C3', ui::accent);
    tile(l.metricX(1) + offset, l.metricY(), 40, ui::lilac, L'\uE8FD', ui::violet);
    tile(l.metricX(2) + offset, l.metricY(), 40, ui::sand, L'\uE8C8', ui::amber);
    tile(l.metricX(3) + offset, l.metricY(), 40, ui::mint, L'\uE8C7', ui::teal);
}

void drawScanState(HDC dc, const Layout& l, const DlgData& d) {
    const int cx = l.w / 2, cy = (l.results + l.h - l.x) / 2;
    ui::box(dc, l.rect(l.x, l.results, l.right - l.x, l.h - l.results - l.x), ui::surface, ui::line, l.px(13));
    const auto& scan = d.results.scan();
    std::wstring title, hint;
    wchar_t glyph = L'\uE73E';
    COLORREF ink = ui::teal, tint = ui::mint;
    if (d.scanning) {
        glyph = L'\uE721';
        ink = ui::accent;
        tint = ui::soft;
        title = d.cancelled.load() ? L"正在取消扫描" :
            d.percent < 0 ? L"正在查找文件" : L"正在比对内容  " + std::to_wstring(d.percent) + L"%";
        hint = L"扫描期间不会移动任何文件";
    } else if (d.cancelled.load()) {
        title = L"扫描已取消";
        hint = L"点击「重新扫描」再次查找";
        glyph = L'\uE72C';
        ink = ui::muted;
        tint = ui::canvas;
    } else if (!d.scanError.empty() || scan.unreadable) {
        title = d.scanError.empty() ? L"在可读取的文件中未发现重复项" : L"扫描失败";
        hint = d.scanError.empty() ? L"有文件无法读取，请检查占用情况或访问权限后重试" :
                                    L"请检查上方目录和访问权限，或更换文件夹";
        glyph = L'\uE7BA';
        ink = ui::amber;
        tint = ui::sand;
    } else if (scan.totalFiles == 0) {
        title = L"没有符合条件的文件";
        hint = L"可调整扫描选项，空文件会自动跳过";
        glyph = L'\uED25';
        ink = ui::accent;
        tint = ui::soft;
    } else {
        title = L"未发现重复文件";
        hint = L"已扫描 " + std::to_wstring(scan.totalFiles) + L" 个文件，可拖入其他文件夹继续查找";
    }
    RECT icon = l.rect(cx - 36, cy - 82, 72, 72);
    ui::box(dc, icon, tint, tint, l.px(36));
    ui::symbol(dc, icon, d.largeIconFont, glyph, ink);
    ui::text(dc, l.rect(cx - 300, cy + 6, 600, 32), d.titleFont, title, ui::ink);
    ui::text(dc, l.rect(cx - 300, cy + 44, 600, 26), d.bodyFont, hint, ui::muted);
}

void drawWorkspace(HDC dc, const Layout& l, const DlgData& d) {
    const int footer = l.footer(), center = l.results + l.toolbar / 2;
    ui::fill(dc, l.rect(0, footer, l.w + 1, l.h - footer + 1), ui::surface);
    ui::fill(dc, l.rect(0, footer, l.w + 1, 1), ui::line);
    ui::fill(dc, l.rect(l.x + 111, (footer + l.h) / 2 - 9, 1, 18), ui::line);
    ui::box(dc, l.rect(l.x, l.results, l.side - l.x - 16, l.bottom - l.results),
            ui::surface, ui::line, l.px(13));
    ui::box(dc, l.rect(l.side, l.results, l.right - l.side, l.bottom - l.results),
            ui::surface, ui::line, l.px(13));
    const bool focus = GetFocus() == GetDlgItem(l.window, IDC_SEARCH_EDIT);
    ui::box(dc, l.rect(l.search, center - 17, l.searchEnd - l.search, 34),
            ui::surface, focus ? ui::accent : ui::border, l.px(7));
    ui::symbol(dc, l.rect(l.search + 8, center - 17, 20, 34),
               d.smallIconFont, L'\uE721', focus ? ui::accent : ui::muted);
}

} // 匿名命名空间

void paintDialog(HWND hDlg, DlgData& d, HDC printDC) {
    PAINTSTRUCT ps{};
    HDC target = printDC ? printDC : BeginPaint(hDlg, &ps);
    RECT client{};
    GetClientRect(hDlg, &client);
    HDC dc = target;
    HPAINTBUFFER buffer = printDC ? nullptr : BeginBufferedPaint(target, &client, BPBF_COMPATIBLEBITMAP, nullptr, &dc);
    if (!buffer) dc = target;
    const Layout l(hDlg);
    FillRect(dc, &client, d.background);
    ui::fill(dc, {0, 0, client.right, l.px(l.header)}, ui::surface);
    ui::fill(dc, {0, l.px(l.header), client.right, l.px(l.header) + 1}, ui::line);
    ui::drawLogo(dc, l.rect(l.x, l.header / 2 - 17, 34, 34));
    ui::fill(dc, l.rect(l.right - 198, l.header / 2 - 10, 1, 20), ui::line);
    if (d.folder.empty()) drawWelcome(dc, l, d);
    else {
        drawScanPanel(dc, l, d);
        if (d.hasGroups()) drawWorkspace(dc, l, d);
        else drawScanState(dc, l, d);
    }
    if (buffer) EndBufferedPaint(buffer, TRUE);
    if (!printDC) EndPaint(hDlg, &ps);
}

void setSummary(HWND hDlg, const ScanResult& result) {
    SetDlgItemTextW(hDlg, IDC_FILES_VALUE, std::to_wstring(result.totalFiles).c_str());
    SetDlgItemTextW(hDlg, IDC_GROUPS_VALUE, std::to_wstring(result.groups.size()).c_str());
    SetDlgItemTextW(hDlg, IDC_DUP_VALUE, std::to_wstring(result.totalDup).c_str());
    SetDlgItemTextW(hDlg, IDC_SPACE_VALUE, fmtSize(result.wastedBytes).c_str());
}

void setProgressMarquee(HWND hDlg, bool enabled) {
    HWND progress = GetDlgItem(hDlg, IDC_PROGRESS);
    LONG_PTR style = GetWindowLongPtrW(progress, GWL_STYLE);
    SetWindowLongPtrW(progress, GWL_STYLE, enabled ? style | PBS_MARQUEE : style & ~PBS_MARQUEE);
    SendMessageW(progress, PBM_SETMARQUEE, enabled, 30);
}

std::wstring fmtSize(uint64_t bytes) {
    wchar_t buf[64];
    if (bytes < 1024) swprintf_s(buf, L"%llu B", bytes);
    else {
        const wchar_t* units[] = {L"KB", L"MB", L"GB", L"TB", L"PB", L"EB"};
        double value = bytes / 1024.0;
        size_t unit = 0;
        while (value >= 1024.0 && unit + 1 < std::size(units)) { value /= 1024; ++unit; }
        swprintf_s(buf, unit < 2 ? L"%.1f %ls" : L"%.2f %ls", value, units[unit]);
    }
    return buf;
}

static INT_PTR colorDialogControl(DlgData* d, WPARAM wp, LPARAM lp) {
    if (!d) return FALSE;
    HDC dc = reinterpret_cast<HDC>(wp);
    const int id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
    COLORREF color = ui::ink;
    switch (id) {
    case IDC_STATUS:
        color = !d->scanning && (!d->scanError.empty() || d->results.scan().unreadable) ? ui::amber : ui::muted;
        break;
    case IDC_HINT: case IDC_MENU_STATUS: case IDC_POSITION: case IDC_PREVIEW_NOTE:
    case IDC_PREVIEW_INFO: case IDC_PREVIEW_PATH: case IDC_GROUPS_LABEL:
    case IDC_FILES_LABEL: case IDC_DUP_LABEL: case IDC_SPACE_LABEL:
        color = ui::muted;
        break;
    case IDC_SPACE_VALUE: color = ui::teal; break;
    case IDC_CLEANUP_HINT: color = d->results.selection().count ? ui::ink : ui::muted; break;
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
        info->ptMinTrackSize = {scaled(hDlg, 780), scaled(hDlg, 490)};
        return TRUE;
    }
    case WM_DPICHANGED: {
        auto* bounds = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hDlg, nullptr, bounds->left, bounds->top,
            bounds->right - bounds->left, bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
        if (d) {
            updateFonts(hDlg, *d);
            if (d->tooltip) SendMessageW(d->tooltip, TTM_SETMAXTIPWIDTH, 0, scaled(hDlg, 520));
            layoutDialog(hDlg);
        }
        return TRUE;
    }
    case WM_ERASEBKGND:
        return TRUE;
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
