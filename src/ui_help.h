#pragma once
#include <windows.h>
#include <string>

namespace ss::ui {

enum class HelpTab
{
    QuickStart = 0,
    Filter     = 1,
    Mcp        = 2,
    Cli        = 3,
    About      = 4,
};

void ShowHelpDialog(HWND owner, HelpTab initialTab, int dpi, bool darkMode, const std::wstring& configPath);

} // namespace ss::ui
