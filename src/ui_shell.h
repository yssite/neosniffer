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
    bool conflict = false;
    bool changed = false;
    LONG errorCode = 0;
    std::wstring detail;
};

enum class ShellRegistration { None, Current, Partial, Other };
enum class ShellIntegrationAction { Enable, Disable, ForceUnregister, Refresh };
ShellRegistration GetShellRegistration();
ShellIntegrationStatus ApplyShellIntegration(ShellIntegrationAction action);
const ShellIntegrationStatus& GetShellIntegrationStatus();
DWORD EnableExplorerDrops(HWND hwnd, bool elevated);

enum class ShortcutFolder { StartMenu, Desktop };
enum class ShortcutOutcome { Created, AlreadyExists, Failed };
struct ShortcutResult
{
    ShortcutOutcome outcome = ShortcutOutcome::Failed;
    HRESULT error = E_FAIL;
    std::wstring path;
};

ShortcutResult CreatePortableShortcut(ShortcutFolder folder);
}
