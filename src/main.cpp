#include "recovery.h"
#include "dialog.h"
#include "theme.h"
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <algorithm>
#include <list>
#include <string>
#include <vector>

static_assert(sizeof(void*) == 8, "Tabora requires x64");

namespace {
constexpr wchar_t panelClass[] = L"Tabora.Tabs";
constexpr wchar_t controllerClass[] = L"Tabora.Controller";
constexpr UINT trayEvent = WM_APP + 1, frameDone = WM_APP + 2;
constexpr UINT_PTR refreshTimer = 1, dragTimer = 2;
constexpr ULONGLONG holdMs = 500;
HWND controller{}, hint{};
HANDLE dragClock{};
HWINEVENTHOOK moveHook{}, locationHook{};
UINT taskbarCreated{};
NOTIFYICONDATAW tray{};

int width(RECT r) { return r.right - r.left; }
int height(RECT r) { return r.bottom - r.top; }
int scale(HWND window, int value) { return MulDiv(value, GetDpiForWindow(window), 96); }
RECT workArea(HWND window) {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
    return info.rcWork;
}

struct Tab {
    HWND window;
    DWORD pid{};
    std::wstring title;
    HICON icon{};

    explicit Tab(HWND hwnd) : window(hwnd) {
        GetWindowThreadProcessId(window, &pid);
        DWORD_PTR result{};
        SendMessageTimeoutW(window, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &result);
        icon = reinterpret_cast<HICON>(result);
        if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICONSM));
        if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON));
        if (!icon) icon = LoadIconW(nullptr, IDI_APPLICATION);
        updateTitle();
    }

    bool exists() const {
        DWORD current{};
        return GetWindowThreadProcessId(window, &current) && current == pid;
    }

    bool updateTitle() {
        wchar_t text[1024]{};
        if (!GetWindowTextW(window, text, ARRAYSIZE(text))) lstrcpyW(text, L"Окно");
        if (title == text) return false;
        title = text;
        return true;
    }
};

struct Group {
    HWND bar{}, active{};
    RECT rect{};
    std::vector<Tab> tabs;
    int first{};
    int pressed{-1};
    POINT start{};
    RECT original{};
    bool dragging{}, movePending{}, moveQueued{};
    POINT destination{}, barOffset{};
    bool closePressed{}, closeHot{};

    int index(HWND window) const {
        for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
            if (tabs[i].window == window) return i;
        return -1;
    }
};
std::list<Group> groups;

Group* findGroup(HWND window) {
    for (auto& group : groups)
        if (group.bar == window || group.index(window) >= 0) return &group;
    return nullptr;
}

bool eligible(HWND window) {
    if (!window || !IsWindowEnabled(window) || !IsWindowVisible(window) || IsIconic(window) ||
        GetWindow(window, GW_OWNER) ||
        IsHungAppWindow(window) || window == GetShellWindow()) return false;
    const auto style = GetWindowLongPtrW(window, GWL_STYLE);
    const auto extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & WS_CAPTION) != WS_CAPTION || !(style & WS_THICKFRAME) || (style & WS_CHILD) ||
        (extended & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST))) return false;
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId()) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    HANDLE token{};
    TOKEN_ELEVATION elevation{};
    DWORD size{};
    bool allowed = OpenProcessToken(process, TOKEN_QUERY, &token) &&
                   GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
                   !elevation.TokenIsElevated;
    if (token) CloseHandle(token);
    CloseHandle(process);
    return allowed;
}

bool position(HWND window, RECT r, bool show, bool activate = false) {
    UINT flags = SWP_ASYNCWINDOWPOS | SWP_NOOWNERZORDER;
    if (!activate) flags |= SWP_NOACTIVATE;
    flags |= show ? SWP_SHOWWINDOW : SWP_NOZORDER;
    return SetWindowPos(window, HWND_TOP, r.left, r.top, width(r), height(r), flags);
}

bool reveal(HWND window, RECT r, bool activate) {
    if (!IsWindow(window)) return false;
    if (IsIconic(window) || IsZoomed(window)) ShowWindowAsync(window, SW_RESTORE);
    if (!position(window, r, true, activate) && !ShowWindowAsync(window, SW_SHOWNOACTIVATE)) return false;
    recovery::release(window);
    if (activate) SetForegroundWindow(window);
    return true;
}

