#include "dialog.h"
#include "context_menu.h"
#include <filesystem>
#include <shlobj.h>
#include <shobjidl.h>

static void scanThread(HWND hDlg, DlgData* d, std::wstring folder, ScanOptions options) {
    try {
        DuplicateScanner scanner;
        auto lastUpdate = std::chrono::steady_clock::time_point{};
        bool discovering = true;
        const auto report = [&](int cur, int total, const std::wstring& file) {
            if (d->cancelled.load()) return;
            const auto now = std::chrono::steady_clock::now();
            const bool discovery = total == 0;
            if (discovery == discovering && (discovery || cur != total) &&
                now - lastUpdate < std::chrono::milliseconds(80)) return;
            discovering = discovery;
            lastUpdate = now;
            // 合并尚未处理的刷新，消息队列中最多保留一条进度消息。
            std::lock_guard<std::mutex> lock(d->progressMutex);
            d->current = cur;
            d->total = total;
            d->currentFile = file;
            if (!d->progressPending.exchange(true) && !PostMessageW(hDlg, WM_SCAN_PROGRESS, 0, 0))
                d->progressPending.store(false);
        };
        d->pendingScan = scanner.scan(folder, report, [d]() { return d->cancelled.load(); }, 0, options,
            [&](int count, const std::wstring& path) { report(count, 0, path); });
    } catch (const ScanError& error) {
        d->scanError = L"扫描失败 · 无法读取目录（错误 " + std::to_wstring(error.code) + L"）· " + error.path;
    } catch (...) {
        d->scanError = L"扫描失败，请重新选择目录后重试";
    }
    d->scanReady.store(true);
    PostMessageW(hDlg, WM_SCAN_DONE, 0, 0);
}

void updateContextMenuState(HWND hDlg, bool scanning) {
    bool registered = isContextMenuRegistered();
    ShowWindow(GetDlgItem(hDlg, IDC_INSTALL_BTN), registered ? SW_HIDE : SW_SHOWNA);
    ShowWindow(GetDlgItem(hDlg, IDC_UNINSTALL_BTN), registered ? SW_SHOWNA : SW_HIDE);
    EnableWindow(GetDlgItem(hDlg, IDC_INSTALL_BTN), !scanning && !registered);
    EnableWindow(GetDlgItem(hDlg, IDC_UNINSTALL_BTN), !scanning && registered);
}

void updateSelection(HWND hDlg, DlgData& d) {
    const auto& selection = d.results.selection();
    const bool filtered = !d.results.query().empty();
    std::wstring text;
    if (d.cleaning) {
        text = L"正在清理 " + std::to_wstring(d.cleanupApplied) + L" / " +
               std::to_wstring(d.cleanupTotal) + L" 项";
    } else if (d.results.rows() == 0 && filtered) {
        text = L"没有匹配项，隐藏的分组不会被清理";
    } else if (d.hasGroups() && d.results.scan().totalDup == 0) {
        text = L"所有重复副本已处理，保留文件仍在原处";
    } else if (selection.count == 0) {
        text = selection.available ? L"勾选需要清理的副本，每组至少保留一份文件" : L"当前没有可清理的副本";
    } else {
        text = L"已选 " + std::to_wstring(selection.count) + L" 个副本   ·   共 " + fmtSize(selection.bytes);
        if (filtered) text += L"   ·   仅处理当前显示的分组";
    }
    SetDlgItemTextW(hDlg, IDC_CLEANUP_HINT, text.c_str());
    EnableWindow(GetDlgItem(hDlg, IDC_CHECK_ALL), !d.busy() && selection.available > 0);
    InvalidateRect(GetDlgItem(hDlg, IDC_CHECK_ALL), nullptr, FALSE);
    EnableWindow(GetDlgItem(hDlg, IDC_DELETE_BTN),
                 d.cleaning ? !d.cancelled.load() : !d.busy() && selection.count > 0);
    EnableWindow(GetDlgItem(hDlg, IDC_SEARCH_CLEAR), !d.busy() && filtered);
    updatePreviewControls(hDlg, d);
    InvalidateRect(GetDlgItem(hDlg, IDC_LIST), nullptr, FALSE);
}

