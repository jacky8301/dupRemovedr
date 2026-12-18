#include "dialog_style.h"
#include <gdiplus.h>

namespace {
using namespace Gdiplus;

Color color(COLORREF rgb) {
    return Color(GetRValue(rgb), GetGValue(rgb), GetBValue(rgb));
}

void rounded(GraphicsPath& path, REAL x, REAL y, REAL w, REAL h, REAL radius) {
    const REAL d = radius * 2;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

void setupCanvas(Graphics& g, RECT rect, REAL w, REAL h) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.TranslateTransform(static_cast<REAL>(rect.left), static_cast<REAL>(rect.top));
    g.ScaleTransform((rect.right - rect.left) / w, (rect.bottom - rect.top) / h);
}

void spark(Graphics& g, REAL x, REAL y, REAL size, const Color& tint) {
    GraphicsPath p;
    p.AddBezier(x, y - size, x + 1, y - 2, x + 2, y - 1, x + size, y);
    p.AddBezier(x + size, y, x + 2, y + 1, x + 1, y + 2, x, y + size);
    p.AddBezier(x, y + size, x - 1, y + 2, x - 2, y + 1, x - size, y);
    p.AddBezier(x - size, y, x - 2, y - 1, x - 1, y - 2, x, y - size);
    SolidBrush brush(tint);
    g.FillPath(&brush, &p);
}

void sheet(Graphics& g, REAL x, REAL y, REAL angle, bool photo) {
    const auto saved = g.Save();
    g.TranslateTransform(x, y);
    g.RotateTransform(angle);
    GraphicsPath paper;
    rounded(paper, 0, 0, 82, 98, 8);
    LinearGradientBrush page(Point(0, 0), Point(0, 80), Color(255, 255, 255), Color(227, 238, 255));
    Pen outline(Color(185, 208, 255), 1.4f);
    g.FillPath(&page, &paper);
    g.DrawPath(&outline, &paper);
    if (photo) {
        GraphicsPath image;
        rounded(image, 9, 9, 64, 42, 5);
        SolidBrush sky(Color(209, 236, 255)), sun(Color(255, 181, 69));
        g.FillPath(&sky, &image);
        g.FillEllipse(&sun, 50, 15, 11, 11);
        const Point hills[] = {{9, 44}, {31, 22}, {53, 44}, {64, 34}, {73, 43}, {73, 51}, {9, 51}};
        SolidBrush mountain(Color(81, 193, 192));
        g.FillPolygon(&mountain, hills, static_cast<INT>(std::size(hills)));
    } else {
        SolidBrush text(Color(167, 193, 248));
        for (int i = 0; i < 4; ++i) {
            GraphicsPath line;
            rounded(line, 12, 14.f + 11 * i, i == 0 ? 34.f : 58.f, 5, 2.5f);
            g.FillPath(&text, &line);
        }
    }
    g.Restore(saved);
}
} // 匿名命名空间

