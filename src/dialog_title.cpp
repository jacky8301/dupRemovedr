#include "dialog.h"
#include <dwmapi.h>
#include <windowsx.h>

#pragma comment(lib, "dwmapi.lib")

int mainTitleBarHeight(int height) {
    return height < 570 ? 48 : height < 640 ? 52 : height < 720 ? 56 : 64;
}

namespace {

// 标题栏占用客户区，窗口仍保留系统菜单、贴靠及调整大小所需的窗口样式。
struct TitleBar {
    HWND window;
    bool main;
    RECT client{};
    int width, height, left, logo, buttons, buttonWidth;

    explicit TitleBar(HWND hwnd) : window(hwnd), main((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_MAXIMIZEBOX) != 0) {
        GetClientRect(hwnd, &client);
        width = client.right;
        height = px(main ? mainTitleBarHeight(MulDiv(client.bottom, 96, GetDpiForWindow(hwnd))) : popupTitleBarHeight);
        left = px(main && width >= px(960) ? 24 : 16);
        logo = px(main ? 34 : 26);
        buttonWidth = px(42);
        buttons = width - px(8) - buttonWidth * (main ? 3 : 1);
    }

    int px(int value) const { return scaled(window, value); }
    RECT icon() const {
        const int top = (height - logo) / 2;
        return {left, top, left + logo, top + logo};
    }
    int toolsEnd() const { return buttons - px(30); }

    void layout() const {
        const auto place = [&](int id, int x, int w) {
            SetWindowPos(GetDlgItem(window, id), nullptr, x, (height - px(34)) / 2, w, px(34),
                         SWP_NOZORDER | SWP_NOACTIVATE);
        };
        place(IDC_TITLE_CLOSE, width - px(8) - buttonWidth, buttonWidth);
        if (!main) return;
        place(IDC_TITLE_MINIMIZE, buttons, buttonWidth);
        place(IDC_TITLE_MAXIMIZE, buttons + buttonWidth, buttonWidth);
        SetDlgItemTextW(window, IDC_TITLE_MAXIMIZE, IsZoomed(window) ? L"还原" : L"最大化");
        place(IDC_HELP_BTN, toolsEnd() - px(304), px(92));
        place(IDC_MENU_STATUS, toolsEnd() - px(183), px(130));
        for (int id : {IDC_INSTALL_BTN, IDC_UNINSTALL_BTN})
            place(id, toolsEnd() - px(45), px(45));
    }

    LRESULT hitTest(POINT pt) const {
        if (!PtInRect(&client, pt)) return HTNOWHERE;
        if (main && IsZoomed(window)) {
            // 最大化时按钮热区延伸到屏幕上沿和右上角。
            if (pt.x >= buttons && pt.y < (height + px(34)) / 2) {
                if (pt.x < buttons + buttonWidth) return HTMINBUTTON;
                return pt.x < buttons + 2 * buttonWidth ? HTMAXBUTTON : HTCLOSE;
            }
        } else if (main) {
            const int edge = px(6);
            const bool l = pt.x < edge, r = pt.x >= width - edge;
            if (pt.y < edge) return l ? HTTOPLEFT : r ? HTTOPRIGHT : HTTOP;
            if (pt.y >= client.bottom - edge) return l ? HTBOTTOMLEFT : r ? HTBOTTOMRIGHT : HTBOTTOM;
            if (l || r) return l ? HTLEFT : HTRIGHT;
        }
        if (pt.y >= height) return HTCLIENT;
        const RECT mark = icon();
        if (PtInRect(&mark, pt)) return HTSYSMENU;
        HWND child = ChildWindowFromPointEx(window, pt, CWP_SKIPINVISIBLE);
        if (!child || child == window) return HTCAPTION;
        switch (GetDlgCtrlID(child)) {
        case IDC_TITLE_MINIMIZE: return HTMINBUTTON;
        case IDC_TITLE_MAXIMIZE: return HTMAXBUTTON;
        case IDC_TITLE_CLOSE: return HTCLOSE;
        case IDC_MENU_STATUS: return HTCAPTION;
        default: return HTCLIENT;
        }
    }
};

int buttonId(WPARAM hit) {
    switch (hit) {
    case HTMINBUTTON: return IDC_TITLE_MINIMIZE;
    case HTMAXBUTTON: return IDC_TITLE_MAXIMIZE;
    case HTCLOSE: return IDC_TITLE_CLOSE;
    default: return 0;
    }
}

// 保持原控件焦点，按下后移出按钮再松开时取消操作。
struct FrameState {
    HWND hot = nullptr;
    HWND pressed = nullptr;
    HFONT font = nullptr;
    bool roundCorners = false;

    ~FrameState() { DeleteObject(font); }

    void updateFont(HWND window) {
        DeleteObject(font);
        font = makeUiFont(window, 12, FW_NORMAL, L"Segoe MDL2 Assets");
    }

    void hover(HWND next) {
        if (hot == next) return;
        if (hot) InvalidateRect(hot, nullptr, FALSE);
        hot = next;
        if (hot) InvalidateRect(hot, nullptr, FALSE);
    }