void syncBar(Group& g) {
    // Moving a disabled owner in the Z order also moves its confirmation
    // behind the application. Leave the pair alone until the user responds.
    if (!IsWindowEnabled(g.bar)) return;
    if (!IsWindowVisible(g.active) || IsIconic(g.active)) {
        if (IsWindowVisible(g.bar)) ShowWindow(g.bar, SW_HIDE);
        return;
    }
    // GetWindowRect includes invisible resize borders. Keep it for positioning
    // applications, but use the composited frame for the panel.
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(g.active, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) ||
        IsRectEmpty(&frame)) frame = g.rect;
    const int h = scale(g.bar, 36);
    RECT desired{frame.left, frame.top - h, frame.right, frame.top};
    RECT actual{};
    GetWindowRect(g.bar, &actual);
    const bool foreground = GetForegroundWindow() == g.active;
    const bool adjacent = GetWindow(g.active, foreground ? GW_HWNDPREV : GW_HWNDNEXT) == g.bar;
    if (!IsWindowVisible(g.bar) || !EqualRect(&desired, &actual) || !adjacent) {
        UINT flags = SWP_NOACTIVATE | SWP_SHOWWINDOW;
        if (adjacent) flags |= SWP_NOZORDER;
        if (width(actual) == width(desired) && height(actual) == h) flags |= SWP_NOSIZE;
        SetWindowPos(g.bar, foreground ? HWND_TOP : g.active, desired.left, desired.top,
                     width(desired), h, flags);
    }
}

// EndDeferWindowPos can wait for a foreign message loop. Keep it off Tabora's
// UI thread and give the worker a snapshot, never a pointer into the group.
struct FrameMove {
    HWND window, bar;
    POINT target, offset;
};

DWORD WINAPI moveFrame(void* data) {
    const auto frame = *static_cast<FrameMove*>(data);
    delete static_cast<FrameMove*>(data);
    constexpr UINT flags = SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER;
    if (IsWindow(frame.bar) && IsWindowVisible(frame.window) && !IsIconic(frame.window) &&
        !IsZoomed(frame.window) && !IsHungAppWindow(frame.window)) {
        HDWP batch = BeginDeferWindowPos(2);
        if (batch) batch = DeferWindowPos(batch, frame.window, nullptr,
            frame.target.x, frame.target.y, 0, 0, flags);
        if (batch) batch = DeferWindowPos(batch, frame.bar, nullptr,
            frame.target.x + frame.offset.x, frame.target.y + frame.offset.y, 0, 0, flags);
        if (batch) EndDeferWindowPos(batch);
    }
    PostMessageW(frame.bar, frameDone, reinterpret_cast<WPARAM>(frame.window), 0);
    return 0;
}

