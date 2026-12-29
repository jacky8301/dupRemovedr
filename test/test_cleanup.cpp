#include "test_support.h"
// 用可控的回收站替身验证清理线程，避免测试触碰用户文件。
#include <windows.h>
#include <shellapi.h>
#include <atomic>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include <string>
#include <filesystem>
#include <fstream>
#include "../src/md5.h"

static std::filesystem::path fixtureRoot;
static void writeFixture(const std::filesystem::path& path, const char* content) {
    std::ofstream(path, std::ios::binary) << content;
}

static DWORD uiThread;
static std::atomic_bool recycledOnUi{false};
static std::atomic_int calls{0};
static HANDLE recycleGate;
static DWORD delayMs = 0;
static bool failSome = false;
static bool throwError = false;
static std::vector<std::wstring> recycledPaths;
static bool checkProtection = false;
static bool protectedDuringRecycle = false;

static int WINAPI fakeShellOperation(LPSHFILEOPSTRUCTW operation) {
    if (GetCurrentThreadId() == uiThread) recycledOnUi.store(true);
    ++calls;
    if (checkProtection) {
        const auto kept = fixtureRoot / L"kept.bin";
        HANDLE changeKept = CreateFileW(kept.c_str(), GENERIC_WRITE | DELETE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        HANDLE changeCopy = CreateFileW(operation->pFrom, GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        protectedDuringRecycle = changeKept == INVALID_HANDLE_VALUE && changeCopy == INVALID_HANDLE_VALUE;
        if (changeKept != INVALID_HANDLE_VALUE) CloseHandle(changeKept);
        if (changeCopy != INVALID_HANDLE_VALUE) CloseHandle(changeCopy);
    }
    WaitForSingleObject(recycleGate, 5000);
    if (delayMs) Sleep(delayMs);
    if (throwError) throw std::runtime_error("模拟回收站异常");
    recycledPaths.push_back(operation->pFrom);
    operation->fAnyOperationsAborted = FALSE;
    if (failSome && recycledPaths.size() % 3 == 0) return 1;
    // 替身将暂存样本放回原位置，保持批量界面测试重复使用同一份样本的约定。
    const auto original = fixtureRoot / std::filesystem::path(operation->pFrom).filename();
    if (std::filesystem::path(operation->pFrom) != original &&
        !MoveFileExW(operation->pFrom, original.c_str(), 0)) return 1;
    return 0;
}

#include "../src/dialog.h"
#include <algorithm>
#include <chrono>

static std::wstring label(HWND window, int id) {
    wchar_t buffer[512]{};
    GetDlgItemTextW(window, id, buffer, static_cast<int>(std::size(buffer)));
    return buffer;
}

static void seed(HWND window, DlgData& state, int count) {
    state.cleanupOperations.shellOperation = fakeShellOperation;
    state.folder = L"测试目录";
    selectPreview(window, state, -1);
    ScanResult scan;
    const auto kept = fixtureRoot / L"kept.bin";
    const auto duplicate = fixtureRoot / L"duplicate.bin";
    writeFixture(kept, "0123456789");
    writeFixture(duplicate, "0123456789");
    DuplicateGroup group{MD5::hashFile(kept.wstring()), {kept.wstring()}, 10};
    // 多行复用同一测试副本，回收站替身不删除文件，用于验证大批量界面更新。
    for (int i = 0; i < count; ++i)
        group.files.push_back(duplicate.wstring());
    scan.groups.push_back(std::move(group));
    scan.totalFiles = count + 1;
    scan.totalDup = count;
    scan.wastedBytes = count * 10ULL;
    state.results.reset(std::move(scan));
    refreshRows(window, state);
    updateScanControls(window, &state);
    calls.store(0);
    recycledPaths.clear();
}

static bool finish(DlgData& state) {
    // 大批量测试包含逐个文件暂存和恢复的磁盘操作，给较慢的测试盘留出余量。
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::seconds(state.cleanupTotal >= 1000 ? 45 : 10);
    while (state.cleaning && std::chrono::steady_clock::now() < deadline) {
        pumpMessages();
        Sleep(1);
    }
    return !state.cleaning;
}

static std::wstring itemLabel(HWND list, int row) {
    wchar_t buffer[80]{};
    LVITEMW item{};
    item.iItem = row;
    item.iSubItem = 1;
    item.mask = LVIF_TEXT;
    item.pszText = buffer;
    item.cchTextMax = static_cast<int>(std::size(buffer));
    return ListView_GetItem(list, &item) ? item.pszText : L"";
}

static bool searchScenario(HWND window, DlgData& state) {
    bool ok = true;
    HWND list = GetDlgItem(window, IDC_LIST);
    state.folder = L"D:\\";
    ScanResult scan;
    scan.groups = {
        {"a", {L"D:\\照片\\original.jpg", L"D:\\副本\\假期.JPG"}, 10},
        {"b", {L"D:\\假期\\Report.TXT", L"D:\\副本\\说明.txt"}, 20},
        {"c", {L"D:\\照片\\Third.jpg", L"D:\\副本\\third-copy.jpg"}, 30}
    };
    scan.totalFiles = 6;
    scan.totalDup = 3;
    scan.wastedBytes = 60;
    state.results.reset(std::move(scan));
    refreshRows(window, state);
    updateScanControls(window, &state);
    focusRow(list, 2);
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"report");
    ok &= expect(ListView_GetItemCount(list) == 2 && state.results.idAt(0) == 2 &&
        state.previewId == 2 && state.previewPath == L"D:\\假期\\Report.TXT",
        "忽略文件名大小写并保持重排行后的预览");
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"假期");
    ok &= expect(ListView_GetItemCount(list) == 2 && state.results.idAt(0) == 0 &&
        state.results.idAt(1) == 1 && state.previewId == -1 &&
        !IsWindowEnabled(GetDlgItem(window, IDC_REVEAL_BTN)),
        "中文文件名命中整组，忽略同名目录并重置已隐藏的预览");
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L".jpg");
    ok &= expect(ListView_GetItemCount(list) == 4 && state.results.idAt(2) == 4 &&
        label(window, IDC_HINT).find(L"2 / 3") != std::wstring::npos,
        "按扩展名搜索只显示两组完整的文件，不插入空行");
    focusRow(list, 2);
    ok &= expect(state.previewPath == L"D:\\照片\\Third.jpg", "筛选后的选择正确映射到原分组");
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"not-present");
    ok &= expect(ListView_GetItemCount(list) == 0 && state.previewId == -1 &&
        label(window, IDC_HINT).find(L"0 / 3") != std::wstring::npos &&
        state.results.scan().totalDup == 3 && state.results.scan().wastedBytes == 60,
        "无结果时清空视图并保留扫描统计");
    SendMessageW(window, WM_COMMAND, IDC_SEARCH_CLEAR, 0);
    ok &= expect(ListView_GetItemCount(list) == 6 && state.results.query().empty() &&
        !IsWindowEnabled(GetDlgItem(window, IDC_SEARCH_CLEAR)), "清空搜索恢复所有分组");

    seed(window, state, 3);
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"not-present");
    startCleanup(window, state);
    ok &= expect(!state.cleaning && !IsWindowEnabled(GetDlgItem(window, IDC_DELETE_BTN)) &&
        calls == 0 && state.results.scan().totalDup == 3,
        "搜索无匹配时直接启动清理也不会处理任何隐藏副本");
    SendMessageW(window, WM_COMMAND, IDC_SEARCH_CLEAR, 0);
    startCleanup(window, state);
    ok &= expect(!IsWindowEnabled(GetDlgItem(window, IDC_SEARCH_EDIT)) && finish(state) &&
        calls == 3 && state.results.scan().totalDup == 0, "清理期间锁定筛选条件，按当前选择提交回收");
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"not-present");
    SendMessageW(window, WM_COMMAND, IDC_SEARCH_CLEAR, 0);
    focusRow(list, 1);
    ok &= expect(state.results.removed(1) && itemLabel(list, 1) == L"已回收" &&
        state.preview.message.find(L"回收站") != std::wstring::npos &&
        !IsWindowEnabled(GetDlgItem(window, IDC_REVEAL_BTN)),
        "清除搜索仍保留回收状态，禁止定位和预览已回收文件");
    return ok;
}