namespace ui {

void drawWindowBorder(HDC dc, RECT rect, UINT dpi, bool active, bool roundCorners) {
    const REAL scale = dpi / 96.f;
    const REAL width = rect.right - rect.left - scale, height = rect.bottom - rect.top - scale;
    if (width <= 0 || height <= 0) return;

    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    LinearGradientBrush tint(Point(0, rect.top), Point(0, rect.bottom),
        color(active ? RGB(126, 160, 233) : RGB(178, 193, 216)),
        color(active ? RGB(173, 191, 221) : border));
    Pen pen(&tint, scale);
    // 描边中心对齐像素，避免最外侧半条线被客户区裁掉。
    const REAL inset = (scale - 1.f) / 2;
    GraphicsPath frame;
    if (roundCorners && width > 16 * scale && height > 16 * scale)
        rounded(frame, rect.left + inset, rect.top + inset, width, height, 7.5f * scale);
    else
        frame.AddRectangle(RectF(rect.left + inset, rect.top + inset, width, height));
    g.DrawPath(&pen, &frame);
}

void drawLogo(HDC dc, RECT rect) {
    Graphics g(dc);
    setupCanvas(g, rect, 40, 40);
    GraphicsPath back;
    rounded(back, 0, 0, 40, 40, 11);
    LinearGradientBrush gradient(Point(0, 0), Point(35, 40), Color(79, 135, 255), Color(38, 69, 206));
    g.FillPath(&gradient, &back);
    Pen edge(Color(200, 221, 255), 2.3f);
    GraphicsPath first;
    rounded(first, 9, 8, 16, 19, 3);
    g.DrawPath(&edge, &first);
    GraphicsPath second;
    rounded(second, 15, 13, 16, 19, 3);
    SolidBrush face(Color(255, 255, 255));
    g.FillPath(&face, &second);
    Pen mark(color(accent), 2.2f);
    mark.SetLineJoin(LineJoinRound);
    mark.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    const Point tick[] = {{19, 23}, {22, 26}, {27, 20}};
    g.DrawLines(&mark, tick, 3);
}

void drawFolderArt(HDC dc, RECT rect) {
    Graphics g(dc);
    setupCanvas(g, rect, 380, 210);
    // 透过文件夹露出文档和照片，右下角的放大镜表示内容比对。
    SolidBrush halo(Color(241, 246, 255)), shadow(Color(227, 236, 253));
    g.FillEllipse(&halo, 66, 10, 242, 183);
    g.FillEllipse(&shadow, 75, 167, 230, 24);
    Pen orbit(Color(210, 226, 255), 1.25f);
    const REAL dash[] = {4, 6};
    orbit.SetDashPattern(dash, 2);
    g.DrawEllipse(&orbit, 33, 43, 313, 116);
    spark(g, 79, 51, 10, Color(108, 158, 255));
    spark(g, 305, 75, 12, Color(255, 180, 55));
    spark(g, 281, 37, 6, Color(115, 165, 254));
    spark(g, 58, 141, 7, Color(107, 195, 195));
    SolidBrush dot(Color(155, 194, 255)), gold(Color(255, 201, 97));
    g.FillEllipse(&dot, 41, 87, 8, 8);
    g.FillEllipse(&dot, 326, 127, 8, 8);
    g.FillEllipse(&gold, 94, 118, 7, 7);

    GraphicsPath back;
    back.AddArc(104, 49, 24, 24, 180, 90);
    back.AddLine(116, 49, 153, 49);
    back.AddBezier(153, 49, 163, 49, 166, 64, 177, 64);
    back.AddLine(177, 64, 247, 64);
    back.AddArc(235, 64, 24, 24, 270, 90);
    back.AddLine(259, 76, 259, 161);
    back.AddArc(235, 149, 24, 24, 0, 90);
    back.AddLine(247, 173, 116, 173);
    back.AddArc(104, 149, 24, 24, 90, 90);
    back.CloseFigure();
    LinearGradientBrush inner(Point(104, 48), Point(260, 152), Color(81, 142, 252), Color(31, 62, 187));
    g.FillPath(&inner, &back);
    sheet(g, 121, 36, -9, false);
    sheet(g, 174, 32, 10, true);
    GraphicsPath front;
    front.AddBezier(94, 100, 92, 91, 97, 85, 106, 85);
    front.AddLine(106, 85, 258, 85);
    front.AddBezier(258, 85, 268, 85, 272, 91, 270, 100);
    front.AddLine(270, 100, 259, 162);
    front.AddBezier(259, 162, 258, 171, 252, 177, 243, 177);
    front.AddLine(243, 177, 121, 177);
    front.AddBezier(121, 177, 112, 177, 106, 171, 105, 162);
    front.CloseFigure();
    LinearGradientBrush cover(Point(101, 80), Point(124, 185), Color(104, 174, 255), Color(48, 91, 226));
    cover.SetWrapMode(WrapModeTileFlipXY);
    g.FillPath(&cover, &front);
    Pen rim(Color(145, 206, 255), 1.8f);
    g.DrawLine(&rim, 105, 86, 258, 86);
    GraphicsPath tab;
    rounded(tab, 116, 102, 35, 6, 3);
    SolidBrush light(Color(204, 230, 255));
    g.FillPath(&light, &tab);

    SolidBrush shade(Color(55, 16, 56, 159));
    g.FillEllipse(&shade, 196, 101, 76, 76);
    Pen handle(Color(33, 61, 139), 15.f);
    handle.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawLine(&handle, 258, 153, 291, 186);
    LinearGradientBrush lens(Point(210, 105), Point(268, 166), Color(250, 254, 255), Color(174, 222, 255));
    g.FillEllipse(&lens, 205, 98, 65, 65);
    Pen frame(Color(34, 66, 153), 8.f);
    g.DrawEllipse(&frame, 205, 98, 65, 65);
    Pen glint(Color(255, 255, 255), 4.5f);
    glint.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawArc(&glint, 216, 109, 42, 42, 183, 74);
}

void dropBorder(HDC dc, RECT rect, bool hot, int radius) {
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    GraphicsPath frame;
    rounded(frame, static_cast<REAL>(rect.left), static_cast<REAL>(rect.top),
            static_cast<REAL>(rect.right - rect.left - 1), static_cast<REAL>(rect.bottom - rect.top - 1),
            static_cast<REAL>(radius));
    Pen pen(color(hot ? accent : RGB(190, 208, 244)), hot ? 3.f : 1.6f);
    const REAL dashes[] = {4, 4};
    pen.SetDashPattern(dashes, 2);
    g.DrawPath(&pen, &frame);
}

void drawSwitch(HDC dc, RECT rect, bool on, bool disabled, bool hot) {
    Graphics g(dc);
    setupCanvas(g, rect, 42, 24);
    GraphicsPath track;
    rounded(track, 1, 1, 40, 22, 11);
    SolidBrush fill(color(disabled ? border : on ? (hot ? hover : accent) : (hot ? muted : faint)));
    g.FillPath(&fill, &track);
    SolidBrush knob(Color(255, 255, 255));
    g.FillEllipse(&knob, on ? 22 : 4, 4, 16, 16);
}

} // 命名空间 ui
