// 在隐藏窗口中验证真实控件布局，并导出界面供视觉检查。
#include "../src/dialog.h"
#include "test_support.h"
#include <filesystem>
#include <fstream>
#include <shlobj.h>
#include <wrl/client.h>

#include <gdiplus.h>
#include <cstdio>

namespace fs = std::filesystem;
static fs::path root;

// 测试窗口本身隐藏，只核对子控件的显示状态。
static bool shown(HWND window, int id) {
    return (GetWindowLongPtrW(GetDlgItem(window, id), GWL_STYLE) & WS_VISIBLE) != 0;
}

static POINT controlCenter(HWND window, int id) {
    RECT r{};
    GetWindowRect(GetDlgItem(window, id), &r);
    return {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
}

static LRESULT hitTest(HWND window, POINT pt) {
    return SendMessageW(window, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
}

static bool checkTitleBar(HWND window) {
    RECT outer{};
    GetWindowRect(window, &outer);
    POINT origin{};
    ClientToScreen(window, &origin);
    const POINT close = controlCenter(window, IDC_TITLE_CLOSE);
    const POINT drag{origin.x + scaled(window, 240), close.y};
    bool ok = expect(origin.y == outer.top && hitTest(window, drag) == HTCAPTION &&
                     hitTest(window, {outer.left + 1, outer.top + 1}) == HTTOPLEFT &&
                     hitTest(window, {outer.right - 1, outer.bottom - 1}) == HTBOTTOMRIGHT,
                     "主窗口只显示自定义标题栏，保留拖动和边角缩放");
    ok &= expect(hitTest(window, controlCenter(window, IDC_TITLE_MINIMIZE)) == HTMINBUTTON &&
                 hitTest(window, controlCenter(window, IDC_TITLE_MAXIMIZE)) == HTMAXBUTTON &&
                 hitTest(window, close) == HTCLOSE &&
                 hitTest(GetDlgItem(window, IDC_TITLE_CLOSE), close) == HTTRANSPARENT &&
                 hitTest(window, controlCenter(window, IDC_HELP_BTN)) == HTCLIENT &&
                 hitTest(window, controlCenter(window, IDC_INSTALL_BTN)) == HTCLIENT,
                 "系统按钮、快捷键和右键菜单开关各自响应点击");
    SendMessageW(window, WM_NCLBUTTONDOWN, HTCLOSE, MAKELPARAM(close.x, close.y));
    SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(drag.x - origin.x, drag.y - origin.y));
    const auto* state = reinterpret_cast<DlgData*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return expect(GetCapture() != window && state && !state->closeAfterWork,
                  "按下关闭按钮后移出再释放不会退出") && ok;
}

static bool snapshot(HWND window, const wchar_t* filename) {
    RECT client{};
    GetClientRect(window, &client);
    HDC screen = GetDC(window);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, client.right, client.bottom);
    HGDIOBJ old = SelectObject(memory, bitmap);
    SendMessageW(window, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(memory), PRF_CLIENT);
    // 对比四边与内侧底色，确保标题栏和结果页底栏没有覆盖描边。
    const int x = client.right / 2, y = client.bottom / 2, inset = scaled(window, 4);
    const bool framed = GetPixel(memory, x, 0) != GetPixel(memory, x, inset) &&
        GetPixel(memory, x, client.bottom - 1) != GetPixel(memory, x, client.bottom - inset) &&
        GetPixel(memory, 0, y) != GetPixel(memory, inset, y) &&
        GetPixel(memory, client.right - 1, y) != GetPixel(memory, client.right - inset, y);
    bool fits = framed == !IsZoomed(window);
    if (!fits) std::printf("%ls 窗口边框绘制异常\n", filename);
    std::vector<RECT> occupied;
    for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (!(GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE)) continue;
        RECT rect{};
        GetWindowRect(child, &rect);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&rect), 2);
        fits &= rect.left >= 0 && rect.top >= 0 && rect.right <= client.right &&
                rect.bottom <= client.bottom && rect.right > rect.left && rect.bottom > rect.top;
        for (const RECT& other : occupied) {
            RECT overlap{};
            if (IntersectRect(&overlap, &other, &rect)) {
                std::printf("%ls: control %d overlaps at (%ld, %ld)\n",
                            filename, GetDlgCtrlID(child), overlap.left, overlap.top);
                fits = false;
            }
        }
        occupied.push_back(rect);
        int saved = SaveDC(memory);
        SetViewportOrgEx(memory, rect.left, rect.top, nullptr);
        IntersectClipRect(memory, 0, 0, rect.right - rect.left, rect.bottom - rect.top);
        SendMessageW(child, WM_PRINT, reinterpret_cast<WPARAM>(memory),
                     PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND);
        RestoreDC(memory, saved);
    }
    GdiFlush();
    SelectObject(memory, old);
    Gdiplus::Bitmap image(bitmap, nullptr);
    const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    bool saved = image.Save(filename, &png, nullptr) == Gdiplus::Ok;
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(window, screen);
    if (!fits || !saved) std::printf("截图或布局失败 %ls\n", filename);
    return fits && saved;
}

