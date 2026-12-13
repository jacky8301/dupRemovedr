#include "dialog.h"
#include <algorithm>
#include <filesystem>
#include <uxtheme.h>

// 沿用系统表头的列宽调整和水平滚动，只更改行高与绘制。
static LRESULT CALLBACK headerProc(HWND header, UINT msg, WPARAM wp, LPARAM lp,
                                   UINT_PTR id, DWORD_PTR) {
    if (msg == HDM_LAYOUT) {
        LRESULT result = DefSubclassProc(header, msg, wp, lp);
        auto* layout = reinterpret_cast<HDLAYOUT*>(lp);
        if (result) {
            const int height = scaled(header, 32);
            layout->prc->top += height - layout->pwpos->cy;
            layout->pwpos->cy = height;
        }
        return result;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(header, headerProc, id);
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT)
        return DefSubclassProc(header, msg, wp, lp);
    auto* state = reinterpret_cast<DlgData*>(GetWindowLongPtrW(GetParent(GetParent(header)), GWLP_USERDATA));
    if (!state || !state->captionFont)
        return DefSubclassProc(header, msg, wp, lp);

    PAINTSTRUCT ps{};
    HDC dc = msg == WM_PAINT ? BeginPaint(header, &ps) : reinterpret_cast<HDC>(wp);
    const int saved = SaveDC(dc);
    RECT rect{};
    GetClientRect(header, &rect);
    ui::fill(dc, rect, ui::canvas);
    SelectObject(dc, state->captionFont);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ui::muted);
    for (int i = 0; i < Header_GetItemCount(header); ++i) {
        wchar_t label[32]{};
        HDITEMW item{};
        item.mask = HDI_TEXT;
        item.pszText = label;
        item.cchTextMax = static_cast<int>(std::size(label));
        Header_GetItem(header, i, &item);
        Header_GetItemRect(header, i, &rect);
        InflateRect(&rect, -scaled(header, 8), 0);
        DrawTextW(dc, label, -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                  (i == 0 ? DT_CENTER : i == 3 ? DT_RIGHT : DT_LEFT));
    }
    RestoreDC(dc, saved);
    if (msg == WM_PAINT) EndPaint(header, &ps);
    return 0;
}

void initListView(HWND hList) {
    ListView_SetExtendedListViewStyle(hList,
        LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP | LVS_EX_INFOTIP);
    SetWindowTheme(hList, L"", L"");
    SetWindowSubclass(ListView_GetHeader(hList), headerProc, 1, 0);
    ListView_SetBkColor(hList, ui::surface);
    ListView_SetTextColor(hList, ui::ink);

    const struct { const wchar_t* t; int w; } cols[] = {
        { L"处理方式", 92 },
        { L"文件名", 180 },
        { L"所在文件夹", 240 },
        { L"文件大小", 94 },
    };
    LVCOLUMNW c = { LVCF_TEXT | LVCF_WIDTH | LVCF_FMT };
    for (int i = 0; i < 4; ++i) {
        c.pszText = const_cast<wchar_t*>(cols[i].t);
        c.cx      = cols[i].w;
        c.fmt     = (i == 3) ? LVCFMT_RIGHT : LVCFMT_LEFT;
        ListView_InsertColumn(hList, i, &c);
    }
}

