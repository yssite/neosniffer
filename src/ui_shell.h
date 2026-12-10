#pragma once
#include <windows.h>
#include <string>

namespace ss::ui
{
struct ShellIntegrationStatus
{
    bool applied = false;
    bool enabled = false;
    bool ok = true;
    LONG errorCode = 0;
    std::wstring detail;
};

ShellIntegrationStatus ApplyShellIntegration(bool enable);
const ShellIntegrationStatus& GetShellIntegrationStatus();
bool HasShellIntegrationEntries();
bool IsShellIntegrationRegistered();
DWORD EnableExplorerDrops(HWND hwnd, bool elevated);
}
