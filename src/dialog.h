#pragma once

#include "resource.h"
#include "dialog_style.h"
#include "result_list.h"
#include "image_preview.h"
#include <commctrl.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// 扫描线程通过消息发布进度和结果，清理与预览通过定时器刷新。
inline constexpr UINT WM_SCAN_PROGRESS = WM_APP;
inline constexpr UINT WM_SCAN_DONE = WM_APP + 2;
inline constexpr UINT WM_CHECK_SELECTION = WM_APP + 3;
inline constexpr UINT_PTR CLEANUP_TIMER = 1;
inline constexpr UINT_PTR PREVIEW_TIMER = 2;
inline constexpr UINT_PTR COPY_TIMER = 3;
inline constexpr UINT_PTR SCAN_TIMER = 4;

struct CleanupOutcome {
    size_t row;
    bool recycled;
    std::wstring recoveryPath;
};

// 工作线程只发布结果，由界面线程分批更新控件和扫描统计。
struct CleanupProgress {
    static constexpr size_t batchLimit = 512;
    std::mutex mutex;
    std::condition_variable spaceAvailable;
    std::vector<CleanupOutcome> outcomes;
    std::vector<CleanupOutcome> batch;  // 仅由界面线程消费，和工作线程的待处理队列交换
    std::wstring file;
    bool fileChanged = false;
    bool finished = false;
    bool failed = false;
};

// 对话框及后台任务的共享状态。
struct DlgData {
    std::wstring    folder;
    ScanOptions     options;
    ResultList      results;
    std::thread     worker;
    bool            changingRows = false;
    bool            dragging = false;
    IDropTarget*    dropTarget = nullptr;
    bool            copied = false;
    HWND            tooltip = nullptr;
    std::wstring    tipText;
    int             percent = -1;
    bool            scanning  = false;
    // 结果由窗口持有，线程结束后再接收，避免将动态分配的指针放入消息队列。
    std::optional<ScanResult> pendingScan;
    std::atomic_bool scanReady = false;
    std::wstring    scanError;
    bool            cleaning = false;
    CleanupProgress cleanup;
    CleanupOperations cleanupOperations;
    size_t          cleanupTotal = 0;
    size_t          cleanupApplied = 0;
    size_t          cleanupSucceeded = 0;
    size_t          cleanupFailed = 0;
    std::wstring    cleanupRecoveryPath;
    std::atomic_bool cancelled = false;
    std::mutex      progressMutex;
    std::wstring    currentFile;
    int             current = 0;
    int             total = 0;
    std::atomic_bool progressPending = false;
    std::chrono::steady_clock::time_point started;
    HFONT           bodyFont = nullptr;
    HFONT           titleFont = nullptr;
    HFONT           numberFont = nullptr;
    HFONT           headingFont = nullptr;
    HFONT           heroFont = nullptr;
    HFONT           captionFont = nullptr;
    HFONT           iconFont = nullptr;
    HFONT           smallIconFont = nullptr;
    HFONT           largeIconFont = nullptr;
    HBRUSH          background = CreateSolidBrush(ui::canvas);
    HBRUSH          card = CreateSolidBrush(ui::surface);
    bool            closeAfterWork = false;
    ImagePreview    previewLoader;
    PreviewImage    preview;
    uint64_t        previewRequest = 0;
    int             previewId = -1;
    std::wstring    previewPath;
    HIMAGELIST      rowHeightImages = nullptr;
    ULONG_PTR       graphicsToken = 0;

    bool busy() const { return scanning || cleaning || closeAfterWork; }
    bool hasGroups() const { return !results.scan().groups.empty(); }

    void cancelWorker() {
        // 与清理队列的等待条件使用同一把锁，确保关闭窗口时不会丢失唤醒。
        {
            std::lock_guard<std::mutex> lock(cleanup.mutex);
            cancelled.store(true);
        }
        cleanup.spaceAvailable.notify_one();
    }

