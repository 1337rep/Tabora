// Run from the directory containing Tabora.exe on an idle, interactive desktop.
// Only the two disposable fixture windows receive mouse input.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Predicate>
void await(Predicate ready, const char* message, int timeout = 4000) {
    const auto deadline = GetTickCount64() + timeout;
    while (!ready()) {
        require(GetTickCount64() < deadline, message);
        Sleep(25);
    }
}

struct Child {
    PROCESS_INFORMATION process{};
    HWND window{};

    void launch(std::wstring command, const wchar_t* name, const wchar_t* title = nullptr) {
        STARTUPINFOW startup{sizeof(startup)};
        require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                               nullptr, nullptr, &startup, &process), "Cannot start fixture or Tabora.exe");
        await([&] {
            require(WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT, "Child exited too soon");
            window = FindWindowW(name, title);
            DWORD pid = 0;
            if (window) GetWindowThreadProcessId(window, &pid);
            return pid == process.dwProcessId;
        }, "Missing test or controller window", 12000);
    }

    void stop(bool crash = false) {
        if (!process.hProcess) return;
        if (crash) TerminateProcess(process.hProcess, 99); // Only our disposable Tabora instance.
        else if (window) PostMessageW(window, WM_CLOSE, 0, 0);
        const auto result = WaitForSingleObject(process.hProcess, 4000);
        DWORD code{};
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        process = {};
        require(result == WAIT_OBJECT_0 && code == (crash ? 99u : 0u), "Unexpected process exit");
    }

    ~Child() {
        if (process.hProcess) {
            if (window) PostMessageW(window, WM_CLOSE, 0, 0);
            if (WaitForSingleObject(process.hProcess, 2000) == WAIT_TIMEOUT)
                TerminateProcess(process.hProcess, 100);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    }
};

LRESULT CALLBACK fixtureProc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(window, msg, w, l);
}

