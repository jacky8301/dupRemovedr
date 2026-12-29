#include "dialog.h"
#include <algorithm>
#include <cstdio>
#include <uxtheme.h>

// 沿用系统表头的列宽调整和水平滚动，只更改行高与绘制。
static LRESULT CALLBACK headerProc(HWND header, UINT msg, WPARAM wp, LPARAM lp,
                                   UINT_PTR id, DWORD_PTR) {
    if (msg == HDM_LAYOUT) {
        LRESULT result = DefSubclassProc(header, msg, wp, lp);
        auto* layout = reinterpret_cast<HDLAYOUT*>(lp);
        if (result) {
            const int height = scaled(header, 34);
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
    ui::fill(dc, rect, ui::subtle);
    ui::fill(dc, {0, rect.bottom - 1, rect.right, rect.bottom}, ui::line);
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
        const GroupOrder order = state->results.order();
        const bool sorted = (i == 2 && order == GroupOrder::Name) ||
                            (i == 3 && order == GroupOrder::Path) || (i == 4 && order == GroupOrder::Size);
        if (sorted) wcscat_s(label, (i != 4) != state->results.reversed() ? L" ↑" : L" ↓");
        SetTextColor(dc, sorted ? ui::accent : ui::muted);
        DrawTextW(dc, label, -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                  (i <= 1 ? DT_CENTER : i == 4 ? DT_RIGHT : DT_LEFT));
    }
    RestoreDC(dc, saved);
    if (msg == WM_PAINT) EndPaint(header, &ps);
    return 0;
}

void initListView(HWND hList) {
    ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    SetWindowTheme(hList, L"", L"");
    SetWindowSubclass(ListView_GetHeader(hList), headerProc, 1, 0);
    ListView_SetBkColor(hList, ui::surface);
    ListView_SetTextColor(hList, ui::ink);

    const wchar_t* labels[] = {L"分组", L"处理方式", L"文件名", L"文件夹", L"大小"};
    LVCOLUMNW column{};
    column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
    for (int i = 0; i < static_cast<int>(std::size(labels)); ++i) {
        column.pszText = const_cast<wchar_t*>(labels[i]);
        column.cx = 100;
        column.fmt = i == 4 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        ListView_InsertColumn(hList, i, &column);
    }
}

void focusRow(HWND list, int row) {
    if (row < 0 || row >= ListView_GetItemCount(list)) return;
    ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list, row, FALSE);
}

void refreshRows(HWND hDlg, DlgData& d, bool selectFirst) {
    HWND list = GetDlgItem(hDlg, IDC_LIST);
    const auto& results = d.results;
    const int selected = selectFirst && results.rows() ? 0 : results.rowOf(d.previewId);
    d.changingRows = true;
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(list, results.rows(), LVSICF_NOSCROLL);
    if (selected >= 0) focusRow(list, selected);
    else if (results.rows() > 0) ListView_EnsureVisible(list, 0, FALSE);
    d.changingRows = false;
    // 只改变可见行号时，沿用已经解码的图片及仍在执行的预览请求。
    if (results.idAt(selected) != d.previewId) selectPreview(hDlg, d, selected);
    InvalidateRect(ListView_GetHeader(list), nullptr, FALSE);
    const auto total = std::to_wstring(results.scan().groups.size());
    const auto hint = results.query().empty() ? L"共 " + total + L" 组" :
        std::to_wstring(results.visibleGroups()) + L" / " + total + L" 组";
    SetDlgItemTextW(hDlg, IDC_HINT, hint.c_str());
    updateSelection(hDlg, d);
}

