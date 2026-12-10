// Explorer context menu registration and file drops.
#include "ui_shell.h"
#include "i18n.h"
#include <shellapi.h>
#include <shlobj.h>
#include <vector>

namespace ss::ui {

DWORD EnableExplorerDrops(HWND hwnd, bool elevated)
{
    DragAcceptFiles(hwnd, TRUE);
    if (!elevated) return ERROR_SUCCESS;

    // Explorer uses WM_COPYGLOBALDATA to transfer the HDROP behind WM_DROPFILES.
    constexpr UINT copyGlobalData = 0x0049;
    if (!ChangeWindowMessageFilterEx(hwnd, copyGlobalData, MSGFLT_ALLOW, nullptr))
        return GetLastError();
    if (!ChangeWindowMessageFilterEx(hwnd, WM_DROPFILES, MSGFLT_ALLOW, nullptr))
    {
        const DWORD error = GetLastError();
        ChangeWindowMessageFilterEx(hwnd, copyGlobalData, MSGFLT_RESET, nullptr);
        return error;
    }
    return ERROR_SUCCESS;
}

static constexpr const wchar_t* kShellRegBases[] = {
    L"Software\\Classes\\Directory\\shell\\NeoSniffer",
    L"Software\\Classes\\Directory\\Background\\shell\\NeoSniffer",
    L"Software\\Classes\\Drive\\shell\\NeoSniffer",
};

static ShellIntegrationStatus g_shellStatus{};

static bool ReadRegStringValue(HKEY root, const wchar_t* subKey, const wchar_t* valName, std::wstring& out)
{
    out.clear();
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, cb = 0;
    LSTATUS st = RegQueryValueExW(k, valName, nullptr, &type, nullptr, &cb);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cb < sizeof(wchar_t))
    {
        RegCloseKey(k);
        return false;
    }
    std::wstring buf(cb / sizeof(wchar_t) + 1, L'\0');
    st = RegQueryValueExW(k, valName, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &cb);
    RegCloseKey(k);
    if (st != ERROR_SUCCESS) return false;
    out = buf.c_str();
    return !out.empty();
}

const ShellIntegrationStatus& GetShellIntegrationStatus()
{
    return g_shellStatus;
}

bool HasShellIntegrationEntries()
{
    for (const wchar_t* base : kShellRegBases)
    {
        HKEY key = nullptr;
        const LSTATUS status = RegOpenKeyExW(HKEY_CURRENT_USER, base, 0, KEY_QUERY_VALUE, &key);
        if (status == ERROR_SUCCESS) RegCloseKey(key);
        if (status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND) return true;
    }
    return false;
}

bool IsShellIntegrationRegistered()
{
    // P1: verify all 3 registry keys exist and point to the current executable path.
    std::wstring exe(4096, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, exe.data(), (DWORD)exe.size());
    if (n == 0 || n >= exe.size()) return false;
    exe.resize(n);
    std::wstring expectedPrefix = L"\"" + exe + L"\"";

    for (const wchar_t* base : kShellRegBases)
    {
        std::wstring cmdPath = std::wstring(base) + L"\\command";
        std::wstring val;
        if (!ReadRegStringValue(HKEY_CURRENT_USER, cmdPath.c_str(), L"", val))
            return false;
        if (val.size() < expectedPrefix.size() ||
            _wcsnicmp(val.c_str(), expectedPrefix.c_str(), expectedPrefix.size()) != 0)
            return false;
    }
    return true;
}