void updateScanControls(HWND hDlg, DlgData* d) {
    if (!d) return;
    const bool hasFolder = !d->folder.empty();
    for (int id : {IDC_BROWSE_BTN, IDC_SCOPE_BTN, IDC_TYPE_BTN, IDC_MINIMUM_BTN, IDC_OPTIONS_BTN})
        EnableWindow(GetDlgItem(hDlg, id), !d->busy());
    EnableWindow(GetDlgItem(hDlg, IDC_SCAN_BTN), hasFolder && !d->cleaning &&
                 !d->closeAfterWork && !(d->scanning && d->cancelled.load()));
    SetDlgItemTextW(hDlg, IDC_SCAN_BTN, d->scanning ? L"取消扫描" : L"重新扫描");
    SetDlgItemTextW(hDlg, IDC_BROWSE_BTN, hasFolder ? L"更换文件夹" : L"选择文件夹");
    SetDlgItemTextW(hDlg, IDC_DELETE_BTN, d->cleaning ? L"停止清理" : L"移入回收站");
    for (int id : {IDC_SEARCH_EDIT, IDC_SORT_BTN})
        EnableWindow(GetDlgItem(hDlg, id), !d->busy() && d->hasGroups());
    updateOptionLabels(hDlg, d->options);
    updateSelection(hDlg, *d);
    updateContextMenuState(hDlg, d->busy());
    layoutDialog(hDlg);
}

void cancelScan(HWND hDlg, DlgData& d) {
    if (!d.scanning || d.cancelled.load()) return;

    d.cancelWorker();
    InvalidateRect(hDlg, nullptr, FALSE);
    SetDlgItemTextW(hDlg, IDC_STATUS, L"正在取消扫描…");
    EnableWindow(GetDlgItem(hDlg, IDC_SCAN_BTN), FALSE);
    EnableWindow(GetDlgItem(hDlg, IDC_BROWSE_BTN), FALSE);
    EnableWindow(GetDlgItem(hDlg, IDC_DELETE_BTN), FALSE);
}

std::wstring chooseFolder(HWND owner, const std::wstring& initialFolder) {
    IFileOpenDialog* dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) return {};

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_PICKFOLDERS |
                           FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    }
    dialog->SetTitle(L"选择需要扫描的文件夹");

    if (!initialFolder.empty()) {
        IShellItem* initialItem = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(
                initialFolder.c_str(), nullptr, IID_PPV_ARGS(&initialItem)))) {
            dialog->SetFolder(initialItem);
            initialItem->Release();
        }
    }

    std::wstring folder;
    hr = dialog->Show(owner);
    if (SUCCEEDED(hr)) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                folder = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }

    dialog->Release();
    return folder;
}

void startScan(HWND hDlg, DlgData& d, const std::wstring& folder) {
    if (d.busy() || folder.empty()) return;

    if (d.worker.joinable()) d.worker.join();

    selectPreview(hDlg, d, -1);
    std::error_code pathError;
    const auto absolute = std::filesystem::absolute(folder, pathError);
    d.folder = pathError ? folder : absolute.lexically_normal().wstring();
    d.results.reset();
    d.percent = -1;
    d.cancelled.store(false);
    d.progressPending.store(false);
    d.current = 0;
    d.total = 0;
    d.started = std::chrono::steady_clock::now();
    d.scanReady.store(false);
    d.pendingScan.reset();
    d.scanning = true;
    d.scanError.clear();
    SetDlgItemTextW(hDlg, IDC_SEARCH_EDIT, L"");
    SetDlgItemTextW(hDlg, IDC_SORT_BTN, L"排序");
    SetDlgItemTextW(hDlg, IDC_HINT, L"");

    SetDlgItemTextW(hDlg, IDC_FOLDER_PATH, d.folder.c_str());
    SetDlgItemTextW(hDlg, IDC_STATUS, optionSummary(d.options).c_str());
    SetDlgItemTextW(hDlg, IDC_FILES_VALUE, L"0");
    for (int id : {IDC_GROUPS_VALUE, IDC_DUP_VALUE, IDC_SPACE_VALUE})
        SetDlgItemTextW(hDlg, id, L"—");
    setProgressMarquee(hDlg, true);
    SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETRANGE32, 0, 1000);
    SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETPOS, 0, 0);
    ListView_SetItemCount(GetDlgItem(hDlg, IDC_LIST), 0);
    updateScanControls(hDlg, &d);
    if (GetActiveWindow() == hDlg) SetFocus(GetDlgItem(hDlg, IDC_SCAN_BTN));

    // 扫描完成消息投递失败时仍可接收结果，不需要在窗口空闲时常驻定时器。
    if (!SetTimer(hDlg, SCAN_TIMER, 250, nullptr)) {
        d.scanError = L"无法启动扫描定时器，请稍后重试";
        d.scanReady.store(true);
        handleScanDone(hDlg, &d);
        return;
    }
    try {
        d.worker = std::thread(scanThread, hDlg, &d, d.folder, d.options);
    } catch (...) {
        d.scanError = L"无法启动扫描，请稍后重试";
        d.scanReady.store(true);
        handleScanDone(hDlg, &d);
    }
}