void submitMove(Group& g) {
    g.moveQueued = false;
    if (g.destination.x == g.rect.left && g.destination.y == g.rect.top) return;
    auto* frame = new FrameMove{g.active, g.bar, g.destination, g.barOffset};
    g.movePending = QueueUserWorkItem(moveFrame, frame, WT_EXECUTEDEFAULT);
    if (!g.movePending) {
        delete frame;
        SetWindowPos(g.active, nullptr, g.destination.x, g.destination.y, 0, 0,
                     SWP_ASYNCWINDOWPOS | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// Windows can coalesce mouse moves. Only sample between messages while the
// panel owns a drag, without changing the system-wide timer resolution.
void stopDragClock() {
    if (dragClock) CloseHandle(dragClock);
    dragClock = nullptr;
}

void armDragClock() {
    if (!dragClock) return;
    LARGE_INTEGER delay{};
    delay.QuadPart = -40000; // 4 ms
    if (!SetWaitableTimer(dragClock, &delay, 0, nullptr, nullptr, FALSE)) stopDragClock();
}

void moveFromPanel(Group& g, bool finalMove) {
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    const POINT next{g.original.left + pt.x - g.start.x, g.original.top + pt.y - g.start.y};
    if (!finalMove && next.x == g.destination.x && next.y == g.destination.y) return;
    g.destination = next;
    if (finalMove)
        g.destination.y = std::max(g.destination.y, workArea(g.active).top - g.barOffset.y);
    // Overwrite the pending destination instead of building up stale mouse events.
    if (g.movePending) g.moveQueued = true;
    else submitMove(g);
}

void CALLBACK followWindow(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !window) return;
    for (auto& g : groups) {
        if (g.active != window) continue;
        if (g.movePending || g.dragging || IsIconic(window) || IsZoomed(window) ||
            !GetWindowRect(window, &g.rect)) return;
        syncBar(g);
        return;
    }
}

void disband(Group& group) {
    for (const auto& tab : group.tabs) {
        if (!tab.exists()) continue;
        if (tab.window != group.active || !IsWindowVisible(tab.window))
            reveal(tab.window, group.rect, false);
        else
            recovery::release(tab.window);
    }
    DestroyWindow(group.bar);
    groups.remove_if([&](const Group& item) { return &item == &group; });
}

void closeGroup(HWND bar) {
    auto* group = findGroup(bar);
    if (!group || !IsWindowEnabled(bar)) return;
    const auto tabs = group->tabs;
    const int choice = confirmGroupClose(bar, group->active);
    if (choice != IDYES && choice != IDNO) return;

    // The modal loop may have dispatched window destruction or group changes.
    group = findGroup(bar);
    if (!group || group->bar != bar || group->tabs.size() != tabs.size()) return;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (!tabs[i].exists() || tabs[i].window != group->tabs[i].window) return;

    // Make every owner accessible before applications ask to save documents.
    disband(*group);
    if (choice == IDNO) return;
    for (const auto& tab : tabs)
        if (tab.exists() && IsWindowEnabled(tab.window)) PostMessageW(tab.window, WM_CLOSE, 0, 0);
}

void disbandAll() {
    while (!groups.empty()) disband(groups.front());
    recovery::restoreAll();
}

void selectTab(Group& g, HWND next) {
    if (next == g.active) {
        SetForegroundWindow(next);
        return;
    }
    if (!IsWindowEnabled(g.active) || !IsWindowEnabled(next) || IsHungAppWindow(next)) return;
    const auto previous = g.active;
    const bool wasHidden = !IsWindowVisible(next);
    if (!reveal(next, g.rect, true)) return;
    if (IsWindow(previous) && !recovery::hide(previous)) {
        if (wasHidden) recovery::hide(next);
        reveal(previous, g.rect, true);
        return;
    }
    g.active = next;
    g.movePending = g.moveQueued = false;
    InvalidateRect(g.bar, nullptr, FALSE);
}

void detach(Group& g, HWND window, POINT at) {
    const int index = g.index(window);
    if (index < 0 || !g.tabs[index].exists()) return;
    RECT r = g.rect;
    OffsetRect(&r, at.x - r.left - std::min(width(r) / 2, scale(window, 100)),
               at.y - r.top - scale(window, 15));
    if (g.active == window) {
        HWND other = g.tabs[index ? index - 1 : 1].window;
        if (!reveal(other, g.rect, false)) return;
        g.active = other;
        g.movePending = g.moveQueued = false;
    }
    g.tabs.erase(g.tabs.begin() + index);
    if (g.tabs.size() == 1) disband(g);
    else InvalidateRect(g.bar, nullptr, FALSE);
    reveal(window, r, true);
}

void join(HWND source, HWND target) {
    if (findGroup(source) || !eligible(source) || !eligible(target) || source == target ||
        !recovery::running()) return;
    Group* group = findGroup(target);
    if (group && target != group->active) return;
    const bool fresh = !group;
    if (fresh) {
        group = &groups.emplace_back();
        group->active = target;
        group->tabs.emplace_back(target);
        GetWindowRect(target, &group->rect);
        const RECT area = workArea(target);
        const int top = area.top + scale(target, 36);
        if (IsZoomed(target)) group->rect = area;
        if (group->rect.top < top) {
            OffsetRect(&group->rect, 0, top - group->rect.top);
            group->rect.bottom = std::min(group->rect.bottom, area.bottom);
        }
        group->bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, panelClass, L"Tabora",
            WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), group);
        if (!group->bar) {
            groups.pop_back();
            return;
        }
    }
    group->tabs.emplace_back(source);
    selectTab(*group, source);
    if (group->active != source) {
        group->tabs.pop_back();
        if (fresh) disband(*group);
        return;
    }
    syncBar(*group);
}

