// U01, S09 and F07. Only manipulate the two disposable TaboraSmoke fixtures.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Predicate>
void waitFor(Predicate ready, const char* message) {
    auto deadline = GetTickCount64() + 3200;
    while (!ready()) {
        require(GetTickCount64() < deadline, message);
        Sleep(20);
    }
}

HWND ownedWindow(DWORD pid, const wchar_t* type, HWND after = nullptr) {
    while ((after = FindWindowExW(nullptr, after, type, nullptr))) {
        DWORD owner{};
        GetWindowThreadProcessId(after, &owner);
        if (owner == pid) return after;
    }
    return nullptr;
}

struct Child {
    PROCESS_INFORMATION process{};
    HWND window{};
    void launch(std::wstring command, const wchar_t* type) {
        STARTUPINFOW startup{sizeof(startup)};
        require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                               nullptr, nullptr, &startup, &process), "Cannot start child");
        waitFor([&] {
            window = ownedWindow(process.dwProcessId, type);
            return window != nullptr;
        }, "Missing window");
    }
    ~Child() {
        if (!process.hProcess) return;
        if (window && WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT) {
            PostMessageW(window, WM_CANCELMODE, 0, 0);
            PostMessageW(window, WM_CLOSE, 0, 0);
            WaitForSingleObject(process.hProcess, 3000);
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
};

RECT bounds(HWND window) {
    RECT r{};
    require(GetWindowRect(window, &r), "Window vanished");
    return r;
}

void mouse(DWORD flag) {
    INPUT event{};
    event.type = INPUT_MOUSE;
    event.mi.dwFlags = flag;
    require(SendInput(1, &event, sizeof(event)) == 1, "Mouse input failed");
}

void point(HWND expected, int x, int y, const char* message) {
    SetCursorPos(x, y);
    Sleep(65);
    waitFor([&] { return WindowFromPoint({x, y}) == expected; }, message);
}

HWND group(const Child& app, HWND editor, HWND other) {
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    SetWindowPos(other, HWND_TOP, area.left + 130, area.top + 95, area.right - area.left - 285,
                 area.bottom - area.top - 210, SWP_SHOWWINDOW);
    SetWindowPos(editor, HWND_TOP, area.left + 55, area.top + 290, 360, 240, SWP_SHOWWINDOW);
    Sleep(200);
    point(editor, area.left + 125, area.top + 310, "Editor title covered");
    mouse(MOUSEEVENTF_LEFTDOWN);
    Sleep(70);
    SetCursorPos(area.left + 260, area.top + 210);
    Sleep(90);
    SetCursorPos((area.left + area.right) / 2, area.top + 115);
    Sleep(820);
    mouse(MOUSEEVENTF_LEFTUP);
    HWND bar{};
    waitFor([&] {
        bar = ownedWindow(app.process.dwProcessId, L"Tabora.Tabs");
        return bar && IsWindowVisible(bar) && !IsWindowVisible(other);
    }, "Could not group fixtures");
    Sleep(250);
    return bar;
}

bool largeDocument(HWND bar, HWND editor) {
    HWND edit = FindWindowExW(editor, nullptr, L"EDIT", nullptr);
    require(edit != nullptr, "Missing document");
    RECT client{};
    GetClientRect(editor, &client);
    MoveWindow(edit, 0, 0, client.right, client.bottom, TRUE);
    std::wstring text;
    for (int i = 0; i < 5000; ++i) text += L"Tabora - large unsaved text document\r\n";
    SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
    Sleep(200);

    const RECT start = bounds(editor), panel = bounds(bar);
    const int x = panel.right - MulDiv(48, GetDpiForWindow(bar), 96);
    const int y = (panel.top + panel.bottom) / 2;
    point(bar, x, y, "Drag area covered");
    mouse(MOUSEEVENTF_LEFTDOWN);
    Sleep(75);
    int liveMoves = 0, maxLag = 0, maxGap = 0;
    LONG previous = start.left;
    for (int i = 1; i <= 36; ++i) {
        const int offset = (i <= 12 ? -i : i - 24) * 9;
        SetCursorPos(x + offset, y + 2 * i);
        Sleep(12);
        const RECT actual = bounds(editor);
        if (actual.left != previous) ++liveMoves;
        previous = actual.left;
        maxLag = std::max(maxLag, static_cast<int>(abs(start.left + offset - actual.left)));
        const auto gap = abs(bounds(bar).bottom - actual.top);
        if (bounds(editor).top == actual.top)
            maxGap = std::max(maxGap, static_cast<int>(gap));
    }
    mouse(MOUSEEVENTF_LEFTUP);
    Sleep(300);
    printf("F07 %ldx%ld, %zu characters, live moves %d/36, peak lag %d px, panel gap %d px\n",
           client.right, client.bottom, text.size(), liveMoves, maxLag, maxGap);
    require(SendMessageW(edit, WM_GETTEXTLENGTH, 0, 0) == static_cast<LRESULT>(text.size()),
            "Unsaved document changed");
    const auto end = bounds(editor);
    return liveMoves > 18 && maxGap == 0 && end.left == start.left + 108 && end.top == start.top + 72 &&
           bounds(bar).bottom == end.top;
}

bool darkSurface(HWND window, int x = 2, int y = 1) {
    HDC dc = GetDC(window);
    COLORREF color = GetPixel(dc, x, y);
    ReleaseDC(window, dc);
    require(color != CLR_INVALID, "Cannot read test surface");
    return GetRValue(color) + GetGValue(color) + GetBValue(color) < 3 * 128;
}

void checkDialog(const Child& app, HWND bar, bool dark) {
    RECT r = bounds(bar);
    point(bar, r.right - MulDiv(18, GetDpiForWindow(bar), 96), (r.top + r.bottom) / 2, "Group X covered");
    mouse(MOUSEEVENTF_LEFTDOWN);
    mouse(MOUSEEVENTF_LEFTUP);
    HWND dialog{};
    waitFor([&] {
        dialog = ownedWindow(app.process.dwProcessId, L"#32770");
        return dialog && IsWindowVisible(dialog) && GetWindow(dialog, GW_OWNER) == bar;
    }, "Missing Tabora dialog");
    Sleep(120);
    const bool match = darkSurface(dialog, 16, 16) == dark;
    PostMessageW(dialog, WM_CLOSE, 0, 0);
    waitFor([&] { return !IsWindow(dialog); }, "Cannot dismiss Tabora dialog");
    require(match, "Dialog and panel themes differ");
}

void chooseTheme(const Child& app, HWND bar, int previous, int index, bool tray) {
    RECT panel = bounds(bar);
    point(bar, (panel.left + panel.right) / 2, (panel.top + panel.bottom) / 2, "Panel menu anchor covered");
    if (tray) PostMessageW(app.window, WM_APP + 1, 1, WM_RBUTTONUP);
    else {
        mouse(MOUSEEVENTF_RIGHTDOWN);
        mouse(MOUSEEVENTF_RIGHTUP);
    }
    HWND popup{};
    waitFor([&] { return (popup = ownedWindow(app.process.dwProcessId, L"#32768")) != nullptr; },
            "Missing context menu");
    HMENU menu = reinterpret_cast<HMENU>(SendMessageW(popup, MN_GETHMENU, 0, 0));
    int pos = 0;
    while (pos < GetMenuItemCount(menu) && !GetSubMenu(menu, pos)) ++pos;
    HMENU themes = GetSubMenu(menu, pos);
    if (!themes || GetMenuItemCount(themes) != 3) {
        PostMessageW(tray ? app.window : bar, WM_CANCELMODE, 0, 0);
        throw std::runtime_error("Missing System / Light / Dark menu");
    }
    require(GetMenuState(themes, previous, MF_BYPOSITION) & MF_CHECKED, "Wrong selected theme");
    RECT r{};
    waitFor([&] { return GetMenuItemRect(nullptr, menu, pos, &r); }, "Missing Theme menu bounds");
    point(popup, (r.left + r.right) / 2, (r.top + r.bottom) / 2, "Theme menu covered");
    HWND submenu{};
    waitFor([&] {
        if (!GetMenuItemRect(nullptr, themes, index, &r)) return false;
        submenu = WindowFromPoint({(r.left + r.right) / 2, (r.top + r.bottom) / 2});
        DWORD pid{};
        GetWindowThreadProcessId(submenu, &pid);
        return pid == app.process.dwProcessId && submenu != popup &&
               reinterpret_cast<HMENU>(SendMessageW(submenu, MN_GETHMENU, 0, 0)) == themes;
    }, "Theme submenu is covered");
    point(submenu, (r.left + r.right) / 2, (r.top + r.bottom) / 2, "Theme choice covered");
    mouse(MOUSEEVENTF_LEFTDOWN);
    mouse(MOUSEEVENTF_LEFTUP);
    waitFor([&] { return !IsWindow(popup); }, "Theme menu stays open");
    Sleep(180);
}

void run() {
    require(!FindWindowW(L"Tabora.Controller", nullptr), "Exit Tabora before testing");
    require(!(GetAsyncKeyState(VK_LBUTTON) & 0x8000), "Mouse in use");
    Child editor, other;
    editor.launch(L".\\TaboraSmoke.exe --window", L"Tabora.Smoke.Native");
    other.launch(L".\\TaboraSmoke.exe --window", L"Tabora.Smoke.Native");
    bool moved = false;
    bool initial = false;
    {
        Child app;
        app.launch(L".\\Tabora.exe", L"Tabora.Controller");
        HWND bar = group(app, editor.window, other.window);
        moved = largeDocument(bar, editor.window);
        initial = darkSurface(bar);
        chooseTheme(app, bar, 0, 1, true);
        require(!darkSurface(bar), "Light mode failed");
        checkDialog(app, bar, false);
        chooseTheme(app, bar, 1, 2, false);
        require(darkSurface(bar), "Dark mode failed");
        checkDialog(app, bar, true);
    }
    Child app;
    app.launch(L".\\Tabora.exe", L"Tabora.Controller");
    HWND bar = group(app, editor.window, other.window);
    require(darkSurface(bar), "Dark mode lost on restart");
    chooseTheme(app, bar, 2, 0, true);
    require(darkSurface(bar) == initial, "System theme did not return");
    puts("PASS U01 instant theme changes, persistence, system default");
    require(moved, "F07 expected aligned movement during drag and correct final geometry");
}

} // namespace

int wmain() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    POINT cursor{};
    GetCursorPos(&cursor);
    auto root = std::filesystem::temp_directory_path() / (L"TaboraUI-" + std::to_wstring(GetCurrentProcessId()));
    if (!std::filesystem::create_directory(root) || !SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str())) return 1;
    int result = 0;
    try {
        run();
    } catch (const std::exception& e) {
        fprintf(stderr, "FAIL %s\n", e.what());
        result = 1;
    }
    SetCursorPos(cursor.x, cursor.y);
    std::filesystem::remove(root / L"Tabora" / L"theme.json");
    std::filesystem::remove(root / L"Tabora");
    std::filesystem::remove(root);
    return result;
}
