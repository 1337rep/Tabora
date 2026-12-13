#pragma once
#include <windows.h>

namespace recovery {
int watch(const wchar_t* arguments);
bool start();
bool running();
bool hide(HWND window);
void release(HWND window);
void restoreAll();
}
