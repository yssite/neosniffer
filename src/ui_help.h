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
    Output     = 4,
    Count,
};

bool CopyTextToClipboard(HWND owner, const std::wstring& text);
std::wstring ResolveMcpExePath(bool& outExists);

void ShowHelpDialog(HWND owner, HelpTab initialTab, int dpi, bool darkMode);

} // namespace ss::ui