static bool testSelectiveCleanup(HWND window, DlgData& state) {
    seed(window, state, 1);
    const auto kept = fixtureRoot / L"kept.bin", copy = fixtureRoot / L"duplicate.bin";
    const auto skipped = fixtureRoot / L"skipped.bin", original = fixtureRoot / L"other.bin";
    const auto hidden = fixtureRoot / L"hidden.bin";
    writeFixture(skipped, "0123456789");
    writeFixture(original, "hidden");
    writeFixture(hidden, "hidden");
    ScanResult scan;
    scan.groups = {{MD5::hashFile(kept.wstring()), {kept.wstring(), copy.wstring(), skipped.wstring()}, 10},
                   {MD5::hashFile(hidden.wstring()), {original.wstring(), hidden.wstring()}, 6}};
    scan.totalFiles = 5;
    scan.totalDup = 3;
    scan.wastedBytes = 26;
    state.results.reset(std::move(scan));
    refreshRows(window, state);
    HWND list = GetDlgItem(window, IDC_LIST);
    focusRow(list, 1);
    SendMessageW(window, WM_COMMAND, IDC_KEEP_BTN, 0);
    focusRow(list, 2);
    SendMessageW(window, WM_COMMAND, IDC_TOGGLE_FILE, 0);
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"duplicate");
    bool ok = expect(state.results.selection().count == 1 && state.results.selection().bytes == 10 &&
        label(window, IDC_CLEANUP_HINT).find(L"当前显示") != std::wstring::npos,
        "清理提示按可见且已勾选的副本计算");
    startCleanup(window, state);
    SendMessageW(window, WM_COMMAND, IDC_CHECK_ALL, 0);
    SendMessageW(window, WM_COMMAND, IDC_KEEP_BTN, 0);
    ok &= expect(finish(state) && calls == 1 && state.results.removed(0) &&
        std::filesystem::path(recycledPaths.front()).filename() == kept.filename() &&
        state.results.kept(1) && !state.results.removed(2) && !state.results.removed(4),
        "只回收原保留文件，新保留文件、跳过的副本和隐藏组不受影响");
    SendMessageW(window, WM_COMMAND, IDC_SEARCH_CLEAR, 0);
    ok &= expect(state.results.scan().totalDup == 2 && state.results.scan().wastedBytes == 16 &&
                 state.results.selection().count == 1 && state.results.selection().bytes == 6 &&
                 state.results.item(4).checked && !state.results.item(2).checked,
                 "恢复完整视图时仍保留未处理副本的勾选状态");
    std::filesystem::remove(skipped);
    std::filesystem::remove(original);
    std::filesystem::remove(hidden);
    return ok;
}