int fixture() {
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpfnWndProc = fixtureProc;
    cls.lpszClassName = L"Tabora.Smoke.Native";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    if (!RegisterClassW(&cls)) return 1;
    HWND window = CreateWindowW(cls.lpszClassName, L"Tabora smoke A", WS_OVERLAPPEDWINDOW,
                                60, 170, 400, 280, nullptr, nullptr, cls.hInstance, nullptr);
    if (!window) return 1;
    CreateWindowW(L"EDIT", L"unsaved text", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE,
                  8, 8, 260, 100, window, nullptr, cls.hInstance, nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

RECT bounds(HWND window) {
    RECT rect{};
    require(GetWindowRect(window, &rect), "Missing window bounds");
    return rect;
}

POINT caption(HWND window) {
    const auto r = bounds(window);
    return {r.left + 75, r.top + GetSystemMetricsForDpi(SM_CYCAPTION, GetDpiForWindow(window)) / 2
                               + GetSystemMetricsForDpi(SM_CYSIZEFRAME, GetDpiForWindow(window)) + 3};
}

void drag(HWND source, POINT start, POINT end, int hold) {
    SetCursorPos(start.x, start.y);
    Sleep(60);
    require(GetAncestor(WindowFromPoint(start), GA_ROOT) == source, "Source obscured, aborting input");
    INPUT click{};
    click.type = INPUT_MOUSE;
    click.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    require(SendInput(1, &click, sizeof(click)) == 1, "Mouse down failed");
    Sleep(65);
    if (start.x != end.x || start.y != end.y) {
        SetCursorPos((start.x + end.x) / 2, (start.y + end.y) / 2);
        Sleep(70);
        SetCursorPos(end.x, end.y);
    }
    Sleep(hold);
    click.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    require(SendInput(1, &click, sizeof(click)) == 1, "Mouse up failed");
    Sleep(180);
}

HWND panel() { return FindWindowW(L"Tabora.Tabs", nullptr); }

void run(const wchar_t* self) {
    require(GetFileAttributesW(L".\\Tabora.exe") != INVALID_FILE_ATTRIBUTES, "Tabora.exe is missing");
    require(!FindWindowW(L"Tabora.Controller", nullptr), "Exit the existing Tabora instance first");
    require(!(GetAsyncKeyState(VK_LBUTTON) & 0x8000), "Mouse is in use");
    Child native, forms, app;
    native.launch(std::wstring(L"\"") + self + L"\" --window", L"Tabora.Smoke.Native");
    forms.launch(L"powershell.exe -NoProfile -NonInteractive -STA -Command \""
                 L"Add-Type -AssemblyName System.Windows.Forms; "
                 L"$f = New-Object System.Windows.Forms.Form; $f.Text = 'Tabora smoke B'; "
                 L"[System.Windows.Forms.Application]::Run($f)\"", nullptr, L"Tabora smoke B");
    const auto a = native.window, b = forms.window;
    const auto position = [&] {
        SetWindowPos(b, HWND_TOP, 480, 125, 480, 350, SWP_SHOWWINDOW);
        SetWindowPos(a, HWND_TOP, 40, 260, 400, 280, SWP_SHOWWINDOW);
        Sleep(240);
    };
    const auto group = [&] {
        position();
        drag(a, caption(a), caption(b), 800);
        await([&] { return panel() && IsWindowVisible(panel()) && IsWindowVisible(a) && !IsWindowVisible(b); },
              "F01: group did not form after holding the caption");
    };
    const auto restored = [&] {
        await([&] { return IsWindowVisible(a) && IsWindowVisible(b) && !panel(); },
              "Windows were not restored");
        wchar_t value[64]{};
        SendMessageTimeoutW(FindWindowExW(a, nullptr, L"EDIT", nullptr), WM_GETTEXT, 64,
                            reinterpret_cast<LPARAM>(value), SMTO_ABORTIFHUNG, 500, nullptr);
        require(std::wstring(value) == L"unsaved text", "F03: state was lost");
    };

    app.launch(L".\\Tabora.exe", L"Tabora.Controller");
    position();
    drag(a, caption(a), caption(b), 65);
    restored();
    puts("PASS F01 early release");
    group();
    RECT bar = bounds(panel()), r = bounds(a);
    require(bar.bottom <= r.top + 2 && bar.bottom > r.top - 5, "F02: panel not above title");
    require(SendMessageW(a, WM_NCHITTEST, 0, MAKELPARAM(caption(a).x, caption(a).y)) == HTCAPTION,
            "F02: caption is not accessible");
    puts("PASS F01 / F02 Win32 + WinForms, panel above caption");
    const auto tab = [&](int index) {
        RECT p = bounds(panel());
        return POINT{p.left + 38 + (p.right - p.left - 46) / 2 * index, (p.top + p.bottom) / 2};
    };
    drag(panel(), tab(0), tab(0), 40);
    await([&] { return IsWindowVisible(b) && !IsWindowVisible(a); }, "F03: switch failed");
    const POINT grip{bar.right - 15, bar.top + 15};
    drag(panel(), grip, {grip.x - 75, grip.y + 90}, 80);
    auto moved = bounds(b);
    require(abs(moved.left - (r.left - 75)) <= 2 && abs(moved.top - (r.top + 90)) <= 2,
            "F07: movement failed");
    drag(panel(), tab(1), tab(1), 40);
    await([&] { return IsWindowVisible(a) && !IsWindowVisible(b); }, "F03: switch back failed");
    r = bounds(a);
    require(EqualRect(&moved, &r), "F07: geometry changed on switch");
    puts("PASS F03 / F07 switching, moving, group geometry");
    drag(panel(), tab(1), {210, 370}, 80);
    restored();
    r = bounds(a);
    require(r.right - r.left == moved.right - moved.left && r.bottom - r.top == moved.bottom - moved.top,
            "F05: detached size changed");
    puts("PASS F05 detach by dragging");
    group();
    app.stop();
    restored();
    puts("PASS F22 normal exit and retained text");
    app.launch(L".\\Tabora.exe", L"Tabora.Controller");
    group();
    app.stop(true);
    restored();
    puts("PASS F23 independent recovery");
}
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 2 && std::wstring(argv[1]) == L"--window") return fixture();
    POINT original{};
    GetCursorPos(&original);
    try {
        run(argv[0]);
    } catch (const std::exception& e) {
        SetCursorPos(original.x, original.y);
        fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
    SetCursorPos(original.x, original.y);
    return 0;
}
