// F12/F18: a confirmation must remain reachable by mouse over a large window.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Predicate>
void waitFor(Predicate ready, const char* message) {
    const auto deadline = GetTickCount64() + 4000;
    while (!ready()) {
        require(GetTickCount64() < deadline, message);
        Sleep(20);
    }
}

struct Child {
    PROCESS_INFORMATION process{};
    HWND window{};

    void launch(std::wstring command, const wchar_t* type) {
        STARTUPINFOW startup{sizeof(startup)};
        require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                               nullptr, nullptr, &startup, &process), "Cannot start child");
        waitFor([&] {
            HWND candidate{};
            while ((candidate = FindWindowExW(nullptr, candidate, type, nullptr))) {
                DWORD pid{};
                GetWindowThreadProcessId(candidate, &pid);
                if (pid == process.dwProcessId) {
                    window = candidate;
                    return true;
                }
            }
            return false;
        }, "Missing test window");
    }

    ~Child() {
        if (!process.hProcess) return;
        if (window && WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT) {
            PostMessageW(window, WM_CLOSE, 0, 0);
            WaitForSingleObject(process.hProcess, 2000);
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
};

void mouse(HWND target, POINT at, const POINT* drop = nullptr) {
    SetCursorPos(at.x, at.y);
    Sleep(60);
    require(WindowFromPoint(at) == target, "Mouse target is covered");
    INPUT event{};
    event.type = INPUT_MOUSE;
    event.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    require(SendInput(1, &event, sizeof(event)) == 1, "Mouse down failed");
    Sleep(70);
    if (drop) {
        SetCursorPos((at.x + drop->x) / 2, (at.y + drop->y) / 2);
        Sleep(90);
        SetCursorPos(drop->x, drop->y);
        Sleep(850);
    }
    event.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    require(SendInput(1, &event, sizeof(event)) == 1, "Mouse up failed");
}

void answer(HWND bar, int id) {
    RECT bounds{};
    require(GetWindowRect(bar, &bounds), "Missing panel");
    mouse(bar, {bounds.right - 16, (bounds.top + bounds.bottom) / 2});
    HWND prompt{};
    waitFor([&] {
        prompt = GetWindow(bar, GW_ENABLEDPOPUP);
        return prompt && GetWindow(prompt, GW_OWNER) == bar && IsWindowVisible(prompt);
    }, "Missing confirmation");

    // Wait through multiple panel refreshes. Posting WM_COMMAND directly would
    // also work on an obscured dialog and would miss the original regression.
    Sleep(650);
    try {
        HWND button = GetDlgItem(prompt, id);
        require(GetWindowRect(button, &bounds), "Missing button");
        wchar_t label[64]{};
        DWORD_PTR length{};
        require(SendMessageTimeoutW(button, WM_GETTEXT, ARRAYSIZE(label), reinterpret_cast<LPARAM>(label),
                                    SMTO_ABORTIFHUNG, 500, &length) && length > 0, "Missing action label");
        require(std::wstring(label) == (id == IDNO ? L"Нет, разделить" : L"Да, закрыть"),
                "Incorrect Russian action label");
        POINT pt{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        require(WindowFromPoint(pt) == button, "F12: application covers confirmation");
        require(GetForegroundWindow() == prompt, "F18: confirmation has no keyboard focus");
        mouse(button, pt);
        waitFor([&] { return !IsWindow(prompt); }, "Click did not dismiss confirmation");
    } catch (...) {
        if (IsWindow(prompt)) PostMessageW(prompt, WM_CLOSE, 0, 0);
        throw;
    }
}

void run() {
    require(!FindWindowW(L"Tabora.Controller", nullptr), "Exit Tabora before running tests");
    require(!(GetAsyncKeyState(VK_LBUTTON) & 0x8000), "Mouse is busy");
    Child target, source, app;
    target.launch(L".\\TaboraSmoke.exe --window", L"Tabora.Smoke.Native");
    source.launch(L".\\TaboraSmoke.exe --window", L"Tabora.Smoke.Native");
    app.launch(L".\\Tabora.exe", L"Tabora.Controller");
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const auto createGroup = [&] {
        SetWindowPos(target.window, HWND_TOP, work.left + 50, work.top + 95,
                     work.right - work.left - 100, work.bottom - work.top - 145, SWP_SHOWWINDOW);
        SetWindowPos(source.window, HWND_TOP, work.left + 55, work.top + 290, 360, 240, SWP_SHOWWINDOW);
        Sleep(250);
        POINT drop{(work.left + work.right) / 2, work.top + 115};
        mouse(source.window, {work.left + 125, work.top + 310}, &drop);
        HWND bar{};
        waitFor([&] {
            bar = FindWindowW(L"Tabora.Tabs", nullptr);
            return bar && IsWindowVisible(bar) && !IsWindowVisible(target.window);
        }, "Cannot create group");
        Sleep(350);
        return bar;
    };
    HWND bar = createGroup();
    answer(bar, IDNO);
    waitFor([&] {
        return !IsWindow(bar) && IsWindowVisible(source.window) && IsWindowVisible(target.window);
    }, "No must disband the group and keep both windows visible");
    puts("PASS No disbands the group without closing either window");

    bar = createGroup();
    answer(bar, IDYES);
    waitFor([&] { return !IsWindow(bar) && !IsWindow(source.window) && !IsWindow(target.window); },
            "Confirm did not close the test group");
    puts("PASS Yes closes all windows after regrouping");
}
}

int wmain() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    POINT cursor{};
    GetCursorPos(&cursor);
    try {
        run();
    } catch (const std::exception& e) {
        SetCursorPos(cursor.x, cursor.y);
        fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
    SetCursorPos(cursor.x, cursor.y);
    return 0;
}