// 用真正的模态对话框验证关闭时先停止后台任务，再销毁窗口。
static INT_PTR CALLBACK closeTestProc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    const INT_PTR handled = DlgProc(window, msg, wp, lp);
    if (msg == WM_INITDIALOG) {
        auto* state = reinterpret_cast<DlgData*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        seed(window, *state, 300);
        startCleanup(window, *state);
        SendDlgItemMessageW(window, IDC_TITLE_CLOSE, BM_CLICK, 0, 0);
    }
    return handled;
}

static bool testPartialFailuresAndRetry(HWND window, DlgData* state) {
    bool ok = true;
    seed(window, *state, 300);
    ListView_SetItemState(GetDlgItem(window, IDC_LIST), 1, LVIS_SELECTED, LVIS_SELECTED);
    delayMs = 2;
    failSome = true;
    startCleanup(window, *state);
    ok &= expect(state->cleaning && label(window, IDC_STATUS).find(L"0 / 300") != std::wstring::npos,
                 "Cleanup starts immediately with a visible total");
    bool sawProgress = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (state->cleaning && std::chrono::steady_clock::now() < deadline) {
        pumpMessages();
        const auto pos = SendDlgItemMessageW(window, IDC_PROGRESS, PBM_GETPOS, 0, 0);
        sawProgress |= state->cleaning && pos > 0 && pos < 1000;
        Sleep(1);
    }
    ok &= expect(!state->cleaning && sawProgress && !recycledOnUi,
                 "UI processes timer progress while recycling runs off the UI thread");
    ok &= expect(state->cleanupSucceeded == 200 && state->cleanupFailed == 100 &&
        state->results.scan().totalDup == 100 && state->results.scan().wastedBytes == 1000 && !state->results.removed(0),
        "Failures stay retryable; retained files and totals are correct");
    ok &= expect(label(window, IDC_STATUS).find(L"失败 100") != std::wstring::npos,
                 "Completion reports failures");
    ok &= expect(state->preview.pixels.empty() && state->preview.message.find(L"回收站") != std::wstring::npos &&
        !IsWindowEnabled(GetDlgItem(window, IDC_REVEAL_BTN)), "Recycling the selected file clears its preview and disables reveal");
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"not-present");
    SendMessageW(window, WM_COMMAND, IDC_SEARCH_CLEAR, 0);
    ok &= expect(itemLabel(GetDlgItem(window, IDC_LIST), 3) == L"清理失败" && !state->results.removed(3),
        "Search round-trip preserves failed cleanup status for retry");
    failSome = false;
    delayMs = 0;
    calls.store(0);
    startCleanup(window, *state);
    ok &= expect(finish(*state) && calls == 100 && state->results.scan().totalDup == 0 && state->results.scan().wastedBytes == 0,
                 "Retry only recycles the previously failed files");
    ok &= expect(!IsWindowEnabled(GetDlgItem(window, IDC_DELETE_BTN)) &&
        SendDlgItemMessageW(window, IDC_PROGRESS, PBM_GETPOS, 0, 0) == 1000,
        "Successful cleanup reaches full progress and disables cleanup");
    return ok;
}

