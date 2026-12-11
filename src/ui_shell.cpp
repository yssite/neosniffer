// Explorer context menu registration, portable shortcuts and file drops.
#include "ui_shell.h"
#include "i18n.h"
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>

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

static bool SamePath(const std::wstring& first, const std::wstring& second)
{
    return CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_EQUAL;
}

static DWORD CurrentExecutable(std::wstring& exe)
{
    exe.resize(32768);
    const DWORD length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (!length) return GetLastError();
    if (length >= exe.size()) return ERROR_INSUFFICIENT_BUFFER;
    exe.resize(length);
    return ERROR_SUCCESS;
}

// Serialize registry and shortcut changes made by NeoSniffer copies in this session.
class ShellWriteLock
{
public:
    explicit ShellWriteLock(const wchar_t* name) : handle(CreateMutexW(nullptr, FALSE, name))
    {
        if (!handle) {
            error = GetLastError();
            return;
        }
        const DWORD wait = WaitForSingleObject(handle, 0);
        if (wait == WAIT_TIMEOUT) error = ERROR_BUSY;
        if (wait == WAIT_FAILED) error = GetLastError();
    }
    ~ShellWriteLock()
    {
        if (!handle) return;
        if (!error) ReleaseMutex(handle);
        CloseHandle(handle);
    }
    DWORD error = ERROR_SUCCESS;
private:
    HANDLE handle;
};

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

enum class VerbOwner { Missing, Current, Other };

static VerbOwner GetVerbOwner(const wchar_t* base, const std::wstring& command)
{
    HKEY key = nullptr;
    const LSTATUS status = RegOpenKeyExW(HKEY_CURRENT_USER, base, 0, KEY_QUERY_VALUE, &key);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) return VerbOwner::Missing;
    if (status != ERROR_SUCCESS) return VerbOwner::Other;
    RegCloseKey(key);

    std::wstring value;
    const auto commandKey = std::wstring(base) + L"\\command";
    if (!command.empty() && ReadRegStringValue(HKEY_CURRENT_USER, commandKey.c_str(), L"", value) &&
        SamePath(value, command))
        return VerbOwner::Current;
    return VerbOwner::Other;
}

static std::wstring ScanCommand(const std::wstring& exe)
{
    return L"\"" + exe + L"\" scan \"%V\"";
}

ShellRegistration GetShellRegistration()
{
    std::wstring exe;
    const auto command = CurrentExecutable(exe) == ERROR_SUCCESS ? ScanCommand(exe) : L"";
    size_t owned = 0;
    for (const wchar_t* base : kShellRegBases) {
        const auto owner = GetVerbOwner(base, command);
        if (owner == VerbOwner::Other) return ShellRegistration::Other;
        if (owner == VerbOwner::Current) ++owned;
    }
    if (owned == _countof(kShellRegBases)) return ShellRegistration::Current;
    return owned ? ShellRegistration::Partial : ShellRegistration::None;
}

