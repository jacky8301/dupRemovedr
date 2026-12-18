#include "dialog.h"
#include "dialog_popup.h"
#include <ole2.h>
#include <shellapi.h>
#include <new>

namespace {

int shortcut(HWND control, WPARAM key) {
    const int id = GetDlgCtrlID(control);
    const bool editing = id == IDC_SEARCH_EDIT;
    if (GetKeyState(VK_MENU) & 0x8000) return 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) {
        if (key == 'O') return IDC_BROWSE_BTN;
        if (key == 'F') return IDC_SEARCH_FOCUS;
        if (!editing && key == 'C') return IDC_COPY_BTN;
        if (!editing && key == 'K') return IDC_KEEP_BTN;
        if (!editing && key == 'A') return IDC_CHECK_ALL;
    } else {
        if (key == VK_F5) return IDC_SCAN_BTN;
        if (key == VK_F1) return IDC_HELP_BTN;
        if (key == VK_SPACE && id == IDC_LIST) return IDC_TOGGLE_FILE;
        if (key == VK_RETURN) return id == IDC_LIST ? IDC_REVEAL_BTN : editing ? IDC_LIST : id;
    }
    return 0;
}

// 在对话框管理器处理 Enter 和空格前分发快捷键，保留编辑框原生复制、全选等行为。
LRESULT CALLBACK inputProc(HWND control, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_GETDLGCODE && lp && reinterpret_cast<MSG*>(lp)->message == WM_KEYDOWN &&
        shortcut(control, wp))
        return DefSubclassProc(control, msg, wp, lp) | DLGC_WANTMESSAGE;
    if (msg == WM_KEYDOWN) {
        const int command = shortcut(control, wp);
        if (command) {
            HWND dialog = GetParent(control);
            auto* d = reinterpret_cast<DlgData*>(GetWindowLongPtrW(dialog, GWLP_USERDATA));
            if (!d || (lp & (1LL << 30))) return 0;
            if (command == IDC_CHECK_ALL && wp == 'A' && !d->busy()) {
                d->results.checkVisible(true);
                updateSelection(dialog, *d);
            } else if (wp != VK_F5 || !d->busy()) {
                SendMessageW(dialog, WM_COMMAND, command, 0);
            }
            return 0;
        }
    }
    // 忽略已处理快捷键生成的控制字符，避免编辑框收到 Ctrl+F 等按键后响铃。
    if (msg == WM_CHAR && (wp == VK_RETURN || (wp == VK_SPACE && GetDlgCtrlID(control) == IDC_LIST) ||
        wp == ('F' & 31) || wp == ('O' & 31) || (wp == ('K' & 31) && GetDlgCtrlID(control) != IDC_SEARCH_EDIT)))
        return 0;
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(control, inputProc, id);
    return DefSubclassProc(control, msg, wp, lp);
}

FORMATETC dropFormat() {
    return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
}

// 只向资源管理器报告复制或链接效果，绝不允许源程序在拖放后移走目录。
class FolderDropTarget final : public IDropTarget {
public:
    explicit FolderDropTarget(HWND dialog) : dialog_(dialog) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        if (iid != IID_IUnknown && iid != IID_IDropTarget) {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --refs_;
        if (remaining == 0) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        auto format = dropFormat();
        acceptable_ = data && data->QueryGetData(&format) == S_OK;
        return feedback(effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        return feedback(effect);
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        acceptable_ = false;
        DWORD effect = 0;
        return feedback(&effect);
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        feedback(effect);
        DragLeave();
        auto* d = state();
        if (!*effect || !d || !data) return S_OK;
        auto format = dropFormat();
        STGMEDIUM medium{};
        if (SUCCEEDED(data->GetData(&format, &medium))) {
            processDrop(dialog_, *d, static_cast<HDROP>(medium.hGlobal));
            ReleaseStgMedium(&medium);
            if (!d->scanning) *effect = DROPEFFECT_NONE;
        } else *effect = DROPEFFECT_NONE;
        return S_OK;
    }
private:
    DlgData* state() const { return reinterpret_cast<DlgData*>(GetWindowLongPtrW(dialog_, GWLP_USERDATA)); }
    HRESULT feedback(DWORD* effect) {
        auto* d = state();
        if (!acceptable_ || !d || d->busy() || !IsWindowEnabled(dialog_)) *effect = DROPEFFECT_NONE;
        else *effect = (*effect & DROPEFFECT_LINK) ? DROPEFFECT_LINK : (*effect & DROPEFFECT_COPY);
        if (d && d->dragging != (*effect != 0)) {
            d->dragging = *effect != 0;
            if (d->folder.empty())
                SetDlgItemTextW(dialog_, IDC_FOLDER_PATH, d->dragging ? L"松开鼠标开始扫描" : L"拖入文件夹开始扫描");
            InvalidateRect(dialog_, nullptr, FALSE);
        }
        return S_OK;
    }

    HWND dialog_;
    ULONG refs_ = 1;
    bool acceptable_ = false;
};

} // 匿名命名空间

void processDrop(HWND hDlg, DlgData& d, HDROP drop) {
    if (d.busy() || !IsWindowEnabled(hDlg)) return;
    if (DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) == 1) {
        std::wstring path(DragQueryFileW(drop, 0, nullptr, 0) + 1, L'\0');
        path.resize(DragQueryFileW(drop, 0, path.data(), static_cast<UINT>(path.size())));
        const DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            startScan(hDlg, d, path);
            return;
        }
    }
    showPopup(hDlg, {PopupKind::Information, L"无法开始扫描", L"请一次拖入一个可访问的文件夹。"});
}