static bool testCancellation(HWND window, DlgData* state) {
    bool ok = true;
    seed(window, *state, 300);
    ResetEvent(recycleGate);
    startCleanup(window, *state);
    const auto started = std::chrono::steady_clock::now();
    while (calls == 0 && std::chrono::steady_clock::now() - started < std::chrono::seconds(2)) {
        pumpMessages();
        Sleep(1);
    }
    SendMessageW(window, WM_COMMAND, IDC_SCAN_BTN, 0);
    ok &= expect(state->cleaning && !state->scanning &&
        !IsWindowEnabled(GetDlgItem(window, IDC_BROWSE_BTN)) &&
        !IsWindowEnabled(GetDlgItem(window, IDC_SCAN_BTN)), "Conflicting actions are blocked during cleanup");
    SendMessageW(window, WM_COMMAND, IDC_DELETE_BTN, 0);
    ok &= expect(state->cancelled && state->cleaning &&
        label(window, IDC_STATUS).find(L"等待当前文件") != std::wstring::npos,
        "Stop responds while an individual recycle operation is blocked");
    SetEvent(recycleGate);
    ok &= expect(finish(*state) && calls == 1 && state->results.scan().totalDup == 299 &&
        label(window, IDC_STATUS).find(L"清理已停止") != std::wstring::npos,
        "Stop preserves the completed result and leaves remaining files untouched");
    return ok;
}

static bool testLargeBatchAndWorkerFailure(HWND window, DlgData* state) {
    bool ok = true;
    seed(window, *state, 5000);
    startCleanup(window, *state);
    ok &= expect(finish(*state) && state->cleanupSucceeded == 5000 && state->results.scan().totalDup == 0,
                 "Large result batches drain without losing outcomes");
    ok &= expect(std::find(recycledPaths.begin(), recycledPaths.end(), (fixtureRoot / L"kept.bin").wstring()) == recycledPaths.end(),
                 "Retained file is never sent to the recycle operation");

    seed(window, *state, 3);
    throwError = true;
    startCleanup(window, *state);
    ok &= expect(finish(*state) && state->results.scan().totalDup == 3 &&
        label(window, IDC_STATUS).find(L"清理中断") != std::wstring::npos &&
        IsWindowEnabled(GetDlgItem(window, IDC_DELETE_BTN)), "Worker exceptions restore the UI and allow retry");
    throwError = false;
    return ok;
}

static bool testFullQueueCancellation(HWND window, DlgData& state) {
    constexpr auto limit = CleanupProgress::batchLimit;
    seed(window, state, static_cast<int>(limit + 1));
    // 模拟界面暂时不取结果。缺失的副本会快速失败，无须调用回收站。
    std::filesystem::remove(fixtureRoot / L"duplicate.bin");
    startCleanup(window, state);
    const auto waitWithoutMessages = [&](bool finished) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            {
                std::lock_guard<std::mutex> lock(state.cleanup.mutex);
                if (state.cleanup.finished == finished && state.cleanup.outcomes.size() == limit) return true;
            }
            Sleep(1);
        }
        return false;
    };
    bool ok = expect(waitWithoutMessages(false), "未消费的清理结果最多积压一个批次");
    cancelCleanup(window, state);
    ok &= expect(waitWithoutMessages(true), "取消能唤醒因队列已满而等待的工作线程");
    ok &= expect(finish(state) && state.cleanupApplied == limit && state.cleanupFailed == limit &&
                 state.cleanup.outcomes.empty() && calls == 0 && state.results.selection().count == limit + 1,
                 "取消后排空已完成结果，失败和未处理副本仍可重试");
    return ok;
}

