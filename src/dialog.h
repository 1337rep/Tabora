#pragma once

#define IDI_TABORA 101
#define IDD_CLOSE_GROUP 102
#define IDC_BRAND 103
#define IDC_HEADING 104
#define IDC_DETAIL 105

#ifndef RC_INVOKED
#include <windows.h>

int confirmGroupClose(HWND bar, HWND active);
#endif
