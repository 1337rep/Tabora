#pragma once
#include <windows.h>

namespace theme {
enum class Mode { System, Light, Dark };

struct Palette {
    bool contrast, dark;
    COLORREF surface, text, secondary, strip, tab, active, activeText;
};

Mode mode();
const Palette& colors();
void load();
void refresh();
bool select(Mode value);
}
