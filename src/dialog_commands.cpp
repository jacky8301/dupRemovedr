#include "dialog.h"
#include "context_menu.h"

namespace {

constexpr const wchar_t* kinds[] = {L"全部类型", L"图片", L"视频", L"音频", L"文档", L"压缩包", L"其他类型"};
constexpr const wchar_t* scopes[] = {L"包含子文件夹", L"仅当前文件夹"};
constexpr const wchar_t* sizes[] = {L"不限大小", L"至少 100 KB", L"至少 1 MB", L"至少 10 MB", L"至少 100 MB", L"至少 1 GB"};
constexpr uint64_t limits[] = {0, 100 * 1024, 1 << 20, 10 << 20, 100 << 20, 1 << 30};
constexpr const wchar_t* orders[] = {L"默认顺序", L"文件名 A → Z", L"可释放空间从大到小", L"文件大小从大到小", L"副本数量从多到少"};
constexpr const wchar_t* orderLabels[] = {L"排序", L"文件名", L"可释放", L"大小", L"副本数"};

template<size_t N>
HMENU optionsMenu(const wchar_t* const (&names)[N], UINT first, int selected) {
    HMENU menu = CreatePopupMenu();
    for (UINT i = 0; i < N; ++i) AppendMenuW(menu, MF_STRING, first + i, names[i]);
    if (selected >= 0) CheckMenuRadioItem(menu, 0, static_cast<UINT>(N - 1), selected, MF_BYPOSITION);
    return menu;
}

int popup(HWND owner, int id, HMENU menu) {
    RECT button{};
    GetWindowRect(GetDlgItem(owner, id), &button);
    const int selection = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN,
        button.left, button.bottom + scaled(owner, 4), 0, owner, nullptr);
    DestroyMenu(menu);
    return selection;
}

int sizeIndex(uint64_t bytes) {
    for (int i = 0; i < static_cast<int>(std::size(limits)); ++i)
        if (bytes == limits[i]) return i;
    return 0;
}

void showOptions(HWND hDlg, DlgData& d, int id) {
    constexpr int scope = 10, kind = 20, minimum = 30;
    auto& options = d.options;
    HMENU menu = nullptr;
    const int type = static_cast<int>(options.kind);
    const int size = sizeIndex(options.minimumBytes);
    const int range = options.recursive ? 0 : 1;
    if (id == IDC_OPTIONS_BTN) {
        menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"更改选项后立即重新扫描");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(optionsMenu(scopes, scope, range)), scopes[range]);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(optionsMenu(kinds, kind, type)), kinds[type]);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(optionsMenu(sizes, minimum, size)), sizes[size]);
    } else if (id == IDC_SCOPE_BTN) menu = optionsMenu(scopes, scope, range);
    else if (id == IDC_TYPE_BTN) menu = optionsMenu(kinds, kind, type);
    else menu = optionsMenu(sizes, minimum, size);

    const int choice = popup(hDlg, id, menu);
    if (!choice || d.busy() || choice == scope + range || choice == kind + type || choice == minimum + size) return;
    if (choice >= minimum) options.minimumBytes = limits[choice - minimum];
    else if (choice >= kind) options.kind = static_cast<FileKind>(choice - kind);
    else options.recursive = choice == scope;
    updateOptionLabels(hDlg, options);
    if (!d.folder.empty()) startScan(hDlg, d, d.folder);
}

void showHelp(HWND hDlg) {
    TaskDialog(hDlg, nullptr, L"重复文件清理", L"键盘快捷键",
        L"Ctrl + O\t选择文件夹\n"
        L"F5\t重新扫描\n"
        L"Ctrl + F\t搜索文件名\n"
        L"Enter\t从搜索框进入结果列表，或定位文件\n"
        L"空格\t切换当前副本的勾选状态\n"
        L"Ctrl + A\t勾选当前显示的所有副本\n"
        L"Ctrl + K\t将当前文件设为本组保留文件\n"
        L"Ctrl + C\t复制当前文件的完整路径\n"
        L"Esc\t停止任务、清空搜索或关闭窗口\n"
        L"F1\t查看快捷键\n\n"
        L"在搜索框中，Ctrl + A 和 Ctrl + C 用于编辑文字。",
        TDCBF_CLOSE_BUTTON, nullptr, nullptr);
}

