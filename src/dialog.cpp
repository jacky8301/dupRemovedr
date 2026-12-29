#include "dialog.h"
#include <algorithm>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <gdiplus.h>

#pragma comment(lib, "comctl32.lib")

// 为应用程序和使用对话框的测试启用系统视觉样式。
#pragma comment(linker, "\"/manifestdependency:type='win32' \
    name='Microsoft.Windows.Common-Controls' version='6.0.0.0' \
    processorArchitecture='*' publicKeyToken='6595b64144ccf1df' \
    language='*'\"")

void requestClose(HWND hDlg, DlgData* d) {
    if (d) {
        d->closeAfterWork = true;
        d->previewLoader.stop();
    }
    if (d && d->cleaning) {
        cancelCleanup(hDlg, *d);
        EnableWindow(GetDlgItem(hDlg, IDC_CLOSE_BTN), FALSE);
        return;
    }
    if (d && d->scanning) {
        cancelScan(hDlg, *d);
        EnableWindow(GetDlgItem(hDlg, IDC_CLOSE_BTN), FALSE);
        return;
    }
    if (d && !d->previewLoader.stopped()) {
        SetDlgItemTextW(hDlg, IDC_STATUS, L"正在结束图片预览…");
        EnableWindow(GetDlgItem(hDlg, IDC_CLOSE_BTN), FALSE);
        // 仅在等待解码退出时轮询。若定时器无法启动，析构函数仍会等待线程结束。
        if (SetTimer(hDlg, PREVIEW_TIMER, 80, nullptr)) return;
    }
    EndDialog(hDlg, 0);
}

static INT_PTR initializeDialog(HWND hDlg) {
    auto* d = new DlgData();
    SetWindowLongPtrW(hDlg, GWLP_USERDATA, (LONG_PTR)d);
    Gdiplus::GdiplusStartupInput graphics;
    Gdiplus::GdiplusStartup(&d->graphicsToken, &graphics, nullptr);
    BufferedPaintInit();

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    HICON hIconBig = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
    HICON hIconSmall = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    if (hIconBig)
        SendMessageW(hDlg, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIconBig));
    if (hIconSmall)
        SendMessageW(hDlg, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIconSmall));

    initTitleBar(hDlg);
    HWND hList = GetDlgItem(hDlg, IDC_LIST);
    initListView(hList);
    SendDlgItemMessageW(hDlg, IDC_SEARCH_EDIT, EM_SETCUEBANNER, TRUE,
        reinterpret_cast<LPARAM>(L"搜索文件名"));
    initInput(hDlg, *d);
    initButtonFeedback(hDlg);
    updateFonts(hDlg, *d);
    selectPreview(hDlg, *d, -1);
    SetWindowTheme(GetDlgItem(hDlg, IDC_PROGRESS), L"", L"");
    SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETBARCOLOR, 0, ui::accent);
    SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETBKCOLOR, 0, ui::canvas);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(hDlg, MONITOR_DEFAULTTONEAREST), &monitor))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &monitor.rcWork, 0);
    const auto& work = monitor.rcWork;
    const int width = (std::min)(scaled(hDlg, 1160), int(work.right - work.left));
    const int height = (std::min)(scaled(hDlg, 830), int(work.bottom - work.top));
    SetWindowPos(hDlg, nullptr,
        work.left + (work.right - work.left - width) / 2,
        work.top + (work.bottom - work.top - height) / 2,
        width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    layoutDialog(hDlg);
    setProgressMarquee(hDlg, false);

    // 从命令行读取初始扫描目录。
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        d->folder = argv[1];
        if (d->folder.size() >= 2 &&
            d->folder.front() == L'"' && d->folder.back() == L'"')
            d->folder = d->folder.substr(1, d->folder.size() - 2);
    }
    LocalFree(argv);

    if (d->folder.empty()) updateScanControls(hDlg, d);
    else startScan(hDlg, *d, d->folder);
    return TRUE;
}

INT_PTR CALLBACK DlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* d = reinterpret_cast<DlgData*>(
        GetWindowLongPtrW(hDlg, GWLP_USERDATA));

    switch (msg) {

    case WM_INITDIALOG:
        return initializeDialog(hDlg);

    case WM_SCAN_PROGRESS:
        return handleScanProgress(hDlg, d);

    case WM_SCAN_DONE:
        return handleScanDone(hDlg, d);

    case WM_CHECK_SELECTION:
        if (d && d->previewId >= 0 && ListView_GetNextItem(GetDlgItem(hDlg, IDC_LIST), -1, LVNI_SELECTED) < 0)
            selectPreview(hDlg, *d, -1);
        return TRUE;

    case WM_TIMER:
        if (wp == COPY_TIMER && d) {
            KillTimer(hDlg, COPY_TIMER);
            d->copied = false;
            SetDlgItemTextW(hDlg, IDC_COPY_BTN, L"复制路径");
            return TRUE;
        }
        if (wp == CLEANUP_TIMER && d) { refreshCleanup(hDlg, *d); return TRUE; }
        if (wp == SCAN_TIMER && d) return handleScanDone(hDlg, d);
        if (wp == PREVIEW_TIMER && d) {
            if (!d->closeAfterWork) refreshPreview(hDlg, *d);
            else if (!d->scanning && !d->cleaning) requestClose(hDlg, d);
            return TRUE;
        }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE)
            updateContextMenuState(hDlg, d && (d->scanning || d->cleaning));
        return FALSE;

    case WM_COMMAND:
        return handleDialogCommand(hDlg, d, wp);

    case WM_NOTIFY:
        if (d && showControlTip(*d, reinterpret_cast<NMHDR*>(lp))) return TRUE;
        return handleListNotification(hDlg, d, lp);

    case WM_DROPFILES:
        if (d) processDrop(hDlg, *d, reinterpret_cast<HDROP>(wp));
        DragFinish(reinterpret_cast<HDROP>(wp));
        return TRUE;

    case WM_CONTEXTMENU:
        if (d && reinterpret_cast<HWND>(wp) == GetDlgItem(hDlg, IDC_LIST)) {
            showFileMenu(hDlg, *d, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return TRUE;
        }
        return FALSE;

    case WM_CLOSE:
        requestClose(hDlg, d);
        return TRUE;

    case WM_DESTROY:
        if (!d) return TRUE;
        KillTimer(hDlg, SCAN_TIMER);
        KillTimer(hDlg, PREVIEW_TIMER);
        KillTimer(hDlg, COPY_TIMER);
        KillTimer(hDlg, CLEANUP_TIMER);
        releaseInput(hDlg, *d);
        d->cancelWorker();
        if (d->worker.joinable()) d->worker.join();
        if (d->graphicsToken) Gdiplus::GdiplusShutdown(d->graphicsToken);
        BufferedPaintUnInit();
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, 0);
        delete d;
        return TRUE;
    }
    return handleDialogAppearance(hDlg, d, msg, wp, lp);
}