ShellIntegrationStatus ApplyShellIntegration(bool enable)
{
    ShellIntegrationStatus res{};
    res.applied = true;
    res.enabled = enable;
    res.ok = true;
    res.errorCode = ERROR_SUCCESS;

    auto recordErr = [&](LSTATUS st, const wchar_t* op, const std::wstring& keyPath)
    {
        if (res.ok)
        {
            res.ok = false;
            res.errorCode = st;
            res.detail = std::wstring(op) + L" " + keyPath;
        }
    };

    if (!enable)
    {
        bool anyDeleted = false;
        for (const wchar_t* base : kShellRegBases)
        {
            HKEY probe = nullptr;
            LSTATUS openSt = RegOpenKeyExW(HKEY_CURRENT_USER, base, 0, KEY_QUERY_VALUE, &probe);
            if (openSt == ERROR_FILE_NOT_FOUND || openSt == ERROR_PATH_NOT_FOUND)
                continue;
            if (openSt == ERROR_SUCCESS && probe)
                RegCloseKey(probe);
            LSTATUS st = RegDeleteTreeW(HKEY_CURRENT_USER, base);
            if (st == ERROR_SUCCESS)
                anyDeleted = true;
            else if (st != ERROR_FILE_NOT_FOUND && st != ERROR_PATH_NOT_FOUND)
                recordErr(st, L"RegDeleteTreeW", base);
        }
        // P1: only notify Explorer when keys were actually removed (avoids desktop flicker on startup).
        if (anyDeleted)
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        g_shellStatus = res;
        return res;
    }

    std::wstring exe(4096, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, exe.data(), (DWORD)exe.size());
    if (n == 0 || n >= exe.size())
    {
        DWORD err = GetLastError();
        recordErr(err ? (LSTATUS)err : ERROR_GEN_FAILURE, L"GetModuleFileNameW", L"");
        g_shellStatus = res;
        return res;
    }
    exe.resize(n);

    const wchar_t* label = ss::i18n::T(L"shell.menu_label");
    std::wstring icon = L"\"" + exe + L"\",0";
    std::wstring cmd = L"\"" + exe + L"\" scan \"%V\"";

    // P1: skip registry writes & SHChangeNotify if all keys already match desired values.
    bool alreadyExact = true;
    for (const wchar_t* base : kShellRegBases)
    {
        std::wstring curLabel, curIcon, curCmd;
        std::wstring cmdPath = std::wstring(base) + L"\\command";
        if (!ReadRegStringValue(HKEY_CURRENT_USER, base, L"", curLabel) || curLabel != label ||
            !ReadRegStringValue(HKEY_CURRENT_USER, base, L"Icon", curIcon) || curIcon != icon ||
            !ReadRegStringValue(HKEY_CURRENT_USER, cmdPath.c_str(), L"", curCmd) || curCmd != cmd)
        {
            alreadyExact = false;
            break;
        }
    }
    if (alreadyExact)
    {
        g_shellStatus = res;
        return res;
    }

    std::vector<const wchar_t*> writtenBases;
    for (const wchar_t* base : kShellRegBases)
    {
        HKEY key = nullptr;
        LSTATUS st = RegCreateKeyExW(HKEY_CURRENT_USER, base, 0, nullptr, REG_OPTION_NON_VOLATILE,
                                     KEY_WRITE, nullptr, &key, nullptr);
        if (st != ERROR_SUCCESS)
        {
            recordErr(st, L"RegCreateKeyExW", base);
            break;
        }
        writtenBases.push_back(base);

        st = RegSetValueExW(key, L"", 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(label),
                            static_cast<DWORD>((wcslen(label) + 1) * sizeof(wchar_t)));
        if (st != ERROR_SUCCESS)
            recordErr(st, L"RegSetValueExW(Default)", base);

        if (res.ok)
        {
            st = RegSetValueExW(key, L"Icon", 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(icon.c_str()),
                                static_cast<DWORD>((icon.size() + 1) * sizeof(wchar_t)));
            if (st != ERROR_SUCCESS)
                recordErr(st, L"RegSetValueExW(Icon)", base);
        }

        if (res.ok)
        {
            HKEY cmdKey = nullptr;
            std::wstring cmdKeyPath = std::wstring(base) + L"\\command";
            st = RegCreateKeyExW(key, L"command", 0, nullptr, REG_OPTION_NON_VOLATILE,
                                 KEY_WRITE, nullptr, &cmdKey, nullptr);
            if (st != ERROR_SUCCESS)
            {
                recordErr(st, L"RegCreateKeyExW", cmdKeyPath);
            }
            else
            {
                st = RegSetValueExW(cmdKey, L"", 0, REG_SZ,
                                    reinterpret_cast<const BYTE*>(cmd.c_str()),
                                    static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
                if (st != ERROR_SUCCESS)
                    recordErr(st, L"RegSetValueExW(Default)", cmdKeyPath);
                RegCloseKey(cmdKey);
            }
        }

        RegCloseKey(key);
        if (!res.ok) break;
    }

    if (!res.ok)
    {
        // P1: roll back partially written registry keys on failure so no half-registered state remains.
        for (const wchar_t* base : writtenBases)
            RegDeleteTreeW(HKEY_CURRENT_USER, base);
    }
    else
    {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    g_shellStatus = res;
    return res;
}

} // namespace ss::ui
