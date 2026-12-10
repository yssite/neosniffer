#pragma once
#include <windows.h>
#include <string>
#include "core.h"
#include "core_report.h"

namespace ss::ui {

bool QuerySystemDarkMode();
bool ShowConfigDialog(HWND owner, ss::AppConfig& cfg, int dpi, bool darkMode, bool& forceShellUnregister);
bool ShowExportOptions(HWND owner, ReportOptions& options, int dpi, bool darkMode);

}
