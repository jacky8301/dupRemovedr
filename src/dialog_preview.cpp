#include "dialog.h"
#include "dialog_popup.h"
#include <algorithm>
#include <filesystem>
#include <shlobj.h>

void drawPreview(const DRAWITEMSTRUCT& item, DlgData& d) {
    const int saved = SaveDC(item.hDC);
    FillRect(item.hDC, &item.rcItem, d.card);
    ui::box(item.hDC, item.rcItem, ui::preview, ui::preview, scaled(item.hwndItem, 9));
    RECT rect = item.rcItem;
    const int padding = scaled(item.hwndItem, rect.right < scaled(item.hwndItem, 120) ? 5 : 12);
    InflateRect(&rect, -padding, -padding);
    if (!d.preview.pixels.empty()) {
        const double ratio = (std::min)(double(rect.right - rect.left) / d.preview.width,
                                       double(rect.bottom - rect.top) / d.preview.height);
        const int width = (std::max)(1, static_cast<int>(d.preview.width * ratio));
        const int height = (std::max)(1, static_cast<int>(d.preview.height * ratio));
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = d.preview.width;
        info.bmiHeader.biHeight = -static_cast<LONG>(d.preview.height);
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(item.hDC, HALFTONE);
        SetBrushOrgEx(item.hDC, 0, 0, nullptr);
        StretchDIBits(item.hDC, rect.left + (rect.right - rect.left - width) / 2,
            rect.top + (rect.bottom - rect.top - height) / 2, width, height,
            0, 0, d.preview.width, d.preview.height, d.preview.pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
    } else {
        const auto px = [&](int n) { return scaled(item.hwndItem, n); };
        const auto style = ui::fileStyle(classifyFile(d.previewPath));
        std::wstring text = d.preview.message;
        if (d.preview.unsupported) {
            auto ext = std::filesystem::path(d.previewPath).extension().wstring();
            if (!ext.empty()) ext.erase(0, 1);
            if (!ext.empty()) CharUpperBuffW(ext.data(), static_cast<DWORD>(ext.size()));
            text = ext.empty() || ext.size() > 12 ? L"无可用预览" : ext + L" 文件";
        }
        if (rect.right - rect.left < px(104)) {
            ui::symbol(item.hDC, rect, d.largeIconFont, style.glyph, style.color);
            RestoreDC(item.hDC, saved);
            return;
        }
        SelectObject(item.hDC, d.bodyFont);
        SetTextColor(item.hDC, ui::muted);
        SetBkMode(item.hDC, TRANSPARENT);
        RECT measured = rect;
        DrawTextW(item.hDC, text.c_str(), -1, &measured, DT_CENTER | DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
        const int space = rect.bottom - rect.top - (measured.bottom - measured.top);
        const int iconHeight = space >= px(78) ? px(76) : space >= px(46) ? px(44) : 0;
        rect.top += (std::max)(0, (space - iconHeight) / 2);
        if (iconHeight) {
            const int cx = (rect.left + rect.right) / 2;
            const int half = (iconHeight - px(10)) / 2;
            RECT icon{cx - half, rect.top, cx + half, rect.top + 2 * half};
            ui::box(item.hDC, icon, ui::surface, ui::line, px(12));
            ui::symbol(item.hDC, icon, half >= px(25) ? d.largeIconFont : d.iconFont,
                       d.previewId >= 0 ? style.glyph : L'\uE7C3', style.color);
            rect.top += iconHeight;
        }
        DrawTextW(item.hDC, text.c_str(), -1, &rect, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }
    RestoreDC(item.hDC, saved);
}

std::wstring previewDetails(const DlgData& d, bool dimensions) {
    if (d.previewId < 0) return {};
    std::wstring info = std::wstring(d.results.label(d.previewId)) + L"  ·  " +
                        fmtSize(d.results.group(d.previewId).fileSize);
    if (dimensions && !d.preview.pixels.empty())
        info += L"  ·  " + std::to_wstring(d.preview.originalWidth) + L" × " + std::to_wstring(d.preview.originalHeight);
    return info;
}

void fitPreviewDetails(HWND hDlg, const DlgData& d) {
    if (d.previewId < 0) return;
    HWND label = GetDlgItem(hDlg, IDC_PREVIEW_INFO);
    RECT bounds{};
    GetClientRect(label, &bounds);
    auto info = previewDetails(d, true);
    if (!d.preview.pixels.empty()) {
        HDC dc = GetDC(label);
        HGDIOBJ old = SelectObject(dc, d.captionFont);
        SIZE size{};
        GetTextExtentPoint32W(dc, info.data(), static_cast<int>(info.size()), &size);
        SelectObject(dc, old);
        ReleaseDC(label, dc);
        if (size.cx > bounds.right) info = previewDetails(d, false);
    }
    SetWindowTextW(label, info.c_str());
}

void updatePreviewControls(HWND hDlg, DlgData& d) {
    const int id = d.previewId;
    const auto& results = d.results;
    const bool accessible = id >= 0 && !results.removed(id);
    for (int button : {IDC_REVEAL_BTN, IDC_COPY_BTN})
        EnableWindow(GetDlgItem(hDlg, button), accessible && !d.busy());
    EnableWindow(GetDlgItem(hDlg, IDC_KEEP_BTN), accessible && results.eligible(id) && !d.busy());
    if (id < 0) return;
    const int position = results.item(id).file + 1;
    const auto& group = results.group(id);
    const int count = static_cast<int>(group.files.size());
    EnableWindow(GetDlgItem(hDlg, IDC_PREVIOUS_BTN), position > 1);
    EnableWindow(GetDlgItem(hDlg, IDC_NEXT_BTN), position < count);
    SetDlgItemTextW(hDlg, IDC_POSITION, (std::to_wstring(position) + L" / " + std::to_wstring(count)).c_str());
    SetDlgItemTextW(hDlg, IDC_KEEP_BTN, results.kept(id) ? L"本组保留文件" :
        results.removed(id) ? L"已移入回收站" :
        results.item(id).status == FileStatus::Staged ? L"已暂存，请手动恢复" : L"设为保留文件");
    fitPreviewDetails(hDlg, d);
    SetDlgItemTextW(hDlg, IDC_PREVIEW_NOTE, d.preview.modified.c_str());
}

void selectPreview(HWND hDlg, DlgData& d, int row) {
    if (d.closeAfterWork) return;
    KillTimer(hDlg, PREVIEW_TIMER);
    const bool hadSelection = d.previewId >= 0;
    d.preview = {};
    d.previewId = d.results.idAt(row);
    d.previewPath = d.previewId < 0 ? L"" : d.results.path(d.previewId);
    if (d.copied) {
        KillTimer(hDlg, COPY_TIMER);
        d.copied = false;
        SetDlgItemTextW(hDlg, IDC_COPY_BTN, L"复制路径");
    }
    SetDlgItemTextW(hDlg, IDC_PREVIEW_TITLE, L"文件详情");
    SetDlgItemTextW(hDlg, IDC_PREVIEW_NAME, fileName(d.previewPath).data());
    SetDlgItemTextW(hDlg, IDC_PREVIEW_PATH, d.previewPath.c_str());
    const bool available = d.previewId >= 0 && !d.results.removed(d.previewId);
    d.preview.message = d.previewId < 0 ? L"选择文件查看详情\n双击可在资源管理器中定位" :
        available ? L"正在加载预览…" : L"此副本已移入回收站\n可切换到同组的保留文件";
    d.previewRequest = d.previewLoader.select(available ? d.previewPath : L"");
    if (available && (!d.previewRequest || !SetTimer(hDlg, PREVIEW_TIMER, 80, nullptr))) {
        d.previewLoader.select(L"");
        d.preview.message = L"预览暂不可用";
    }
    if (hadSelection != (d.previewId >= 0)) layoutPreview(hDlg, d.previewId >= 0);
    updatePreviewControls(hDlg, d);
    SetDlgItemTextW(hDlg, IDC_PREVIEW_IMAGE, d.preview.message.c_str());
    InvalidateRect(GetDlgItem(hDlg, IDC_PREVIEW_IMAGE), nullptr, FALSE);
}

void refreshPreview(HWND hDlg, DlgData& d) {
    auto image = d.previewLoader.takeReady();
    if (!image || image->request != d.previewRequest || d.previewId < 0) return;
    KillTimer(hDlg, PREVIEW_TIMER);
    d.preview = std::move(*image);
    if (!d.preview.pixels.empty()) SetDlgItemTextW(hDlg, IDC_PREVIEW_TITLE, L"图片预览");
    updatePreviewControls(hDlg, d);
    SetDlgItemTextW(hDlg, IDC_PREVIEW_IMAGE,
        d.preview.pixels.empty() ? d.preview.message.c_str() : L"已加载所选图片预览");
    InvalidateRect(GetDlgItem(hDlg, IDC_PREVIEW_IMAGE), nullptr, FALSE);
}

void revealSelectedFile(HWND hDlg, DlgData& d) {
    if (d.busy() || d.previewId < 0 || d.results.removed(d.previewId)) return;
    PIDLIST_ABSOLUTE item = nullptr;
    HRESULT hr = SHParseDisplayName(d.previewPath.c_str(), nullptr, &item, 0, nullptr);
    if (SUCCEEDED(hr)) hr = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    CoTaskMemFree(item);
    if (FAILED(hr)) showPopup(hDlg, {PopupKind::Information, L"定位文件", L"无法定位文件，文件可能已移动或删除。"});
}

void copySelectedPath(HWND hDlg, DlgData& d) {
    if (d.busy() || d.previewId < 0 || d.results.removed(d.previewId)) return;
    const size_t bytes = (d.previewPath.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory) {
        if (void* data = GlobalLock(memory)) {
            memcpy(data, d.previewPath.c_str(), bytes);
            GlobalUnlock(memory);
            if (OpenClipboard(hDlg)) {
                const bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
                CloseClipboard();
                if (copied) {
                    d.copied = true;
                    SetDlgItemTextW(hDlg, IDC_COPY_BTN, L"已复制");
                    SetTimer(hDlg, COPY_TIMER, 1800, nullptr);
                    return;
                }
            }
        }
        GlobalFree(memory);
    }
    showPopup(hDlg, {PopupKind::Information, L"复制路径", L"无法写入剪贴板，请稍后重试。"});
}