    void draw(const DRAWITEMSTRUCT& item) const {
        const auto px = [&](int n) { return scaled(item.hwndItem, n); };
        const bool over = hot == item.hwndItem;
        const bool down = over && pressed == hot;
        const bool close = item.CtlID == IDC_TITLE_CLOSE;
        HDC dc = item.hDC;
        RECT r = item.rcItem;
        ui::fill(dc, r, ui::surface);
        if (over) {
            const auto fill = close ? (down ? RGB(151, 32, 49) : ui::danger)
                                    : (down ? ui::line : ui::soft);
            InflateRect(&r, -px(2), 0);
            ui::box(dc, r, fill, fill, px(7));
        }
        const wchar_t glyph = close ? L'\uE8BB' : item.CtlID == IDC_TITLE_MINIMIZE ? L'\uE921' :
                              IsZoomed(GetParent(item.hwndItem)) ? L'\uE923' : L'\uE922';
        ui::symbol(dc, r, font, glyph, over ? (close ? ui::surface : ui::accent) : ui::ink);
    }
};

LRESULT CALLBACK titleProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    auto& buttons = *reinterpret_cast<FrameState*>(data);
    switch (msg) {
    case WM_NCCALCSIZE:
        // 最大化时系统会把调整大小的边框放到工作区以外，客户区需排除这部分。
        if (IsZoomed(window)) {
            RECT& bounds = *reinterpret_cast<RECT*>(lp);
            const RECT outer = bounds;
            DefSubclassProc(window, msg, wp, lp);
            bounds.top = outer.top + (bounds.left - outer.left);
        }
        return 0;
    case WM_NCHITTEST: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(window, &pt);
        return TitleBar(window).hitTest(pt);
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) TitleBar(window).layout();
        break;
    case WM_ACTIVATE:
        InvalidateRect(window, nullptr, FALSE);
        break;
    case WM_DPICHANGED: {
        buttons.updateFont(window);
        const LRESULT result = DefSubclassProc(window, msg, wp, lp);
        TitleBar(window).layout();
        return result;
    }
    case WM_NCMOUSEMOVE: {
        const int control = buttonId(wp);
        buttons.hover(control ? GetDlgItem(window, control) : nullptr);
        if (control) {
            TRACKMOUSEEVENT track{sizeof(track), TME_NONCLIENT | TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
        }
        break;
    }
    case WM_NCMOUSELEAVE:
        if (!buttons.pressed) buttons.hover(nullptr);
        break;
    case WM_NCLBUTTONDBLCLK:
    case WM_NCLBUTTONDOWN:
        if (const int control = buttonId(wp)) {
            HWND button = GetDlgItem(window, control);
            if (!button) break;
            buttons.pressed = button;
            buttons.hover(button);
            SetCapture(window);
            InvalidateRect(button, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (buttons.pressed) {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            HWND button = buttons.pressed;
            const int control = GetDlgCtrlID(button);
            const bool inside = buttonId(TitleBar(window).hitTest(pt)) == control;
            buttons.hover(inside ? buttons.pressed : nullptr);
            if (msg == WM_LBUTTONUP) {
                ReleaseCapture();
                if (inside) SendMessageW(window, WM_COMMAND, MAKEWPARAM(control, BN_CLICKED),
                                         reinterpret_cast<LPARAM>(button));
            }
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        buttons.pressed = nullptr;
        buttons.hover(nullptr);
        break;
    case WM_COMMAND:
        if (HIWORD(wp) != BN_CLICKED) break;
        switch (LOWORD(wp)) {
        case IDC_TITLE_CLOSE: return SendMessageW(window, WM_CLOSE, 0, 0);
        case IDC_TITLE_MINIMIZE: return SendMessageW(window, WM_SYSCOMMAND, SC_MINIMIZE, 0);
        case IDC_TITLE_MAXIMIZE: return SendMessageW(window, WM_SYSCOMMAND, IsZoomed(window) ? SC_RESTORE : SC_MAXIMIZE, 0);
        }
        break;
    case WM_DRAWITEM:
        if (wp == IDC_TITLE_MINIMIZE || wp == IDC_TITLE_MAXIMIZE || wp == IDC_TITLE_CLOSE) {
            buttons.draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
            return TRUE;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(window, titleProc, id);
        delete &buttons;
        break;
    }
    return DefSubclassProc(window, msg, wp, lp);
}

} // 匿名命名空间

void initTitleBar(HWND window) {
    auto* buttons = new FrameState();
    buttons->updateFont(window);
    if (!SetWindowSubclass(window, titleProc, 1, reinterpret_cast<DWORD_PTR>(buttons))) {
        delete buttons;
        return;
    }
    // 让系统裁切圆角，关闭原生描边以免叠线。不支持圆角的系统沿用直角边框。
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    buttons->roundCorners = SUCCEEDED(DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE,
                                                           &corners, sizeof(corners)));
    const COLORREF none = DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(window, DWMWA_BORDER_COLOR, &none, sizeof(none));
    SetWindowPos(window, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    TitleBar(window).layout();
}

void paintWindowFrame(HWND window, HDC dc, HFONT titleFont) {
    const TitleBar bar(window);
    ui::fill(dc, {0, 0, bar.width, bar.height}, ui::surface);
    ui::fill(dc, {0, bar.height, bar.width, bar.height + 1}, ui::line);
    const RECT icon = bar.icon();
    ui::drawLogo(dc, icon);
    wchar_t title[128]{};
    GetWindowTextW(window, title, static_cast<int>(std::size(title)));
    const int end = bar.main ? bar.toolsEnd() - bar.px(316) : bar.buttons;
    ui::text(dc, {icon.right + bar.px(bar.main ? 13 : 10), 0, end, bar.height}, titleFont, title, ui::ink, DT_LEFT);
    if (bar.main) {
        for (int x : {bar.toolsEnd() - bar.px(198), bar.buttons - bar.px(15)})
            ui::fill(dc, {x, bar.height / 2 - bar.px(10), x + 1, bar.height / 2 + bar.px(10)}, ui::line);
    }
    if (!IsZoomed(window)) {
        DWORD_PTR data = 0;
        const bool rounded = GetWindowSubclass(window, titleProc, 1, &data) &&
                             reinterpret_cast<FrameState*>(data)->roundCorners;
        ui::drawWindowBorder(dc, bar.client, GetDpiForWindow(window), GetActiveWindow() == window, rounded);
    }
}