    ~DlgData() {
        DeleteObject(bodyFont);
        DeleteObject(titleFont);
        DeleteObject(numberFont);
        DeleteObject(headingFont);
        DeleteObject(heroFont);
        DeleteObject(captionFont);
        DeleteObject(iconFont);
        DeleteObject(smallIconFont);
        DeleteObject(largeIconFont);
        DeleteObject(background);
        DeleteObject(card);
        if (rowHeightImages) ImageList_Destroy(rowHeightImages);
    }
};

// 界面模块的内部协作接口，状态仍由对话框统一持有。
int scaled(HWND window, int value);
HFONT makeUiFont(HWND window, int size, int weight, const wchar_t* face = L"Microsoft YaHei UI");
inline constexpr int popupTitleBarHeight = 48;
int mainTitleBarHeight(int height);
void initTitleBar(HWND window);
void paintWindowFrame(HWND window, HDC dc, HFONT titleFont);
std::wstring fmtSize(uint64_t bytes);
void updateFonts(HWND hDlg, DlgData& d);
void initButtonFeedback(HWND hDlg);
bool isButtonHot(HWND button);
void initInput(HWND hDlg, DlgData& d);
void releaseInput(HWND hDlg, DlgData& d);
void processDrop(HWND hDlg, DlgData& d, HDROP drop);
bool showControlTip(DlgData& d, NMHDR* message);
void layoutDialog(HWND hDlg);
void layoutPreview(HWND hDlg, bool selected);
void paintDialog(HWND hDlg, DlgData& d, HDC printDC = nullptr);
void drawButton(const DRAWITEMSTRUCT& item, DlgData& d);
INT_PTR handleDialogAppearance(HWND hDlg, DlgData* d, UINT msg, WPARAM wp, LPARAM lp);
void setSummary(HWND hDlg, const ScanResult& result);
void setProgressMarquee(HWND hDlg, bool enabled);
void drawPreview(const DRAWITEMSTRUCT& item, DlgData& d);
void selectPreview(HWND hDlg, DlgData& d, int row);
void refreshPreview(HWND hDlg, DlgData& d);
std::wstring previewDetails(const DlgData& d, bool dimensions);
void fitPreviewDetails(HWND hDlg, const DlgData& d);
void updatePreviewControls(HWND hDlg, DlgData& d);
void revealSelectedFile(HWND hDlg, DlgData& d);
void copySelectedPath(HWND hDlg, DlgData& d);
void initListView(HWND hList);
void refreshRows(HWND hDlg, DlgData& d, bool selectFirst = false);
void orderResults(HWND hDlg, DlgData& d, GroupOrder order, bool reverse);
void focusRow(HWND list, int row);
void showFileMenu(HWND hDlg, DlgData& d, POINT point);
INT_PTR handleListNotification(HWND hDlg, DlgData* d, LPARAM lp);
void updateContextMenuState(HWND hDlg, bool busy);
void updateScanControls(HWND hDlg, DlgData* d);
void updateSelection(HWND hDlg, DlgData& d);
void updateOptionLabels(HWND hDlg, const ScanOptions& options);
std::wstring optionSummary(const ScanOptions& options);
void cancelScan(HWND hDlg, DlgData& d);
std::wstring chooseFolder(HWND owner, const std::wstring& initialFolder);
void startScan(HWND hDlg, DlgData& d, const std::wstring& folder);
INT_PTR handleScanProgress(HWND hDlg, DlgData* d);
INT_PTR handleScanDone(HWND hDlg, DlgData* d);
void cancelCleanup(HWND hDlg, DlgData& d);
void refreshCleanup(HWND hDlg, DlgData& d);
void startCleanup(HWND hDlg, DlgData& d);
void requestClose(HWND hDlg, DlgData* d);
INT_PTR handleDialogCommand(HWND hDlg, DlgData* d, WPARAM wp);
INT_PTR CALLBACK DlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp);