ShellIntegrationStatus ApplyShellIntegration(ShellIntegrationAction action)
{
    const bool refresh = action == ShellIntegrationAction::Refresh;
    const bool enable = refresh || action == ShellIntegrationAction::Enable;
    const bool force = action == ShellIntegrationAction::ForceUnregister;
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

    const ShellWriteLock lock(L"Local\\NeoSniffer.ExplorerVerbs");
    std::wstring exe;
    const DWORD error = lock.error ? lock.error : (force ? ERROR_SUCCESS : CurrentExecutable(exe));
    if (error)
    {
        recordErr(error, lock.error ? L"CreateMutexW/WaitForSingleObject" : L"GetModuleFileNameW", L"");
        return g_shellStatus = res;
    }
    const auto cmd = force ? L"" : ScanCommand(exe);

    if (!enable)
    {
        for (const wchar_t* base : kShellRegBases)
        {
            const auto owner = GetVerbOwner(base, cmd);
            if (owner == VerbOwner::Missing || (!force && owner != VerbOwner::Current)) continue;
            LSTATUS st = RegDeleteTreeW(HKEY_CURRENT_USER, base);
            if (st == ERROR_SUCCESS)
                res.changed = true;
            else if (st != ERROR_FILE_NOT_FOUND && st != ERROR_PATH_NOT_FOUND)
                recordErr(st, L"RegDeleteTreeW", base);
        }
        // P1: only notify Explorer when keys were actually removed (avoids desktop flicker on startup).
        if (res.changed)
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        g_shellStatus = res;
        return res;
    }

    for (const wchar_t* base : kShellRegBases)
    {
        const auto owner = GetVerbOwner(base, cmd);
        if (refresh && owner != VerbOwner::Current) return g_shellStatus = res;
        if (owner == VerbOwner::Other) {
            res.conflict = true;
            recordErr(ERROR_ALREADY_EXISTS, L"", base);
            return g_shellStatus = res;
        }
    }

    const wchar_t* label = ss::i18n::T(L"shell.menu_label");
    std::wstring icon = L"\"" + exe + L"\",0";

    // P1: skip registry writes & SHChangeNotify if all keys already match desired values.
    bool alreadyExact = true;
    for (const wchar_t* base : kShellRegBases)
    {
        std::wstring curLabel, curIcon;
        if (!ReadRegStringValue(HKEY_CURRENT_USER, base, L"", curLabel) || curLabel != label ||
            !ReadRegStringValue(HKEY_CURRENT_USER, base, L"Icon", curIcon) || curIcon != icon)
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

    const wchar_t* createdBases[_countof(kShellRegBases)]{};
    size_t created = 0;
    for (const wchar_t* base : kShellRegBases)
    {
        const auto owner = GetVerbOwner(base, cmd);
        if (owner == VerbOwner::Other || (refresh && owner == VerbOwner::Missing)) {
            res.conflict = true;
            recordErr(ERROR_ALREADY_EXISTS, L"", base);
            break;
        }
        HKEY key = nullptr;
        DWORD disposition = 0;
        const bool missing = owner == VerbOwner::Missing;
        LSTATUS st = missing
            ? RegCreateKeyExW(HKEY_CURRENT_USER, base, 0, nullptr, REG_OPTION_NON_VOLATILE,
                              KEY_WRITE, nullptr, &key, &disposition)
            : RegOpenKeyExW(HKEY_CURRENT_USER, base, 0, KEY_SET_VALUE, &key);
        if (st != ERROR_SUCCESS)
        {
            recordErr(st, missing ? L"RegCreateKeyExW" : L"RegOpenKeyExW", base);
            break;
        }
        if (disposition == REG_CREATED_NEW_KEY)
            createdBases[created++] = base;
        else if (GetVerbOwner(base, cmd) != VerbOwner::Current) {
            RegCloseKey(key);
            res.conflict = true;
            recordErr(ERROR_ALREADY_EXISTS, L"", base);
            break;
        }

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

        if (res.ok && disposition == REG_CREATED_NEW_KEY)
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
        // Leave any registration that was already present intact.
        for (size_t i = 0; i < created; ++i)
            RegDeleteTreeW(HKEY_CURRENT_USER, createdBases[i]);
    }
    else
    {
        res.changed = true;
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    g_shellStatus = res;
    return res;
}

static ShortcutResult CreateShortcutAt(const std::wstring& path, const std::wstring& exe)
{
    using Microsoft::WRL::ComPtr;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        return {ShortcutOutcome::AlreadyExists, S_OK, path};
    if (const DWORD error = GetLastError(); error != ERROR_FILE_NOT_FOUND)
        return {ShortcutOutcome::Failed, HRESULT_FROM_WIN32(error), path};

    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
    if (SUCCEEDED(hr)) hr = link.As(&file);
    if (SUCCEEDED(hr)) hr = link->SetPath(exe.c_str());
    if (SUCCEEDED(hr))
        hr = link->SetWorkingDirectory(exe.substr(0, exe.find_last_of(L"\\/") + 1).c_str());
    GUID id{};
    if (SUCCEEDED(hr)) hr = CoCreateGuid(&id);
    if (FAILED(hr)) return {ShortcutOutcome::Failed, hr, path};

    wchar_t suffix[39]{};
    if (!StringFromGUID2(id, suffix, _countof(suffix)))
        return {ShortcutOutcome::Failed, E_FAIL, path};
    const auto staged = path + suffix + L".tmp";
    hr = file->Save(staged.c_str(), FALSE);
    file.Reset();
    link.Reset();
    if (SUCCEEDED(hr)) {
        // No replacement flag: keep any item created after the initial existence check.
        if (MoveFileExW(staged.c_str(), path.c_str(), 0)) {
            SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, path.c_str(), nullptr);
            return {ShortcutOutcome::Created, S_OK, path};
        }
        const DWORD error = GetLastError();
        if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ||
            GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            DeleteFileW(staged.c_str());
            return {ShortcutOutcome::AlreadyExists, S_OK, path};
        }
        hr = HRESULT_FROM_WIN32(error);
    }
    DeleteFileW(staged.c_str());
    return {ShortcutOutcome::Failed, hr, path};
}

ShortcutResult CreatePortableShortcut(ShortcutFolder folder)
{
    std::wstring exe;
    if (const DWORD error = CurrentExecutable(exe))
        return {ShortcutOutcome::Failed, HRESULT_FROM_WIN32(error)};

    PWSTR directory = nullptr;
    const auto& id = folder == ShortcutFolder::StartMenu ? FOLDERID_Programs : FOLDERID_Desktop;
    const HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &directory);
    std::wstring path;
    if (SUCCEEDED(hr)) path = std::wstring(directory) + L"\\NeoSniffer (Portable).lnk";
    CoTaskMemFree(directory);
    if (FAILED(hr)) return {ShortcutOutcome::Failed, hr};
    return CreateShortcutAt(path, exe);
}

} // namespace ss::ui
