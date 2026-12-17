#pragma once

#include "resource.h"
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include <initializer_list>
#include <windowsx.h>

namespace keyturn {
// Keep the dialog's native controls, tab order, mnemonics and accessibility providers.
// Decorations use the same dialog units as windows.rc and no persistent drawing surface.
class SettingsStyle {
    static constexpr COLORREF canvas = RGB(243, 246, 251), card = RGB(255, 255, 255);
    static constexpr COLORREF ink = RGB(24, 34, 51), secondary = RGB(76, 91, 111);
    static constexpr COLORREF accent = RGB(18, 88, 186), edge = RGB(216, 224, 234);
    HFONT title{}, strong{}, icons{};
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
        const RECT logo = units(window, {16, 13, 37, 34});
        const int size = logo.right - logo.left;
        const auto image = reinterpret_cast<HICON>(SendMessageW(window, WM_GETICON, ICON_BIG, 0));
        DrawIconEx(dc, logo.left, logo.top, image, size, size, 0, nullptr, DI_NORMAL);
        const int diameter = units(window, {0, 0, 10, 0}).right;
        rounded(dc, units(window, {14, 43, 298, 125}), diameter, card, edge);
        rounded(dc, units(window, {14, 131, 298, 232}), diameter, card, edge);
        for (int y : {73, 176, 204}) {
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
        icon(58, L"\uE765"); // Keyboard
        icon(89, L"\uE70F"); // Edit
        icon(146, L"\uE774"); // Language
        icon(190, L"\uE8AB"); // Switch
        icon(218, L"\uE7E8"); // Power
        RestoreDC(dc, saved);
    }

    static void picker(const DRAWITEMSTRUCT& item) {
        const HDC dc = item.hDC;
        const int saved = SaveDC(dc);
        const bool field = (item.itemState & ODS_COMBOBOXEDIT) != 0;
        const bool selected = !field && (item.itemState & ODS_SELECTED);
        const bool focused = (item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS;
        FillRect(dc, &item.rcItem, GetSysColorBrush(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        if (item.itemID != static_cast<UINT>(-1)) {
            wchar_t value[64]{};
            const auto length = ComboBox_GetLBTextLen(item.hwndItem, item.itemID);
            if (length > 0 && length < static_cast<int>(ARRAYSIZE(value)))
                ComboBox_GetLBText(item.hwndItem, item.itemID, value);
            SelectObject(dc, GetWindowFont(item.hwndItem));
            SetTextColor(dc, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
            SetBkMode(dc, TRANSPARENT);
            RECT text = item.rcItem;
            text.left += MulDiv(field ? 8 : 10, GetDpiForWindow(item.hwndItem), 96);
            DrawTextW(dc, value, -1, &text, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        if (focused) {
            if (field) FrameRect(dc, &item.rcItem, GetSysColorBrush(COLOR_HIGHLIGHT));
            else DrawFocusRect(dc, &item.rcItem);
        }
        RestoreDC(dc, saved);
    }

    // The track and thumb share a centerline. Round caps avoid seams at fractional DPI.
    static void toggle(HDC dc, RECT track, bool on, bool hot, COLORREF blue) {
        struct DrawingSession {
            ULONG_PTR token{};
            DrawingSession() {
                Gdiplus::GdiplusStartupInput input;
                Gdiplus::GdiplusStartup(&token, &input, nullptr);
            }
            ~DrawingSession() { if (token) Gdiplus::GdiplusShutdown(token); }
        };
        static DrawingSession session;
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
    void refresh(HWND window) {
        HIGHCONTRASTW contrast{sizeof(contrast)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
        highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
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
        const int height = units(window, {0, 0, 0, 12}).bottom;
        const int rowHeight = units(window, {0, 0, 0, 15}).bottom;
        for (int id : {IDC_MODIFIERS, IDC_KEY, IDC_MODE}) {
            SendDlgItemMessageW(window, id, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), height);
            SendDlgItemMessageW(window, id, CB_SETITEMHEIGHT, 0, rowHeight);
        }
    }

    ~SettingsStyle() {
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
            const bool outer = id == IDC_HEADING || id == IDC_VERSION || id == IDC_CREDITS || id == IDC_STATUS;
            const COLORREF fill = outer ? canvas : card;
            SetBkColor(dc, fill);
            SetTextColor(dc, id == IDC_STATUS && error ? RGB(169, 34, 38) :
                (outer && id != IDC_HEADING) || id == IDC_HINT || id == IDC_LAYOUTS ? secondary : ink);
            return reinterpret_cast<INT_PTR>(brush(dc, fill));
        }
        if (msg == WM_NOTIFY) {
            const auto* header = reinterpret_cast<const NMHDR*>(l);
            if (header->code == NM_CUSTOMDRAW && (header->idFrom == IDC_SWITCH_LAYOUT ||
                header->idFrom == IDC_STARTUP || header->idFrom == IDOK || header->idFrom == IDCANCEL)) {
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
