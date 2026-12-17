#pragma once

#include "resource.h"
#include "github_mark.h"
#include "settings_theme.hpp"
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <initializer_list>
#include <windowsx.h>

namespace keyturn {
constexpr COLORREF winColor(unsigned rgb) {
    return RGB(rgb >> 16, (rgb >> 8) & 255, rgb & 255);
}

// Keep the dialog's native controls, tab order, mnemonics and accessibility providers.
// Decorations use the same dialog units as windows.rc and no persistent drawing surface.
class SettingsStyle {
    static constexpr COLORREF canvas = winColor(theme::canvas), card = winColor(theme::card);
    static constexpr COLORREF ink = winColor(theme::ink), secondary = winColor(theme::secondary);
    static constexpr COLORREF accent = winColor(theme::accent), edge = winColor(theme::edge);
    HFONT title{}, strong{}, icons{};
    HICON github{};
    bool highContrast{};

    static RECT units(HWND window, RECT r) {
        MapDialogRect(window, &r);
        return r;
    }

    static HBRUSH brush(HDC dc, COLORREF color) {
        SetDCBrushColor(dc, color);
        return GetStockBrush(DC_BRUSH);
    }

    static void rounded(HDC dc, RECT r, int diameter, COLORREF fill, COLORREF outline) {
        SelectObject(dc, brush(dc, fill));
        SelectObject(dc, GetStockPen(DC_PEN));
        SetDCPenColor(dc, outline);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, diameter, diameter);
    }

    void background(HWND window, HDC dc) const {
        const int saved = SaveDC(dc);
        RECT frame;
        GetClientRect(window, &frame);
        FillRect(dc, &frame, brush(dc, canvas));
        const int diameter = units(window, {0, 0, 10, 0}).right;
        rounded(dc, units(window, {14, 33, 298, 115}), diameter, card, edge);
        rounded(dc, units(window, {14, 121, 298, 222}), diameter, card, edge);
        for (int y : {63, 166, 194}) {
            RECT line = units(window, {26, y, 286, y});
            ++line.bottom;
            FillRect(dc, &line, brush(dc, edge));
        }
        SelectObject(dc, icons);
        SetTextColor(dc, accent);
        SetBkMode(dc, TRANSPARENT);
        auto icon = [&](int y, const wchar_t* glyph) {
            RECT r = units(window, {24, y - 8, 39, y + 8});
            DrawTextW(dc, glyph, 1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        };
        icon(48, L"\uE765"); // Keyboard
        icon(79, L"\uE70F"); // Edit
        icon(136, L"\uE774"); // Language
        icon(180, L"\uE8AB"); // Switch
        icon(208, L"\uE7E8"); // Power
        RestoreDC(dc, saved);
    }

    static void ensureGraphics() {
        struct DrawingSession {
            ULONG_PTR token{};
            DrawingSession() {
                Gdiplus::GdiplusStartupInput input;
                Gdiplus::GdiplusStartup(&token, &input, nullptr);
            }
            ~DrawingSession() { if (token) Gdiplus::GdiplusShutdown(token); }
        };
        static DrawingSession session;
    }

    // Only the closed field is custom painted. The OS still owns the popup,
    // keyboard navigation, type-ahead, accessibility and scroll handling.
    static void field(HWND control, HDC dc) {
        const int dpi = GetDpiForWindow(control);
        const auto scale = [dpi](int value) { return MulDiv(value, dpi, 96); };
        const bool active = GetFocus() == control || ComboBox_GetDroppedState(control);
        RECT r;
        GetClientRect(control, &r);
        const int saved = SaveDC(dc);
        FillRect(dc, &r, brush(dc, card));
        ensureGraphics();
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const float unit = dpi / 96.0f;
            const float weight = active ? 2 * unit : unit;
            const float a = (weight - 1) / 2, b = r.right - 1 - a, c = r.bottom - 1 - a;
            const float d = 10 * unit;
            Gdiplus::GraphicsPath path;
            path.AddArc(a, a, d, d, 180, 90);
            path.AddArc(b - d, a, d, d, 270, 90);
            path.AddArc(b - d, c - d, d, d, 0, 90);
            path.AddArc(a, c - d, d, d, 90, 90);
            path.CloseFigure();
            Gdiplus::Color color;
            color.SetFromCOLORREF(active ? accent : winColor(theme::field));
            Gdiplus::Pen outline(color, weight);
            g.DrawPath(&outline, &path);
            color.SetFromCOLORREF(secondary);
            Gdiplus::Pen arrow(color, 1.4f * unit);
            arrow.SetLineJoin(Gdiplus::LineJoinRound);
            const float x = r.right - 16 * unit, y = r.bottom * 0.5f;
            const Gdiplus::PointF points[] = {{x - 4 * unit, y - 2 * unit}, {x, y + 2 * unit},
                                             {x + 4 * unit, y - 2 * unit}};
            g.DrawLines(&arrow, points, 3);
        }
        wchar_t value[64];
        GetWindowTextW(control, value, ARRAYSIZE(value));
        SelectObject(dc, GetWindowFont(control));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ink);
        r.left += scale(11);
        r.right -= scale(28);
        DrawTextW(dc, value, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        RestoreDC(dc, saved);
    }