static void drawEmptyResults(HWND list, HDC dc, const DlgData& d) {
    RECT area{}, header{};
    GetClientRect(list, &area);
    GetClientRect(ListView_GetHeader(list), &header);
    area.top += header.bottom;
    const auto px = [list](int n) { return scaled(list, n); };
    const int cx = area.right / 2, cy = (area.top + area.bottom) / 2;
    ui::fill(dc, area, ui::surface);
    RECT icon{cx - px(30), cy - px(64), cx + px(30), cy - px(4)};
    ui::box(dc, icon, ui::soft, ui::soft, px(30));
    ui::symbol(dc, icon, d.largeIconFont, L'\uE721', ui::accent);
    RECT line{0, cy + px(8), area.right, cy + px(34)};
    ui::text(dc, line, d.headingFont, L"没有匹配的分组", ui::ink);
    OffsetRect(&line, 0, px(27));
    ui::text(dc, line, d.captionFont, L"尝试其他文件名，或按 Esc 清空搜索", ui::muted);
}

static std::wstring_view folderOf(const std::wstring& path, const std::wstring& root) {
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L"根目录";
    auto parent = std::wstring_view(path).substr(0, slash);
    auto base = std::wstring_view(root);
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.remove_suffix(1);
    if (!base.empty() && parent.substr(0, base.size()) == base) {
        if (parent.size() == base.size()) return L"根目录";
        if (parent[base.size()] == L'\\' || parent[base.size()] == L'/')
            parent.remove_prefix(base.size() + 1);
    }
    return parent;
}

static std::wstring columnText(const DlgData& d, int id, int column) {
    const auto& results = d.results;
    switch (column) {
    case 0: return std::to_wstring(results.groupNumber(id));
    case 1: return results.label(id);
    case 2: return std::wstring(fileName(results.path(id)));
    case 3: return std::wstring(folderOf(results.path(id), d.folder));
    case 4: return fmtSize(results.group(id).fileSize);
    default: return {};
    }
}

static RECT cellBounds(HWND list, int column, const RECT& bounds) {
    HWND header = ListView_GetHeader(list);
    RECT cell{};
    Header_GetItemRect(header, column, &cell);
    MapWindowPoints(header, list, reinterpret_cast<POINT*>(&cell), 2);
    cell.top = bounds.top;
    cell.bottom = bounds.bottom;
    return cell;
}