static bool testFileProtection(HWND window, DlgData* state) {
    bool ok = true;
    seed(window, *state, 1);
    checkProtection = true;
    startCleanup(window, *state);
    ok &= expect(finish(*state) && calls == 1 && protectedDuringRecycle,
                 "Retained file and duplicate content remain protected during recycling");
    checkProtection = false;
    for (const auto* lockedName : {L"kept.bin", L"duplicate.bin"}) {
        seed(window, *state, 1);
        HANDLE locked = CreateFileW((fixtureRoot / lockedName).c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        startCleanup(window, *state);
        ok &= expect(locked != INVALID_HANDLE_VALUE && finish(*state) && calls == 0,
                     "Files open for writing cannot be cleaned up");
        if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
    }

    for (const auto* changed : {L"duplicate.bin", L"kept.bin"}) {
        seed(window, *state, 1);
        writeFixture(fixtureRoot / changed, "9876543210");
        startCleanup(window, *state);
        ok &= expect(finish(*state) && calls == 0 && state->results.scan().totalDup == 1,
                     "Changed copies and changed retained files are never sent to deletion");
    }
    for (const auto* missing : {L"duplicate.bin", L"kept.bin"}) {
        seed(window, *state, 1);
        std::filesystem::remove(fixtureRoot / missing);
        startCleanup(window, *state);
        ok &= expect(finish(*state) && calls == 0 && state->results.scan().totalDup == 1,
                     "Missing copies and missing retained files prevent deletion");
    }
    calls.store(0);
    ok &= expect(!recycleFile(L"relative.bin", state->cleanupOperations) && calls == 0,
                 "Recycle entry rejects relative paths before calling the shell");
    return ok;
}

static bool testScanFailure(HWND window, DlgData* state) {
    bool ok = true;
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"duplicate");
    startScan(window, *state, (fixtureRoot / L"missing-directory").wstring());
    ok &= expect(state->results.query().empty() && label(window, IDC_SEARCH_EDIT).empty() &&
        !IsWindowEnabled(GetDlgItem(window, IDC_SEARCH_EDIT)),
        "Starting another scan clears the query and disables search until results arrive");
    const auto scanDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (state->scanning && std::chrono::steady_clock::now() < scanDeadline) { pumpMessages(); Sleep(1); }
    ok &= expect(!state->scanning && label(window, IDC_STATUS).find(L"扫描失败") != std::wstring::npos &&
        label(window, IDC_STATUS).find(L"missing-directory") != std::wstring::npos &&
        !IsWindowEnabled(GetDlgItem(window, IDC_DELETE_BTN)), "Invalid scan roots show failure and disable cleanup");
    return ok;
}

int main() {
    fixtureRoot = std::filesystem::current_path() /
        (L"cleanup-fixtures-" + std::to_wstring(GetCurrentProcessId()));
    if (!std::filesystem::create_directory(fixtureRoot)) return 2;
    uiThread = GetCurrentThreadId();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    recycleGate = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    HWND window = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_MAIN_DLG), nullptr, DlgProc, 0);
    if (!window || !recycleGate) return 2;
    auto* state = reinterpret_cast<DlgData*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    bool ok = true;
    ok &= searchScenario(window, *state);
    ok &= testSelectiveCleanup(window, *state);

    ok &= testPartialFailuresAndRetry(window, state);
    ok &= testCancellation(window, state);
    ok &= testLargeBatchAndWorkerFailure(window, state);
    ok &= testFullQueueCancellation(window, *state);
    ok &= testFileProtection(window, state);
    ok &= testScanFailure(window, state);
    if (state->worker.joinable()) { state->cancelled.store(true); state->worker.join(); }
    DestroyWindow(window);

    delayMs = 2;
    const auto closeResult = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_MAIN_DLG),
                                           nullptr, closeTestProc, 0);
    ok &= expect(closeResult == 0 && calls <= 1, "Closing cancels cleanup and joins the worker before destruction");
    CloseHandle(recycleGate);
    // 批量测试可能留下未及时移除的空暂存目录。只重试本次样本下的空目录，不递归删除。
    std::filesystem::remove(fixtureRoot / L"kept.bin");
    std::filesystem::remove(fixtureRoot / L"duplicate.bin");
    for (const auto& entry : std::filesystem::directory_iterator(fixtureRoot)) {
        if (entry.path().filename().native().find(L".dupRemover-staging-") == 0)
            RemoveDirectoryW(entry.path().c_str());
    }
    ok &= expect(RemoveDirectoryW(fixtureRoot.c_str()) != FALSE, "测试样本目录已清空");
    CoUninitialize();
    return ok ? 0 : 1;
}
