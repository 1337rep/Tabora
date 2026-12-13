// Interactive checks for F02, F07 and F12 on two disposable windows.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <atomic>
#include <cstdio>
#include <stdexcept>
#include <thread>

namespace {
std::atomic_bool delayMove{}, waiting{}, closeRequested{};
HWND first{}, second{};
int failures{};

LRESULT CALLBACK fixture(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_WINDOWPOSCHANGING && window == first && delayMove &&
        !(reinterpret_cast<WINDOWPOS*>(l)->flags & SWP_NOMOVE)) {
        delayMove = false;
        waiting = true;
        Sleep(220);
        waiting = false;
    }
    if (msg == WM_CLOSE && window == second) {
        closeRequested = true;
        MessageBoxW(window, L"Unsaved test document", L"Tabora test save", MB_OKCANCEL);
        return 0; // The document stays open when the test cancels the save dialog.
    }
    return DefWindowProcW(window, msg, w, l);
}

void check(bool passed, const char* text) {
    printf("%s %s\n", passed ? "PASS" : "FAIL", text);
    if (!passed) ++failures;
}

template<class Predicate>
bool waitFor(Predicate ready, int timeout = 2500) {
    const auto deadline = GetTickCount64() + timeout;
    while (!ready()) {
        if (GetTickCount64() >= deadline) return false;
        Sleep(10);
    }
    return true;
}

RECT rect(HWND window) {
    RECT result{};
    if (!GetWindowRect(window, &result)) throw std::runtime_error("Missing test window");
    return result;
}

void press(HWND window, POINT at) {
    SetCursorPos(at.x, at.y);
    Sleep(60);
    if (GetAncestor(WindowFromPoint(at), GA_ROOT) != window)
        throw std::runtime_error("Test surface obscured");
    INPUT event{};
    event.type = INPUT_MOUSE;
    event.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    if (!SendInput(1, &event, sizeof(event))) throw std::runtime_error("Mouse down failed");
    Sleep(65);
}

void release() {
    INPUT event{};
    event.type = INPUT_MOUSE;
    event.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, &event, sizeof(event));
    Sleep(150);
}