void initInput(HWND hDlg, DlgData& d) {
    for (HWND child = GetWindow(hDlg, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        if (GetWindowLongPtrW(child, GWL_STYLE) & WS_TABSTOP)
            SetWindowSubclass(child, inputProc, 1, 0);
    d.dropTarget = new(std::nothrow) FolderDropTarget(hDlg);
    if (d.dropTarget && FAILED(RegisterDragDrop(hDlg, d.dropTarget))) {
        d.dropTarget->Release();
        d.dropTarget = nullptr;
    }
    if (!d.dropTarget) DragAcceptFiles(hDlg, TRUE);

    d.tooltip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        CW_USEDEFAULT, hDlg, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!d.tooltip) return;
    SendMessageW(d.tooltip, TTM_SETMAXTIPWIDTH, 0, scaled(hDlg, 520));
    SendMessageW(d.tooltip, TTM_SETDELAYTIME, TTDT_INITIAL, 450);
    for (int id : {IDC_FOLDER_PATH, IDC_STATUS, IDC_PREVIEW_NAME, IDC_PREVIEW_PATH,
                   IDC_PREVIEW_INFO, IDC_CLEANUP_HINT, IDC_KEEP_BTN, IDC_CHECK_ALL, IDC_BROWSE_BTN,
                   IDC_SCAN_BTN, IDC_HELP_BTN, IDC_PREVIOUS_BTN, IDC_NEXT_BTN, IDC_SORT_BTN,
                   IDC_COPY_BTN, IDC_REVEAL_BTN, IDC_OPTIONS_BTN, IDC_SEARCH_EDIT}) {
        HWND child = GetDlgItem(hDlg, id);
        if (id == IDC_FOLDER_PATH || id == IDC_STATUS || id == IDC_PREVIEW_NAME ||
            id == IDC_PREVIEW_PATH || id == IDC_PREVIEW_INFO || id == IDC_CLEANUP_HINT)
            SetWindowLongPtrW(child, GWL_STYLE, GetWindowLongPtrW(child, GWL_STYLE) | SS_NOTIFY);
        TOOLINFOW tool{};
        tool.cbSize = sizeof(tool);
        tool.hwnd = hDlg;
        tool.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
        tool.uId = reinterpret_cast<UINT_PTR>(child);
        tool.lpszText = LPSTR_TEXTCALLBACKW;
        SendMessageW(d.tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
}

bool showControlTip(DlgData& d, NMHDR* message) {
    if (!message || message->hwndFrom != d.tooltip || message->code != TTN_GETDISPINFOW) return false;
    HWND child = reinterpret_cast<HWND>(message->idFrom);
    auto& text = d.tipText;
    text.clear();
    switch (GetDlgCtrlID(child)) {
    case IDC_BROWSE_BTN: text = L"选择一个文件夹开始扫描  (Ctrl + O)"; break;
    case IDC_SCAN_BTN: text = d.scanning ? L"取消本次扫描  (Esc)" : L"按当前选项重新扫描  (F5)"; break;
    case IDC_HELP_BTN: text = L"查看所有快捷键  (F1)"; break;
    case IDC_PREVIOUS_BTN: text = L"查看本组上一份文件"; break;
    case IDC_NEXT_BTN: text = L"查看本组下一份文件"; break;
    case IDC_SORT_BTN: text = L"按分组排序，不改变保留文件和勾选状态"; break;
    case IDC_COPY_BTN: text = L"复制完整文件路径  (Ctrl + C)"; break;
    case IDC_REVEAL_BTN: text = L"在资源管理器中定位文件  (Enter)"; break;
    case IDC_OPTIONS_BTN: text = L"更改扫描选项后立即重新扫描"; break;
    case IDC_CHECK_ALL: text = L"只切换当前显示的分组，始终保留每组的保留文件"; break;
    case IDC_SEARCH_EDIT: text = L"按文件名或扩展名搜索，命中时显示整组文件  (Ctrl + F)"; break;
    case IDC_KEEP_BTN:
        if (d.previewId >= 0 && d.results.eligible(d.previewId))
            text = d.results.item(d.previewId).checked ?
                L"保留当前文件，将本组原保留文件改为待清理  (Ctrl + K)" :
                L"保留当前文件，本组原保留文件将跳过清理  (Ctrl + K)";
        break;
    case IDC_PREVIEW_INFO: text = previewDetails(d, true); break;
    default:
        if (!d.folder.empty()) {
            text.resize(GetWindowTextLengthW(child) + 1);
            text.resize(GetWindowTextW(child, text.data(), static_cast<int>(text.size())));
        }
    }
    reinterpret_cast<NMTTDISPINFOW*>(message)->lpszText = text.data();
    return true;
}

void releaseInput(HWND hDlg, DlgData& d) {
    if (d.dropTarget) {
        RevokeDragDrop(hDlg);
        d.dropTarget->Release();
        d.dropTarget = nullptr;
    } else DragAcceptFiles(hDlg, FALSE);
    if (d.tooltip && IsWindow(d.tooltip)) DestroyWindow(d.tooltip);
}