void confirmCleanup(HWND hDlg, DlgData& d) {
    if (d.cleaning) { cancelCleanup(hDlg, d); return; }
    const auto selected = d.results.selection();
    if (d.busy() || !selected.count) return;
    const std::wstring title = L"将 " + std::to_wstring(selected.count) + L" 个副本移入回收站？";
    const std::wstring content = L"已勾选的副本共 " + fmtSize(selected.bytes) +
        L"。每组的保留文件和未勾选的副本将留在原处。" +
        (d.results.query().empty() ? L"" : L"\n仅处理当前显示的分组，隐藏分组不参与清理。") +
        L"\n\n清理前将重新核对文件内容。若从回收站还原，文件会回到原目录下的 "
        L".dupRemover-staging-* 子目录，请再将文件移回上一级目录。";
    // 保持确认窗口紧凑，展开时只列出有限数量的完整路径，避免大批量操作撑出屏幕。
    std::wstring paths;
    int shown = 0;
    for (int row = 0; row < d.results.rows() && shown < 5; ++row) {
        const int id = d.results.idAt(row);
        if (!d.results.item(id).checked || !d.results.eligible(id)) continue;
        if (shown++) paths += L"\n";
        paths += d.results.path(id);
    }
    if (selected.count > shown)
        paths += L"\n另有 " + std::to_wstring(selected.count - shown) + L" 项，请返回列表查看完整选择。";
    const TASKDIALOG_BUTTON buttons[] = {{IDOK, L"移入回收站"}, {IDCANCEL, L"取消"}};
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof(config);
    config.hwndParent = hDlg;
    config.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    config.pszWindowTitle = L"确认清理";
    config.pszMainIcon = TD_WARNING_ICON;
    config.pszMainInstruction = title.c_str();
    config.pszContent = content.c_str();
    config.pszExpandedInformation = paths.c_str();
    config.pszCollapsedControlText = selected.count > shown ? L"查看前 5 个待清理路径" : L"查看待清理路径";
    config.pszExpandedControlText = L"收起路径";
    config.cButtons = static_cast<UINT>(std::size(buttons));
    config.pButtons = buttons;
    config.nDefaultButton = IDCANCEL;
    int response = IDCANCEL;
    if (SUCCEEDED(TaskDialogIndirect(&config, &response, nullptr, nullptr)) && response == IDOK)
        startCleanup(hDlg, d);
}

void changeContextMenu(HWND hDlg, bool install) {
    std::wstring error;
    const bool success = install ? registerContextMenu(error) : unregisterContextMenu(error);
    updateContextMenuState(hDlg, false);
    if (success)
        SetFocus(GetDlgItem(hDlg, install ? IDC_UNINSTALL_BTN : IDC_INSTALL_BTN));
    else
        MessageBoxW(hDlg, error.c_str(), install ? L"添加右键菜单失败" : L"移除右键菜单失败",
                    MB_OK | (install ? MB_ICONERROR : MB_ICONWARNING));
}

} // 匿名命名空间

std::wstring optionSummary(const ScanOptions& options) {
    std::wstring summary = scopes[options.recursive ? 0 : 1];
    if (options.kind != FileKind::Any) summary += std::wstring(L"  ·  ") + kinds[static_cast<int>(options.kind)];
    if (options.minimumBytes) summary += std::wstring(L"  ·  ") + sizes[sizeIndex(options.minimumBytes)];
    return summary;
}

void updateOptionLabels(HWND hDlg, const ScanOptions& options) {
    SetDlgItemTextW(hDlg, IDC_SCOPE_BTN, scopes[options.recursive ? 0 : 1]);
    SetDlgItemTextW(hDlg, IDC_TYPE_BTN, kinds[static_cast<int>(options.kind)]);
    SetDlgItemTextW(hDlg, IDC_MINIMUM_BTN, sizes[sizeIndex(options.minimumBytes)]);
}

void orderResults(HWND hDlg, DlgData& d, GroupOrder order, bool reverse) {
    if (d.busy() || !d.hasGroups()) return;
    d.results.sortBy(order, reverse);
    SetDlgItemTextW(hDlg, IDC_SORT_BTN, reverse && order == GroupOrder::Path ?
                    L"路径" : orderLabels[static_cast<int>(order)]);
    refreshRows(hDlg, d, true);
}

