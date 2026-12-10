#pragma once
#include <windows.h>
#include <string>
#include "core.h"

namespace ss::ui {

bool QuerySystemDarkMode();
bool ShowConfigDialog(HWND owner, ss::AppConfig& cfg, int dpi, bool darkMode, bool& forceShellUnregister);

}