void checkFrame(HWND bar, HWND active) {
    RECT frame{};
    DwmFlush();
    if (FAILED(DwmGetWindowAttribute(active, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
        throw std::runtime_error("DWM frame unavailable");
    const auto panel = rect(bar);
    printf("Edge offsets (px): left %ld right %ld top %ld\n",
           panel.left - frame.left, panel.right - frame.right, panel.bottom - frame.top);
    check(panel.left == frame.left && panel.right == frame.right && panel.bottom == frame.top,
          "F02 panel fits visible window frame");
}

HWND dialog(HWND owner) {
    HWND found{};
    waitFor([&] {
        found = GetWindow(owner, GW_ENABLEDPOPUP);
        return found && found != owner && GetWindow(found, GW_OWNER) == owner;
    }, 1000);
    return found == owner ? nullptr : found;
}

void exercise() {
    if (!waitFor([] { return FindWindowW(L"Tabora.Controller", nullptr); }))
        throw std::runtime_error("Tabora failed to start");
    Sleep(200);
    press(first, {120, 280});
    SetCursorPos(310, 230);
    Sleep(100);
    SetCursorPos(535, 165);
    Sleep(800);
    release();
    HWND bar = FindWindowW(L"Tabora.Tabs", nullptr);
    if (!bar || IsWindowVisible(second)) throw std::runtime_error("Grouping failed");
    checkFrame(bar, first);
    RECT before = rect(bar), initial = rect(first);
    POINT grip{before.right - 15, before.top + 15};
    press(bar, grip);
    delayMove = true;
    SetCursorPos(grip.x - 95, grip.y + 70);
    bool delayed = waitFor([] { return waiting.load(); }, 600);
    Sleep(50);
    const auto during = rect(bar);
    const auto application = rect(first);
    check(delayed && during.left - before.left == application.left - initial.left &&
          during.top - before.top == application.top - initial.top,
          "F07 panel does not run ahead of a slow window");
    SetCursorPos(grip.x - 130, grip.y + 105);
    Sleep(280);
    release();
    check(rect(first).left == initial.left - 130 && rect(first).top == initial.top + 105,
          "F07 drag ends at last pointer position");
    checkFrame(bar, first);
    RECT p = rect(bar);
    press(bar, {p.left + 40, p.top + 15});
    release();
    if (!waitFor([] { return IsWindowVisible(second) && !IsWindowVisible(first); }))
        throw std::runtime_error("Switch failed");
    Sleep(200);
    checkFrame(bar, second);

    p = rect(bar);
    const POINT close{p.right - 18, (p.top + p.bottom) / 2};
    press(bar, close);
    release();
    HWND prompt = dialog(bar);
    check(prompt && GetDlgItem(prompt, IDNO), "F12 group X requests confirmation");
    if (!prompt) return;
    PostMessageW(prompt, WM_CLOSE, 0, 0);
    check(waitFor([&] { return !IsWindow(prompt); }), "F12 dismiss dialog with X");
    check(IsWindow(bar) && IsWindow(first) && !IsWindowVisible(first) && IsWindowVisible(second)
          && !closeRequested, "F12 cancellation preserves the group");
    press(bar, close);
    release();
    prompt = dialog(bar);
    if (!prompt) throw std::runtime_error("Missing Escape confirmation");
    PostMessageW(prompt, WM_KEYDOWN, VK_ESCAPE, 1);
    check(waitFor([&] { return !IsWindow(prompt); }) && IsWindowEnabled(bar) &&
          !IsWindowVisible(first) && IsWindowVisible(second) && !closeRequested,
          "F12 Escape preserves the group");
    press(bar, close);
    release();
    prompt = dialog(bar);
    if (!prompt) throw std::runtime_error("Missing second confirmation");
    PostMessageW(prompt, WM_COMMAND, IDYES, 0);
    check(waitFor([&] { return closeRequested && !IsWindow(bar) && !IsWindow(first); }),
          "F12 confirmed close notifies both windows");
    HWND save = dialog(second);
    check(save && IsWindowVisible(save) && IsWindowVisible(second), "F12 save prompt remains accessible");
    if (save) PostMessageW(save, WM_COMMAND, IDCANCEL, 0);
    check(waitFor([&] { return !IsWindow(save) && IsWindowVisible(second); }),
          "F12 application can decline close");
}
}

int wmain() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FindWindowW(L"Tabora.Controller", nullptr) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return 1;
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpfnWndProc = fixture;
    cls.lpszClassName = L"Tabora.PanelFixture";
    cls.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&cls)) return 1;
    second = CreateWindowW(cls.lpszClassName, L"Panel test B", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           460, 145, 490, 340, nullptr, nullptr, cls.hInstance, nullptr);
    first = CreateWindowW(cls.lpszClassName, L"Panel test A", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                          45, 260, 380, 280, nullptr, nullptr, cls.hInstance, nullptr);
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(L".\\Tabora.exe", nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                        &startup, &process)) return 1;
    const auto uiThread = GetCurrentThreadId();
    std::thread driver([&] {
        POINT cursor{};
        GetCursorPos(&cursor);
        try {
            exercise();
        } catch (const std::exception& e) {
            release();
            check(false, e.what());
        }
        SetCursorPos(cursor.x, cursor.y);
        HWND app = FindWindowW(L"Tabora.Controller", nullptr);
        DWORD pid{};
        if (app) GetWindowThreadProcessId(app, &pid);
        if (pid == process.dwProcessId) PostMessageW(app, WM_CLOSE, 0, 0);
        check(WaitForSingleObject(process.hProcess, 4000) == WAIT_OBJECT_0, "Tabora exits normally");
        PostThreadMessageW(uiThread, WM_QUIT, 0, 0);
    });
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    driver.join();
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return failures ? 1 : 0;
}