struct PopupCheck {
    const wchar_t* title;
    const wchar_t* screenshot;
    bool visited = false;
    bool ok = false;
};

// 由模态消息循环提供弹框句柄，只操作本测试窗口拥有的对话框。
static LRESULT CALLBACK inspectPopup(HWND owner, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    if (msg != WM_ENTERIDLE || wp != MSGF_DIALOGBOX)
        return DefSubclassProc(owner, msg, wp, lp);
    HWND popup = reinterpret_cast<HWND>(lp);
    if (GetWindow(popup, GW_OWNER) != owner || GetWindowThreadProcessId(popup, nullptr) != GetCurrentThreadId())
        return DefSubclassProc(owner, msg, wp, lp);
    auto& check = *reinterpret_cast<PopupCheck*>(data);
    if (check.visited) {
        // 关闭按钮失效时仍要退出模态循环，避免测试卡住。
        check.ok = false;
        EndDialog(popup, IDCANCEL);
        return 0;
    }
    check.visited = true;
    wchar_t title[64]{};
    GetWindowTextW(popup, title, static_cast<int>(std::size(title)));
    check.ok = expect(!IsWindowEnabled(owner) && wcscmp(title, check.title) == 0 && shown(popup, IDC_TITLE_CLOSE),
                      "弹框标题正确，显示自定义关闭按钮并禁用主窗口");
    RECT close{};
    GetWindowRect(GetDlgItem(popup, IDC_TITLE_CLOSE), &close);
    const auto drag = MAKELPARAM(close.left - scaled(popup, 24), (close.top + close.bottom) / 2);
    check.ok &= expect(SendMessageW(popup, WM_NCHITTEST, 0, drag) == HTCAPTION, "弹框标题栏空白处可拖动");
    check.ok &= snapshot(popup, check.screenshot);
    if (id == IDC_DELETE_BTN) {
        check.ok &= expect(GetFocus() == GetDlgItem(popup, IDCANCEL) &&
                           LOWORD(SendMessageW(popup, DM_GETDEFID, 0, 0)) == IDCANCEL &&
                           shown(popup, IDC_POPUP_CONFIRM) && !shown(popup, IDC_POPUP_PATHS),
                           "清理确认默认聚焦取消且收起路径");
        HWND toggle = GetDlgItem(popup, IDC_POPUP_TOGGLE);
        SetFocus(toggle);
        MSG enter{toggle, WM_KEYDOWN, VK_RETURN, 1};
        IsDialogMessageW(popup, &enter);
        check.ok &= expect(shown(popup, IDC_POPUP_PATHS) && GetWindowTextLengthW(GetDlgItem(popup, IDC_POPUP_PATHS)) > 0,
                           "聚焦展开按钮后按回车查看待清理路径");
        check.ok &= snapshot(popup, L"ui-confirm-expanded.png");
        SendDlgItemMessageW(popup, IDC_POPUP_TOGGLE, BM_CLICK, 0, 0);
        check.ok &= expect(!shown(popup, IDC_POPUP_PATHS), "再次收起待清理路径");
    }
    POINT point = controlCenter(popup, IDC_TITLE_CLOSE);
    check.ok &= expect(hitTest(popup, point) == HTCLOSE, "弹框关闭按钮命中正确");
    SendMessageW(popup, WM_NCLBUTTONDOWN, HTCLOSE, MAKELPARAM(point.x, point.y));
    ScreenToClient(popup, &point);
    SendMessageW(popup, WM_LBUTTONUP, 0, MAKELPARAM(point.x, point.y));
    PostMessageW(popup, WM_NULL, 0, 0);
    return 0;
}