void filterListView(HWND hList, DlgData& d) {
    HWND dialog = GetParent(hList);
    const int selected = d.previewRow >= 0 ? d.visibleRows[d.previewRow] : -1;
    selectPreview(dialog, d, -1);
    SendMessageW(hList, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(hList);
    d.visibleRows.clear();
    d.itemRows.assign(d.items.size(), -1);

    std::vector<bool> matches(d.result.groups.size(), d.searchQuery.empty());
    size_t matchedGroups = 0;
    for (size_t g = 0; g < d.result.groups.size(); ++g) {
        if (!matches[g]) {
            for (const auto& file : d.result.groups[g].files) {
                const auto name = std::filesystem::path(file).filename().wstring();
                if (FindStringOrdinal(FIND_FROMSTART, name.c_str(), static_cast<int>(name.size()),
                    d.searchQuery.c_str(), static_cast<int>(d.searchQuery.size()), TRUE) >= 0) {
                    matches[g] = true;
                    break;
                }
            }
        }
        if (matches[g]) ++matchedGroups;
    }

    LVITEMW item{};
    int previousGroup = -1;
    for (int index = 0; index < static_cast<int>(d.items.size()); ++index) {
        const auto& ref = d.items[index];
        if (ref.g < 0 || !matches[ref.g]) continue;
        const auto& grp = d.result.groups[ref.g];
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iSubItem = 0;
        // 只在可见组之间插入分隔行，并沿用该组前的完整结果索引。
        if (previousGroup >= 0 && previousGroup != ref.g) {
            item.iItem = static_cast<int>(d.visibleRows.size());
            item.pszText = const_cast<wchar_t*>(L"");
            item.lParam = index - 1;
            ListView_InsertItem(hList, &item);
            d.itemRows[index - 1] = item.iItem;
            d.visibleRows.push_back(index - 1);
        }
        previousGroup = ref.g;
        item.iItem = static_cast<int>(d.visibleRows.size());
        item.pszText = const_cast<wchar_t*>(!ref.status.empty() ? ref.status.c_str() :
            ref.removed ? L"已回收" : ref.f == 0 ? L"保留" : L"重复副本");
        item.lParam = index;
        d.itemRows[index] = item.iItem;
        d.visibleRows.push_back(index);
        ListView_InsertItem(hList, &item);
        const std::filesystem::path path(grp.files[ref.f]);
        auto name = path.filename().wstring();
        auto folder = path.parent_path().wstring();
        ListView_SetItemText(hList, item.iItem, 1, name.data());
        ListView_SetItemText(hList, item.iItem, 2, folder.data());
        auto size = fmtSize(grp.fileSize);
        ListView_SetItemText(hList, item.iItem, 3, size.data());
    }
    const auto total = std::to_wstring(d.result.groups.size());
    const auto hint = d.searchQuery.empty() ? L"共 " + total + L" 组" :
        L"显示 " + std::to_wstring(matchedGroups) + L" / " + total + L" 组";
    SetDlgItemTextW(dialog, IDC_HINT, hint.c_str());
    if (selected >= 0 && d.itemRows[selected] >= 0) {
        const int row = d.itemRows[selected];
        ListView_SetItemState(hList, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(hList, row, FALSE);
    }
    SendMessageW(hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hList, nullptr, TRUE);
}

void populateListView(HWND hList, DlgData& d) {
    selectPreview(GetParent(hList), d, -1);
    d.items.clear();
    for (int g = 0; g < static_cast<int>(d.result.groups.size()); ++g) {
        if (g > 0) d.items.push_back({-1, -1, false, {}});
        for (int f = 0; f < static_cast<int>(d.result.groups[g].files.size()); ++f)
            d.items.push_back({g, f, false, {}});
    }
    filterListView(hList, d);
}

static void drawEmptyResults(HWND list, HDC dc, const DlgData& d) {
    RECT area{}, header{};
    GetClientRect(list, &area);
    GetClientRect(ListView_GetHeader(list), &header);
    area.top += header.bottom;
    const auto px = [list](int n) { return scaled(list, n); };
    const int cx = area.right / 2, cy = (area.top + area.bottom) / 2;
    const wchar_t* title = L"等待扫描";
    const wchar_t* hint = L"点击上方「选择文件夹」开始查找重复文件";
    wchar_t glyph = L'\uE721';
    if (d.scanning) {
        title = L"正在扫描文件";
        hint = L"扫描完成后将在这里显示重复分组";
    } else if (!d.searchQuery.empty()) {
        title = L"没有匹配的分组";
        hint = L"请尝试其他文件名，或清空搜索";
    } else if (d.cancelled.load()) {
        title = L"扫描已取消";
        hint = L"点击「重新扫描」再次查找";
        glyph = L'\uE72C';
    } else if (!d.scanError.empty()) {
        title = L"扫描失败";
        hint = L"请检查文件夹后重试";
        glyph = L'\uE7BA';
    } else if (!d.folder.empty()) {
        title = L"未发现重复文件";
        hint = L"可以更换文件夹继续扫描";
        glyph = L'\uE8FB';
    }
    const int saved = SaveDC(dc);
    ui::fill(dc, area, ui::surface);
    RECT icon{cx - px(32), cy - px(66), cx + px(32), cy - px(2)};
    ui::box(dc, icon, ui::mint, ui::mint, px(32));
    ui::symbol(dc, icon, d.largeIconFont, glyph, ui::accent);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ui::ink);
    SelectObject(dc, d.headingFont);
    RECT line{0, cy + px(12), area.right, cy + px(38)};
    DrawTextW(dc, title, -1, &line, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    OffsetRect(&line, 0, px(28));
    SetTextColor(dc, ui::muted);
    SelectObject(dc, d.captionFont);
    DrawTextW(dc, hint, -1, &line, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    RestoreDC(dc, saved);
}

static LRESULT drawListView(NMLVCUSTOMDRAW* draw, DlgData* d) {
    if (!d) return CDRF_DODEFAULT;
    auto& event = draw->nmcd;
    HWND list = event.hdr.hwndFrom;
    HDC dc = event.hdc;
    if (event.dwDrawStage == CDDS_PREPAINT)
        return d->visibleRows.empty() ? CDRF_NOTIFYPOSTPAINT : CDRF_NOTIFYITEMDRAW;
    if (event.dwDrawStage == CDDS_POSTPAINT && d->visibleRows.empty())
        drawEmptyResults(list, dc, *d);
    if (event.dwDrawStage != CDDS_ITEMPREPAINT || event.dwItemSpec >= d->visibleRows.size())
        return CDRF_DODEFAULT;

    const int row = static_cast<int>(event.dwItemSpec);
    const auto& ref = d->items[d->visibleRows[row]];
    const auto px = [list](int n) { return scaled(list, n); };
    RECT bounds = event.rc;
    RECT client{};
    GetClientRect(list, &client);
    bounds.right = (std::max)(bounds.right, client.right);
    const int cy = (bounds.top + bounds.bottom) / 2;
    if (ref.g < 0) {
        ui::fill(dc, {bounds.left + px(16), cy, bounds.right - px(16), cy + 1}, ui::line);
        return CDRF_SKIPDEFAULT;
    }
    const int saved = SaveDC(dc);
    const bool selected = ListView_GetItemState(list, row, LVIS_SELECTED) != 0;
    const bool hot = ListView_GetHotItem(list) == row;
    ui::fill(dc, bounds, selected ? RGB(228, 247, 244) : hot ? ui::canvas : ui::surface);
    if (selected)
        ui::fill(dc, {bounds.left, bounds.top, bounds.left + px(3), bounds.bottom}, ui::accent);

    SetBkMode(dc, TRANSPARENT);
    for (int col = 0; col < 4; ++col) {
        RECT cell{};
        Header_GetItemRect(ListView_GetHeader(list), col, &cell);
        OffsetRect(&cell, bounds.left, 0);
        cell.top = bounds.top;
        cell.bottom = bounds.bottom;
        InflateRect(&cell, -px(8), 0);
        if (cell.right <= cell.left) continue;
        wchar_t value[1024]{};
        ListView_GetItemText(list, row, col, value, static_cast<int>(std::size(value)));
        UINT format = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        SelectObject(dc, col == 0 ? d->captionFont : d->bodyFont);
        SetTextColor(dc, ref.removed || col == 2 ? ui::muted : ui::ink);
        if (col == 0) {
            const int half = (std::min)(int(cell.right - cell.left) / 2, px(36));
            const int cx = (cell.left + cell.right) / 2;
            cell = {cx - half, cy - px(12), cx + half, cy + px(12)};
            const COLORREF bg = ref.removed ? ui::canvas : ref.f == 0 ? RGB(211, 242, 229) : ui::rose;
            ui::box(dc, cell, bg, bg, px(6));
            SetTextColor(dc, ref.removed ? ui::muted : ref.f == 0 ? RGB(15, 106, 74) : ui::danger);
            format |= DT_CENTER;
        }
        if (col == 2) format |= DT_PATH_ELLIPSIS;
        if (col == 3) format |= DT_RIGHT;
        DrawTextW(dc, value, -1, &cell, format);
    }
    if ((event.uItemState & CDIS_FOCUS) && GetFocus() == list)
        DrawFocusRect(dc, &bounds);
    RestoreDC(dc, saved);
    return CDRF_SKIPDEFAULT;
}

INT_PTR handleListNotification(HWND hDlg, DlgData* d, LPARAM lp) {
    auto* hdr = reinterpret_cast<NMHDR*>(lp);
    if (hdr && d && hdr->idFrom == IDC_LIST && hdr->code == LVN_GETINFOTIP) {
        auto* tip = reinterpret_cast<NMLVGETINFOTIPW*>(lp);
        if (tip->iItem >= 0 && tip->iItem < static_cast<int>(d->visibleRows.size())) {
            const auto& ref = d->items[d->visibleRows[tip->iItem]];
            if (ref.g >= 0 && ref.f >= 0)
                wcsncpy_s(tip->pszText, tip->cchTextMax, d->result.groups[ref.g].files[ref.f].c_str(), _TRUNCATE);
        }
        return TRUE;
    }
    if (hdr && d && hdr->idFrom == IDC_LIST && hdr->code == LVN_ITEMCHANGED) {
        auto* change = reinterpret_cast<NMLISTVIEW*>(lp);
        if ((change->uChanged & LVIF_STATE) && ((change->uOldState ^ change->uNewState) & LVIS_SELECTED))
            selectPreview(hDlg, *d, ListView_GetNextItem(hdr->hwndFrom, -1, LVNI_SELECTED));
        return TRUE;
    }
    if (hdr && d && hdr->idFrom == IDC_LIST && hdr->code == NM_DBLCLK) {
        if (reinterpret_cast<NMITEMACTIVATE*>(lp)->iItem >= 0) revealSelectedFile(hDlg, *d);
        return TRUE;
    }
    if (hdr && hdr->idFrom == IDC_LIST && hdr->code == NM_CUSTOMDRAW) {
        SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, drawListView(
            reinterpret_cast<NMLVCUSTOMDRAW*>(lp), d));
        return TRUE;
    }
    return FALSE;
}