void refreshGroups() {
    for (auto it = groups.begin(); it != groups.end();) {
        auto& g = *it++;
        const auto removed = std::erase_if(g.tabs, [](const Tab& tab) { return !tab.exists(); });
        if (g.tabs.size() < 2) {
            disband(g);
            continue;
        }
        if (g.index(g.active) < 0) {
            g.active = g.tabs.front().window;
            g.movePending = g.moveQueued = false;
            reveal(g.active, g.rect, true);
        }
        if (g.movePending || g.dragging) continue;
        if (IsWindowVisible(g.active) && !IsIconic(g.active)) {
            recovery::release(g.active);
            RECT current{};
            if (GetWindowRect(g.active, &current)) {
                if (IsZoomed(g.active)) {
                    g.rect = workArea(g.active);
                    g.rect.top += scale(g.active, 36);
                    reveal(g.active, g.rect, true);
                } else {
                    g.rect = current;
                }
            }
        }
        for (auto& tab : g.tabs)
            if (tab.updateTitle() || removed) InvalidateRect(g.bar, nullptr, FALSE);
        syncBar(g);
    }
}

struct NativeMove {
    HWND source{}, target{};
    RECT initial{};
    ULONGLONG since{};
    bool ready{};
};
NativeMove moving;

struct Hit {
    POINT pt;
    HWND window{};
};

BOOL CALLBACK underCursor(HWND window, LPARAM data) {
    auto& hit = *reinterpret_cast<Hit*>(data);
    if (window == moving.source || window == hint || !IsWindowVisible(window) || IsIconic(window)) return TRUE;
    RECT rect{};
    if (!GetWindowRect(window, &rect) || !PtInRect(&rect, hit.pt)) return TRUE;
    DWORD cloaked{};
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked || (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TRANSPARENT)) return TRUE;
    hit.window = window;
    return FALSE;
}

HWND dropTarget(POINT pt) {
    Hit hit{pt};
    EnumWindows(underCursor, reinterpret_cast<LPARAM>(&hit));
    if (!hit.window) return nullptr;
    if (auto* group = findGroup(hit.window); group && hit.window == group->bar) return group->active;
    DWORD_PTR area{};
    if (!SendMessageTimeoutW(hit.window, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y),
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 35, &area) || area != HTCAPTION)
        return nullptr;
    if (hit.window == moving.target || eligible(hit.window)) return hit.window;
    return nullptr;
}

void cancelMove() {
    KillTimer(controller, dragTimer);
    moving = {};
    ShowWindow(hint, SW_HIDE);
}

void trackMove(bool ended) {
    if (!moving.source) return;
    if (!ended && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        // MOVESIZEEND can arrive one timer tick after the mouse button is released.
        KillTimer(controller, dragTimer);
        return;
    }
    if (!IsWindow(moving.source) || (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        cancelMove();
        return;
    }
    if (auto* group = findGroup(moving.source)) {
        if (group->active == moving.source && !IsIconic(moving.source) && !IsZoomed(moving.source)) {
            GetWindowRect(group->active, &group->rect);
            const int minY = workArea(group->active).top + scale(group->active, 36);
            if (ended && group->rect.top < minY) {
                OffsetRect(&group->rect, 0, minY - group->rect.top);
                position(group->active, group->rect, false);
            }
            syncBar(*group);
        }
        if (ended) cancelMove();
        return;
    }
    POINT pt{};
    GetCursorPos(&pt);
    RECT current{};
    if (!GetWindowRect(moving.source, &current) || width(current) != width(moving.initial) ||
        height(current) != height(moving.initial)) {
        cancelMove();
        return;
    }
    HWND target = dropTarget(pt);
    if (target != moving.target) {
        moving.target = target;
        moving.since = GetTickCount64();
        moving.ready = false;
        ShowWindow(hint, SW_HIDE);
    }
    if (target && !moving.ready && GetTickCount64() - moving.since >= holdMs) {
        moving.ready = true;
        SetWindowPos(hint, HWND_TOPMOST, pt.x - scale(target, 110), pt.y + scale(target, 24),
                     scale(target, 220), scale(target, 32), SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (ended) {
        const auto finished = moving;
        cancelMove();
        if (finished.ready && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000))
            join(finished.source, finished.target);
    }
}

void CALLBACK onMove(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG, DWORD, DWORD) {
    if (object != OBJID_WINDOW || !window) return;
    if (event == EVENT_SYSTEM_MOVESIZEEND) {
        if (moving.source == window) trackMove(true);
        return;
    }
    cancelMove();
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000) || !eligible(window)) return;
    // At MOVESIZESTART the cursor can already be ahead of the moving frame.
    // Compare the actual sizes instead of hit-testing the old frame.
    if (!GetWindowRect(window, &moving.initial)) return;
    moving.source = window;
    SetTimer(controller, dragTimer, 24, nullptr);
    trackMove(false);
}