template<class Trigger>
static bool checkPopup(HWND window, UINT id, PopupCheck check, Trigger trigger) {
    if (!SetWindowSubclass(window, inspectPopup, id, reinterpret_cast<DWORD_PTR>(&check))) return false;
    trigger();
    RemoveWindowSubclass(window, inspectPopup, id);
    return expect(check.ok && IsWindowEnabled(window), "标题栏关闭弹框后恢复主窗口");
}

static bool waitForPreview(DlgData& state) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (state.preview.request != state.previewRequest && std::chrono::steady_clock::now() < deadline) {
        pumpMessages();
        Sleep(1);
    }
    return state.preview.request == state.previewRequest;
}

static void clickHeader(HWND list, int column) {
    HWND header = ListView_GetHeader(list);
    RECT bounds{};
    Header_GetItemRect(header, column, &bounds);
    const auto point = MAKELPARAM((bounds.left + bounds.right) / 2, bounds.bottom / 2);
    PostMessageW(header, WM_LBUTTONDOWN, MK_LBUTTON, point);
    PostMessageW(header, WM_LBUTTONUP, 0, point);
    pumpMessages();
}

// 仅切换测试线程输入队列的按键状态，不向桌面或其他进程发送按键。
static void pressKey(HWND control, WPARAM key, bool ctrl = false) {
    BYTE original[256]{}, pressed[256]{};
    GetKeyboardState(original);
    if (ctrl) pressed[VK_CONTROL] = 0x80;
    SetKeyboardState(pressed);
    SendMessageW(control, WM_KEYDOWN, key, 1);
    SetKeyboardState(original);
}

static bool checkIdleTimers(HWND window) {
    // 先排空停止定时器前已经投递的消息，再检查一个完整的扫描定时周期。
    pumpMessages();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(320);
    bool idle = true;
    while (std::chrono::steady_clock::now() < deadline) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.hwnd == window && msg.message == WM_TIMER &&
                (msg.wParam == SCAN_TIMER || msg.wParam == PREVIEW_TIMER)) idle = false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    }
    return expect(idle, "空闲窗口不轮询扫描结果或预览线程");
}