INT_PTR handleDialogCommand(HWND hDlg, DlgData* d, WPARAM wp) {
    if (!d || d->closeAfterWork) return TRUE;
    const int command = LOWORD(wp);
    const bool busy = d->busy();
    switch (command) {
    case IDCANCEL:
        if (d->scanning) cancelScan(hDlg, *d);
        else if (d->cleaning) cancelCleanup(hDlg, *d);
        else if (!d->results.query().empty()) SetDlgItemTextW(hDlg, IDC_SEARCH_EDIT, L"");
        else if (GetFocus() == GetDlgItem(hDlg, IDC_SEARCH_EDIT)) SetFocus(GetDlgItem(hDlg, IDC_LIST));
        else requestClose(hDlg, d);
        return TRUE;
    case IDC_CLOSE_BTN:
        requestClose(hDlg, d);
        return TRUE;
    case IDC_HELP_BTN:
        showHelp(hDlg);
        return TRUE;
    case IDC_SEARCH_EDIT:
        if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)
            InvalidateRect(hDlg, nullptr, FALSE);
        if (HIWORD(wp) == EN_CHANGE && !busy) {
            HWND edit = GetDlgItem(hDlg, IDC_SEARCH_EDIT);
            std::wstring query(GetWindowTextLengthW(edit) + 1, L'\0');
            query.resize(GetWindowTextW(edit, query.data(), static_cast<int>(query.size())));
            d->results.search(std::move(query));
            refreshRows(hDlg, *d);
        }
        return TRUE;
    case IDC_SEARCH_FOCUS:
    case IDC_SEARCH_CLEAR:
        if (!busy && d->hasGroups()) {
            HWND edit = GetDlgItem(hDlg, IDC_SEARCH_EDIT);
            if (command == IDC_SEARCH_CLEAR) SetWindowTextW(edit, L"");
            SetFocus(edit);
            SendMessageW(edit, EM_SETSEL, 0, -1);
        }
        return TRUE;
    case IDC_LIST:
        if (d->results.rows() > 0) {
            HWND list = GetDlgItem(hDlg, IDC_LIST);
            SetFocus(list);
            focusRow(list, d->previewId < 0 ? 0 : d->results.rowOf(d->previewId));
        }
        return TRUE;
    case IDC_SORT_BTN:
        if (!busy && d->hasGroups()) {
            const int current = d->results.reversed() ? -1 : static_cast<int>(d->results.order());
            const int choice = popup(hDlg, command, optionsMenu(orders, 1, current));
            if (choice) orderResults(hDlg, *d, static_cast<GroupOrder>(choice - 1), false);
        }
        return TRUE;
    case IDC_PREVIOUS_BTN:
    case IDC_NEXT_BTN:
        if (d->previewId >= 0) {
            const int row = d->results.rowOf(d->previewId) + (command == IDC_NEXT_BTN ? 1 : -1);
            const int next = d->results.idAt(row);
            if (next >= 0 && d->results.item(next).group == d->results.item(d->previewId).group) {
                focusRow(GetDlgItem(hDlg, IDC_LIST), row);
                if (!IsWindowEnabled(GetDlgItem(hDlg, command)))
                    SetFocus(GetDlgItem(hDlg, command == IDC_NEXT_BTN ? IDC_PREVIOUS_BTN : IDC_NEXT_BTN));
            }
        }
        return TRUE;
    case IDC_CHECK_ALL:
        if (!busy) {
            const auto& selection = d->results.selection();
            d->results.checkVisible(selection.count < selection.available);
            updateSelection(hDlg, *d);
        }
        return TRUE;
    case IDC_TOGGLE_FILE:
    case IDC_KEEP_BTN:
        if (!busy && (command == IDC_KEEP_BTN ? d->results.keep(d->previewId) : d->results.toggle(d->previewId)))
            updateSelection(hDlg, *d);
        return TRUE;
    case IDC_REVEAL_BTN:
        revealSelectedFile(hDlg, *d);
        return TRUE;
    case IDC_COPY_BTN:
        copySelectedPath(hDlg, *d);
        return TRUE;
    case IDC_BROWSE_BTN:
        if (!busy) {
            const auto folder = chooseFolder(hDlg, d->folder);
            if (!folder.empty()) startScan(hDlg, *d, folder);
        }
        return TRUE;
    case IDC_SCOPE_BTN: case IDC_TYPE_BTN: case IDC_MINIMUM_BTN: case IDC_OPTIONS_BTN:
        if (!busy) showOptions(hDlg, *d, command);
        return TRUE;
    case IDC_SCAN_BTN:
        if (d->scanning) cancelScan(hDlg, *d);
        else if (!busy && !d->folder.empty()) startScan(hDlg, *d, d->folder);
        return TRUE;
    case IDC_DELETE_BTN:
        confirmCleanup(hDlg, *d);
        return TRUE;
    case IDC_INSTALL_BTN:
    case IDC_UNINSTALL_BTN:
        if (!busy) changeContextMenu(hDlg, command == IDC_INSTALL_BTN);
        return TRUE;
    }
    return FALSE;
}