INT_PTR handleScanProgress(HWND hDlg, DlgData* d) {
    if (!d || !d->scanning) return TRUE;
    int current, total;
    std::wstring file;
    {
        std::lock_guard<std::mutex> lock(d->progressMutex);
        current = d->current;
        total = d->total;
        file = d->currentFile;
        d->progressPending.store(false);
    }
    if (d->cancelled.load()) return TRUE;
    if (total == 0) {
        SetDlgItemTextW(hDlg, IDC_STATUS, (L"已找到 " + std::to_wstring(current) + L" 个候选文件  ·  " + file).c_str());
        return TRUE;
    }
    if (d->percent < 0) setProgressMarquee(hDlg, false);
    const int position = static_cast<int>(1000LL * current / total);
    if (d->percent != position / 10) {
        d->percent = position / 10;
        InvalidateRect(hDlg, nullptr, FALSE);
    }
    SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETPOS, position, 0);
    SetDlgItemTextW(hDlg, IDC_FILES_VALUE, std::to_wstring(current).c_str());
    SetDlgItemTextW(hDlg, IDC_STATUS,
        (L"正在比对 " + std::to_wstring(current) + L" / " + std::to_wstring(total) + L" · " + file).c_str());
    return TRUE;
}

INT_PTR handleScanDone(HWND hDlg, DlgData* d) {
    if (!d || !d->scanning || !d->scanReady.exchange(false)) return TRUE;
    KillTimer(hDlg, SCAN_TIMER);
    if (d->worker.joinable()) d->worker.join();
    auto completed = std::move(d->pendingScan);
    d->pendingScan.reset();
    d->scanning = false;
    setProgressMarquee(hDlg, false);
    if (d->closeAfterWork) {
        requestClose(hDlg, d);
        return TRUE;
    }

    if (completed && !d->cancelled.load()) {
        d->results.reset(std::move(*completed));
        const auto& scan = d->results.scan();
        refreshRows(hDlg, *d, true);

        wchar_t buf[256];
        const double seconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - d->started).count();
        swprintf_s(buf, L"扫描完成  ·  %.2f 秒", seconds);
        std::wstring status = buf;
        if (scan.unreadable) status += L"  ·  " + std::to_wstring(scan.unreadable) + L" 个文件未能读取";
        status += L"  ·  " + optionSummary(d->options);
        SetDlgItemTextW(hDlg, IDC_STATUS, status.c_str());
        setSummary(hDlg, scan);
        SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETPOS, 1000, 0);
    } else {
        setSummary(hDlg, d->results.scan());
        SetDlgItemTextW(hDlg, IDC_STATUS,
                        d->cancelled.load()
                            ? L"扫描已取消"
                            : d->scanError.c_str());
        SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETPOS, 0, 0);
    }
    updateScanControls(hDlg, d);
    if (GetActiveWindow() == hDlg)
        SetFocus(GetDlgItem(hDlg, d->hasGroups() ? IDC_LIST : IDC_BROWSE_BTN));
    return TRUE;
}