static bool previewScenario(HWND window, DlgData& state) {
    // 生成几何测试图，便于肉眼核对宽高比、颜色和预览位置。
    const auto path = root / L"山间日落.png";
    const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    {
        Gdiplus::Bitmap bitmap(960, 640, PixelFormat32bppARGB);
        Gdiplus::Graphics graphics(&bitmap);
        graphics.Clear(Gdiplus::Color(255, 223, 237, 250));
        Gdiplus::SolidBrush sun(Gdiplus::Color(255, 252, 191, 73));
        graphics.FillEllipse(&sun, 650, 80, 160, 160);
        Gdiplus::SolidBrush back(Gdiplus::Color(255, 101, 153, 164));
        Gdiplus::Point hills[] = {{0, 480}, {310, 140}, {650, 510}, {800, 330}, {960, 470}, {960, 640}, {0, 640}};
        graphics.FillPolygon(&back, hills, static_cast<INT>(std::size(hills)));
        Gdiplus::SolidBrush front(Gdiplus::Color(255, 41, 94, 106));
        Gdiplus::Point foreground[] = {{0, 600}, {430, 330}, {790, 640}, {0, 640}};
        graphics.FillPolygon(&front, foreground, static_cast<INT>(std::size(foreground)));
        if (bitmap.Save(path.c_str(), &png, nullptr) != Gdiplus::Ok) return false;
    }
    selectPreview(window, state, -1);
    ScanResult scan;
    const auto bytes = fs::file_size(path);
    scan.groups = {{"sample", {path.wstring(), (root / L"备份\\山间日落 - 副本.png").wstring(),
                                (root / L"旅行相册\\假期.png").wstring()}, bytes},
                   {"text", {(root / L"项目文档\\设计说明.pdf").wstring(), (root / L"下载\\设计说明 (1).pdf").wstring()}, 1712928},
                   {"clip", {(root / L"视频\\剪辑素材.mp4").wstring(), (root / L"备份\\春游.mp4").wstring()}, 82765632},
                   {"zip", {(root / L"系统备份\\归档.zip").wstring(), (root / L"文档\\历史归档.zip").wstring()}, 104857600}};
    scan.totalFiles = 83;
    scan.totalDup = 5;
    scan.wastedBytes = 2 * bytes + 1712928 + 82765632 + 104857600;
    state.results.reset(std::move(scan));
    refreshRows(window, state, true);
    updateScanControls(window, &state);
    setSummary(window, state.results.scan());
    SetDlgItemTextW(window, IDC_STATUS, L"扫描完成  ·  0.26 秒  ·  包含子文件夹");
    HWND list = GetDlgItem(window, IDC_LIST);
    bool ok = expect(waitForPreview(state) && state.preview.width == 960 && state.preview.height == 640 &&
                     !state.preview.modified.empty() && state.previewId == 0, "自动选择第一份并显示图片和修改时间");
    ok &= IsWindowEnabled(GetDlgItem(window, IDC_REVEAL_BTN)) != FALSE;
    ok &= snapshot(window, L"ui-preview.png");
    // 只用上述虚构副本验证清理确认，不操作扫描得到的真实样本。
    ok &= checkPopup(window, IDC_DELETE_BTN, {L"确认清理", L"ui-confirm.png"}, [&] {
        SendMessageW(window, WM_COMMAND, IDC_DELETE_BTN, 0);
    });
    ok &= expect(!state.cleaning && !state.cleanupTotal && state.results.selection().count == 5,
                 "关闭确认框不启动清理且保留全部勾选");
    clickHeader(list, 4);
    ok &= expect(state.results.order() == GroupOrder::Size && state.results.idAt(0) == 7 &&
                 state.previewId == 7 && state.results.selection().count == 5, "点击大小表头将最大文件组排在前面");
    clickHeader(list, 4);
    ok &= expect(state.results.reversed() && state.results.idAt(0) == 0 &&
                 state.previewId == 0 && waitForPreview(state), "再次点击表头反向排序并更新预览");
    clickHeader(list, 3);
    ok &= expect(state.results.order() == GroupOrder::Path && !state.results.reversed(),
                 "点击文件夹表头恢复路径顺序");
    const auto resize = [&](int width, int height) {
        SetWindowPos(window, nullptr, 0, 0, scaled(window, width), scaled(window, height), SWP_NOMOVE | SWP_NOZORDER);
    };
    resize(780, 490);
    ok &= snapshot(window, L"ui-small.png");
    resize(840, 620);
    ok &= snapshot(window, L"ui-preview-minimum.png");
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"假期");
    pressKey(list, 'F', true);
    ok &= expect(SendDlgItemMessageW(window, IDC_SEARCH_EDIT, EM_GETSEL, 0, 0) == MAKELONG(0, 2),
                 "Ctrl+F 选中当前搜索词");
    ok &= expect(ListView_GetItemCount(list) == 3 && state.results.selection().count == 2 &&
                 state.previewId == 0, "搜索保留同组图片和预览");
    ok &= snapshot(window, L"ui-search-minimum.png");
    SetDlgItemTextW(window, IDC_SEARCH_EDIT, L"不存在");
    ok &= ListView_GetItemCount(list) == 0 && !shown(window, IDC_REVEAL_BTN);
    ok &= shown(window, IDC_SEARCH_EDIT) && IsWindowEnabled(GetDlgItem(window, IDC_SEARCH_CLEAR));
    ok &= !IsWindowEnabled(GetDlgItem(window, IDC_DELETE_BTN));
    ok &= snapshot(window, L"ui-no-match.png");
    SendMessageW(window, WM_COMMAND, IDCANCEL, 0);
    ok &= expect(state.results.query().empty() && state.results.rows() == 9 && !state.closeAfterWork,
                 "按 Esc 恢复全部分组且不会关闭窗口");
    pressKey(GetDlgItem(window, IDC_SEARCH_EDIT), VK_RETURN);
    SendMessageW(window, WM_COMMAND, IDC_NEXT_BTN, 0);
    ok &= expect(waitForPreview(state) && state.previewId == 1 && state.preview.pixels.empty() &&
                 !state.preview.message.empty(), "组内下一份指向正确的文件并处理缺失图片");
    pressKey(list, 'K', true);
    ok &= expect(state.results.kept(1) && state.results.item(0).checked &&
                 !IsWindowEnabled(GetDlgItem(window, IDC_KEEP_BTN)), "一键切换本组保留文件");
    SendMessageW(window, WM_COMMAND, IDC_PREVIOUS_BTN, 0);
    ok &= expect(state.previewId == 0 && !IsWindowEnabled(GetDlgItem(window, IDC_PREVIOUS_BTN)),
                 "组内第一份不能再向前翻页");
    pressKey(list, VK_SPACE);
    ok &= expect(!state.results.item(0).checked && state.results.selection().count == 4, "空格取消勾选当前副本");
    RECT cell{};
    ListView_GetSubItemRect(list, 0, 1, LVIR_BOUNDS, &cell);
    const auto pt = MAKELPARAM(cell.left + scaled(list, 24), (cell.top + cell.bottom) / 2);
    PostMessageW(list, WM_LBUTTONDOWN, MK_LBUTTON, pt);
    PostMessageW(list, WM_LBUTTONUP, 0, pt);
    pumpMessages();
    ok &= expect(state.results.item(0).checked, "点击处理方式切换副本勾选状态");
    SendMessageW(window, WM_COMMAND, IDC_CHECK_ALL, 0);
    ok &= expect(state.results.selection().count == 0 && !IsWindowEnabled(GetDlgItem(window, IDC_DELETE_BTN)),
                 "取消全选后禁止清理");
    pressKey(list, 'A', true);
    ok &= expect(state.results.selection().count == 5 && state.results.kept(1), "Ctrl+A 恢复勾选并继续保护指定保留文件");
    focusRow(list, 4);
    ok &= expect(waitForPreview(state) && state.preview.message.find(L"不支持") != std::wstring::npos,
                 "非图片文件显示类型占位内容");
    SendMessageW(window, WM_COMMAND, IDC_TOGGLE_FILE, 0);
    resize(1160, 830);
    ok &= snapshot(window, L"ui-document.png");
    state.results.toggle(4);
    state.results.record(4, true, L"");
    selectPreview(window, state, 4);
    ok &= expect(state.preview.pixels.empty() && !IsWindowEnabled(GetDlgItem(window, IDC_REVEAL_BTN)) &&
                 !IsWindowEnabled(GetDlgItem(window, IDC_COPY_BTN)) && state.preview.message.find(L"回收站") != std::wstring::npos,
                 "回收后无法定位或复制已失效的路径");
    selectPreview(window, state, -1);
    ok &= DeleteFileW(path.c_str()) != FALSE;
    return ok;
}