    static LRESULT CALLBACK pickerProc(HWND control, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
        if (msg == WM_NCDESTROY) RemoveWindowSubclass(control, pickerProc, id);
        if (!reinterpret_cast<const SettingsStyle*>(data)->highContrast) {
            switch (msg) {
            case WM_ERASEBKGND: return TRUE;
            case WM_PRINTCLIENT:
                field(control, reinterpret_cast<HDC>(w));
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT paint;
                const HDC dc = BeginPaint(control, &paint);
                field(control, dc);
                EndPaint(control, &paint);
                return 0;
            }
            case WM_SETFOCUS: case WM_KILLFOCUS: case CB_SETCURSEL:
                InvalidateRect(control, nullptr, FALSE);
                break;
            }
        }
        return DefSubclassProc(control, msg, w, l);
    }

    void picker(const DRAWITEMSTRUCT& item) const {
        const bool closed = (item.itemState & ODS_COMBOBOXEDIT) != 0;
        if (closed && !highContrast) {
            InvalidateRect(item.hwndItem, nullptr, FALSE);
            return;
        }
        const HDC dc = item.hDC;
        const int saved = SaveDC(dc);
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const auto scale = [dpi = GetDpiForWindow(item.hwndItem)](int value) { return MulDiv(value, dpi, 96); };
        const bool detailed = !closed && item.CtlID == IDC_MODE;
        const auto fill = highContrast ? GetSysColor(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW) :
            selected ? RGB(227, 239, 255) : card;
        FillRect(dc, &item.rcItem, brush(dc, fill));
        if (item.itemID != static_cast<UINT>(-1)) {
            wchar_t value[64]{};
            const auto length = ComboBox_GetLBTextLen(item.hwndItem, item.itemID);
            if (length > 0 && length < static_cast<int>(ARRAYSIZE(value)))
                ComboBox_GetLBText(item.hwndItem, item.itemID, value);
            SetBkMode(dc, TRANSPARENT);
            const auto textColor = highContrast ? GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT) : ink;
            SetTextColor(dc, textColor);
            SelectObject(dc, detailed ? strong : GetWindowFont(item.hwndItem));
            RECT text = item.rcItem;
            text.left += scale(12);
            text.right -= scale(5);
            if (selected && !highContrast) {
                RECT marker{scale(3), text.top + scale(7), scale(6), text.bottom - scale(7)};
                FillRect(dc, &marker, brush(dc, accent));
            }
            const UINT flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
            if (detailed) text.bottom = (text.top + text.bottom) / 2 + scale(3);
            DrawTextW(dc, value, -1, &text, flags);
            if (detailed) {
                text.top = text.bottom - scale(6);
                text.bottom = item.rcItem.bottom;
                SelectObject(dc, GetWindowFont(item.hwndItem));
                SetTextColor(dc, highContrast ? textColor : secondary);
                DrawTextW(dc, reinterpret_cast<const wchar_t*>(item.itemData), -1, &text, flags);
            }
        }
        if (highContrast && (item.itemState & ODS_FOCUS)) DrawFocusRect(dc, &item.rcItem);
        RestoreDC(dc, saved);
    }

    // The track and thumb share a centerline. Round caps avoid seams at fractional DPI.
    static void toggle(HDC dc, RECT track, bool on, bool hot, COLORREF blue) {
        ensureGraphics();
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        const float radius = (track.bottom - track.top) * 0.5f;
        const float left = track.left + radius, right = track.right - radius, y = track.top + radius;
        Gdiplus::Color color;
        color.SetFromCOLORREF(on ? blue : secondary);
        Gdiplus::Pen stroke(color, radius * 2);
        stroke.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapFlat);
        graphics.DrawLine(&stroke, left, y, right, y);
        if (!on) {
            color.SetFromCOLORREF(hot ? edge : canvas);
            stroke.SetColor(color);
            stroke.SetWidth(radius * 1.8f);
            graphics.DrawLine(&stroke, left, y, right, y);
        }
        const float thumb = radius * (hot ? 0.7f : 0.6f);
        color.SetFromCOLORREF(on ? card : secondary);
        Gdiplus::SolidBrush fill(color);
        graphics.FillEllipse(&fill, (on ? right : left) - thumb, y - thumb, thumb * 2, thumb * 2);
    }

    void button(const NMCUSTOMDRAW& draw) const {
        const HWND control = draw.hdr.hwndFrom;
        const HDC dc = draw.hdc;
        const int saved = SaveDC(dc);
        const bool primary = draw.hdr.idFrom == IDOK;
        const bool action = primary || draw.hdr.idFrom == IDCANCEL;
        const bool hot = (draw.uItemState & CDIS_HOT) != 0;
        const bool down = (draw.uItemState & CDIS_SELECTED) != 0;
        const bool focus = (draw.uItemState & CDIS_FOCUS) != 0 &&
            !(SendMessageW(control, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
        const auto scale = [dpi = GetDpiForWindow(control)](int value) { return MulDiv(value, dpi, 96); };
        if (draw.hdr.idFrom == IDC_WEBSITE || draw.hdr.idFrom == IDC_GITHUB) {
            FillRect(dc, &draw.rc, brush(dc, canvas));
            if (hot || down) rounded(dc, draw.rc, scale(10), down ? edge : RGB(228, 235, 246), edge);
            if (draw.hdr.idFrom == IDC_WEBSITE) {
                RECT box = draw.rc;
                SelectObject(dc, icons);
                SetTextColor(dc, ink);
                SetBkMode(dc, TRANSPARENT);
                DrawTextW(dc, L"\uE77B", 1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                const int size = scale(20);
                DrawIconEx(dc, (draw.rc.right - size) / 2, (draw.rc.bottom - size) / 2,
                           github, size, size, 0, nullptr, DI_NORMAL);
            }
            if (focus) DrawFocusRect(dc, &draw.rc);
            RestoreDC(dc, saved);
            return;
        }
        wchar_t text[96];
        GetWindowTextW(control, text, ARRAYSIZE(text));
        RECT r = draw.rc;
        FillRect(dc, &r, brush(dc, action ? canvas : card));
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, primary ? strong : GetWindowFont(control));
        SetTextColor(dc, primary ? card : ink);
        UINT flags = DT_VCENTER | DT_SINGLELINE;
        if (SendMessageW(control, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL) flags |= DT_HIDEPREFIX;
        const COLORREF blue = down ? RGB(14, 65, 143) : hot ? RGB(24, 103, 207) : accent;
        if (action) {
            rounded(dc, r, scale(9), primary ? blue : down ? edge : hot ? canvas : card,
                    primary ? blue : RGB(186, 197, 212));
            DrawTextW(dc, text, -1, &r, flags | DT_CENTER);
        } else {
            const bool on = Button_GetCheck(control) == BST_CHECKED;
            const int mid = (r.top + r.bottom) / 2;
            RECT track{r.right - scale(43), mid - scale(10), r.right - scale(3), mid + scale(10)};
            toggle(dc, track, on, hot, blue);
            r.right = track.left - scale(9);
            r.left += scale(3);
            DrawTextW(dc, text, -1, &r, flags);
            SetTextColor(dc, secondary);
            DrawTextW(dc, on ? L"On" : L"Off", -1, &r, flags | DT_RIGHT);
        }
        if (focus) {
            r = draw.rc;
            InflateRect(&r, -2, -2);
            DrawFocusRect(dc, &r);
        }
        RestoreDC(dc, saved);
    }

public:
    static bool inHeader(HWND window, POINT point) {
        const auto drag = units(window, {0, 0, 246, 33});
        return PtInRect(&drag, point) != FALSE;
    }

    void refresh(HWND window) {
        HIGHCONTRASTW contrast{sizeof(contrast)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
        highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
        // Windows 11 can blend the standard caption into the settings surface.
        // Earlier versions retain the system caption and all non-client controls.
        const COLORREF caption = highContrast ? DWMWA_COLOR_DEFAULT : canvas;
        const COLORREF text = highContrast ? DWMWA_COLOR_DEFAULT : ink;
        DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &text, sizeof(text));
        InvalidateRect(window, nullptr, TRUE);
    }

    void fonts(HWND window) {
        LOGFONTW spec{};
        GetObjectW(GetWindowFont(window), sizeof(spec), &spec);
        const int size = spec.lfHeight;
        spec.lfWeight = FW_SEMIBOLD;
        HFONT oldTitle = title, oldStrong = strong;
        strong = CreateFontIndirectW(&spec);
        spec.lfHeight = MulDiv(size, 17, 10);
        title = CreateFontIndirectW(&spec);
        SetWindowFont(GetDlgItem(window, IDC_HEADING), title, FALSE);
        for (int id : {IDC_SHORTCUT, IDC_ACTION_LABEL, IDC_LAYOUT_LABEL})
            SetWindowFont(GetDlgItem(window, id), strong, FALSE);
        if (oldTitle) DeleteObject(oldTitle);
        if (oldStrong) DeleteObject(oldStrong);
        if (icons) DeleteObject(icons);
        wcscpy_s(spec.lfFaceName, L"Segoe MDL2 Assets");
        spec.lfWeight = FW_NORMAL;
        spec.lfHeight = MulDiv(size, 14, 10);
        icons = CreateFontIndirectW(&spec);
        if (github) DestroyIcon(github);
        const int sizePx = MulDiv(20, GetDpiForWindow(window), 96);
        github = CreateIconFromResourceEx(const_cast<BYTE*>(githubMark), sizeof(githubMark), TRUE,
                                          0x00030000, sizePx, sizePx, LR_DEFAULTCOLOR);
        const int height = units(window, {0, 0, 0, 12}).bottom;
        const int rowHeight = units(window, {0, 0, 0, 15}).bottom;
        const int detailHeight = units(window, {0, 0, 0, 25}).bottom;
        for (int id : {IDC_MODIFIERS, IDC_KEY, IDC_MODE, IDC_WORD_LIMIT}) {
            const HWND control = GetDlgItem(window, id);
            SetWindowSubclass(control, pickerProc, 1, reinterpret_cast<DWORD_PTR>(this));
            SendMessageW(control, CB_SETITEMHEIGHT, 0, id == IDC_MODE ? detailHeight : rowHeight);
            SendMessageW(control, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), height);
            COMBOBOXINFO info{sizeof(info)};
            if (GetComboBoxInfo(control, &info)) {
                const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUNDSMALL;
                DwmSetWindowAttribute(info.hwndList, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
            }
        }
    }

    ~SettingsStyle() {
        if (github) DestroyIcon(github);
        if (title) DeleteObject(title);
        if (strong) DeleteObject(strong);
        if (icons) DeleteObject(icons);
    }

    INT_PTR paint(HWND window, UINT msg, WPARAM w, LPARAM l, bool error) const {
        if (msg == WM_DRAWITEM) {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(l);
            if (item.CtlType != ODT_COMBOBOX) return FALSE;
            picker(item);
            return TRUE;
        }
        if (highContrast) return FALSE;
        if (msg == WM_ERASEBKGND) {
            background(window, reinterpret_cast<HDC>(w));
            return TRUE;
        }
        if (msg == WM_CTLCOLORSTATIC) {
            const int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
            const HDC dc = reinterpret_cast<HDC>(w);
            const bool outer = id == IDC_HEADING || id == IDC_VERSION || id == IDC_STATUS;
            const COLORREF fill = outer ? canvas : card;
            SetBkColor(dc, fill);
            SetTextColor(dc, id == IDC_STATUS && error ? RGB(169, 34, 38) :
                (outer && id != IDC_HEADING) || id == IDC_HINT || id == IDC_LAYOUTS ? secondary : ink);
            return reinterpret_cast<INT_PTR>(brush(dc, fill));
        }
        if (msg == WM_NOTIFY) {
            const auto* header = reinterpret_cast<const NMHDR*>(l);
            if (header->code == NM_CUSTOMDRAW && (header->idFrom == IDC_SWITCH_LAYOUT ||
                header->idFrom == IDC_STARTUP || header->idFrom == IDC_WEBSITE || header->idFrom == IDC_GITHUB ||
                header->idFrom == IDOK || header->idFrom == IDCANCEL)) {
                const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(l);
                if (draw.dwDrawStage != CDDS_PREPAINT) return FALSE;
                button(draw);
                SetWindowLongPtrW(window, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
                return TRUE;
            }
        }
        return FALSE;
    }
};
} // namespace keyturn
