#include "dialog.h"
#include "theme.h"
#include <algorithm>
#include <windowsx.h>

namespace {
int px(HWND window, int value) {
    return MulDiv(value, GetDpiForWindow(window), 96);
}

struct Appearance {
    HWND active;
    bool contrast{};
    bool dark{};
    HFONT heading{}, label{}, body{};
    HICON icon{};
    HBRUSH background{};
    COLORREF surface{}, text{}, secondary{};

    void updateColors() {
        const auto& colors = theme::colors();
        contrast = colors.contrast;
        dark = colors.dark;
        surface = colors.surface;
        text = colors.text;
        secondary = colors.secondary;
        if (background) DeleteObject(background);
        background = CreateSolidBrush(surface);
    }

    void init(HWND dialog) {
        updateColors();
        auto font = [&](int size, int weight) {
            return CreateFontW(-px(dialog, size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH, L"Segoe UI");
        };
        heading = font(21, FW_SEMIBOLD);
        label = font(14, FW_SEMIBOLD);
        body = font(14, FW_NORMAL);
        const int edge = px(dialog, 28);
        icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_TABORA),
                                            IMAGE_ICON, edge, edge, LR_SHARED));
    }

    ~Appearance() {
        DeleteObject(heading);
        DeleteObject(label);
        DeleteObject(body);
        DeleteObject(background);
    }
};

void placeDialog(HWND dialog, HWND active) {
    RECT bounds{}, owner{};
    GetWindowRect(dialog, &bounds);
    GetWindowRect(active, &owner);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(active, MONITOR_DEFAULTTONEAREST), &info);
    const auto& work = info.rcWork;
    const LONG w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    const LONG x = std::clamp((owner.left + owner.right - w) / 2, work.left, std::max(work.left, work.right - w));
    const LONG y = std::clamp((owner.top + owner.bottom - h) / 2, work.top, std::max(work.top, work.bottom - h));
    SetWindowPos(dialog, HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    const int diameter = px(dialog, 24);
    HRGN shape = CreateRoundRectRgn(0, 0, w + 1, h + 1, diameter, diameter);
    if (!SetWindowRgn(dialog, shape, FALSE)) DeleteObject(shape);
}

void paintButton(const DRAWITEMSTRUCT& item, const Appearance& style) {
    HWND button = item.hwndItem;
    HDC dc = item.hDC;
    RECT r = item.rcItem;
    const bool cancel = item.CtlID == IDCANCEL;
    const bool primary = item.CtlID == IDYES;
    const bool down = item.itemState & ODS_SELECTED;
    const bool focused = (item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT);
    COLORREF fill = style.surface, ink = style.text;
    COLORREF line = style.dark ? RGB(86, 89, 96) : RGB(197, 204, 214);
    if (style.contrast) {
        line = style.text;
        if (down || primary) {
            fill = GetSysColor(COLOR_HIGHLIGHT);
            ink = GetSysColor(COLOR_HIGHLIGHTTEXT);
        }
    } else if (primary) {
        fill = down ? RGB(24, 76, 158) : RGB(29, 99, 210);
        ink = RGB(255, 255, 255);
        line = fill;
    } else if (down) {
        fill = style.dark ? RGB(57, 60, 67) : RGB(229, 235, 244);
    }
    if (cancel && !style.contrast) line = fill;
    const int saved = SaveDC(dc);
    FillRect(dc, &r, style.background);
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, fill);
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCPenColor(dc, line);
    const int diameter = px(button, 14);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, diameter, diameter);
    if (cancel) {
        const int x = r.right / 2, y = r.bottom / 2, d = px(button, 5);
        SetDCPenColor(dc, ink);
        MoveToEx(dc, x - d, y - d, nullptr);
        LineTo(dc, x + d + 1, y + d + 1);
        MoveToEx(dc, x + d, y - d, nullptr);
        LineTo(dc, x - d - 1, y + d + 1);
    } else {
        wchar_t title[64]{};
        GetWindowTextW(button, title, ARRAYSIZE(title));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ink);
        SelectObject(dc, style.label);
        DrawTextW(dc, title, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    }
    if (focused) {
        InflateRect(&r, -px(button, 4), -px(button, 4));
        DrawFocusRect(dc, &r);
    }
    RestoreDC(dc, saved);
}

INT_PTR CALLBACK dialogProc(HWND dialog, UINT msg, WPARAM w, LPARAM l) {
    auto* style = reinterpret_cast<Appearance*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        style = reinterpret_cast<Appearance*>(l);
        SetWindowLongPtrW(dialog, DWLP_USER, l);
        placeDialog(dialog, style->active);
        style->init(dialog);
        SetWindowTextW(dialog, L"Tabora — Закрыть все окна группы?");
        SetWindowFont(GetDlgItem(dialog, IDC_BRAND), style->label, FALSE);
        SetWindowFont(GetDlgItem(dialog, IDC_HEADING), style->heading, FALSE);
        SetWindowFont(GetDlgItem(dialog, IDC_DETAIL), style->body, FALSE);
        SendMessageW(dialog, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(style->icon));
        SendMessageW(dialog, DM_SETDEFID, IDNO, 0);
        ShowWindow(dialog, SW_SHOW);
        SetForegroundWindow(dialog);
        SetFocus(GetDlgItem(dialog, IDNO));
        return FALSE;
    }
    if (!style) return FALSE;
    switch (msg) {
    case WM_THEMECHANGED:
        style->updateColors();
        RedrawWindow(dialog, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return TRUE;
    case WM_CTLCOLORSTATIC:
        SetBkColor(reinterpret_cast<HDC>(w), style->surface);
        SetTextColor(reinterpret_cast<HDC>(w), GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_DETAIL
                     ? style->secondary : style->text);
        return reinterpret_cast<INT_PTR>(style->background);
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(dialog, &ps);
        RECT r{};
        GetClientRect(dialog, &r);
        FillRect(dc, &r, style->background);
        const int diameter = px(dialog, 24);
        auto brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        auto pen = SelectObject(dc, GetStockObject(DC_PEN));
        SetDCPenColor(dc, style->contrast ? style->text : style->dark ? RGB(85, 88, 98) : RGB(205, 211, 221));
        RoundRect(dc, r.left, r.top, r.right, r.bottom, diameter, diameter);
        SelectObject(dc, pen);
        SelectObject(dc, brush);
        RECT icon{14, 8, 30, 22};
        MapDialogRect(dialog, &icon);
        const int edge = px(dialog, 28);
        DrawIconEx(dc, icon.left, icon.top, style->icon, edge, edge, 0, nullptr, DI_NORMAL);
        EndPaint(dialog, &ps);
        return TRUE;
    }
    case WM_DRAWITEM:
        paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l), *style);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w) == IDYES || LOWORD(w) == IDNO || LOWORD(w) == IDCANCEL) {
            EndDialog(dialog, LOWORD(w));
            return TRUE;
        }
        break;
    case WM_CLOSE:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
}

int confirmGroupClose(HWND bar, HWND active) {
    Appearance style{active};
    return static_cast<int>(DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CLOSE_GROUP),
                                            bar, dialogProc, reinterpret_cast<LPARAM>(&style)));
}