static bool waitForScan(DlgData& state) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (state.scanning && std::chrono::steady_clock::now() < deadline) {
        pumpMessages();
        Sleep(1);
    }
    return !state.scanning;
}

static void dropFolder(HWND window, const fs::path& path) {
    const auto& name = path.native();
    const size_t bytes = sizeof(DROPFILES) + (name.size() + 2) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    auto* data = static_cast<DROPFILES*>(GlobalLock(memory));
    data->pFiles = sizeof(DROPFILES);
    data->fWide = TRUE;
    memcpy(data + 1, name.c_str(), name.size() * sizeof(wchar_t));
    GlobalUnlock(memory);
    SendMessageW(window, WM_DROPFILES, reinterpret_cast<WPARAM>(memory), 0);
}

static bool explorerDrop(HWND window, DlgData& state) {
    Microsoft::WRL::ComPtr<IShellItem> folder;
    Microsoft::WRL::ComPtr<IDataObject> data;
    if (!state.dropTarget || FAILED(SHCreateItemFromParsingName(root.c_str(), nullptr, IID_PPV_ARGS(&folder))) ||
        FAILED(folder->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)))) return false;
    auto* target = state.dropTarget;
    DWORD effect = DROPEFFECT_MOVE;
    target->DragEnter(data.Get(), MK_LBUTTON, {}, &effect);
    bool ok = expect(effect == DROPEFFECT_NONE && !state.dragging, "拖放绝不接受移动源目录的操作");
    effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    target->DragOver(MK_LBUTTON, {}, &effect);
    ok &= expect(effect == DROPEFFECT_COPY && state.dragging, "资源管理器拖入时高亮接收区");
    ok &= snapshot(window, L"ui-drag.png");
    target->DragLeave();
    ok &= expect(!state.dragging && !state.scanning, "离开接收区恢复初始状态");
    effect = DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK;
    target->DragEnter(data.Get(), MK_LBUTTON, {}, &effect);
    target->Drop(data.Get(), 0, {}, &effect);
    ok &= expect(effect == DROPEFFECT_LINK && !state.dragging && state.scanning &&
                 state.folder == root.wstring(), "接收真实的文件夹数据对象并按原路径扫描");
    return ok;
}

