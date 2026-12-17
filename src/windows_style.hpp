#pragma once

#include "resource.h"
#include <windows.h>
#include <commctrl.h>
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
            rounded(dc, track, scale(20), on ? blue : hot ? edge : canvas, on ? blue : secondary);
            const int x = on ? track.right - scale(10) : track.left + scale(10);
            const int radius = scale(hot ? 7 : 6);
            const COLORREF knob = on ? card : secondary;
            rounded(dc, {x - radius, mid - radius, x + radius, mid + radius}, radius * 2, knob, knob);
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
        for (int id : {IDC_MODIFIERS, IDC_KEY, IDC_MODE}) {
            SendDlgItemMessageW(window, id, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), height);
            SendDlgItemMessageW(window, id, CB_SETITEMHEIGHT, 0, height);
        }
    }

    ~SettingsStyle() {
        if (title) DeleteObject(title);
        if (strong) DeleteObject(strong);
        if (icons) DeleteObject(icons);
    }

    INT_PTR paint(HWND window, UINT msg, WPARAM w, LPARAM l, bool error) const {
        if (highContrast) return FALSE;
        if (msg == WM_ERASEBKGND) {
            background(window, reinterpret_cast<HDC>(w));
            return TRUE;
        }
        if (msg == WM_CTLCOLORSTATIC) {
            const int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
            const HDC dc = reinterpret_cast<HDC>(w);
            const bool outer = id == IDC_HEADING || id == IDC_DESCRIPTION ||
                id == IDC_VERSION || id == IDC_CREDITS || id == IDC_STATUS;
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
