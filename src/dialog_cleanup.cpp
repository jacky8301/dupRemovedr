#include "dialog.h"
#include <algorithm>
#include <stdexcept>

static void cleanupThread(DlgData* d, std::vector<CleanupTarget> targets) {
    const HRESULT comHr = CoInitializeEx(nullptr,
        COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool failed = FAILED(comHr);
    try {
        if (!failed) for (const auto& target : targets) {
            // 只在处理当前项时复制路径。发布结果后不再访问该副本，界面可以安全更新暂存路径。
            const auto task = target.snapshot();
            {
                std::unique_lock<std::mutex> lock(d->cleanup.mutex);
                d->cleanup.spaceAvailable.wait(lock, [d] {
                    return d->cancelled.load() || d->cleanup.outcomes.size() < CleanupProgress::batchLimit;
                });
                if (d->cancelled.load()) break;
                d->cleanup.file = task.path;
                d->cleanup.fileChanged = true;
            }
            std::wstring recoveryPath;
            bool recycled = false;
            try { recycled = recycleVerifiedDuplicate(task, d->cancelled, &recoveryPath, d->cleanupOperations); }
            catch (...) { failed = true; }
            if (!recycled && d->cancelled.load() && recoveryPath.empty()) break;
            std::lock_guard<std::mutex> lock(d->cleanup.mutex);
            d->cleanup.outcomes.push_back({task.row, recycled, std::move(recoveryPath)});
            if (failed) break;
        }
    } catch (...) {
        failed = true;
    }
    if (SUCCEEDED(comHr)) CoUninitialize();
    std::lock_guard<std::mutex> lock(d->cleanup.mutex);
    d->cleanup.failed = failed;
    d->cleanup.finished = true;
}

void cancelCleanup(HWND hDlg, DlgData& d) {
    if (!d.cleaning || d.cancelled.load()) return;
    d.cancelWorker();
    SetDlgItemTextW(hDlg, IDC_STATUS, L"正在停止清理，等待当前文件处理完成…");
    EnableWindow(GetDlgItem(hDlg, IDC_DELETE_BTN), FALSE);
}

void refreshCleanup(HWND hDlg, DlgData& d) {
    if (!d.cleaning) return;
    // 交换预先分配的缓冲区，解锁后再更新界面，避免逐项复制暂存路径。
    auto& batch = d.cleanup.batch;
    bool finished, failed;
    std::wstring file;
    {
        std::lock_guard<std::mutex> lock(d.cleanup.mutex);
        if (d.cleanup.outcomes.empty() && !d.cleanup.fileChanged && !d.cleanup.finished) return;
        batch.swap(d.cleanup.outcomes);
        finished = d.cleanup.finished;
        failed = d.cleanup.failed;
        file = d.cleanup.file;
        d.cleanup.fileChanged = false;
    }
    if (!batch.empty()) d.cleanup.spaceAvailable.notify_one();
    bool refreshSelection = false;
    for (auto& outcome : batch) {
        const int id = static_cast<int>(outcome.row);
        d.results.record(id, outcome.recycled, outcome.recoveryPath);
        if (outcome.recycled) {
            ++d.cleanupSucceeded;
        } else {
            ++d.cleanupFailed;
            if (!outcome.recoveryPath.empty())
                d.cleanupRecoveryPath = std::move(outcome.recoveryPath);
        }
        if (id == d.previewId) refreshSelection = true;
    }
    if (!batch.empty()) {
        d.cleanupApplied += batch.size();
        batch.clear();
        if (refreshSelection) selectPreview(hDlg, d, d.results.rowOf(d.previewId));
        setSummary(hDlg, d.results.scan());
        updateSelection(hDlg, d);
    }
    const int position = d.cleanupTotal ? static_cast<int>(1000ULL * d.cleanupApplied / d.cleanupTotal) : 0;
    SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETPOS, position, 0);
    const std::wstring counts = std::to_wstring(d.cleanupApplied) + L" / " + std::to_wstring(d.cleanupTotal) +
        L" · 已回收 " + std::to_wstring(d.cleanupSucceeded) + L" · 失败 " + std::to_wstring(d.cleanupFailed);
    if (!finished) {
        SetDlgItemTextW(hDlg, IDC_STATUS, ((d.cancelled.load()
            ? L"正在停止，等待当前文件完成 · " : L"正在清理 ") + counts + L" · " + file).c_str());
        return;
    }
    KillTimer(hDlg, CLEANUP_TIMER);
    if (d.worker.joinable()) d.worker.join();
    d.cleaning = false;
    if (d.results.order() == GroupOrder::Space || d.results.order() == GroupOrder::Copies) {
        d.results.sortBy(d.results.order(), d.results.reversed());
        refreshRows(hDlg, d);
    }
    const wchar_t* status = failed ? L"清理中断 · " :
        d.cleanupApplied < d.cleanupTotal ? L"清理已停止 · " : L"清理完成 · ";
    SetDlgItemTextW(hDlg, IDC_STATUS, (status + counts + (d.cleanupRecoveryPath.empty()
        ? L"" : L" · 未覆盖原位置的新文件，副本保存在：" + d.cleanupRecoveryPath)).c_str());
    updateScanControls(hDlg, &d);
    if (d.closeAfterWork) requestClose(hDlg, &d);
}

void startCleanup(HWND hDlg, DlgData& d) {
    if (d.busy() || d.results.selection().count == 0) return;
    if (d.worker.joinable()) d.worker.join();
    try {
        auto targets = d.results.cleanupTargets();
        if (targets.empty()) return;
        const size_t capacity = (std::min)(targets.size(), CleanupProgress::batchLimit);
        d.cleanup.outcomes.clear();
        d.cleanup.outcomes.reserve(capacity);
        d.cleanup.batch.clear();
        d.cleanup.batch.reserve(capacity);
        d.cleanup.file.clear();
        d.cleanup.fileChanged = false;
        d.cleanup.finished = false;
        d.cleanup.failed = false;
        d.cleanupTotal = targets.size();
        d.cleanupApplied = d.cleanupSucceeded = d.cleanupFailed = 0;
        d.cleanupRecoveryPath.clear();
        d.cancelled.store(false);
        d.cleaning = true;
        setProgressMarquee(hDlg, false);
        SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETRANGE32, 0, 1000);
        SendDlgItemMessageW(hDlg, IDC_PROGRESS, PBM_SETPOS, 0, 0);
        SetDlgItemTextW(hDlg, IDC_STATUS,
            (L"正在清理 0 / " + std::to_wstring(d.cleanupTotal) + L" · 正在准备回收文件…").c_str());
        updateScanControls(hDlg, &d);
        if (!SetTimer(hDlg, CLEANUP_TIMER, 80, nullptr))
            throw std::runtime_error("cleanup timer");
        d.worker = std::thread(cleanupThread, &d, std::move(targets));
    } catch (...) {
        KillTimer(hDlg, CLEANUP_TIMER);
        d.cleaning = false;
        SetDlgItemTextW(hDlg, IDC_STATUS, L"无法启动清理，请稍后重试");
        updateScanControls(hDlg, &d);
    }
}
