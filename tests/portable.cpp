// D04: run in a disposable directory, with a different process working directory.
#define WIN32_LEAN_AND_MEAN
#include "theme.h"
#include <cstdio>
#include <filesystem>
#include <fstream>

int wmain() {
    namespace fs = std::filesystem;
    wchar_t image[32768];
    const DWORD n = GetModuleFileNameW(nullptr, image, ARRAYSIZE(image));
    if (!n || n >= ARRAYSIZE(image)) return 1;
    const auto config = fs::path(image).parent_path() / L"theme.json";
    const auto profile = fs::temp_directory_path() / (L"Tabora-D04-" + std::to_wstring(GetCurrentProcessId()));
    if (fs::exists(config) || fs::exists(config.wstring() + L".tmp") || !fs::create_directory(profile)) return 1;
    const auto original = fs::current_path();
    if (!SetEnvironmentVariableW(L"LOCALAPPDATA", profile.c_str())) return 1;
    fs::current_path(profile);
    theme::load();
    bool ok = theme::mode() == theme::Mode::System && theme::select(theme::Mode::Dark) &&
              fs::is_regular_file(config) && fs::is_empty(profile);
    if (ok) {
        std::ofstream(config) << R"("light")";
        theme::load();
        ok = theme::mode() == theme::Mode::Light;
    }
    fs::current_path(original);
    fs::remove(config);
    fs::remove(profile / L"Tabora" / L"theme.json");
    fs::remove(profile / L"Tabora");
    fs::remove(profile);
    puts(ok ? "PASS D04 portable theme beside executable, no AppData" :
              "FAIL D04 portable settings must stay next to the executable");
    return ok ? 0 : 1;
}
