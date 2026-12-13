#include "theme.h"
#include <filesystem>
#include <fstream>
#include <string>

namespace theme {
namespace {
Mode selected = Mode::System;
Palette palette;
std::filesystem::path file;
constexpr const char* values[]{R"("system")", R"("light")", R"("dark")"};
}

Mode mode() { return selected; }
const Palette& colors() { return palette; }

void refresh() {
    HIGHCONTRASTW hc{sizeof(hc)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    if (hc.dwFlags & HCF_HIGHCONTRASTON) {
        palette = {true, false, GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT),
                   GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOW),
                   GetSysColor(COLOR_HIGHLIGHT), GetSysColor(COLOR_HIGHLIGHTTEXT)};
        return;
    }
    DWORD light = 1, bytes = sizeof(light);
    if (selected == Mode::System)
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
    if (selected == Mode::Dark || !light) {
        palette = {false, true, RGB(34, 35, 38), RGB(245, 246, 249), RGB(195, 199, 207),
                   RGB(29, 31, 36), RGB(42, 45, 51), RGB(66, 72, 83), RGB(245, 246, 249)};
    } else {
        palette = {false, false, RGB(255, 255, 255), RGB(26, 43, 62), RGB(80, 90, 106),
                   RGB(213, 223, 236), RGB(231, 238, 246), RGB(255, 255, 255), RGB(26, 43, 62)};
    }
}

void load() {
    wchar_t root[32768];
#ifdef TABORA_PORTABLE
    const DWORD n = GetModuleFileNameW(nullptr, root, ARRAYSIZE(root));
    if (n && n < ARRAYSIZE(root))
        file = std::filesystem::path(root).parent_path() / L"theme.json";
#else
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", root, ARRAYSIZE(root));
    if (n && n < ARRAYSIZE(root))
        file = std::filesystem::path(root) / L"Tabora" / L"theme.json";
#endif
    if (!file.empty()) {
        std::ifstream input(file);
        std::string choice;
        input.width(16);
        if ((input >> choice) && (input >> std::ws).eof()) {
            if (choice == values[1]) selected = Mode::Light;
            if (choice == values[2]) selected = Mode::Dark;
        }
    }
    refresh();
}

bool select(Mode value) {
    selected = value;
    refresh();
    if (file.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error) return false;
    auto temporary = file;
    temporary += L".tmp";
    std::ofstream output(temporary, std::ios::trunc);
    if (!output) return false;
    output << values[static_cast<int>(value)] << '\n';
    output.close();
    if (output && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    std::filesystem::remove(temporary, error);
    return false;
}
}