struct Layout {
    int w, h, count, tabWidth, visible, inset, pad;
    RECT closeGroupButton;
    explicit Layout(Group& g) {
        RECT client{};
        GetClientRect(g.bar, &client);
        w = width(client);
        h = height(client);
        count = static_cast<int>(g.tabs.size());
        pad = scale(g.bar, 3);
        closeGroupButton = {w - scale(g.bar, 36), 0, w, h};
        int room = closeGroupButton.left - scale(g.bar, 24) - pad;
        const int minimum = scale(g.bar, 80);
        inset = room < count * minimum ? scale(g.bar, 24) : 0;
        room = std::max(1, room - 2 * inset);
        visible = std::clamp(room / minimum, 1, count);
        tabWidth = std::max(1, std::min(scale(g.bar, 240), room / visible));
        int active = g.index(g.active);
        g.first = std::clamp(g.first, std::max(0, active - visible + 1), std::min(active, count - visible));
    }
    RECT tab(int slot) const {
        int left = pad + inset + slot * tabWidth;
        return {left, pad, left + tabWidth - pad, h - pad};
    }
};

// The system font, icons and metrics are resolved at the panel's current DPI.
void paint(Group& g) {
    PAINTSTRUCT ps{};
    HDC screen = BeginPaint(g.bar, &ps);
    Layout layout(g);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP image = CreateCompatibleBitmap(screen, layout.w, layout.h);
    auto oldBitmap = SelectObject(dc, image);
    auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    const auto& colors = theme::colors();
    SetDCBrushColor(dc, colors.strip);
    Rectangle(dc, 0, 0, layout.w + 1, layout.h + 1);
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, GetDpiForWindow(g.bar));
    HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
    auto oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    const auto px = [&](int v) { return scale(g.bar, v); };
    for (int i = 0; i < layout.visible; ++i) {
        const auto& item = g.tabs[g.first + i];
        RECT t = layout.tab(i);
        const bool active = item.window == g.active;
        SetDCBrushColor(dc, active ? colors.active : colors.tab);
        SetTextColor(dc, active ? colors.activeText : colors.text);
        RoundRect(dc, t.left, t.top, t.right, t.bottom, px(10), px(10));
        const int icon = px(16);
        DrawIconEx(dc, t.left + px(8), (layout.h - icon) / 2, item.icon, icon, icon, 0, nullptr, DI_NORMAL);
        RECT label{t.left + px(30), t.top, t.right - px(25), t.bottom};
        DrawTextW(dc, item.title.c_str(), -1, &label,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        RECT close{t.right - px(24), t.top, t.right - px(2), t.bottom};
        DrawTextW(dc, L"×", 1, &close, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
    SetTextColor(dc, colors.text);
    if (layout.inset) {
        RECT arrow{0, 0, layout.inset, layout.h};
        DrawTextW(dc, L"‹", 1, &arrow, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        OffsetRect(&arrow, layout.inset + layout.visible * layout.tabWidth, 0);
        DrawTextW(dc, L"›", 1, &arrow, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
    const RECT button = layout.closeGroupButton;
    if (g.closeHot) {
        SetDCBrushColor(dc, colors.contrast ? colors.active :
                            g.closePressed ? RGB(170, 30, 25) : RGB(196, 43, 28));
        FillRect(dc, &button, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    const int cx = (button.left + button.right) / 2, cy = layout.h / 2, radius = px(5);
    const COLORREF hoverText = colors.contrast ? colors.activeText : RGB(255, 255, 255);
    HPEN cross = CreatePen(PS_SOLID, px(1), g.closeHot ? hoverText : colors.text);
    SelectObject(dc, cross);
    MoveToEx(dc, cx - radius, cy - radius, nullptr);
    LineTo(dc, cx + radius + 1, cy + radius + 1);
    MoveToEx(dc, cx + radius, cy - radius, nullptr);
    LineTo(dc, cx - radius - 1, cy + radius + 1);
    SelectObject(dc, oldPen);
    DeleteObject(cross);
    BitBlt(screen, 0, 0, layout.w, layout.h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldBitmap);
    DeleteObject(image);
    DeleteDC(dc);
    EndPaint(g.bar, &ps);
}

int hitTab(Group& g, POINT pt) {
    Layout layout(g);
    for (int i = 0; i < layout.visible; ++i) {
        RECT r = layout.tab(i);
        if (PtInRect(&r, pt)) return g.first + i;
    }
    return -1;
}

void redrawTheme() {
    InvalidateRect(hint, nullptr, TRUE);
    for (const auto& group : groups) {
        InvalidateRect(group.bar, nullptr, FALSE);
        HWND prompt = GetWindow(group.bar, GW_ENABLEDPOPUP);
        if (prompt && GetWindow(prompt, GW_OWNER) == group.bar)
            SendMessageW(prompt, WM_THEMECHANGED, 0, 0);
    }
}

void showMenu(HWND owner, Group* group, POINT screen) {
    HWND tab{};
    HWND bar{};
    HMENU menu = CreatePopupMenu();
    if (group) {
        bar = group->bar;
        POINT local = screen;
        ScreenToClient(bar, &local);
        const int index = hitTab(*group, local);
        if (index >= 0) {
            tab = group->tabs[index].window;
            AppendMenuW(menu, MF_STRING, 1, L"Отделить вкладку");
        }
        AppendMenuW(menu, MF_STRING, 2, L"Расформировать группу");
    } else {
        AppendMenuW(menu, MF_STRING | (groups.empty() ? MF_GRAYED : 0), 3, L"Расформировать все");
    }
    constexpr int firstTheme = 10;
    HMENU themes = CreatePopupMenu();
    AppendMenuW(themes, MF_STRING, firstTheme, L"Системная");
    AppendMenuW(themes, MF_STRING, firstTheme + 1, L"Светлая");
    AppendMenuW(themes, MF_STRING, firstTheme + 2, L"Тёмная");
    CheckMenuRadioItem(themes, 0, 2, static_cast<UINT>(theme::mode()), MF_BYPOSITION);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(themes), L"Тема");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 4, L"Выход из Tabora");
    SetForegroundWindow(owner);
    int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, owner, nullptr);
    DestroyMenu(menu);
    PostMessageW(owner, WM_NULL, 0, 0);
    if (choice >= firstTheme && choice <= firstTheme + 2) {
        const bool saved = theme::select(static_cast<theme::Mode>(choice - firstTheme));
        redrawTheme();
        if (!saved) {
            NOTIFYICONDATAW notice = tray;
            notice.uFlags = NIF_INFO;
            notice.dwInfoFlags = NIIF_WARNING;
            lstrcpyW(notice.szInfoTitle, L"Tabora");
            lstrcpyW(notice.szInfo, L"Тема применена. Не удалось сохранить её для следующего запуска.");
            Shell_NotifyIconW(NIM_MODIFY, &notice);
        }
        return;
    }
    group = bar ? findGroup(bar) : nullptr;
    if (choice == 1 && group && tab) detach(*group, tab, {group->rect.left + 145, group->rect.top + 60});
    if (choice == 2 && group) disband(*group);
    if (choice == 3) disbandAll();
    if (choice == 4) PostMessageW(controller, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK panelProc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* g = reinterpret_cast<Group*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!g || !g->bar) return DefWindowProcW(window, msg, w, l);
    POINT local{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (msg) {
    case frameDone:
        if (g->active != reinterpret_cast<HWND>(w)) return 0;
        g->movePending = false;
        if (!GetWindowRect(g->active, &g->rect)) return 0;
        if (g->moveQueued) submitMove(*g);
        if (!g->dragging && !g->movePending) syncBar(*g);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(*g);
        return 0;
    case WM_CLOSE:
        disband(*g);
        return 0;
    case WM_RBUTTONUP: {
        POINT pt{};
        GetCursorPos(&pt);
        showMenu(window, g, pt);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        Layout layout(*g);
        g->pressed = hitTab(*g, local);
        g->closePressed = PtInRect(&layout.closeGroupButton, local);
        const int rightArrow = layout.inset + layout.visible * layout.tabWidth;
        if (layout.inset && (local.x < layout.inset ||
            (local.x >= rightArrow && local.x < rightArrow + layout.inset))) {
            int next = g->index(g->active) + (local.x < layout.inset ? -1 : 1);
            if (next >= 0 && next < layout.count) selectTab(*g, g->tabs[next].window);
            return 0;
        }
        GetCursorPos(&g->start);
        RECT bar{};
        GetWindowRect(window, &bar);
        GetWindowRect(g->active, &g->original);
        g->barOffset = {bar.left - g->original.left, bar.top - g->original.top};
        if (!g->movePending) g->destination = {g->original.left, g->original.top};
        if (g->closePressed) InvalidateRect(window, &layout.closeGroupButton, FALSE);
        SetCapture(window);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (GetCapture() == window && g->pressed < 0) {
            if (!g->dragging) {
                POINT pt{};
                if (!GetCursorPos(&pt) ||
                    (abs(pt.x - g->start.x) < GetSystemMetrics(SM_CXDRAG) &&
                     abs(pt.y - g->start.y) < GetSystemMetrics(SM_CYDRAG))) return 0;
                g->dragging = true;
                dragClock = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                   TIMER_MODIFY_STATE | SYNCHRONIZE);
                armDragClock();
            }
            moveFromPanel(*g, false);
            if (!g->closeHot) return 0;
        }
        const RECT button = Layout(*g).closeGroupButton;
        const bool hot = !g->dragging && PtInRect(&button, local);
        if (g->closeHot != hot) {
            g->closeHot = hot;
            if (hot) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
                TrackMouseEvent(&track);
            }
            InvalidateRect(window, &button, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g->closeHot = false;
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_CAPTURECHANGED:
        if (g->dragging) stopDragClock();
        g->dragging = false;
        g->closePressed = false;
        g->pressed = -1;
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        if (GetCapture() != window) return 0;
        const int pressed = g->pressed;
        Layout layout(*g);
        const bool close = g->closePressed && !g->dragging && PtInRect(&layout.closeGroupButton, local);
        if (g->dragging) moveFromPanel(*g, true);
        ReleaseCapture();
        if (close) {
            closeGroup(window);
            return 0;
        }
        if (pressed < 0 || pressed >= static_cast<int>(g->tabs.size())) return 0;
        HWND tab = g->tabs[pressed].window;
        const int margin = scale(window, 10);
        if (local.y < -margin || local.y >= layout.h + margin ||
            local.x < -margin || local.x >= layout.w + margin) {
            POINT pt{};
            GetCursorPos(&pt);
            detach(*g, tab, pt);
        } else if (hitTab(*g, local) == pressed) {
            const RECT cell = layout.tab(pressed - g->first);
            POINT initial = g->start;
            ScreenToClient(window, &initial);
            selectTab(*g, tab);
            int closeFrom = cell.right - scale(window, 24);
            if (local.x >= closeFrom && initial.x >= closeFrom && g->active == tab)
                PostMessageW(tab, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    }
    return DefWindowProcW(window, msg, w, l);
}

LRESULT CALLBACK hintProc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg != WM_PAINT) return DefWindowProcW(window, msg, w, l);
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(window, &ps);
    RECT client{};
    GetClientRect(window, &client);
    SetDCBrushColor(dc, theme::colors().surface);
    FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetTextColor(dc, theme::colors().text);
    SetBkMode(dc, TRANSPARENT);
    auto font = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    DrawTextW(dc, L"Отпустите, чтобы объединить", -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, font);
    EndPaint(window, &ps);
    return 0;
}

LRESULT CALLBACK controllerProc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (taskbarCreated && msg == taskbarCreated) Shell_NotifyIconW(NIM_ADD, &tray);
    switch (msg) {
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
        theme::refresh();
        if (hint) redrawTheme();
        return 0;
    case WM_TIMER:
        if (w == dragTimer) trackMove(false);
        if (w == refreshTimer) {
            if (!recovery::running()) PostMessageW(window, WM_CLOSE, 0, 0);
            else refreshGroups();
        }
        return 0;
    case trayEvent:
        if (l == WM_RBUTTONUP || l == WM_LBUTTONUP) {
            POINT pt{};
            GetCursorPos(&pt);
            showMenu(window, nullptr, pt);
        }
        return 0;
    case WM_QUERYENDSESSION:
        disbandAll();
        return TRUE;
    case WM_DESTROY:
        if (moveHook) UnhookWinEvent(moveHook);
        if (locationHook) UnhookWinEvent(locationHook);
        cancelMove();
        disbandAll();
        if (hint) DestroyWindow(hint);
        Shell_NotifyIconW(NIM_DELETE, &tray);
        if (tray.hIcon) DestroyIcon(tray.hIcon);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, msg, w, l);
}

bool startApp(HINSTANCE instance) {
    theme::load();
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_TABORA));
    cls.lpszClassName = controllerClass;
    cls.lpfnWndProc = controllerProc;
    if (!RegisterClassW(&cls)) return false;
    cls.lpszClassName = panelClass;
    cls.lpfnWndProc = panelProc;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.style = CS_HREDRAW | CS_VREDRAW;
    if (!RegisterClassW(&cls)) return false;
    cls.lpszClassName = L"Tabora.Hint";
    cls.lpfnWndProc = hintProc;
    if (!RegisterClassW(&cls) || !recovery::start()) return false;
    controller = CreateWindowExW(WS_EX_TOOLWINDOW, controllerClass, L"Tabora", WS_POPUP,
                                 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!controller) return false;
    hint = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        L"Tabora.Hint", nullptr, WS_POPUP | WS_BORDER,
        0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!hint) return false;
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    tray.cbSize = sizeof(tray);
    tray.hWnd = controller;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    tray.uCallbackMessage = trayEvent;
    tray.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_TABORA), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    lstrcpyW(tray.szTip, L"Tabora — удерживайте окно над заголовком другого окна 0,5 с");
    if (!Shell_NotifyIconW(NIM_ADD, &tray)) return false;
    moveHook = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr,
                               onMove, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    locationHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE,
                                   nullptr, followWindow, 0, 0,
                                   WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    return moveHook && locationHook && SetTimer(controller, refreshTimer, 160, nullptr);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    if (wcsncmp(args, L"--watch ", 8) == 0) return recovery::watch(args);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE singleton = CreateMutexW(nullptr, FALSE, L"Local\\Tabora.Main");
    if (!singleton || GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    if (!startApp(instance)) {
        if (controller) DestroyWindow(controller);
        MessageBoxW(nullptr, L"Не удалось запустить Tabora. Проверьте доступ к трею и процессу восстановления.",
                    L"Tabora", MB_ICONERROR);
        return 1;
    }
    MSG msg{};
    for (;;) {
        if (dragClock) {
            const DWORD ready = MsgWaitForMultipleObjectsEx(1, &dragClock, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (ready == WAIT_OBJECT_0) {
                auto* g = findGroup(GetCapture());
                if (g && g->dragging && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
                    moveFromPanel(*g, false);
                    armDragClock();
                } else stopDragClock();
            } else if (ready == WAIT_FAILED) stopDragClock();
            if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) continue;
            if (msg.message == WM_QUIT) break;
        } else if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    stopDragClock();
    CloseHandle(singleton);
    return 0;
}