int main() {
    const bool classic = GetEnvironmentVariableW(L"DUPREMOVER_TEST_96", nullptr, 0) != 0;
    SetProcessDpiAwarenessContext(classic ? DPI_AWARENESS_CONTEXT_UNAWARE :
                                            DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &startup, nullptr) != Gdiplus::Ok) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    HWND window = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_MAIN_DLG), nullptr, DlgProc, 0);
    if (!window) {
        std::printf("创建测试窗口失败，系统错误码 %lu\n", GetLastError());
        return 2;
    }
    const auto resize = [&](int width, int height) {
        SetWindowPos(window, nullptr, 0, 0, scaled(window, width), scaled(window, height), SWP_NOMOVE | SWP_NOZORDER);
    };
    auto* state = reinterpret_cast<DlgData*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    bool ok = snapshot(window, L"ui-ready.png");
    ok &= expect(state->previewLoader.stopped(), "未选择文件时未启动预览线程");
    ok &= checkIdleTimers(window);
    std::printf("窗口 DPI %u\n", GetDpiForWindow(window));
    ok &= !classic || GetDpiForWindow(window) == 96;
    ok &= expect(shown(window, IDC_BROWSE_BTN) && !shown(window, IDC_SCAN_BTN) && shown(window, IDC_TYPE_BTN) &&
                 shown(window, IDC_INSTALL_BTN) != shown(window, IDC_UNINSTALL_BTN) &&
                 !shown(window, IDC_SEARCH_EDIT) && !shown(window, IDC_LIST) && !shown(window, IDC_DELETE_BTN),
                 "初始界面只显示扫描入口、选项和全局设置");
    resize(780, 490);
    ok &= checkTitleBar(window);
    ok &= snapshot(window, L"ui-ready-small.png");
    resize(840, 620);
    ok &= snapshot(window, L"ui-ready-minimum.png");
    resize(1160, 830);
    root = fs::current_path() / (L"界面测试-" + std::to_wstring(GetCurrentProcessId()));
    if (!fs::create_directory(root)) return 2;
    ok &= checkPopup(window, IDC_HELP_BTN, {L"键盘快捷键", L"ui-help.png"}, [&] {
        pressKey(GetDlgItem(window, IDC_BROWSE_BTN), VK_F1);
    });
    ok &= checkPopup(window, WM_DROPFILES, {L"无法开始扫描", L"ui-message.png"}, [&] {
        dropFolder(window, root / L"不存在");
    });
    // 只创建属于本次测试的少量文件，无需准备性能基准数据。
    std::vector<fs::path> files;
    for (int i = 0; i < 80; ++i) {
        const auto file = root / (std::to_wstring(i) + L".bin");
        std::ofstream(file, std::ios::binary) << std::string(i < 72 ? i + 1 : 10240, 'A');
        files.push_back(file);
    }
    ok &= explorerDrop(window, *state);
    if (!state->scanning) dropFolder(window, root);
    dropFolder(window, root.parent_path());
    ok &= expect(state->folder == root.wstring(), "扫描中忽略另一次拖放");
    ok &= expect(state->scanning && !shown(window, IDC_TYPE_BTN) && shown(window, IDC_PROGRESS),
                 "拖入文件夹立即启动扫描");
    ok &= snapshot(window, L"ui-scanning.png");
    ok &= expect(waitForScan(*state) && state->results.scan().totalFiles == 80 &&
                 state->results.scan().totalDup == 7, "扫描完成并生成正确分组");
    ok &= shown(window, IDC_SEARCH_EDIT) && shown(window, IDC_SCAN_BTN);
    ok &= SendDlgItemMessageW(window, IDC_PROGRESS, PBM_GETPOS, 0, 0) == 1000;
    ok &= waitForPreview(*state);
    ok &= checkIdleTimers(window);
    ok &= snapshot(window, L"ui-completed.png");
    ok &= previewScenario(window, *state);
    resize(860, 680);
    ok &= snapshot(window, L"ui-minimum.png");
    for (int height : {750, 770}) {
        resize(960, height);
        ok &= snapshot(window, height == 750 ? L"ui-compact.png" : L"ui-regular.png");
    }
    state->options.kind = FileKind::Picture;
    pressKey(GetDlgItem(window, IDC_BROWSE_BTN), VK_F5);
    ok &= expect(waitForScan(*state) && state->results.scan().totalFiles == 0 && !state->hasGroups() &&
                 !shown(window, IDC_LIST) && !shown(window, IDC_DELETE_BTN), "F5 重新扫描应用类型过滤，并清除旧的可清理状态");
    ok &= snapshot(window, L"ui-empty.png");
    dropFolder(window, root);
    SendMessageW(window, WM_COMMAND, IDCANCEL, 0);
    ok &= expect(waitForScan(*state) && state->cancelled && !state->closeAfterWork, "扫描期间按 Esc 仅取消扫描");
    ok &= snapshot(window, L"ui-cancelled.png");
    startScan(window, *state, (root / L"已移动").wstring());
    ok &= expect(waitForScan(*state) && !state->scanError.empty(), "无效目录显示错误并允许重试");
    ok &= snapshot(window, L"ui-error.png");
    DestroyWindow(window);
    for (const auto& file : files) ok &= fs::remove(file);
    ok &= fs::remove(root);
    Gdiplus::GdiplusShutdown(token);
    OleUninitialize();
    std::printf("界面布局与交互检查 %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