static LRESULT drawListView(NMLVCUSTOMDRAW* draw, DlgData* d) {
    if (!d) return CDRF_DODEFAULT;
    auto& event = draw->nmcd;
    HWND list = event.hdr.hwndFrom;
    HDC dc = event.hdc;
    if (event.dwDrawStage == CDDS_PREPAINT)
        return d->results.rows() == 0 ? CDRF_NOTIFYPOSTPAINT : CDRF_NOTIFYITEMDRAW;
    if (event.dwDrawStage == CDDS_POSTPAINT && d->results.rows() == 0)
        drawEmptyResults(list, dc, *d);
    if (event.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;

    const int row = static_cast<int>(event.dwItemSpec);
    const auto& results = d->results;
    const int id = results.idAt(row);
    if (id < 0) return CDRF_DODEFAULT;
    const auto& file = results.item(id);
    const auto px = [list](int n) { return scaled(list, n); };
    RECT bounds = event.rc, client{};
    GetClientRect(list, &client);
    bounds.right = (std::max)(bounds.right, client.right);
    const int cy = (bounds.top + bounds.bottom) / 2;
    const bool selected = ListView_GetItemState(list, row, LVIS_SELECTED) != 0;
    const bool hot = ListView_GetHotItem(list) == row;
    const int number = results.groupNumber(id);
    const COLORREF bg = selected ? ui::selected : hot ? ui::canvas : (number % 2) ? ui::surface : ui::subtle;
    ui::fill(dc, bounds, bg);
    if (file.file == 0 && row != 0)
        ui::fill(dc, {bounds.left, bounds.top, bounds.right, bounds.top + 1}, ui::line);
    if (selected)
        ui::fill(dc, {bounds.left, bounds.top, bounds.left + px(3), bounds.bottom}, ui::accent);

    for (int col = 0; col < 5; ++col) {
        RECT cell = cellBounds(list, col, bounds);
        if (cell.right <= cell.left || cell.right <= 0 || cell.left >= client.right) continue;
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, cell.left, cell.top, cell.right, cell.bottom);
        const int cx = (cell.left + cell.right) / 2;
        InflateRect(&cell, -px(8), 0);
        if (col == 0) {
            // 纵向连接同一组的每份文件，不插入可被选中的空行。
            const bool last = file.file + 1 == static_cast<int>(results.group(id).files.size());
            if (file.file == 0 || row == ListView_GetTopIndex(list)) {
                const int half = number >= 1000 ? px(22) : px(16);
                RECT badge{cx - half, cy - px(11), cx + half, cy + px(11)};
                const auto tint = selected ? ui::surface : ui::soft;
                ui::box(dc, badge, tint, tint, px(6));
                ui::text(dc, badge, d->captionFont, std::to_wstring(number), ui::accent);
                if (!last) ui::fill(dc, {cx, cy + px(12), cx + 1, cell.bottom}, ui::border);
            } else {
                ui::fill(dc, {cx, cell.top, cx + 1, last ? cy : cell.bottom}, ui::border);
                ui::box(dc, {cx - px(3), cy - px(3), cx + px(3), cy + px(3)}, ui::border, ui::border, px(3));
            }
        } else if (col == 1) {
            const bool failed = file.status == FileStatus::Failed;
            const int left = cx - px(failed ? 37 : 32);
            RECT icon{left, cy - px(8), left + px(16), cy + px(8)};
            const bool kept = results.kept(id);
            const COLORREF color = kept ? ui::teal : failed ? ui::danger :
                file.status == FileStatus::Staged ? ui::amber : file.checked ? ui::ink : ui::muted;
            if (results.eligible(id))
                ui::check(dc, icon, d->smallIconFont, file.checked, false, d->busy());
            else
                ui::symbol(dc, icon, d->smallIconFont, kept ? L'\uEA18' :
                           results.removed(id) ? L'\uE73E' : L'\uE7BA', color);
            cell.left = icon.right + px(7);
            cell.right += px(6);
            ui::text(dc, cell, d->captionFont, results.label(id), color, DT_LEFT);
        } else {
            if (col == 2) {
                const auto style = ui::fileStyle(classifyFile(results.path(id)));
                RECT icon{cell.left, bounds.top, cell.left + px(18), bounds.bottom};
                ui::symbol(dc, icon, d->smallIconFont, style.glyph, results.removed(id) ? ui::faint : style.color);
                cell.left += px(24);
            }
            if (cell.right > cell.left) {
                const UINT align = col == 4 ? DT_RIGHT : col == 3 ? DT_PATH_ELLIPSIS : DT_LEFT;
                const auto size = col == 4 ? fmtSize(results.group(id).fileSize) : std::wstring{};
                const auto text = col == 2 ? fileName(results.path(id)) : col == 3 ?
                    folderOf(results.path(id), d->folder) : std::wstring_view(size);
                ui::text(dc, cell, col == 2 ? d->bodyFont : d->captionFont, text,
                         results.removed(id) ? ui::faint : col == 3 ? ui::muted : ui::ink, align);
            }
        }
        RestoreDC(dc, saved);
    }
    if ((event.uItemState & CDIS_FOCUS) && GetFocus() == list &&
        !(SendMessageW(list, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
        DrawFocusRect(dc, &bounds);
    return CDRF_SKIPDEFAULT;
}

void showFileMenu(HWND hDlg, DlgData& d, POINT point) {
    if (d.busy()) return;
    HWND list = GetDlgItem(hDlg, IDC_LIST);
    if (point.x == -1 && point.y == -1) {
        if (d.previewId < 0) return;
        RECT rect{};
        ListView_GetItemRect(list, d.results.rowOf(d.previewId), &rect, LVIR_BOUNDS);
        point = {rect.left + scaled(list, 95), rect.bottom};
        ClientToScreen(list, &point);
    } else {
        LVHITTESTINFO hit{};
        hit.pt = point;
        ScreenToClient(list, &hit.pt);
        const int row = ListView_SubItemHitTest(list, &hit);
        if (row < 0) return;
        focusRow(list, row);
    }

    const int id = d.previewId;
    if (id < 0 || d.results.removed(id)) return;
    HMENU menu = CreatePopupMenu();
    const UINT action = MF_STRING | (d.results.eligible(id) ? MF_ENABLED : MF_GRAYED);
    AppendMenuW(menu, action, IDC_KEEP_BTN, d.results.kept(id) ? L"本组保留文件" : L"设为保留文件\tCtrl+K");
    AppendMenuW(menu, action, IDC_TOGGLE_FILE, d.results.item(id).checked ? L"取消勾选\t空格" : L"勾选清理\t空格");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDC_REVEAL_BTN, L"定位文件\tEnter");
    AppendMenuW(menu, MF_STRING, IDC_COPY_BTN, L"复制路径\tCtrl+C");
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                       point.x, point.y, 0, hDlg, nullptr);
    DestroyMenu(menu);
    if (command && id == d.previewId) SendMessageW(hDlg, WM_COMMAND, command, 0);
}

INT_PTR handleListNotification(HWND hDlg, DlgData* d, LPARAM lp) {
    auto* hdr = reinterpret_cast<NMHDR*>(lp);
    if (!hdr || !d || hdr->idFrom != IDC_LIST) return FALSE;
    const auto& results = d->results;
    switch (hdr->code) {
    case LVN_COLUMNCLICK: {
        const int column = reinterpret_cast<NMLISTVIEW*>(lp)->iSubItem;
        if (column < 2 || column > 4) return FALSE;
        const GroupOrder order = column == 2 ? GroupOrder::Name : column == 3 ? GroupOrder::Path : GroupOrder::Size;
        orderResults(hDlg, *d, order, order == results.order() && !results.reversed());
        return TRUE;
    }
    case LVN_GETDISPINFO: {
        auto& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
        const int id = results.idAt(item.iItem);
        if (id >= 0 && (item.mask & LVIF_TEXT) && item.pszText && item.cchTextMax > 0)
            wcsncpy_s(item.pszText, item.cchTextMax, columnText(*d, id, item.iSubItem).c_str(), _TRUNCATE);
        return TRUE;
    }
    case LVN_GETINFOTIP: {
        auto* tip = reinterpret_cast<NMLVGETINFOTIPW*>(lp);
        const int id = results.idAt(tip->iItem);
        if (id >= 0) wcsncpy_s(tip->pszText, tip->cchTextMax, results.path(id).c_str(), _TRUNCATE);
        return TRUE;
    }
    case LVN_ITEMCHANGED: {
        const auto& change = *reinterpret_cast<NMLISTVIEW*>(lp);
        if (!d->changingRows && (change.uChanged & LVIF_STATE) &&
            ((change.uOldState ^ change.uNewState) & LVIS_SELECTED)) {
            // 换行时系统先取消旧选择再选中新行，等本轮通知结束后再决定是否清空详情。
            if (change.uNewState & LVIS_SELECTED)
                selectPreview(hDlg, *d, change.iItem);
            else
                PostMessageW(hDlg, WM_CHECK_SELECTION, 0, 0);
        }
        return TRUE;
    }
    case LVN_ENDSCROLL: {
        // 顶行位于组内时也显示组号，滚动后更新该列中复用的像素。
        RECT band{};
        GetClientRect(hdr->hwndFrom, &band);
        band.right = ListView_GetColumnWidth(hdr->hwndFrom, 0);
        InvalidateRect(hdr->hwndFrom, &band, FALSE);
        return TRUE;
    }
    case NM_CLICK:
    case NM_DBLCLK: {
        const auto& hit = *reinterpret_cast<NMITEMACTIVATE*>(lp);
        const int id = results.idAt(hit.iItem);
        if (id < 0 || d->busy()) return TRUE;
        if (hit.iSubItem == 1) {
            if (hdr->code == NM_CLICK && d->results.toggle(id)) updateSelection(hDlg, *d);
        } else if (hdr->code == NM_DBLCLK && d->previewId == id) revealSelectedFile(hDlg, *d);
        return TRUE;
    }
    case NM_CUSTOMDRAW:
        SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, drawListView(reinterpret_cast<NMLVCUSTOMDRAW*>(lp), d));
        return TRUE;
    }
    return FALSE;
}
