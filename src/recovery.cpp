#include "recovery.h"
#include <cstdint>
#include <cwchar>

namespace recovery {
namespace {
wchar_t marker[80];
HANDLE watcher{};

void initMarker(DWORD pid) {
    swprintf_s(marker, L"Tabora.Restore.%lu", pid);
}

// Keep the recovery record on the actual window, so a reused HWND cannot inherit it.
HANDLE ownerId(HWND window) {
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(pid));
}

BOOL CALLBACK restore(HWND window, LPARAM) {
    const HANDLE tag = GetPropW(window, marker);
    if (tag && tag == ownerId(window)) {
        ShowWindowAsync(window, SW_SHOWNOACTIVATE);
        if (IsWindowVisible(window)) RemovePropW(window, marker);
    }
    return TRUE;
}
}

void restoreAll() {
    EnumWindows(restore, 0);
}

int watch(const wchar_t* arguments) {
    uintptr_t parentValue{}, readyValue{};
    if (swscanf_s(arguments, L"--watch %llu %llu", &parentValue, &readyValue) != 2) return 1;
    HANDLE parent = reinterpret_cast<HANDLE>(parentValue);
    HANDLE ready = reinterpret_cast<HANDLE>(readyValue);
    const DWORD pid = GetProcessId(parent);
    if (!pid) return 1;
    initMarker(pid);
    if (!SetEvent(ready)) return 1;
    CloseHandle(ready);
    if (WaitForSingleObject(parent, INFINITE) != WAIT_OBJECT_0) return 1;
    CloseHandle(parent);
    restoreAll();
    Sleep(150);
    restoreAll();
    return 0;
}

bool start() {
    initMarker(GetCurrentProcessId());
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!length || length == ARRAYSIZE(path)) return false;
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE ready = CreateEventW(&security, TRUE, FALSE, nullptr);
    HANDLE parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, TRUE, GetCurrentProcessId());
    if (parent && ready) {
        wchar_t command[32850];
        swprintf_s(command, L"\"%ls\" --watch %llu %llu", path,
                   reinterpret_cast<uintptr_t>(parent), reinterpret_cast<uintptr_t>(ready));
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if (CreateProcessW(path, command, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
            CloseHandle(process.hThread);
            HANDLE signals[]{ready, process.hProcess};
            if (WaitForMultipleObjects(2, signals, FALSE, 5000) == WAIT_OBJECT_0)
                watcher = process.hProcess;
            else
                CloseHandle(process.hProcess);
        }
    }
    if (ready) CloseHandle(ready);
    if (parent) CloseHandle(parent);
    return running();
}

bool running() {
    return watcher && WaitForSingleObject(watcher, 0) == WAIT_TIMEOUT;
}

bool hide(HWND window) {
    HANDLE pid = ownerId(window);
    if (!running() || !pid || !SetPropW(window, marker, pid)) return false;
    if (ShowWindowAsync(window, SW_HIDE)) return true;
    RemovePropW(window, marker);
    return false;
}

void release(HWND window) {
    if (IsWindowVisible(window)) RemovePropW(window, marker);
}
}
