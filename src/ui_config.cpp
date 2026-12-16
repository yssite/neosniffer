// ============================================================================
// NeoSniffer Native Config Dialog (Compact + Anti-Aliased, Win32 Tool Style)
//
// Architecture (3 Layers):
//   1. Layout & Theme Layer   : DPI scaling, dark/light color tokens, window /
//                               sidebar / content / row / table / footer rects.
//   2. Control & State Layer  : C++20 config field adapters, tab/row schemas,
//                               hit-testing, slider/scrollbar capture, native
//                               inline cell editor, modal dialog loop.
//   3. Render Layer           : Offscreen double-buffered GDI (1px hairlines,
//                               ClearType text) + lightweight SSAA checkbox
//                               tick via AlphaBlend (zero GDI+ dependency).
//
// Constraints: Win32 + GDI + msimg32, C++20, no exceptions, no RTTI.
// ============================================================================

#include "ui_config.h"
#include "ui_shell.h"
#include "ui_help.h"
#include "ui_theme.h"
#include "i18n.h"
#include "app_version.h"

#include <windowsx.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <string_view>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace ss::ui {

bool QuerySystemDarkMode() {
    DWORD light = 0, bytes = sizeof(light);
    return RegGetValueW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes) == ERROR_SUCCESS &&
           bytes == sizeof(light) && light == 0;
}

namespace {

// ============================================================================
// Utilities & RAII Wrappers (Zero GDI / GDI+ Leaks)
// ============================================================================

constexpr int kMinInt(int a, int b) { return a < b ? a : b; }
constexpr int kMaxInt(int a, int b) { return a > b ? a : b; }
constexpr int kClampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

constexpr wchar_t kReleaseRoot[] = L"/yssite/neosniffer/releases";
constexpr wchar_t kGitHub[] = L"https://github.com";
constexpr UINT_PTR kUpdateTimer = 1;
constexpr UINT_PTR kConfigTransferTimer = 2;
constexpr UINT_PTR kShortcutTimer = 3;
constexpr int kUpdateAction = 3;

enum class UpdateStatus { Failed, Current, NoPackage, Available };
struct UpdateCheck {
    std::atomic<bool> done{false};
    UpdateStatus status = UpdateStatus::Failed;
    std::wstring releaseUrl;
};

bool ParseReleaseVersion(std::wstring_view version, std::array<unsigned, 3>& parts)
{
    for (size_t i = 0; i < parts.size(); ++i) {
        const size_t end = version.find(L'.');
        if ((end == version.npos) != (i == parts.size() - 1)) return false;
        const auto component = version.substr(0, end);
        if (component.empty() || component.size() > 5) return false;
        for (wchar_t digit : component) {
            if (digit < L'0' || digit > L'9') return false;
            parts[i] = parts[i] * 10 + (digit - L'0');
        }
        if (end != version.npos) version.remove_prefix(end + 1);
    }
    return true;
}

DWORD ReleaseHead(HINTERNET connection, const std::wstring& path, std::wstring* location = nullptr)
{
    using HttpHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    HttpHandle request(WinHttpOpenRequest(connection, L"HEAD", path.c_str(), nullptr,
                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE),
                       WinHttpCloseHandle);
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!request || !WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)) ||
        !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) return 0;

    DWORD status = 0, bytes = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &bytes, WINHTTP_NO_HEADER_INDEX)) return 0;
    if (location) {
        wchar_t value[256]{};
        bytes = sizeof(value);
        if (WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                value, &bytes, WINHTTP_NO_HEADER_INDEX)) *location = value;
    }
    return status;
}

UpdateStatus FindRelease(std::wstring& url)
{
    using HttpHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    HttpHandle session(WinHttpOpen(L"NeoSniffer/" NEOSNIFFER_VERSION_TEXT, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), 4000, 4000, 4000, 4000))
        return UpdateStatus::Failed;
    HttpHandle connection(WinHttpConnect(session.get(), L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0),
                          WinHttpCloseHandle);
    if (!connection) return UpdateStatus::Failed;

    std::wstring location;
    if (ReleaseHead(connection.get(), std::wstring(kReleaseRoot) + L"/latest", &location) != 302)
        return UpdateStatus::Failed;
    std::wstring_view path = location;
    if (path.starts_with(kGitHub)) path.remove_prefix(std::wstring_view(kGitHub).size());
    const std::wstring tagPrefix = std::wstring(kReleaseRoot) + L"/tag/v";
    if (!path.starts_with(tagPrefix)) return UpdateStatus::Failed;
    const auto version = path.substr(tagPrefix.size());
    std::array<unsigned, 3> latest{};
    if (!ParseReleaseVersion(version, latest)) return UpdateStatus::Failed;
    constexpr std::array<unsigned, 3> current{NEOSNIFFER_VERSION_MAJOR, NEOSNIFFER_VERSION_MINOR,
                                              NEOSNIFFER_VERSION_PATCH};
    if (latest <= current) return UpdateStatus::Current;

    const std::wstring versionText(version);
#if defined(_M_ARM64) || defined(__aarch64__)
    constexpr auto archiveSuffix = L"-win-arm64.zip";
#else
    constexpr auto archiveSuffix = L"-win-x64.zip";
#endif
    const DWORD status = ReleaseHead(connection.get(), std::wstring(kReleaseRoot) + L"/download/v" + versionText +
                                     L"/NeoSniffer-" + versionText + archiveSuffix);
    if (status == 404) return UpdateStatus::NoPackage;
    if (status != 302 && status != 200) return UpdateStatus::Failed;
    url = std::wstring(kGitHub) + tagPrefix + versionText;
    return UpdateStatus::Available;
}

DWORD WINAPI RunUpdateCheck(void* param)
{
    std::unique_ptr<std::shared_ptr<UpdateCheck>> job(static_cast<std::shared_ptr<UpdateCheck>*>(param));
    (*job)->status = FindRelease((*job)->releaseUrl);
    (*job)->done.store(true, std::memory_order_release);
    return 0;
}

struct ScopedFont {
    HFONT handle = nullptr;
    ScopedFont() = default;
    explicit ScopedFont(HFONT h) : handle(h) {}
    ~ScopedFont() { Reset(); }
    ScopedFont(const ScopedFont&) = delete;
    ScopedFont& operator=(const ScopedFont&) = delete;
    void Reset(HFONT h = nullptr) {
        if (handle) DeleteObject(handle);
        handle = h;
    }
    operator HFONT() const { return handle; }
};

struct ScopedPen {
    HPEN handle = nullptr;
    explicit ScopedPen(HPEN h = nullptr) : handle(h) {}
    ~ScopedPen() { if (handle) DeleteObject(handle); }
    ScopedPen(const ScopedPen&) = delete;
    ScopedPen& operator=(const ScopedPen&) = delete;
    operator HPEN() const { return handle; }
};

struct ScopedBrush {
    HBRUSH handle = nullptr;
    explicit ScopedBrush(HBRUSH h = nullptr) : handle(h) {}
    ~ScopedBrush() { if (handle) DeleteObject(handle); }
    ScopedBrush(const ScopedBrush&) = delete;
    ScopedBrush& operator=(const ScopedBrush&) = delete;
    operator HBRUSH() const { return handle; }
};

struct ScopedBitmap {
    HBITMAP handle = nullptr;
    explicit ScopedBitmap(HBITMAP h = nullptr) : handle(h) {}
    ~ScopedBitmap() { if (handle) DeleteObject(handle); }
    ScopedBitmap(const ScopedBitmap&) = delete;
    ScopedBitmap& operator=(const ScopedBitmap&) = delete;
    operator HBITMAP() const { return handle; }
};

struct ScopedDC {
    HDC handle = nullptr;
    explicit ScopedDC(HDC h = nullptr) : handle(h) {}
    ~ScopedDC() { if (handle) DeleteDC(handle); }
    ScopedDC(const ScopedDC&) = delete;
    ScopedDC& operator=(const ScopedDC&) = delete;
    operator HDC() const { return handle; }
};

// ============================================================================
// C++20 Safe Adapters for ss::AppConfig Fields
// ============================================================================

namespace cfg_detail {

template <typename T>
std::wstring ToWString(const T& v) {
    using D = std::decay_t<T>;
    if constexpr (std::is_same_v<D, std::wstring>) {
        return v;
    } else if constexpr (requires(const D& x) { x.wstring(); }) {
        return v.wstring();
    } else {
        return {};
    }
}

template <typename T>
void AssignFromWString(T& dst, const std::wstring& src) {
    using D = std::decay_t<T>;
    if constexpr (std::is_same_v<D, std::wstring>) {
        dst = src;
    }
}

template <typename T>
COLORREF ReadColor(const T& c) {
    return static_cast<COLORREF>(c);
}

template <typename T>
void WriteColor(T& dst, COLORREF c) {
    dst = static_cast<std::decay_t<T>>(c);
}

template <typename T>
int ReadStyleIndex(const T& v) {
    using D = std::decay_t<T>;
    if constexpr (std::is_enum_v<D> || std::is_integral_v<D>) {
        return static_cast<int>(v) == 0 ? 0 : 1;
    } else {
        std::wstring s = ToWString(v);
        for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
        return (s.find(L"class") != std::wstring::npos || s == L"1") ? 1 : 0;
    }
}

template <typename T>
void WriteStyleIndex(T& dst, int idx) {
    using D = std::decay_t<T>;
    int clamped = idx == 0 ? 0 : 1;
    if constexpr (std::is_enum_v<D> || std::is_integral_v<D>) {
        dst = static_cast<D>(clamped);
    } else {
        AssignFromWString(dst, clamped == 0 ? L"Flat Colors" : L"File Classes");
    }
}

int ReadLanguageIndex(const std::wstring& v) {
    std::wstring s = v;
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    if (s == L"zh") return 1;
    if (s == L"en") return 2;
    return 0;  // "auto"
}

void WriteLanguageIndex(std::wstring& dst, int idx) {
    if (idx == 1) dst = L"zh";
    else if (idx == 2) dst = L"en";
    else dst = L"auto";
}

template <typename T>
std::wstring ExtensionsToWString(const T& v) {
    using D = std::decay_t<T>;
    if constexpr (std::is_same_v<D, std::wstring> || std::is_same_v<D, std::string>) {
        return ToWString(v);
    } else {
        std::wstring out;
        for (const auto& tok : v) {
            std::wstring w = ToWString(tok);
            if (w.empty()) continue;
            if (!out.empty()) out += L"; ";
            out += w;
        }
        return out;
    }
}

template <typename T>
void AssignExtensions(T& dst, const std::wstring& text) {
    using D = std::decay_t<T>;
    if constexpr (std::is_same_v<D, std::wstring> || std::is_same_v<D, std::string>) {
        AssignFromWString(dst, text);
    } else {
        dst.clear();
        std::wstring cur;
        auto flush = [&]() {
            size_t start = 0;
            while (start < cur.size() && (cur[start] == L'*' || cur[start] == L'.')) ++start;
            if (start < cur.size()) {
                typename D::value_type elem{};
                AssignFromWString(elem, cur.substr(start));
                dst.push_back(std::move(elem));
            }
            cur.clear();
        };
        for (wchar_t ch : text) {
            if (ch == L';' || ch == L',' || ch == L' ' || ch == L'\t') {
                flush();
            } else {
                cur.push_back(ch);
            }
        }
        flush();
    }
}

template <typename Item>
std::wstring GetClassName(const Item& item) {
    return ToWString(item.name);
}

template <typename Item>
void SetClassName(Item& item, const std::wstring& v) {
    AssignFromWString(item.name, v);
}

template <typename Item>
std::wstring GetClassExts(const Item& item) {
    if constexpr (requires { item.extensions; }) {
        return ExtensionsToWString(item.extensions);
    } else if constexpr (requires { item.exts; }) {
        return ExtensionsToWString(item.exts);
    } else if constexpr (requires { item.patterns; }) {
        return ExtensionsToWString(item.patterns);
    } else if constexpr (requires { item.pattern; }) {
        return ExtensionsToWString(item.pattern);
    } else {
        return {};
    }
}

template <typename Item>
void SetClassExts(Item& item, const std::wstring& v) {
    if constexpr (requires { item.extensions; }) {
        AssignExtensions(item.extensions, v);
    } else if constexpr (requires { item.exts; }) {
        AssignExtensions(item.exts, v);
    } else if constexpr (requires { item.patterns; }) {
        AssignExtensions(item.patterns, v);
    } else if constexpr (requires { item.pattern; }) {
        AssignExtensions(item.pattern, v);
    }
}

template <typename Item>
COLORREF GetClassColor(const Item& item) {
    return ReadColor(item.color);
}

template <typename Item>
void SetClassColor(Item& item, COLORREF c) {
    WriteColor(item.color, c);
}

}  // namespace cfg_detail

// ============================================================================
// LAYER 1: Layout & Theme
// ============================================================================

struct ThemePalette {
    COLORREF bg;
    COLORREF panel;
    COLORREF input;
    COLORREF border;
    COLORREF borderHover;
    COLORREF text;
    COLORREF textHover;
    COLORREF textMuted;
    COLORREF accent;
    COLORREF accentHover;
    COLORREF accentText;
    COLORREF rowSelected;
    COLORREF thumbBorder;
    COLORREF thumbBorderActive;
};

ThemePalette MakePalette(bool dark) {
    if (dark) {
        return ThemePalette{
            kDarkChrome,            // bg
            RGB(0x22, 0x22, 0x27),  // panel
            RGB(0x2A, 0x2A, 0x31),  // input
            RGB(0x39, 0x39, 0x43),  // border
            RGB(0x58, 0x58, 0x66),  // borderHover
            RGB(0xEC, 0xEC, 0xF0),  // text
            RGB(0xFF, 0xFF, 0xFF),  // textHover
            RGB(0xA8, 0xAA, 0xB4),  // textMuted
            RGB(0x4C, 0x9A, 0xFF),  // accent
            RGB(0x66, 0xA9, 0xFF),  // accentHover
            RGB(0xFF, 0xFF, 0xFF),  // accentText
            RGB(0x1D, 0x30, 0x48),  // rowSelected
            RGB(0x1B, 0x1B, 0x1F),  // thumbBorder
            RGB(0xEC, 0xEC, 0xF0),  // thumbBorderActive
        };
    }
    return ThemePalette{
        kLightChrome,            // bg
        RGB(0xFF, 0xFF, 0xFF),  // panel
        RGB(0xEC, 0xEE, 0xF2),  // input
        RGB(0xCF, 0xD4, 0xDC),  // border
        RGB(0x8C, 0x95, 0xA4),  // borderHover
        RGB(0x1B, 0x1D, 0x22),  // text
        RGB(0x00, 0x00, 0x00),  // textHover
        RGB(0x52, 0x58, 0x64),  // textMuted
        RGB(0x1F, 0x6F, 0xEB),  // accent
        RGB(0x19, 0x5F, 0xD0),  // accentHover
        RGB(0xFF, 0xFF, 0xFF),  // accentText
        RGB(0xE0, 0xEC, 0xFC),  // rowSelected
        RGB(0xFF, 0xFF, 0xFF),  // thumbBorder
        RGB(0x1B, 0x1D, 0x22),  // thumbBorderActive
    };
}

struct LayoutMetrics {
    int dpi = 96;

    int S(int px) const { return MulDiv(px, dpi, 96); }
    float Sf(float px) const { return px * static_cast<float>(dpi) / 96.0f; }

    int WindowW() const { return S(720); }
    int WindowH() const { return S(560); }
    int NavW() const { return S(160); }
    int FooterH() const { return S(48); }

    int PageHeaderH() const { return S(36); }
    int GroupHeaderH() const { return S(26); }
    int GroupHeaderBottomGap() const { return S(6); }
    int GroupGap() const { return S(12); }

    int PadX() const { return S(12); }
    int PadTop() const { return S(10); }
    int InlineGap() const { return S(10); }

    int RowH() const { return S(32); }
    int LabelW() const { return S(185); }
    int CtrlH() const { return S(18); }

    int CheckboxSize() const { return S(16); }
    int SwatchSize() const { return S(18); }
    int SliderTrackH() const { return kMaxInt(2, S(2)); }
    int SliderThumbSize() const { return kMaxInt(8, S(10)); }
    int SliderValueW() const { return S(52); }

    int SegItemW() const { return S(96); }
    int SegLangItemW() const { return S(84); }
    int SegItemH() const { return S(24); }

    int NavItemH() const { return S(32); }

    int FooterBtnW() const { return S(80); }
    int FooterBtnH() const { return S(26); }
    int FooterBtnGap() const { return S(6); }

    int ToolbarH() const { return S(32); }
    int ToolBtnW() const { return S(62); }
    int ToolBtnH() const { return S(24); }
    int RestoreBtnW() const { return S(116); }
    int TableRowH() const { return S(22); }
    int TableHeaderH() const { return S(22); }
    int TableNameColW() const { return S(170); }
    int TableColorColW() const { return S(50); }  // Fits the 18 px swatch and the localized column heading.
    int TableSwatchSize() const { return S(16); }
    int ScrollbarW() const { return S(8); }
    int BodyScrollbarW() const { return S(8); }
};

struct TableLayout {
    RECT descriptionRect{};
    RECT toolbarRect{};
    RECT btnAddRect{};
    RECT btnDelRect{};
    RECT btnRestoreRect{};
    RECT hintRect{};

    RECT frameRect{};
    RECT headerRect{};
    RECT bodyRect{};
    RECT scrollTrackRect{};
    RECT scrollThumbRect{};

    int colNameX = 0;
    int colNameW = 0;
    int colExtX = 0;
    int colExtW = 0;
    int colColorX = 0;
    int colColorW = 0;

    int visibleRows = 0;
    bool hasScrollbar = false;

    RECT RowRect(int visIdx, int rowH) const {
        int y = bodyRect.top + visIdx * rowH;
        return RECT{bodyRect.left, y, colColorX + colColorW, y + rowH};
    }
    RECT CellRect(int visIdx, int col, int rowH) const {
        int y = bodyRect.top + visIdx * rowH;
        if (col == 0) return RECT{colNameX, y, colNameX + colNameW, y + rowH};
        if (col == 1) return RECT{colExtX, y, colExtX + colExtW, y + rowH};
        return RECT{colColorX, y, colColorX + colColorW, y + rowH};
    }
    RECT SwatchRect(int visIdx, int rowH, int swatchSz) const {
        RECT cell = CellRect(visIdx, 2, rowH);
        int cx = (cell.left + cell.right) / 2;
        int cy = (cell.top + cell.bottom) / 2;
        int half = swatchSz / 2;
        return RECT{cx - half, cy - half, cx - half + swatchSz, cy - half + swatchSz};
    }
};

struct DialogLayout {
    RECT clientRect{};
    RECT navRect{};
    RECT contentRect{};
    RECT pageTitleRect{};
    RECT bodyRect{};
    RECT footerRect{};

    RECT okBtnRect{};
    RECT cancelBtnRect{};

    bool bodyHasScrollbar = false;
    int bodyContentH = 0;
    int bodyViewportH = 0;
    RECT bodyScrollTrackRect{};
    RECT bodyScrollThumbRect{};

    TableLayout table{};
};

// ============================================================================
// LAYER 2: Control Model & Interaction State
// ============================================================================

enum class TabId : int {
    General,
    Scanning,
    Treemap,
    FileClasses,
    About,
    Count,
};

constexpr const wchar_t* kTabNameKeys[] = {
    L"cfg.tab.general",
    L"cfg.tab.scanning",
    L"cfg.tab.treemap",
    L"cfg.tab.classes",
    L"cfg.tab.about",
};
static_assert(_countof(kTabNameKeys) == static_cast<int>(TabId::Count));

enum class RowKind {
    GroupHeader,
    Note,
    Slider,
    Checkbox,
    ColorSwatch,
    Segmented,
    ShellCleanup,
    Shortcuts,
    ConfigActions,
};

enum class ConfigAction { Import, Export, RestoreDefaults };

constexpr const wchar_t* kConfigActionKeys[] = {
    L"cfg.file.import", L"cfg.file.export", L"cfg.btn.restore_defaults",
};

constexpr const wchar_t* kShortcutActionKeys[] = {
    L"cfg.shortcut_start", L"cfg.shortcut_desktop",
};

struct ShortcutTask {
    ShortcutFolder folder;
    ShortcutResult result;
    std::atomic<bool> done{false};
};

DWORD WINAPI RunShortcutTask(void* argument) {
    std::unique_ptr<std::shared_ptr<ShortcutTask>> holder(
        static_cast<std::shared_ptr<ShortcutTask>*>(argument));
    auto& task = **holder;
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        task.result = CreatePortableShortcut(task.folder);
        CoUninitialize();
    } else {
        task.result.error = hr;
    }
    task.done.store(true, std::memory_order_release);
    return 0;
}

enum class ConfigTransferResult { Failed, Completed, IsActiveConfig };

struct ConfigTransfer {
    std::atomic<bool> done{false};
    ConfigAction action = ConfigAction::Import;
    ConfigTransferResult result = ConfigTransferResult::Failed;
    ss::AppConfig draft{};
    std::wstring file;
    std::wstring activeFile;
};

bool ReadConfigFileId(const std::wstring& path, BY_HANDLE_FILE_INFORMATION& info) {
    const auto filePath = ss::ToLongPath(path);
    HANDLE file = CreateFileW(filePath.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const bool ok = GetFileInformationByHandle(file, &info) != FALSE;
    CloseHandle(file);
    return ok;
}

bool SameConfigFile(const std::wstring& first, const std::wstring& second) {
    if (CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_EQUAL) return true;
    BY_HANDLE_FILE_INFORMATION a{}, b{};
    return ReadConfigFileId(first, a) && ReadConfigFileId(second, b) &&
           a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
           a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
}

DWORD WINAPI RunConfigTransfer(void* argument) {
    std::unique_ptr<std::shared_ptr<ConfigTransfer>> transferHolder(
        static_cast<std::shared_ptr<ConfigTransfer>*>(argument));
    auto& transfer = **transferHolder;
    if (transfer.action == ConfigAction::Import) {
        constexpr size_t maxImportBytes = 16u * 1024 * 1024;
        if (transfer.draft.Load(transfer.file, maxImportBytes))
            transfer.result = ConfigTransferResult::Completed;
    } else if (SameConfigFile(transfer.activeFile, transfer.file)) {
        transfer.result = ConfigTransferResult::IsActiveConfig;
    } else {
        transfer.draft.path = std::move(transfer.file);
        if (transfer.draft.Save()) transfer.result = ConfigTransferResult::Completed;
    }
    transfer.done.store(true, std::memory_order_release);
    return 0;
}

enum class FieldId {
    None,
    // Geometry
    MinElementSizePx,
    InitialDetailLevel,
    FontSize,
    Proportions,
    LevelContrast,
    BorderContrast,
    // Animation
    ZoomTimeMs,
    UseDynaSmooth,
    // Behavior
    UseMftScanner,
    HideAdminHint,
    AlwaysRunAsAdmin,
    ShellIntegration,
    ShowFreeSpace,
    ShowUnknownSpace,
    UseSorting,
    ShowTypeHints,
    ShowTooltipDate,
    ShowTooltipAge,
    // Appearance & Colors
    ThemeMode,
    Language,
    InitialStyle,
    TreemapRenderer,
    DriveColor,
    FolderColor,
    FileColor,
    FreeColor,
    UnknownColor,
};

struct SettingRow {
    RowKind kind = RowKind::GroupHeader;
    FieldId field = FieldId::None;
    const wchar_t* label = L"";
    int minVal = 0;
    int maxVal = 100;
    const wchar_t* suffix = L"";
    bool showSign = false;
};

struct RowGeometry {
    RECT rowRect{};
    RECT labelRect{};
    RECT controlRect{};
    RECT valueRect{};
    // Segments and grouped action buttons share the same rectangle slots.
    RECT segRects[3]{};
    int segCount = 0;
};

enum class HitKind {
    None,
    NavItem,
    RowControl,
    RowSegButton,
    FooterOk,
    FooterCancel,
    TableAdd,
    TableDelete,
    TableRestoreDefaults,
    TableRow,
    TableSwatch,
    TableScrollThumb,
    TableScrollTrack,
    BodyScrollThumb,
    BodyScrollTrack,
    AboutAction,
    ShellCleanup,
    ShortcutAction,
    ConfigAction,
};

struct HitTarget {
    HitKind kind = HitKind::None;
    int index = -1;
    int subIndex = -1;

    bool operator==(const HitTarget& o) const {
        return kind == o.kind && index == o.index && subIndex == o.subIndex;
    }
    bool operator!=(const HitTarget& o) const { return !(*this == o); }
};

std::vector<SettingRow> BuildRowsForTab(TabId tab) {
    using ss::i18n::T;
    std::vector<SettingRow> rows;
    switch (tab) {
        case TabId::General:
            rows = {
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.theme")},
                {RowKind::Segmented, FieldId::ThemeMode, T(L"cfg.theme")},
                {RowKind::Segmented, FieldId::Language, T(L"cfg.language")},
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.integration")},
                {RowKind::Checkbox, FieldId::ShellIntegration, T(L"cfg.shell_integration")},
                {RowKind::ShellCleanup, FieldId::None, T(L"cfg.shell_cleanup")},
                {RowKind::Shortcuts, FieldId::None, T(L"cfg.shortcuts")},
                {RowKind::GroupHeader, FieldId::None, T(L"about.config_path")},
                {RowKind::ConfigActions},
            };
            break;
        case TabId::Scanning:
            rows = {
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.scanning")},
                {RowKind::Checkbox, FieldId::UseMftScanner, T(L"cfg.use_mft")},
                {RowKind::Note, FieldId::None, T(L"cfg.use_mft.note")},
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.system")},
                {RowKind::Checkbox, FieldId::AlwaysRunAsAdmin, T(L"cfg.always_admin")},
                {RowKind::Checkbox, FieldId::HideAdminHint, T(L"cfg.hide_admin_hint")},
                {RowKind::Note, FieldId::None, T(L"cfg.admin.note")},
            };
            break;
        case TabId::Treemap:
            rows = {
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.display")},
                {RowKind::Checkbox, FieldId::ShowFreeSpace, T(L"cfg.show_free")},
                {RowKind::Checkbox, FieldId::ShowUnknownSpace, T(L"cfg.show_unknown")},
                {RowKind::Checkbox, FieldId::UseSorting, T(L"cfg.use_sorting")},
                {RowKind::Segmented, FieldId::InitialStyle, T(L"cfg.init_style")},
                {RowKind::Checkbox, FieldId::ShowTypeHints, T(L"cfg.type_hints")},
                {RowKind::Checkbox, FieldId::ShowTooltipDate, T(L"cfg.tip_date")},
                {RowKind::Checkbox, FieldId::ShowTooltipAge, T(L"cfg.tip_age")},
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.layout")},
                {RowKind::Slider, FieldId::InitialDetailLevel, T(L"cfg.init_detail"), 1, 15, L"", false},
                {RowKind::Slider, FieldId::MinElementSizePx, T(L"cfg.min_elem_size"), 3, 20, L" px", false},
                {RowKind::Slider, FieldId::FontSize, T(L"cfg.font_size"), 7, 16, L" pt", false},
                {RowKind::Slider, FieldId::Proportions, T(L"cfg.proportions"), -60, 60, L"", true},
                {RowKind::Slider, FieldId::LevelContrast, T(L"cfg.level_contrast"), 0, 50, L"", false},
                {RowKind::Slider, FieldId::BorderContrast, T(L"cfg.border_contrast"), 0, 50, L"", false},
                {RowKind::Checkbox, FieldId::UseDynaSmooth, T(L"cfg.dyna_smooth")},
                {RowKind::Slider, FieldId::ZoomTimeMs, T(L"cfg.zoom_time"), 0, 600, L" ms", false},
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.colors")},
                {RowKind::Note, FieldId::None, T(L"cfg.colors.note")},
                {RowKind::ColorSwatch, FieldId::DriveColor, T(L"cfg.color.drive")},
                {RowKind::ColorSwatch, FieldId::FolderColor, T(L"cfg.color.folder")},
                {RowKind::ColorSwatch, FieldId::FileColor, T(L"cfg.color.file")},
                {RowKind::ColorSwatch, FieldId::FreeColor, T(L"cfg.color.free")},
                {RowKind::ColorSwatch, FieldId::UnknownColor, T(L"cfg.color.unknown")},
                {RowKind::GroupHeader, FieldId::None, T(L"cfg.grp.advanced")},
                {RowKind::Segmented, FieldId::TreemapRenderer, T(L"cfg.treemap_renderer")},
            };
            break;
        case TabId::FileClasses:
        case TabId::About:
        case TabId::Count:
            break;
    }
    return rows;
}

int GetIntField(const ss::AppConfig& c, FieldId id) {
    switch (id) {
        case FieldId::MinElementSizePx: return static_cast<int>(c.minElementSizePx);
        case FieldId::InitialDetailLevel: return static_cast<int>(c.initialDetailLevel);
        case FieldId::FontSize: return static_cast<int>(c.fontSize);
        case FieldId::Proportions: return static_cast<int>(c.proportions);
        case FieldId::LevelContrast: return static_cast<int>(c.levelContrast);
        case FieldId::BorderContrast: return static_cast<int>(c.borderContrast);
        case FieldId::ZoomTimeMs: return static_cast<int>(c.zoomTimeMs);
        default: return 0;
    }
}

void SetIntField(ss::AppConfig& c, FieldId id, int val) {
    switch (id) {
        case FieldId::MinElementSizePx: c.minElementSizePx = static_cast<decltype(c.minElementSizePx)>(val); break;
        case FieldId::InitialDetailLevel: c.initialDetailLevel = static_cast<decltype(c.initialDetailLevel)>(val); break;
        case FieldId::FontSize: c.fontSize = static_cast<decltype(c.fontSize)>(val); break;
        case FieldId::Proportions: c.proportions = static_cast<decltype(c.proportions)>(val); break;
        case FieldId::LevelContrast: c.levelContrast = static_cast<decltype(c.levelContrast)>(val); break;
        case FieldId::BorderContrast: c.borderContrast = static_cast<decltype(c.borderContrast)>(val); break;
        case FieldId::ZoomTimeMs: c.zoomTimeMs = static_cast<decltype(c.zoomTimeMs)>(val); break;
        default: break;
    }
}

bool GetBoolField(const ss::AppConfig& c, FieldId id) {
    switch (id) {
        case FieldId::UseDynaSmooth: return static_cast<bool>(c.useDynaSmooth);
        case FieldId::UseMftScanner: return static_cast<bool>(c.useMftScanner);
        case FieldId::HideAdminHint: return static_cast<bool>(c.hideAdminHint);
        case FieldId::AlwaysRunAsAdmin: return static_cast<bool>(c.alwaysRunAsAdmin);
        case FieldId::ShellIntegration: return static_cast<bool>(c.shellIntegration);
        case FieldId::ShowFreeSpace: return static_cast<bool>(c.showFreeSpace);
        case FieldId::ShowUnknownSpace: return static_cast<bool>(c.showUnknownSpace);
        case FieldId::UseSorting: return static_cast<bool>(c.useSorting);
        case FieldId::ShowTypeHints: return c.showTypeHints;
        case FieldId::ShowTooltipDate: return static_cast<bool>(c.showTooltipDate);
        case FieldId::ShowTooltipAge: return static_cast<bool>(c.showTooltipAge);
        default: return false;
    }
}

void SetBoolField(ss::AppConfig& c, FieldId id, bool val) {
    switch (id) {
        case FieldId::UseDynaSmooth: c.useDynaSmooth = static_cast<decltype(c.useDynaSmooth)>(val); break;
        case FieldId::UseMftScanner: c.useMftScanner = static_cast<decltype(c.useMftScanner)>(val); break;
        case FieldId::HideAdminHint: c.hideAdminHint = static_cast<decltype(c.hideAdminHint)>(val); break;
        case FieldId::AlwaysRunAsAdmin: c.alwaysRunAsAdmin = static_cast<decltype(c.alwaysRunAsAdmin)>(val); break;
        case FieldId::ShellIntegration: c.shellIntegration = static_cast<decltype(c.shellIntegration)>(val); break;
        case FieldId::ShowFreeSpace: c.showFreeSpace = static_cast<decltype(c.showFreeSpace)>(val); break;
        case FieldId::ShowUnknownSpace: c.showUnknownSpace = static_cast<decltype(c.showUnknownSpace)>(val); break;
        case FieldId::UseSorting: c.useSorting = static_cast<decltype(c.useSorting)>(val); break;
        case FieldId::ShowTypeHints: c.showTypeHints = val; break;
        case FieldId::ShowTooltipDate: c.showTooltipDate = static_cast<decltype(c.showTooltipDate)>(val); break;
        case FieldId::ShowTooltipAge: c.showTooltipAge = static_cast<decltype(c.showTooltipAge)>(val); break;
        default: break;
    }
}

COLORREF GetColorField(const ss::AppConfig& c, FieldId id) {
    switch (id) {
        case FieldId::DriveColor: return cfg_detail::ReadColor(c.driveColor);
        case FieldId::FolderColor: return cfg_detail::ReadColor(c.folderColor);
        case FieldId::FileColor: return cfg_detail::ReadColor(c.fileColor);
        case FieldId::FreeColor: return cfg_detail::ReadColor(c.freeColor);
        case FieldId::UnknownColor: return cfg_detail::ReadColor(c.unknownColor);
        default: return RGB(128, 128, 128);
    }
}

void SetColorField(ss::AppConfig& c, FieldId id, COLORREF color) {
    switch (id) {
        case FieldId::DriveColor: cfg_detail::WriteColor(c.driveColor, color); break;
        case FieldId::FolderColor: cfg_detail::WriteColor(c.folderColor, color); break;
        case FieldId::FileColor: cfg_detail::WriteColor(c.fileColor, color); break;
        case FieldId::FreeColor: cfg_detail::WriteColor(c.freeColor, color); break;
        case FieldId::UnknownColor: cfg_detail::WriteColor(c.unknownColor, color); break;
        default: break;
    }
}


struct GdiFonts {
    ScopedFont ui;          // 9.5pt regular
    ScopedFont title;       // 12pt semibold
    ScopedFont group;       // 11pt semibold
    ScopedFont tableHeader; // 9pt semibold
    ScopedFont small;       // 9pt regular

    void Create(int dpi) {
        auto make = [&](int tenthPt, int weight) -> HFONT {
            int height = -MulDiv(tenthPt, dpi, 720);
            return CreateFontW(
                height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        };
        ui.Reset(make(95, FW_NORMAL));
        title.Reset(make(120, FW_SEMIBOLD));
        group.Reset(make(110, FW_SEMIBOLD));
        tableHeader.Reset(make(90, FW_SEMIBOLD));
        small.Reset(make(90, FW_NORMAL));
    }
};

struct DialogState {
    HWND hwnd = nullptr;
    HWND owner = nullptr;
    LayoutMetrics m{};
    ThemePalette pal{};
    GdiFonts fonts{};

    ss::AppConfig draft{};
    bool darkMode = true;
    std::wstring configPath;
    std::wstring mcpPath;
    bool mcpPresent = false;
    int copiedAboutAction = -1;
    std::shared_ptr<UpdateCheck> updateCheck;
    std::shared_ptr<ConfigTransfer> configTransfer;
    std::shared_ptr<ShortcutTask> shortcutTask;

    TabId activeTab = TabId::General;
    std::vector<SettingRow> rows;
    std::vector<RowGeometry> rowGeoms;
    DialogLayout layout{};

    HitTarget hover{};
    HitTarget pressed{};
    bool trackingMouse = false;

    // Slider drag capture
    int dragSliderRow = -1;

    // Settings body scroll state (tabs 0..3)
    int bodyScrollY = 0;
    bool draggingBodyScroll = false;
    int bodyScrollDragOffsetY = 0;

    // Cached shell integration registry presence on dialog open
    ShellRegistration shellRegistration = ShellRegistration::None;
    bool forceShellUnregister = false;

    // File classes table state
    int selectedClass = -1;
    int tableScroll = 0;
    bool draggingScroll = false;
    int scrollDragOffsetY = 0;

    // Native edit control over the selected table cell.
    HWND cellEdit = nullptr;
    int editRow = -1;
    int editCol = -1;  // 0 = name, 1 = extensions

    // Persistent custom colors for ChooseColorW
    std::array<COLORREF, 16> customColors{};

    // Modal loop state
    bool accepted = false;
    bool closed = false;

    bool IsEditingCell() const { return cellEdit != nullptr; }

    int ClassCount() const { return static_cast<int>(draft.classes.items.size()); }

    int MaxTableScroll() const {
        int excess = ClassCount() - layout.table.visibleRows;
        return excess > 0 ? excess : 0;
    }

    void ClampTableScroll() {
        tableScroll = kClampInt(tableScroll, 0, MaxTableScroll());
    }

    void EnsureRowVisible(int rowIdx) {
        if (rowIdx < 0 || layout.table.visibleRows <= 0) return;
        if (rowIdx < tableScroll) {
            tableScroll = rowIdx;
        } else if (rowIdx >= tableScroll + layout.table.visibleRows) {
            tableScroll = rowIdx - layout.table.visibleRows + 1;
        }
        ClampTableScroll();
    }

    int MaxBodyScroll() const {
        int excess = layout.bodyContentH - layout.bodyViewportH;
        return excess > 0 ? excess : 0;
    }

    void ClampBodyScroll() {
        bodyScrollY = kClampInt(bodyScrollY, 0, MaxBodyScroll());
    }

    void SwitchTab(TabId tab) {
        if (IsEditingCell()) CommitCellEdit();
        activeTab = tab;
        copiedAboutAction = -1;
        rows = BuildRowsForTab(tab);
        dragSliderRow = -1;
        bodyScrollY = 0;
        draggingBodyScroll = false;
        draggingScroll = false;
        hover = {};
        if (tab == TabId::FileClasses) {
            if (selectedClass >= ClassCount()) selectedClass = ClassCount() - 1;
            if (selectedClass < 0 && ClassCount() > 0) selectedClass = 0;
        }
        RebuildLayout();
    }

    void PositionCellEdit() {
        if (!cellEdit) return;
        RECT cell = layout.table.CellRect(editRow - tableScroll, editCol, m.TableRowH());
        const int height = m.S(18);
        const int top = cell.top + (cell.bottom - cell.top - height) / 2;
        SendMessageW(cellEdit, WM_SETFONT, reinterpret_cast<WPARAM>(fonts.ui.handle), FALSE);
        SendMessageW(cellEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(m.S(4), m.S(4)));
        SetWindowPos(cellEdit, nullptr, cell.left + 1, top, kMaxInt(1, cell.right - cell.left - 2), height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void PlaceCellCaret(POINT point) const {
        MapWindowPoints(hwnd, cellEdit, &point, 1);
        const LRESULT position = SendMessageW(cellEdit, EM_CHARFROMPOS, 0, MAKELPARAM(point.x, point.y));
        SendMessageW(cellEdit, EM_SETSEL, LOWORD(position), LOWORD(position));
    }

    void BeginCellEdit(int rowIdx, int col, const POINT* click = nullptr) {
        if (rowIdx < 0 || rowIdx >= ClassCount() || (col != 0 && col != 1)) return;
        if (IsEditingCell()) CommitCellEdit();
        selectedClass = rowIdx;
        EnsureRowVisible(rowIdx);
        const auto& item = draft.classes.items[static_cast<size_t>(rowIdx)];
        const auto text = col == 0 ? cfg_detail::GetClassName(item) : cfg_detail::GetClassExts(item);
        cellEdit = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | ES_AUTOHSCROLL,
                                   0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!cellEdit) return;
        editRow = rowIdx;
        editCol = col;
        RebuildLayout();
        ShowWindow(cellEdit, SW_SHOW);
        SetFocus(cellEdit);
        if (click) {
            SendMessageW(cellEdit, EM_SETSEL, 0, 0);
            PlaceCellCaret(*click);
        } else {
            SendMessageW(cellEdit, EM_SETSEL, 0, -1);
        }
    }

    void CommitCellEdit() {
        if (!IsEditingCell()) return;
        const int length = GetWindowTextLengthW(cellEdit);
        std::wstring text(static_cast<size_t>(length) + 1, L'\0');
        text.resize(GetWindowTextW(cellEdit, text.data(), length + 1));
        auto& item = draft.classes.items[static_cast<size_t>(editRow)];
        if (editCol == 1) cfg_detail::SetClassExts(item, text);
        else if (!text.empty()) cfg_detail::SetClassName(item, text);
        CancelCellEdit();
    }

    void CancelCellEdit() {
        if (!IsEditingCell()) return;
        HWND edit = cellEdit;
        cellEdit = nullptr;
        editRow = -1;
        editCol = -1;
        if (GetFocus() == edit) SetFocus(hwnd);
        DestroyWindow(edit);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void AddFileClass() {
        if (IsEditingCell()) CommitCellEdit();
        using ItemT = typename decltype(draft.classes.items)::value_type;
        ItemT item{};
        cfg_detail::SetClassName(item, ss::i18n::T(L"cfg.classes.new_name"));
        cfg_detail::SetClassExts(item, L"ext");
        cfg_detail::SetClassColor(item, pal.accent);
        draft.classes.items.push_back(std::move(item));
        selectedClass = ClassCount() - 1;
        RebuildLayout();
        EnsureRowVisible(selectedClass);
        RebuildLayout();
        BeginCellEdit(selectedClass, 0);
    }

    void DeleteSelectedFileClass() {
        if (IsEditingCell()) CancelCellEdit();
        if (selectedClass < 0 || selectedClass >= ClassCount()) return;
        draft.classes.items.erase(draft.classes.items.begin() + selectedClass);
        if (selectedClass >= ClassCount()) selectedClass = ClassCount() - 1;
        RebuildLayout();
        ClampTableScroll();
        RebuildLayout();
    }

    void RestoreFileClasses() {
        if (MessageBoxW(hwnd, ss::i18n::T(L"cfg.classes.restore_confirm"),
                        ss::i18n::T(L"cfg.tab.classes"),
                        MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK) return;
        draft.classes = ss::FileClasses::Default();
        selectedClass = 0;
        tableScroll = 0;
        RebuildLayout();
    }

    void ReplaceDraft(ss::AppConfig replacement) {
        CancelCellEdit();
        replacement.path = draft.path;
        draft = std::move(replacement);
        if (draft.shellIntegration) forceShellUnregister = false;
        darkMode = draft.followSystemTheme ? QuerySystemDarkMode() : draft.darkMode;
        pal = MakePalette(darkMode);
        ApplyWindowChrome(hwnd, darkMode);
        ss::i18n::Init(draft.language);
        SetWindowTextW(hwnd, ss::i18n::T(L"cfg.window_title"));
        selectedClass = activeTab == TabId::FileClasses && ClassCount() > 0 ? 0 : -1;
        tableScroll = 0;
        rows = BuildRowsForTab(activeTab);
        RebuildLayout();
    }

    bool ImportInProgress() const {
        return configTransfer && configTransfer->action == ConfigAction::Import;
    }

    void RebuildLayout() {
        if (!hwnd) return;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        layout.clientRect = rc;

        const int navW = m.NavW();
        const int footerH = m.FooterH();
        const int upperBottom = kMaxInt(0, rc.bottom - footerH);

        layout.navRect = RECT{0, 0, navW, upperBottom};
        layout.contentRect = RECT{navW + 1, 0, rc.right, upperBottom};
        layout.footerRect = RECT{0, upperBottom + 1, rc.right, rc.bottom};

        // Page title + body inside content pane
        layout.pageTitleRect = RECT{
            layout.contentRect.left,
            layout.contentRect.top,
            layout.contentRect.right,
            layout.contentRect.top + m.PageHeaderH(),
        };
        layout.bodyRect = RECT{
            layout.contentRect.left,
            layout.pageTitleRect.bottom + 1,
            layout.contentRect.right,
            layout.contentRect.bottom,
        };

        // Footer buttons (right-aligned, 80x24, 6px gap)
        const int btnW = m.FooterBtnW();
        const int btnH = m.FooterBtnH();
        const int btnGap = m.FooterBtnGap();
        const int padX = m.PadX();
        const int btnY = layout.footerRect.top + (layout.footerRect.bottom - layout.footerRect.top - btnH) / 2;

        layout.cancelBtnRect = RECT{
            layout.footerRect.right - padX - btnW,
            btnY,
            layout.footerRect.right - padX,
            btnY + btnH,
        };
        layout.okBtnRect = RECT{
            layout.cancelBtnRect.left - btnGap - btnW,
            btnY,
            layout.cancelBtnRect.left - btnGap,
            btnY + btnH,
        };
        rowGeoms.clear();
        layout.bodyHasScrollbar = false;
        layout.bodyContentH = 0;
        layout.bodyViewportH = kMaxInt(0, layout.bodyRect.bottom - layout.bodyRect.top);
        layout.bodyScrollTrackRect = RECT{};
        layout.bodyScrollThumbRect = RECT{};

        if (activeTab != TabId::FileClasses) {
            const int labelW = m.LabelW();
            const int gap = m.InlineGap();
            const int rowH = m.RowH();
            const int ctrlH = m.CtrlH();
            const int padTop = m.PadTop();
            const int padBottom = m.S(14); // P1: clear margin so last row is never occluded by footer divider
            const int shortcutBtnW = m.S(160);
            const bool stackShortcuts = layout.bodyRect.right - layout.bodyRect.left -
                2 * padX - labelW - gap - m.BodyScrollbarW() - m.S(2) <
                2 * shortcutBtnW + m.FooterBtnGap();

            // First pass: measure total content height to decide scrollbar & clamp scroll offset
            int contentH = padTop;
            {
                bool seenGroup = false;
                for (const auto& row : rows) {
                    if (row.kind == RowKind::GroupHeader) {
                        if (seenGroup) contentH += m.GroupGap();
                        seenGroup = true;
                        contentH += m.GroupHeaderH() + m.GroupHeaderBottomGap();
                    } else {
                        contentH += row.kind == RowKind::Note ? m.S(38) : rowH;
                        if (row.kind == RowKind::Shortcuts && stackShortcuts) contentH += rowH;
                    }
                }
            }
            contentH += padBottom;

            layout.bodyContentH = contentH;
            layout.bodyHasScrollbar = (layout.bodyContentH > layout.bodyViewportH && layout.bodyViewportH > 0);
            ClampBodyScroll();

            int sbReserve = 0;
            if (layout.bodyHasScrollbar) {
                const int sbW = m.BodyScrollbarW();
                sbReserve = sbW + m.S(2);
                layout.bodyScrollTrackRect = RECT{
                    layout.bodyRect.right - sbW,
                    layout.bodyRect.top,
                    layout.bodyRect.right,
                    layout.bodyRect.bottom,
                };
                int trackH = kMaxInt(1, layout.bodyScrollTrackRect.bottom - layout.bodyScrollTrackRect.top);
                int minThumb = kMinInt(m.S(20), trackH);
                int thumbH = kClampInt(MulDiv(trackH, layout.bodyViewportH, kMaxInt(1, layout.bodyContentH)),
                                       minThumb, trackH);
                int maxScroll = kMaxInt(1, MaxBodyScroll());
                int thumbTop = layout.bodyScrollTrackRect.top + MulDiv(trackH - thumbH, bodyScrollY, maxScroll);
                layout.bodyScrollThumbRect = RECT{
                    layout.bodyScrollTrackRect.left + 1,
                    thumbTop,
                    layout.bodyScrollTrackRect.right - 1,
                    thumbTop + thumbH,
                };
            }

            const int innerL = layout.bodyRect.left + padX;
            const int innerR = kMaxInt(innerL, layout.bodyRect.right - padX - sbReserve);
            int y = layout.bodyRect.top + padTop - bodyScrollY;

            bool seenGroup = false;
            for (const auto& row : rows) {
                RowGeometry g{};
                if (row.kind == RowKind::GroupHeader) {
                    if (seenGroup) y += m.GroupGap();
                    seenGroup = true;
                    const int gh = m.GroupHeaderH();
                    g.rowRect = RECT{innerL, y, innerR, y + gh};
                    g.labelRect = g.rowRect;
                    y += gh + m.GroupHeaderBottomGap();
                } else if (row.kind == RowKind::Note) {
                    g.rowRect = g.labelRect = RECT{innerL, y, innerR, y + m.S(38)};
                    y = g.rowRect.bottom;
                } else {
                    g.rowRect = RECT{innerL, y, innerR, y + rowH};
                    g.labelRect = RECT{innerL, y, kMinInt(innerL + labelW, innerR), y + rowH};
                    const int ctrlX = innerL + labelW + gap;
                    const int ctrlTop = y + (rowH - ctrlH) / 2;

                    switch (row.kind) {
                        case RowKind::ShellCleanup: {
                            const int top = y + (rowH - m.ToolBtnH()) / 2;
                            g.controlRect = RECT{ctrlX, top, kMinInt(innerR, ctrlX + m.S(144)), top + m.ToolBtnH()};
                            break;
                        }
                        case RowKind::Shortcuts: {
                            const int top = y + (rowH - m.ToolBtnH()) / 2;
                            g.segCount = 2;
                            g.segRects[0] = RECT{ctrlX, top, kMinInt(innerR, ctrlX + shortcutBtnW), top + m.ToolBtnH()};
                            const int nextX = stackShortcuts ? ctrlX : g.segRects[0].right + m.FooterBtnGap();
                            const int nextY = stackShortcuts ? top + rowH : top;
                            g.segRects[1] = RECT{nextX, nextY, kMinInt(innerR, nextX + shortcutBtnW), nextY + m.ToolBtnH()};
                            if (stackShortcuts) g.rowRect.bottom += rowH;
                            break;
                        }
                        case RowKind::ConfigActions: {
                            g.segCount = static_cast<int>(_countof(kConfigActionKeys));
                            const int buttonH = m.ToolBtnH();
                            const int top = y + (rowH - buttonH) / 2;
                            int left = innerL;
                            for (int button = 0; button < g.segCount; ++button) {
                                const int width = button == static_cast<int>(ConfigAction::RestoreDefaults)
                                    ? m.RestoreBtnW() : m.FooterBtnW();
                                const int right = kMinInt(innerR, left + width);
                                g.segRects[button] = RECT{left, top, right, top + buttonH};
                                left = kMinInt(innerR, right + m.FooterBtnGap());
                            }
                            break;
                        }
                        case RowKind::Checkbox: {
                            int sz = m.CheckboxSize();
                            int cy = y + (rowH - sz) / 2;
                            g.controlRect = RECT{ctrlX, cy, ctrlX + sz, cy + sz};
                            g.valueRect = RECT{g.controlRect.right + gap, y, innerR, y + rowH};
                            break;
                        }
                        case RowKind::Slider: {
                            int valW = m.SliderValueW();
                            int valL = kMaxInt(ctrlX + m.S(60), innerR - valW);
                            g.valueRect = RECT{valL, y, innerR, y + rowH};
                            g.controlRect = RECT{ctrlX, ctrlTop, kMaxInt(ctrlX + m.S(40), valL - gap), ctrlTop + ctrlH};
                            break;
                        }
                        case RowKind::ColorSwatch: {
                            int sz = m.SwatchSize();
                            int cy = y + (rowH - sz) / 2;
                            g.controlRect = RECT{ctrlX, cy, ctrlX + sz, cy + sz};
                            g.valueRect = RECT{g.controlRect.right + gap, y, innerR, y + rowH};
                            break;
                        }
                        case RowKind::Segmented: {
                            bool threeWay = (row.field == FieldId::Language || row.field == FieldId::ThemeMode);
                            int count = threeWay ? 3 : 2;
                            int availW = kMaxInt(count * m.S(40), innerR - ctrlX);
                            int sw = kMinInt(threeWay ? m.SegLangItemW() : m.SegItemW(), (availW + count - 1) / count);
                            int sh = m.SegItemH();
                            int sy = y + (rowH - sh) / 2;
                            g.segCount = count;
                            for (int s = 0; s < count; ++s) {
                                int sx = ctrlX + s * (sw - 1);
                                int sr = kMinInt(innerR, sx + sw);
                                g.segRects[s] = RECT{sx, sy, sr, sy + sh};
                            }
                            g.controlRect = RECT{g.segRects[0].left, sy, g.segRects[count - 1].right, sy + sh};
                            break;
                        }
                        case RowKind::GroupHeader:
                        case RowKind::Note:
                            break;
                    }
                    y = g.rowRect.bottom;
                }
                rowGeoms.push_back(g);
            }
        } else {
            // File classes table layout
            TableLayout& tl = layout.table;
            const int innerL = layout.bodyRect.left + padX;
            const int innerR = layout.bodyRect.right - padX;
            const int descTop = layout.bodyRect.top + m.PadTop();
            const int topY = descTop + m.S(22);
            tl.descriptionRect = RECT{innerL, descTop, innerR, topY};

            tl.toolbarRect = RECT{innerL, topY, innerR, topY + m.ToolbarH()};
            const int tBtnW = m.ToolBtnW();
            const int tBtnH = m.ToolBtnH();
            const int tBtnY = tl.toolbarRect.top + (m.ToolbarH() - tBtnH) / 2;

            tl.btnAddRect = RECT{innerL, tBtnY, innerL + tBtnW, tBtnY + tBtnH};
            tl.btnDelRect = RECT{tl.btnAddRect.right + m.FooterBtnGap(), tBtnY,
                                 tl.btnAddRect.right + m.FooterBtnGap() + tBtnW, tBtnY + tBtnH};
            const int restoreX = tl.btnDelRect.right + m.FooterBtnGap();
            tl.btnRestoreRect = RECT{restoreX, tBtnY, restoreX + m.RestoreBtnW(), tBtnY + tBtnH};
            tl.hintRect = RECT{tl.btnRestoreRect.right + m.InlineGap(), tl.toolbarRect.top,
                               innerR, tl.toolbarRect.bottom};

            const int frameTop = tl.toolbarRect.bottom + m.S(4);
            // P1: clamp table frame strictly inside bodyRect so the last row is never occluded by footer.
            const int maxFrameBottom = kMaxInt(frameTop, layout.bodyRect.bottom - m.S(6));
            const int frameBottom = kMinInt(maxFrameBottom,
                                            kMaxInt(frameTop + m.TableHeaderH() + m.TableRowH(),
                                                    layout.bodyRect.bottom - m.S(10)));
            tl.frameRect = RECT{innerL, frameTop, innerR, frameBottom};

            const int innerLeft = tl.frameRect.left + 1;
            const int innerRight = tl.frameRect.right - 1;
            const int headerH = m.TableHeaderH();
            const int rowH = m.TableRowH();

            tl.headerRect = RECT{innerLeft, tl.frameRect.top + 1, innerRight, tl.frameRect.top + 1 + headerH};
            tl.bodyRect = RECT{innerLeft, tl.headerRect.bottom + 1, innerRight, tl.frameRect.bottom - 1};

            int bodyH = kMaxInt(0, tl.bodyRect.bottom - tl.bodyRect.top);
            tl.visibleRows = kMaxInt(1, bodyH / rowH);
            ClampTableScroll();

            const int totalItems = ClassCount();
            tl.hasScrollbar = totalItems > tl.visibleRows;
            const int sbW = tl.hasScrollbar ? m.ScrollbarW() : 0;

            const int usableW = kMaxInt(0, (innerRight - innerLeft) - sbW);
            tl.colNameW = kMinInt(m.TableNameColW(), usableW / 2);
            tl.colColorW = kMinInt(m.TableColorColW(), kMaxInt(0, usableW - tl.colNameW));
            tl.colExtW = kMaxInt(0, usableW - tl.colNameW - tl.colColorW);

            tl.colNameX = innerLeft;
            tl.colExtX = tl.colNameX + tl.colNameW;
            tl.colColorX = tl.colExtX + tl.colExtW;

            if (tl.hasScrollbar) {
                tl.scrollTrackRect = RECT{innerRight - sbW, tl.bodyRect.top, innerRight, tl.bodyRect.bottom};
                int trackH = kMaxInt(1, tl.scrollTrackRect.bottom - tl.scrollTrackRect.top);
                int minThumb = kMinInt(m.S(18), trackH);
                int thumbH = kClampInt(MulDiv(trackH, tl.visibleRows, totalItems), minThumb, trackH);
                int maxScroll = kMaxInt(1, totalItems - tl.visibleRows);
                int thumbTop = tl.scrollTrackRect.top + MulDiv(trackH - thumbH, tableScroll, maxScroll);
                tl.scrollThumbRect = RECT{tl.scrollTrackRect.left + 1, thumbTop,
                                          tl.scrollTrackRect.right - 1, thumbTop + thumbH};
            } else {
                tl.scrollTrackRect = RECT{};
                tl.scrollThumbRect = RECT{};
            }
            PositionCellEdit();
        }
    }

    RECT NavItemRect(int idx) const {
        const int top = layout.navRect.top + m.PadTop() + idx * m.NavItemH();
        return RECT{layout.navRect.left, top, layout.navRect.right, top + m.NavItemH()};
    }

    RECT AboutRowRect(int index) const {
        const RECT& body = layout.bodyRect;
        return RECT{body.left + m.PadX(), body.top + m.S(105 + index * 56),
                    body.right - m.PadX(), body.top + m.S(105 + (index + 1) * 56)};
    }

    RECT AboutActionRect(int index) const {
        const RECT row = AboutRowRect(index == kUpdateAction ? 0 : index);
        const int height = m.S(26);
        const int top = index == kUpdateAction ? layout.bodyRect.top + m.PadTop() + m.S(3)
                                             : row.top + (row.bottom - row.top - height) / 2;
        return RECT{row.right - m.S(108), top, row.right, top + height};
    }

    HitTarget HitTest(int x, int y) const {
        POINT pt{x, y};

        // Footer buttons
        if (!shortcutTask && !ImportInProgress() && PtInRect(&layout.okBtnRect, pt)) return {HitKind::FooterOk, 0, 0};
        if (!shortcutTask && PtInRect(&layout.cancelBtnRect, pt)) return {HitKind::FooterCancel, 0, 0};

        // Left navigation items
        if (PtInRect(&layout.navRect, pt)) {
            for (int i = 0; i < static_cast<int>(TabId::Count); ++i) {
                RECT nr = NavItemRect(i);
                if (PtInRect(&nr, pt)) return {HitKind::NavItem, i, 0};
            }
            return {};
        }

        // Content area
        if (activeTab == TabId::About && PtInRect(&layout.bodyRect, pt)) {
            for (int i = 0; i <= kUpdateAction; ++i) {
                RECT action = AboutActionRect(i);
                if (PtInRect(&action, pt) && (i != 1 || !configPath.empty()) &&
                    (i != kUpdateAction || !updateCheck))
                    return {HitKind::AboutAction, i, 0};
            }
            return {};
        }
        if (activeTab != TabId::FileClasses) {
            if (!PtInRect(&layout.bodyRect, pt)) return {};
            if (layout.bodyHasScrollbar) {
                RECT thumbHit = layout.bodyScrollThumbRect;
                RECT trackHit = layout.bodyScrollTrackRect;
                thumbHit.left -= m.S(2);
                thumbHit.right += m.S(2);
                trackHit.left -= m.S(2);
                trackHit.right += m.S(2);
                if (PtInRect(&thumbHit, pt)) return {HitKind::BodyScrollThumb, 0, 0};
                if (PtInRect(&trackHit, pt)) return {HitKind::BodyScrollTrack, 0, 0};
            }
            const int rowCount = kMinInt(static_cast<int>(rows.size()), static_cast<int>(rowGeoms.size()));
            for (int i = 0; i < rowCount; ++i) {
                const auto& row = rows[static_cast<size_t>(i)];
                const auto& g = rowGeoms[static_cast<size_t>(i)];
                if (row.kind == RowKind::GroupHeader || row.kind == RowKind::Note) continue;
                if (g.rowRect.bottom <= layout.bodyRect.top || g.rowRect.top >= layout.bodyRect.bottom) continue;

                if (row.kind == RowKind::ShellCleanup) {
                    if (!forceShellUnregister && PtInRect(&g.controlRect, pt)) return {HitKind::ShellCleanup, i, 0};
                } else if (row.kind == RowKind::Shortcuts) {
                    if (shortcutTask) continue;
                    for (int button = 0; button < g.segCount; ++button)
                        if (PtInRect(&g.segRects[button], pt)) return {HitKind::ShortcutAction, i, button};
                } else if (row.kind == RowKind::Segmented || row.kind == RowKind::ConfigActions) {
                    if (row.kind == RowKind::ConfigActions && configTransfer) continue;
                    const HitKind hitKind = row.kind == RowKind::ConfigActions ? HitKind::ConfigAction : HitKind::RowSegButton;
                    for (int s = 0; s < g.segCount && s < 3; ++s) {
                        if (PtInRect(&g.segRects[s], pt)) return {hitKind, i, s};
                    }
                } else if (row.kind == RowKind::Checkbox) {
                    RECT hitBox{g.rowRect.left, g.rowRect.top, g.rowRect.right, g.rowRect.bottom};
                    if (PtInRect(&hitBox, pt)) return {HitKind::RowControl, i, 0};
                } else if (row.kind == RowKind::ColorSwatch) {
                    RECT hitBox = g.controlRect;
                    hitBox.right = kMinInt(g.rowRect.right, g.controlRect.right + m.S(84));
                    if (PtInRect(&hitBox, pt)) return {HitKind::RowControl, i, 0};
                } else if (row.kind == RowKind::Slider) {
                    if (PtInRect(&g.controlRect, pt)) return {HitKind::RowControl, i, 0};
                }
            }
        } else {
            const auto& tl = layout.table;
            if (PtInRect(&tl.btnAddRect, pt)) return {HitKind::TableAdd, 0, 0};
            if (PtInRect(&tl.btnDelRect, pt)) return {HitKind::TableDelete, 0, 0};
            if (PtInRect(&tl.btnRestoreRect, pt)) return {HitKind::TableRestoreDefaults, 0, 0};
            if (tl.hasScrollbar) {
                if (PtInRect(&tl.scrollThumbRect, pt)) return {HitKind::TableScrollThumb, 0, 0};
                if (PtInRect(&tl.scrollTrackRect, pt)) return {HitKind::TableScrollTrack, 0, 0};
            }
            if (PtInRect(&tl.bodyRect, pt)) {
                int rowH = kMaxInt(1, m.TableRowH());
                int visIdx = (y - tl.bodyRect.top) / rowH;
                int rowIdx = tableScroll + visIdx;
                if (visIdx >= 0 && visIdx < tl.visibleRows && rowIdx >= 0 && rowIdx < ClassCount()) {
                    RECT sw = tl.SwatchRect(visIdx, rowH, m.TableSwatchSize());
                    if (PtInRect(&sw, pt)) {
                        return {HitKind::TableSwatch, rowIdx, 2};
                    }
                    int col = (x < tl.colExtX) ? 0 : ((x < tl.colColorX) ? 1 : 2);
                    return {HitKind::TableRow, rowIdx, col};
                }
            }
        }
        return {};
    }

    bool UpdateSliderFromX(int rowIdx, int x) {
        if (rowIdx < 0 || rowIdx >= static_cast<int>(rows.size()) ||
            rowIdx >= static_cast<int>(rowGeoms.size())) return false;
        const auto& row = rows[static_cast<size_t>(rowIdx)];
        const auto& g = rowGeoms[static_cast<size_t>(rowIdx)];
        if (row.kind != RowKind::Slider) return false;

        int halfThumb = m.SliderThumbSize() / 2;
        int trackL = g.controlRect.left + halfThumb;
        int trackR = g.controlRect.right - halfThumb;
        if (trackR <= trackL) return false;

        int clampedX = kClampInt(x, trackL, trackR);
        double ratio = static_cast<double>(clampedX - trackL) / static_cast<double>(trackR - trackL);
        int range = row.maxVal - row.minVal;
        int newVal = row.minVal + static_cast<int>(ratio * range + (ratio >= 0.0 ? 0.5 : -0.5));
        newVal = kClampInt(newVal, row.minVal, row.maxVal);

        int oldVal = GetIntField(draft, row.field);
        if (newVal == oldVal) return false;
        SetIntField(draft, row.field, newVal);
        return true;
    }

    bool PickColor(COLORREF initial, COLORREF& outColor) {
        if (GetCapture() == hwnd) ReleaseCapture();
        CHOOSECOLORW cc{};
        cc.lStructSize = sizeof(cc);
        cc.hwndOwner = hwnd;
        cc.rgbResult = initial;
        cc.lpCustColors = customColors.data();
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) {
            outColor = cc.rgbResult;
            return true;
        }
        return false;
    }
};

void HandleConfigAction(DialogState& st, ConfigAction action) {
    using ss::i18n::T;
    if (action == ConfigAction::RestoreDefaults) {
        if (MessageBoxW(st.hwnd, T(L"cfg.file.restore_confirm"), T(L"about.config_path"),
                        MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK) {
            auto defaults = ss::AppConfig::Default();
            defaults.shellIntegration = st.draft.shellIntegration;
            st.ReplaceDraft(std::move(defaults));
        }
        return;
    }

    const bool importing = action == ConfigAction::Import;
    std::wstring filter = T(L"cfg.file.filter");
    filter.append(L"\0*.xml\0", 7);
    std::array<wchar_t, 4096> file{};
    if (!importing) wcscpy_s(file.data(), file.size(), L"NeoSniffer-settings.xml");
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = st.hwnd;
    dialog.lpstrFilter = filter.c_str();
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.lpstrDefExt = L"xml";
    dialog.lpstrTitle = T(importing ? L"cfg.file.import_title" : L"cfg.file.export_title");
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                   (importing ? OFN_FILEMUSTEXIST : OFN_OVERWRITEPROMPT);
    if (!(importing ? GetOpenFileNameW(&dialog) : GetSaveFileNameW(&dialog))) {
        if (CommDlgExtendedError())
            MessageBoxW(st.hwnd, T(L"cfg.file.picker_failed"), T(L"about.config_path"), MB_OK | MB_ICONWARNING);
        return;
    }

    auto transfer = std::make_shared<ConfigTransfer>();
    transfer->action = action;
    transfer->file = file.data();
    transfer->activeFile = st.configPath;
    transfer->draft = importing ? ss::AppConfig::Default() : st.draft;
    auto* argument = new std::shared_ptr<ConfigTransfer>(transfer);
    HANDLE worker = nullptr;
    if (SetTimer(st.hwnd, kConfigTransferTimer, 100, nullptr))
        worker = CreateThread(nullptr, 0, RunConfigTransfer, argument, 0, nullptr);
    if (worker) {
        CloseHandle(worker);
        st.configTransfer = std::move(transfer);
        return;
    }
    delete argument;
    KillTimer(st.hwnd, kConfigTransferTimer);
    MessageBoxW(st.hwnd, T(L"cfg.file.start_failed"), T(L"about.config_path"), MB_OK | MB_ICONWARNING);
}

void FinishConfigTransfer(DialogState& st) {
    using ss::i18n::T;
    KillTimer(st.hwnd, kConfigTransferTimer);
    auto transfer = std::move(st.configTransfer);
    InvalidateRect(st.hwnd, nullptr, FALSE);
    const bool importing = transfer->action == ConfigAction::Import;
    if (transfer->result == ConfigTransferResult::Completed) {
        if (importing && MessageBoxW(st.hwnd, T(L"cfg.file.import_confirm"), T(L"about.config_path"),
                                     MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK)
            st.ReplaceDraft(std::move(transfer->draft));
        InvalidateRect(st.hwnd, nullptr, FALSE);
        return;
    }
    const wchar_t* key = importing ? L"cfg.file.import_failed" :
        transfer->result == ConfigTransferResult::IsActiveConfig ? L"cfg.file.export_active" : L"cfg.file.export_failed";
    MessageBoxW(st.hwnd, T(key), T(L"about.config_path"), MB_OK | MB_ICONWARNING);
}

void StartShortcutTask(DialogState& st, ShortcutFolder folder) {
    using ss::i18n::T;
    auto job = std::make_shared<ShortcutTask>();
    job->folder = folder;
    auto* argument = new std::shared_ptr<ShortcutTask>(job);
    HANDLE worker = nullptr;
    if (SetTimer(st.hwnd, kShortcutTimer, 100, nullptr))
        worker = CreateThread(nullptr, 0, RunShortcutTask, argument, 0, nullptr);
    if (worker) {
        CloseHandle(worker);
        st.shortcutTask = std::move(job);
        InvalidateRect(st.hwnd, nullptr, FALSE);
        return;
    }
    const DWORD error = GetLastError();
    delete argument;
    KillTimer(st.hwnd, kShortcutTimer);
    const auto message = std::wstring(T(L"cfg.shortcut_failed")) + L"\n" + std::to_wstring(error);
    MessageBoxW(st.hwnd, message.c_str(), T(L"cfg.shortcuts"), MB_OK | MB_ICONWARNING);
}

void FinishShortcutTask(DialogState& st) {
    using ss::i18n::T;
    KillTimer(st.hwnd, kShortcutTimer);
    auto job = std::move(st.shortcutTask);
    InvalidateRect(st.hwnd, nullptr, FALSE);
    const auto& result = job->result;
    const wchar_t* key = L"cfg.shortcut_failed";
    switch (result.outcome) {
        case ShortcutOutcome::Created: key = L"cfg.shortcut_created"; break;
        case ShortcutOutcome::AlreadyExists: key = L"cfg.shortcut_exists"; break;
        case ShortcutOutcome::Failed: break;
    }
    std::wstring message = T(key);
    if (!result.path.empty()) message += L"\n\n" + result.path;
    if (FAILED(result.error) && result.outcome == ShortcutOutcome::Failed) {
        wchar_t detail[256]{}, code[16]{};
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
            static_cast<DWORD>(result.error), 0, detail, _countof(detail), nullptr);
        std::swprintf(code, _countof(code), L"0x%08lX", static_cast<unsigned long>(result.error));
        message += L"\n\n";
        message += detail;
        message += code;
    }
    MessageBoxW(st.hwnd, message.c_str(), T(L"cfg.shortcuts"), MB_OK |
        (result.outcome == ShortcutOutcome::Failed ? MB_ICONWARNING : MB_ICONINFORMATION));
}

// ============================================================================
// LAYER 3: Rendering (Double-Buffered GDI + Lightweight SSAA Checkmark)
// ============================================================================

void FillSolidRect(HDC hdc, const RECT& rc, COLORREF color) {
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    HBRUSH br = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(hdc, color);
    FillRect(hdc, &rc, br);
}

void DrawRectBorder1px(HDC hdc, const RECT& rc, COLORREF color) {
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    HBRUSH br = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(hdc, color);
    FrameRect(hdc, &rc, br);
}

void DrawLine1px(HDC hdc, int x1, int y1, int x2, int y2, COLORREF color) {
    if (x1 == x2) {
        int top = kMinInt(y1, y2);
        int bot = kMaxInt(y1, y2);
        FillSolidRect(hdc, RECT{x1, top, x1 + 1, bot}, color);
        return;
    }
    if (y1 == y2) {
        int left = kMinInt(x1, x2);
        int right = kMaxInt(x1, x2);
        FillSolidRect(hdc, RECT{left, y1, right, y1 + 1}, color);
        return;
    }
    ScopedPen pen(CreatePen(PS_SOLID, 1, color));
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    MoveToEx(hdc, x1, y1, nullptr);
    LineTo(hdc, x2, y2);
    SelectObject(hdc, oldPen);
}

void DrawTextClipped(HDC hdc, HFONT font, COLORREF color, const wchar_t* text, int len,
                     const RECT& rc, UINT flags) {
    HGDIOBJ oldFont = SelectObject(hdc, font);
    SetTextColor(hdc, color);
    RECT copy = rc;
    DrawTextW(hdc, text, len, &copy, flags | DT_NOPREFIX);
    SelectObject(hdc, oldFont);
}

float DistPointToSegmentSq(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float len2 = dx * dx + dy * dy;
    float t = (len2 > 1e-6f) ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0f;
    if (t < 0.0f) t = 0.0f;
    else if (t > 1.0f) t = 1.0f;
    const float cx = ax + t * dx;
    const float cy = ay + t * dy;
    const float ex = px - cx;
    const float ey = py - cy;
    return ex * ex + ey * ey;
}

void DrawCheckmarkAA(HDC hdc, const RECT& box, float strokeW, COLORREF col) {
    const int w = box.right - box.left;
    const int h = box.bottom - box.top;
    if (w <= 2 || h <= 2) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* bits = nullptr;
    ScopedDC memDc(CreateCompatibleDC(hdc));
    ScopedBitmap bmp(CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0));
    if (!memDc || !bmp || !bits) return;
    HGDIOBJ oldBmp = SelectObject(memDc, bmp);

    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    const float x0 = fw * 0.22f, y0 = fh * 0.52f;
    const float x1 = fw * 0.42f, y1 = fh * 0.72f;
    const float x2 = fw * 0.78f, y2 = fh * 0.28f;
    const float halfW = strokeW * 0.5f;
    const float halfW2 = halfW * halfW;

    const float cr = static_cast<float>(GetRValue(col));
    const float cg = static_cast<float>(GetGValue(col));
    const float cb = static_cast<float>(GetBValue(col));

    for (int py = 0; py < h; ++py) {
        uint32_t* row = bits + py * w;
        for (int px = 0; px < w; ++px) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                const float fy = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * 0.25f;
                for (int sx = 0; sx < 4; ++sx) {
                    const float fx = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) * 0.25f;
                    const float d1 = DistPointToSegmentSq(fx, fy, x0, y0, x1, y1);
                    const float d2 = DistPointToSegmentSq(fx, fy, x1, y1, x2, y2);
                    if (d1 <= halfW2 || d2 <= halfW2) ++hits;
                }
            }
            if (hits == 0) {
                row[px] = 0;
                continue;
            }
            const float a = static_cast<float>(hits) / 16.0f;
            const BYTE ba = static_cast<BYTE>(kClampInt(static_cast<int>(a * 255.0f + 0.5f), 0, 255));
            const BYTE br = static_cast<BYTE>(kClampInt(static_cast<int>(cr * a + 0.5f), 0, ba));
            const BYTE bg = static_cast<BYTE>(kClampInt(static_cast<int>(cg * a + 0.5f), 0, ba));
            const BYTE bb = static_cast<BYTE>(kClampInt(static_cast<int>(cb * a + 0.5f), 0, ba));
            row[px] = (static_cast<uint32_t>(ba) << 24) |
                      (static_cast<uint32_t>(br) << 16) |
                      (static_cast<uint32_t>(bg) << 8)  |
                       static_cast<uint32_t>(bb);
        }
    }

    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    AlphaBlend(hdc, box.left, box.top, w, h, memDc, 0, 0, w, h, bf);
    SelectObject(memDc, oldBmp);
}

void DrawCheckboxControl(HDC hdc, const ThemePalette& pal, const LayoutMetrics& m,
                         const RECT& box, bool checked, bool hovered) {
    if (checked) {
        FillSolidRect(hdc, box, hovered ? pal.accentHover : pal.accent);
        DrawRectBorder1px(hdc, box, hovered ? pal.accentHover : pal.accent);
        float strokeW = std::max(1.8f, m.Sf(2.0f));
        DrawCheckmarkAA(hdc, box, strokeW, pal.accentText);
    } else {
        FillSolidRect(hdc, box, pal.input);
        DrawRectBorder1px(hdc, box, hovered ? pal.accent : pal.border);
    }
}

void DrawSliderRail(HDC hdc, const ThemePalette& pal, const LayoutMetrics& m,
                    const RECT& rc, int thumbCx, bool filled, bool active) {
    const int thumbSz = m.SliderThumbSize();
    const int halfThumb = thumbSz / 2;
    const int trackH = m.SliderTrackH();
    const int cy = (rc.top + rc.bottom) / 2;
    const int trackTop = cy - trackH / 2;
    const int trackBot = trackTop + trackH;

    FillSolidRect(hdc, RECT{rc.left, trackTop, rc.right, trackBot}, pal.border);
    if (filled)
        FillSolidRect(hdc, RECT{rc.left, trackTop, thumbCx, trackBot}, pal.accent);
    const int tx = thumbCx - halfThumb;
    const int ty = cy - halfThumb;
    RECT thumbRc{tx, ty, tx + thumbSz, ty + thumbSz};
    FillSolidRect(hdc, thumbRc, active ? pal.accentHover : pal.accent);
    DrawRectBorder1px(hdc, thumbRc, active ? pal.thumbBorderActive : pal.thumbBorder);
}

void DrawSliderControl(HDC hdc, const DialogState& st,
                       const RECT& rc, int val, int minVal, int maxVal,
                       bool hovered, bool dragging) {
    const int halfThumb = st.m.SliderThumbSize() / 2;
    const int trackL = rc.left + halfThumb;
    const int trackR = rc.right - halfThumb;
    const int offset = maxVal > minVal ? MulDiv(kClampInt(val, minVal, maxVal) - minVal,
                                                trackR - trackL, maxVal - minVal) : 0;
    DrawSliderRail(hdc, st.pal, st.m, rc, trackL + offset, val > minVal, hovered || dragging);
}

void DrawButtonFlat(HDC hdc, const ThemePalette& pal, HFONT font, bool dark, const RECT& rc, const wchar_t* label,
                    bool primary, bool hovered, bool enabled = true, bool isPressed = false) {
    COLORREF bg = pal.input;
    COLORREF bd = pal.border;
    COLORREF fg = pal.text;

    if (!enabled) {
        bg = pal.panel;
        bd = pal.border;
        fg = pal.textMuted;
    } else if (primary) {
        bg = isPressed ? (dark ? RGB(0x3B, 0x87, 0xEB) : RGB(0x16, 0x52, 0xB5))
           : hovered   ? pal.accentHover : pal.accent;
        bd = hovered ? pal.accentHover : bg;
        fg = pal.accentText;
    } else {
        bg = isPressed ? pal.input : (hovered ? pal.input : pal.panel);
        bd = hovered ? pal.accent : pal.border;
        fg = hovered ? pal.textHover : pal.text;
    }

    FillSolidRect(hdc, rc, bg);
    DrawRectBorder1px(hdc, rc, bd);
    DrawTextClipped(hdc, font, fg, label, -1, rc,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void DrawButtonFlat(HDC hdc, const DialogState& st, const RECT& rc, const wchar_t* label,
                    bool primary, bool hovered, bool enabled = true, bool isPressed = false) {
    DrawButtonFlat(hdc, st.pal, st.fonts.ui, st.darkMode, rc, label, primary, hovered, enabled, isPressed);
}

void DrawSidebar(HDC hdc, const DialogState& st) {
    const auto& pal = st.pal;
    const auto& nav = st.layout.navRect;

    FillSolidRect(hdc, nav, pal.panel);
    DrawLine1px(hdc, nav.right, nav.top, nav.right, nav.bottom, pal.border);

    for (int i = 0; i < static_cast<int>(TabId::Count); ++i) {
        RECT itemRc = st.NavItemRect(i);
        bool active = (static_cast<int>(st.activeTab) == i);
        bool hovered = (st.hover.kind == HitKind::NavItem && st.hover.index == i);

        if (active) {
            FillSolidRect(hdc, itemRc, pal.bg);
            RECT indicator{itemRc.left, itemRc.top, itemRc.left + st.m.S(2), itemRc.bottom};
            FillSolidRect(hdc, indicator, pal.accent);
        } else if (hovered) {
            FillSolidRect(hdc, itemRc, pal.input);
        }

        COLORREF fg = active ? pal.text : (hovered ? pal.textHover : pal.textMuted);
        RECT textRc{itemRc.left + st.m.PadX(), itemRc.top, itemRc.right - st.m.S(8), itemRc.bottom};
        DrawTextClipped(hdc, st.fonts.ui, fg, ss::i18n::T(kTabNameKeys[i]), -1, textRc,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

void DrawSettingsBody(HDC hdc, const DialogState& st) {
    const auto& pal = st.pal;
    const RECT& bodyRc = st.layout.bodyRect;
    if (bodyRc.right <= bodyRc.left || bodyRc.bottom <= bodyRc.top) return;

    int savedDc = SaveDC(hdc);
    IntersectClipRect(hdc, bodyRc.left, bodyRc.top, bodyRc.right, bodyRc.bottom);

    const int rowCount = kMinInt(static_cast<int>(st.rows.size()), static_cast<int>(st.rowGeoms.size()));
    for (int i = 0; i < rowCount; ++i) {
        const auto& row = st.rows[static_cast<size_t>(i)];
        const auto& rg = st.rowGeoms[static_cast<size_t>(i)];
        if (rg.rowRect.bottom <= bodyRc.top || rg.rowRect.top >= bodyRc.bottom) continue;

        if (row.kind == RowKind::GroupHeader) {
            DrawTextClipped(hdc, st.fonts.group, pal.textMuted, row.label, -1, rg.labelRect,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            DrawLine1px(hdc, rg.rowRect.left, rg.rowRect.bottom - 1,
                        rg.rowRect.right, rg.rowRect.bottom - 1, pal.border);
            continue;
        }

        if (row.kind == RowKind::Note) {
            DrawTextClipped(hdc, st.fonts.small, pal.textMuted, row.label, -1, rg.labelRect,
                            DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            continue;
        }

        if (row.kind == RowKind::ShellCleanup) {
            const HitTarget action{HitKind::ShellCleanup, i, 0};
            const wchar_t* label = st.forceShellUnregister ? ss::i18n::T(L"cfg.shell_cleanup_pending") : row.label;
            DrawButtonFlat(hdc, st, rg.controlRect, label, false, st.hover == action,
                           !st.forceShellUnregister, st.pressed == action);
            DrawLine1px(hdc, rg.rowRect.left, rg.rowRect.bottom - 1,
                        rg.rowRect.right, rg.rowRect.bottom - 1, pal.border);
            continue;
        }

        if (row.kind == RowKind::ConfigActions) {
            using ss::i18n::T;
            for (int button = 0; button < rg.segCount; ++button) {
                const HitTarget action{HitKind::ConfigAction, i, button};
                const wchar_t* key = kConfigActionKeys[button];
                if (st.configTransfer && button == static_cast<int>(st.configTransfer->action))
                    key = st.ImportInProgress() ? L"cfg.file.importing" : L"cfg.file.exporting";
                DrawButtonFlat(hdc, st, rg.segRects[button], T(key), false,
                               st.hover == action, !st.configTransfer, st.pressed == action);
            }
            continue;
        }

        const bool ctrlHover = (st.hover.kind == HitKind::RowControl && st.hover.index == i);
        const bool isDragging = (st.dragSliderRow == i);

        // Label column (never washes row white)
        COLORREF labelColor = (ctrlHover || isDragging) ? pal.textHover : pal.text;
        DrawTextClipped(hdc, st.fonts.ui, labelColor, row.label, -1, rg.labelRect,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        switch (row.kind) {
            case RowKind::Checkbox: {
                bool val = GetBoolField(st.draft, row.field);
                DrawCheckboxControl(hdc, st.pal, st.m, rg.controlRect, val, ctrlHover);
                const wchar_t* stateStr = ss::i18n::T(val ? L"cfg.enabled" : L"cfg.disabled");
                COLORREF valColor = ctrlHover ? pal.text : pal.textMuted;
                DrawTextClipped(hdc, st.fonts.small, valColor, stateStr, -1, rg.valueRect,
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                if (row.field == FieldId::ShellIntegration) {
                    const auto& sh = GetShellIntegrationStatus();
                    std::wstring badge;
                    COLORREF badgeColor = pal.textMuted;
                    // P1: only display the failure badge while the checkbox matches the failed action.
                    if (!st.forceShellUnregister && st.shellRegistration == ShellRegistration::Other) {
                        badge = ss::i18n::T(L"cfg.shell_other");
                    } else if (sh.applied && !sh.ok && (val == sh.enabled)) {
                        badge = std::wstring(ss::i18n::T(L"cfg.shell_reg_failed_prefix")) +
                                std::to_wstring(sh.errorCode) +
                                ss::i18n::T(L"cfg.shell_reg_failed_suffix");
                        badgeColor = st.darkMode ? RGB(0xF8, 0x71, 0x71) : RGB(0xD1, 0x24, 0x2F);
                    } else if (val && st.shellRegistration == ShellRegistration::Current) {
                        badge = ss::i18n::T(L"cfg.shell_registered");
                        badgeColor = st.darkMode ? RGB(0x4A, 0xDE, 0x80) : RGB(0x1A, 0x7F, 0x37);
                    }
                    if (!badge.empty()) {
                        SIZE stateSz{};
                        HGDIOBJ oldF = SelectObject(hdc, st.fonts.small);
                        GetTextExtentPoint32W(hdc, stateStr, static_cast<int>(std::wcslen(stateStr)), &stateSz);
                        SelectObject(hdc, oldF);
                        RECT badgeRc{
                            rg.valueRect.left + stateSz.cx + st.m.S(12),
                            rg.valueRect.top,
                            rg.valueRect.right,
                            rg.valueRect.bottom,
                        };
                        if (badgeRc.right > badgeRc.left) {
                            DrawTextClipped(hdc, st.fonts.small, badgeColor, badge.c_str(),
                                            static_cast<int>(badge.size()), badgeRc,
                                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                        }
                    }
                }
                break;
            }

            case RowKind::Slider: {
                int val = GetIntField(st.draft, row.field);
                DrawSliderControl(hdc, st, rg.controlRect, val, row.minVal, row.maxVal, ctrlHover, isDragging);

                wchar_t numBuf[32]{};
                if (row.showSign && val > 0) {
                    std::swprintf(numBuf, 32, L"+%d%ls", val, row.suffix);
                } else {
                    std::swprintf(numBuf, 32, L"%d%ls", val, row.suffix);
                }
                COLORREF valColor = (ctrlHover || isDragging) ? pal.textHover : pal.textMuted;
                DrawTextClipped(hdc, st.fonts.small, valColor, numBuf, -1, rg.valueRect,
                                DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                break;
            }

            case RowKind::ColorSwatch: {
                COLORREF c = GetColorField(st.draft, row.field);
                FillSolidRect(hdc, rg.controlRect, c);
                DrawRectBorder1px(hdc, rg.controlRect, ctrlHover ? pal.accent : pal.border);

                wchar_t hexBuf[16]{};
                std::swprintf(hexBuf, 16, L"#%02X%02X%02X",
                              static_cast<unsigned>(GetRValue(c)),
                              static_cast<unsigned>(GetGValue(c)),
                              static_cast<unsigned>(GetBValue(c)));
                COLORREF valColor = ctrlHover ? pal.textHover : pal.textMuted;
                DrawTextClipped(hdc, st.fonts.small, valColor, hexBuf, -1, rg.valueRect,
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                break;
            }

            case RowKind::Segmented: {
                using ss::i18n::T;
                const wchar_t* labels[3]{};
                int count = 2;
                int activeIdx = 0;
                if (row.field == FieldId::ThemeMode) {
                    count = 3;
                    activeIdx = st.draft.followSystemTheme ? 0 : (st.draft.darkMode ? 1 : 2);
                    labels[0] = T(L"cfg.theme.auto");
                    labels[1] = T(L"cfg.theme.dark");
                    labels[2] = T(L"cfg.theme.light");
                } else if (row.field == FieldId::Language) {
                    count = 3;
                    activeIdx = cfg_detail::ReadLanguageIndex(st.draft.language);
                    labels[0] = T(L"cfg.lang.auto");
                    labels[1] = T(L"cfg.lang.zh");
                    labels[2] = T(L"cfg.lang.en");
                } else if (row.field == FieldId::TreemapRenderer) {
                    activeIdx = st.draft.treemapDirect2D ? 0 : 1;
                    labels[0] = L"Direct2D";
                    labels[1] = L"GDI";
                } else {
                    count = 2;
                    activeIdx = cfg_detail::ReadStyleIndex(st.draft.initialStyle);
                    labels[0] = T(L"cfg.style.flat");
                    labels[1] = T(L"cfg.style.classes");
                }
                for (int s = 0; s < count && s < rg.segCount; ++s) {
                    bool sel = (activeIdx == s);
                    bool segHover = (st.hover.kind == HitKind::RowSegButton &&
                                     st.hover.index == i && st.hover.subIndex == s);
                    COLORREF bg = sel ? pal.accent : pal.input;
                    COLORREF bd = sel ? pal.accent : (segHover ? pal.accent : pal.border);
                    COLORREF fg = sel ? pal.accentText : (segHover ? pal.textHover : pal.text);
                    FillSolidRect(hdc, rg.segRects[s], bg);
                    DrawRectBorder1px(hdc, rg.segRects[s], bd);
                    DrawTextClipped(hdc, st.fonts.small, fg, labels[s], -1, rg.segRects[s],
                                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                // Redraw selected segment border on top of shared center seam
                if (activeIdx >= 0 && activeIdx < rg.segCount) {
                    DrawRectBorder1px(hdc, rg.segRects[activeIdx], pal.accent);
                }
                break;
            }

            case RowKind::Shortcuts:
                for (int button = 0; button < rg.segCount; ++button) {
                    const HitTarget action{HitKind::ShortcutAction, i, button};
                    const bool working = st.shortcutTask && static_cast<int>(st.shortcutTask->folder) == button;
                    DrawButtonFlat(hdc, st, rg.segRects[button],
                        ss::i18n::T(working ? L"cfg.shortcut_working" : kShortcutActionKeys[button]),
                        false, st.hover == action, !st.shortcutTask, st.pressed == action);
                }
                break;
            case RowKind::GroupHeader:
            case RowKind::Note:
            case RowKind::ShellCleanup:
            case RowKind::ConfigActions:
                break;
        }

        // Keep the Explorer toggle and its cleanup button in the same group.
        if (row.field != FieldId::ShellIntegration)
            DrawLine1px(hdc, rg.rowRect.left, rg.rowRect.bottom - 1,
                        rg.rowRect.right, rg.rowRect.bottom - 1, pal.border);
    }

    // Unified 8px sharp scrollbar matching the File Classes table scrollbar
    if (st.layout.bodyHasScrollbar) {
        FillSolidRect(hdc, st.layout.bodyScrollTrackRect, pal.panel);
        DrawLine1px(hdc, st.layout.bodyScrollTrackRect.left, st.layout.bodyScrollTrackRect.top,
                    st.layout.bodyScrollTrackRect.left, st.layout.bodyScrollTrackRect.bottom, pal.border);
        bool thumbHot = st.draggingBodyScroll || st.hover.kind == HitKind::BodyScrollThumb;
        FillSolidRect(hdc, st.layout.bodyScrollThumbRect, thumbHot ? pal.borderHover : pal.border);
    }

    if (savedDc) RestoreDC(hdc, savedDc);
}

void DrawFileClassesBody(HDC hdc, const DialogState& st) {
    const auto& pal = st.pal;
    const auto& tl = st.layout.table;
    const RECT& bodyRc = st.layout.bodyRect;
    if (bodyRc.right <= bodyRc.left || bodyRc.bottom <= bodyRc.top) return;

    // P1: clip entire FileClasses body to bodyRect so nothing can bleed over the footer bar.
    int savedBody = SaveDC(hdc);
    IntersectClipRect(hdc, bodyRc.left, bodyRc.top, bodyRc.right, bodyRc.bottom);

    // Toolbar
    using ss::i18n::T;
    DrawTextClipped(hdc, st.fonts.small, pal.textMuted, T(L"cfg.classes.desc"), -1,
                    tl.descriptionRect, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawButtonFlat(hdc, st, tl.btnAddRect, T(L"cfg.btn.add"), false,
                   st.hover.kind == HitKind::TableAdd, true,
                   st.pressed.kind == HitKind::TableAdd && st.hover.kind == HitKind::TableAdd);
    DrawButtonFlat(hdc, st, tl.btnDelRect, T(L"cfg.btn.delete"), false,
                   st.hover.kind == HitKind::TableDelete, st.selectedClass >= 0,
                   st.pressed.kind == HitKind::TableDelete && st.hover.kind == HitKind::TableDelete);
    DrawButtonFlat(hdc, st, tl.btnRestoreRect, T(L"cfg.btn.restore_defaults"), false,
                   st.hover.kind == HitKind::TableRestoreDefaults, true,
                   st.pressed.kind == HitKind::TableRestoreDefaults && st.hover.kind == HitKind::TableRestoreDefaults);
    DrawTextClipped(hdc, st.fonts.small, pal.textMuted, T(L"cfg.classes.hint"), -1,
                    tl.hintRect, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Table frame
    FillSolidRect(hdc, tl.frameRect, pal.bg);
    DrawRectBorder1px(hdc, tl.frameRect, pal.border);

    // Table header (9pt semibold + 1px bottom border)
    FillSolidRect(hdc, tl.headerRect, pal.panel);
    DrawLine1px(hdc, tl.headerRect.left, tl.headerRect.bottom,
                tl.headerRect.right, tl.headerRect.bottom, pal.border);

    const int cellPad = st.m.S(6);
    RECT hName{tl.colNameX + cellPad, tl.headerRect.top, tl.colNameX + tl.colNameW - cellPad, tl.headerRect.bottom};
    RECT hExt{tl.colExtX + cellPad, tl.headerRect.top, tl.colExtX + tl.colExtW - cellPad, tl.headerRect.bottom};
    RECT hColor{tl.colColorX, tl.headerRect.top, tl.colColorX + tl.colColorW, tl.headerRect.bottom};

    DrawTextClipped(hdc, st.fonts.tableHeader, pal.textMuted, T(L"cfg.classes.col.name"), -1, hName,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextClipped(hdc, st.fonts.tableHeader, pal.textMuted, T(L"cfg.classes.col.ext"), -1, hExt,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextClipped(hdc, st.fonts.tableHeader, pal.textMuted, T(L"cfg.classes.col.color"), -1, hColor,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Column vertical hairlines in header
    DrawLine1px(hdc, tl.colExtX, tl.headerRect.top, tl.colExtX, tl.headerRect.bottom, pal.border);
    DrawLine1px(hdc, tl.colColorX, tl.headerRect.top, tl.colColorX, tl.headerRect.bottom, pal.border);

    // Table rows (22px height, no zebra striping, 1px separators, #22344E selected)
    const int rowH = st.m.TableRowH();
    const int count = st.ClassCount();

    if (count == 0) {
        DrawTextClipped(hdc, st.fonts.small, pal.textMuted, T(L"cfg.classes.empty"), -1,
                        tl.bodyRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        int saved = SaveDC(hdc);
        IntersectClipRect(hdc, tl.bodyRect.left, tl.bodyRect.top,
                          tl.colColorX + tl.colColorW, tl.bodyRect.bottom);

        for (int vis = 0; vis < tl.visibleRows; ++vis) {
            int idx = st.tableScroll + vis;
            if (idx >= count) break;

            const auto& item = st.draft.classes.items[static_cast<size_t>(idx)];
            RECT rowRc = tl.RowRect(vis, rowH);
            bool selected = (idx == st.selectedClass);
            bool rowHovered = (st.hover.kind == HitKind::TableRow && st.hover.index == idx);

            if (selected) {
                FillSolidRect(hdc, rowRc, pal.rowSelected);
            }

            // Cell 0: Name
            RECT nameCell = tl.CellRect(vis, 0, rowH);
            if (st.editRow == idx && st.editCol == 0) {
                FillSolidRect(hdc, nameCell, pal.input);
                DrawRectBorder1px(hdc, nameCell, pal.accent);
            } else {
                std::wstring name = cfg_detail::GetClassName(item);
                RECT textRc{nameCell.left + cellPad, nameCell.top, nameCell.right - cellPad, nameCell.bottom};
                COLORREF fg = (rowHovered && st.hover.subIndex == 0) ? pal.textHover : pal.text;
                DrawTextClipped(hdc, st.fonts.ui, fg, name.c_str(), static_cast<int>(name.size()), textRc,
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }

            // Cell 1: Extensions
            RECT extCell = tl.CellRect(vis, 1, rowH);
            if (st.editRow == idx && st.editCol == 1) {
                FillSolidRect(hdc, extCell, pal.input);
                DrawRectBorder1px(hdc, extCell, pal.accent);
            } else {
                std::wstring exts = cfg_detail::GetClassExts(item);
                RECT textRc{extCell.left + cellPad, extCell.top, extCell.right - cellPad, extCell.bottom};
                COLORREF fg = (rowHovered && st.hover.subIndex == 1)
                                  ? pal.textHover
                                  : (selected ? pal.text : pal.textMuted);
                DrawTextClipped(hdc, st.fonts.small, fg, exts.c_str(), static_cast<int>(exts.size()), textRc,
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }

            // Cell 2: Color swatch
            RECT swRc = tl.SwatchRect(vis, rowH, st.m.TableSwatchSize());
            bool swHover = (st.hover.kind == HitKind::TableSwatch && st.hover.index == idx);
            FillSolidRect(hdc, swRc, cfg_detail::GetClassColor(item));
            DrawRectBorder1px(hdc, swRc, swHover ? pal.accent : pal.border);

            // Row bottom 1px divider
            DrawLine1px(hdc, rowRc.left, rowRc.bottom - 1, rowRc.right, rowRc.bottom - 1, pal.border);
        }

        // Subtle column separators across body
        DrawLine1px(hdc, tl.colExtX, tl.bodyRect.top, tl.colExtX, tl.bodyRect.bottom, pal.border);
        DrawLine1px(hdc, tl.colColorX, tl.bodyRect.top, tl.colColorX, tl.bodyRect.bottom, pal.border);

        if (saved) RestoreDC(hdc, saved);
    }

    // Compact scrollbar
    if (tl.hasScrollbar) {
        FillSolidRect(hdc, tl.scrollTrackRect, pal.panel);
        DrawLine1px(hdc, tl.scrollTrackRect.left, tl.scrollTrackRect.top,
                    tl.scrollTrackRect.left, tl.scrollTrackRect.bottom, pal.border);
        bool thumbHot = st.draggingScroll || st.hover.kind == HitKind::TableScrollThumb;
        FillSolidRect(hdc, tl.scrollThumbRect, thumbHot ? pal.borderHover : pal.border);
    }

    if (savedBody) RestoreDC(hdc, savedBody);
}

void DrawAboutBody(HDC hdc, const DialogState& st) {
    using ss::i18n::T;
    const auto& body = st.layout.bodyRect;
    const int left = body.left + st.m.PadX();
    const int right = body.right - st.m.PadX();
    const int top = body.top + st.m.PadTop();
    const int icon = st.m.S(32);
    const int titleLeft = left + icon + st.m.S(10);
    const RECT update = st.AboutActionRect(kUpdateAction);
    const int titleRight = update.left - st.m.S(12);
    const int mid = (update.top + update.bottom) / 2;
    const int titleH = st.m.S(19), licenseH = st.m.S(15);
    const int titleTop = mid - (titleH + licenseH) / 2;
    auto hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                                              IMAGE_ICON, icon, icon, LR_SHARED));
    DrawIconEx(hdc, left, mid - icon / 2, hIcon,
               icon, icon, 0, nullptr, DI_NORMAL);
    DrawTextClipped(hdc, st.fonts.title, st.pal.text, T(L"about.heading"), -1,
                    RECT{titleLeft, titleTop, titleRight, titleTop + titleH}, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextClipped(hdc, st.fonts.small, st.pal.textMuted, T(L"about.license"), -1,
                    RECT{titleLeft, titleTop + titleH, titleRight, titleTop + titleH + licenseH},
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const bool updateHot = st.hover.kind == HitKind::AboutAction && st.hover.index == kUpdateAction;
    DrawButtonFlat(hdc, st, update, T(st.updateCheck ? L"about.checking" : L"about.check_update"),
                   false, updateHot, !st.updateCheck, updateHot && st.pressed == st.hover);
    DrawTextClipped(hdc, st.fonts.ui, st.pal.text, T(L"about.body"), -1,
                    RECT{left, top + st.m.S(48), right, top + st.m.S(89)}, DT_LEFT | DT_WORDBREAK);

    const wchar_t* labels[] = {T(L"about.repo_label"), T(L"about.config_path"), T(L"about.mcp_path")};
    const wchar_t* values[] = {T(L"about.repo_url"), st.configPath.c_str(), st.mcpPath.c_str()};
    for (int i = 0; i < 3; ++i) {
        const RECT row = st.AboutRowRect(i);
        const RECT action = st.AboutActionRect(i);
        const int textRight = action.left - st.m.S(12);
        const int textTop = row.top + (row.bottom - row.top - st.m.S(39)) / 2;
        const int valueTop = textTop + st.m.S(21);
        DrawLine1px(hdc, row.left, row.top, row.right, row.top, st.pal.border);
        DrawTextClipped(hdc, st.fonts.ui, st.pal.text, labels[i], -1,
                        RECT{row.left, textTop, textRight, valueTop}, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        DrawTextClipped(hdc, st.fonts.small, st.pal.textMuted, values[i], -1,
                        RECT{row.left, valueTop, textRight, valueTop + st.m.S(18)},
                        DT_LEFT | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX | DT_VCENTER);
        const bool hot = st.hover.kind == HitKind::AboutAction && st.hover.index == i;
        const bool pressed = hot && st.pressed == st.hover;
        DrawButtonFlat(hdc, st, action, T(i == 0 ? L"about.open" : i == 1 ? L"about.edit" :
                       st.copiedAboutAction == i ? L"about.copied" : L"about.copy"),
                       false, hot, i != 1 || !st.configPath.empty(), pressed);
    }
    if (!st.mcpPresent) {
        const int y = st.AboutRowRect(2).bottom + st.m.S(8);
        DrawTextClipped(hdc, st.fonts.small, st.pal.textMuted, T(L"about.mcp_missing"), -1,
                        RECT{left, y, right, y + st.m.S(20)}, DT_LEFT | DT_SINGLELINE);
    }
}

void DrawFooter(HDC hdc, const DialogState& st) {
    const auto& pal = st.pal;
    const auto& f = st.layout.footerRect;

    FillSolidRect(hdc, f, pal.panel);
    DrawLine1px(hdc, f.left, f.top - 1, f.right, f.top - 1, pal.border);

    DrawButtonFlat(hdc, st, st.layout.okBtnRect, ss::i18n::T(L"cfg.btn.ok"), true,
                   st.hover.kind == HitKind::FooterOk, !st.shortcutTask && !st.ImportInProgress(),
                   st.pressed.kind == HitKind::FooterOk && st.hover.kind == HitKind::FooterOk);
    DrawButtonFlat(hdc, st, st.layout.cancelBtnRect, ss::i18n::T(L"cfg.btn.cancel"), false,
                   st.hover.kind == HitKind::FooterCancel, !st.shortcutTask,
                   st.pressed.kind == HitKind::FooterCancel && st.hover.kind == HitKind::FooterCancel);
}

void PaintDialog(HWND hwnd, const DialogState& st) {
    PAINTSTRUCT ps{};
    HDC paintDC = BeginPaint(hwnd, &ps);
    if (!paintDC) return;

    const int cw = st.layout.clientRect.right - st.layout.clientRect.left;
    const int ch = st.layout.clientRect.bottom - st.layout.clientRect.top;
    if (cw <= 0 || ch <= 0) {
        EndPaint(hwnd, &ps);
        return;
    }

    ScopedDC memDC(CreateCompatibleDC(paintDC));
    ScopedBitmap bmp(CreateCompatibleBitmap(paintDC, cw, ch));
    if (!memDC || !bmp) {
        EndPaint(hwnd, &ps);
        return;
    }
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    SetBkMode(memDC, TRANSPARENT);

    // Base fill
    FillSolidRect(memDC, st.layout.clientRect, st.pal.bg);

    // Sidebar
    DrawSidebar(memDC, st);

    // Page title bar (12pt semibold + 1px bottom border)
    RECT titleTextRc{
        st.layout.pageTitleRect.left + st.m.PadX(),
        st.layout.pageTitleRect.top,
        st.layout.pageTitleRect.right - st.m.PadX(),
        st.layout.pageTitleRect.bottom,
    };
    DrawTextClipped(memDC, st.fonts.title, st.pal.text,
                    ss::i18n::T(kTabNameKeys[static_cast<int>(st.activeTab)]), -1,
                    titleTextRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawLine1px(memDC, st.layout.pageTitleRect.left, st.layout.pageTitleRect.bottom,
                st.layout.pageTitleRect.right, st.layout.pageTitleRect.bottom, st.pal.border);

    // Content body
    if (st.activeTab == TabId::About) {
        DrawAboutBody(memDC, st);
    } else if (st.activeTab == TabId::FileClasses) {
        DrawFileClassesBody(memDC, st);
    } else {
        DrawSettingsBody(memDC, st);
    }

    // Footer drawn after body so nothing can ever overlap the footer bar
    DrawFooter(memDC, st);

    BitBlt(paintDC, 0, 0, cw, ch, memDC, 0, 0, SRCCOPY);

    SelectObject(memDC, oldBmp);
    EndPaint(hwnd, &ps);
}

// ============================================================================
// Window Procedure & Input Handling
// ============================================================================

void HandleKeyDown(DialogState& st, WPARAM vk) {
    if (st.activeTab == TabId::FileClasses) {
        switch (vk) {
            case VK_UP:
                if (st.selectedClass > 0) {
                    --st.selectedClass;
                    st.EnsureRowVisible(st.selectedClass);
                    st.RebuildLayout();
                    InvalidateRect(st.hwnd, nullptr, FALSE);
                }
                break;
            case VK_DOWN:
                if (st.selectedClass + 1 < st.ClassCount()) {
                    ++st.selectedClass;
                    st.EnsureRowVisible(st.selectedClass);
                    st.RebuildLayout();
                    InvalidateRect(st.hwnd, nullptr, FALSE);
                }
                break;
            case VK_F2:
                if (st.selectedClass >= 0) {
                    st.BeginCellEdit(st.selectedClass, 0);
                    InvalidateRect(st.hwnd, nullptr, FALSE);
                }
                break;
            case VK_INSERT:
                st.AddFileClass();
                InvalidateRect(st.hwnd, nullptr, FALSE);
                break;
            case VK_DELETE:
                st.DeleteSelectedFileClass();
                InvalidateRect(st.hwnd, nullptr, FALSE);
                break;
            default:
                break;
        }
    }
}

void HandleLButtonDown(DialogState& st, int x, int y) {
    SetFocus(st.hwnd);
    HitTarget hit = st.HitTest(x, y);

    // If clicking outside the currently edited cell, commit first
    if (st.IsEditingCell()) {
        bool sameCell = (hit.kind == HitKind::TableRow &&
                         hit.index == st.editRow && hit.subIndex == st.editCol);
        if (!sameCell) {
            st.CommitCellEdit();
        } else {
            SetFocus(st.cellEdit);
            st.PlaceCellCaret(POINT{x, y});
            return;
        }
    }

    switch (hit.kind) {
        case HitKind::NavItem:
            st.SwitchTab(static_cast<TabId>(hit.index));
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;

        case HitKind::FooterOk:
        case HitKind::FooterCancel:
        case HitKind::AboutAction:
        case HitKind::ShellCleanup:
        case HitKind::ShortcutAction:
        case HitKind::TableAdd:
        case HitKind::TableDelete:
        case HitKind::TableRestoreDefaults:
        case HitKind::ConfigAction:
            if (hit.kind == HitKind::TableDelete && st.selectedClass < 0) break;
            st.pressed = hit;
            SetCapture(st.hwnd);
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;

        case HitKind::RowControl: {
            if (hit.index < 0 || hit.index >= static_cast<int>(st.rows.size())) break;
            const auto& row = st.rows[static_cast<size_t>(hit.index)];
            if (row.kind == RowKind::Checkbox) {
                bool next = !GetBoolField(st.draft, row.field);
                SetBoolField(st.draft, row.field, next);
                if (row.field == FieldId::ShellIntegration && next) st.forceShellUnregister = false;
                InvalidateRect(st.hwnd, nullptr, FALSE);
            } else if (row.kind == RowKind::Slider) {
                st.dragSliderRow = hit.index;
                SetCapture(st.hwnd);
                st.UpdateSliderFromX(hit.index, x);
                InvalidateRect(st.hwnd, nullptr, FALSE);
            } else if (row.kind == RowKind::ColorSwatch) {
                FieldId field = row.field;
                COLORREF picked = GetColorField(st.draft, field);
                if (st.PickColor(picked, picked)) {
                    SetColorField(st.draft, field, picked);
                    if (IsWindow(st.hwnd)) InvalidateRect(st.hwnd, nullptr, FALSE);
                }
            }
            break;
        }

        case HitKind::RowSegButton: {
            if (hit.index < 0 || hit.index >= static_cast<int>(st.rows.size())) break;
            const auto& row = st.rows[static_cast<size_t>(hit.index)];
            if (row.field == FieldId::ThemeMode) {
                if (hit.subIndex == 0) {
                    st.draft.followSystemTheme = true;
                    st.darkMode = QuerySystemDarkMode();
                } else {
                    st.draft.followSystemTheme = false;
                    st.draft.darkMode = (hit.subIndex == 1);
                    st.darkMode = st.draft.darkMode;
                }
                st.pal = MakePalette(st.darkMode);
                ApplyWindowChrome(st.hwnd, st.darkMode);
            } else if (row.field == FieldId::Language) {
                cfg_detail::WriteLanguageIndex(st.draft.language, hit.subIndex);
                ss::i18n::Init(st.draft.language);
                st.rows = BuildRowsForTab(st.activeTab);
                st.RebuildLayout();
                if (st.hwnd) SetWindowTextW(st.hwnd, ss::i18n::T(L"cfg.window_title"));
            } else if (row.field == FieldId::TreemapRenderer) {
                st.draft.treemapDirect2D = hit.subIndex == 0;
            } else {
                cfg_detail::WriteStyleIndex(st.draft.initialStyle, hit.subIndex);
            }
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;
        }

        case HitKind::TableSwatch: {
            int rowIdx = hit.index;
            if (rowIdx >= 0 && rowIdx < st.ClassCount()) {
                st.selectedClass = rowIdx;
                COLORREF picked = cfg_detail::GetClassColor(st.draft.classes.items[static_cast<size_t>(rowIdx)]);
                if (st.PickColor(picked, picked) && rowIdx >= 0 && rowIdx < st.ClassCount()) {
                    cfg_detail::SetClassColor(st.draft.classes.items[static_cast<size_t>(rowIdx)], picked);
                }
                if (IsWindow(st.hwnd)) InvalidateRect(st.hwnd, nullptr, FALSE);
            }
            break;
        }

        case HitKind::TableRow:
            st.selectedClass = hit.index;
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;

        case HitKind::TableScrollThumb:
            st.draggingScroll = true;
            st.scrollDragOffsetY = y - st.layout.table.scrollThumbRect.top;
            SetCapture(st.hwnd);
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;

        case HitKind::TableScrollTrack: {
            const auto& tl = st.layout.table;
            if (y < tl.scrollThumbRect.top) {
                st.tableScroll -= tl.visibleRows;
            } else {
                st.tableScroll += tl.visibleRows;
            }
            st.ClampTableScroll();
            st.RebuildLayout();
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;
        }

        case HitKind::BodyScrollThumb:
            st.draggingBodyScroll = true;
            st.bodyScrollDragOffsetY = y - st.layout.bodyScrollThumbRect.top;
            SetCapture(st.hwnd);
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;

        case HitKind::BodyScrollTrack: {
            int page = kMaxInt(st.m.RowH(), st.layout.bodyViewportH - st.m.RowH());
            if (y < st.layout.bodyScrollThumbRect.top) {
                st.bodyScrollY -= page;
            } else {
                st.bodyScrollY += page;
            }
            st.ClampBodyScroll();
            st.RebuildLayout();
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;
        }

        case HitKind::None:
            InvalidateRect(st.hwnd, nullptr, FALSE);
            break;
    }
}

void HandleLButtonDblClk(DialogState& st, int x, int y) {
    HitTarget hit = st.HitTest(x, y);
    if (hit.kind == HitKind::TableRow && (hit.subIndex == 0 || hit.subIndex == 1)) {
        const POINT click{x, y};
        st.BeginCellEdit(hit.index, hit.subIndex, &click);
        InvalidateRect(st.hwnd, nullptr, FALSE);
    }
}

void HandleMouseMove(DialogState& st, int x, int y) {
    if (!st.trackingMouse) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = st.hwnd;
        TrackMouseEvent(&tme);
        st.trackingMouse = true;
    }

    if (st.dragSliderRow >= 0) {
        if (st.UpdateSliderFromX(st.dragSliderRow, x)) {
            InvalidateRect(st.hwnd, nullptr, FALSE);
        }
        return;
    }

    if (st.draggingBodyScroll && st.layout.bodyHasScrollbar) {
        const auto& track = st.layout.bodyScrollTrackRect;
        const auto& thumb = st.layout.bodyScrollThumbRect;
        int trackH = track.bottom - track.top;
        int thumbH = thumb.bottom - thumb.top;
        int travel = kMaxInt(1, trackH - thumbH);
        int relY = kClampInt(y - track.top - st.bodyScrollDragOffsetY, 0, travel);
        int maxScroll = st.MaxBodyScroll();
        int nextScroll = MulDiv(relY, maxScroll, travel);
        if (nextScroll != st.bodyScrollY) {
            st.bodyScrollY = nextScroll;
            st.RebuildLayout();
            InvalidateRect(st.hwnd, nullptr, FALSE);
        }
        return;
    }

    if (st.draggingScroll && st.layout.table.hasScrollbar) {
        const auto& tl = st.layout.table;
        int trackH = tl.scrollTrackRect.bottom - tl.scrollTrackRect.top;
        int thumbH = tl.scrollThumbRect.bottom - tl.scrollThumbRect.top;
        int travel = kMaxInt(1, trackH - thumbH);
        int relY = kClampInt(y - tl.scrollTrackRect.top - st.scrollDragOffsetY, 0, travel);
        int maxScroll = st.MaxTableScroll();
        int nextScroll = MulDiv(relY, maxScroll, travel);
        if (nextScroll != st.tableScroll) {
            st.tableScroll = nextScroll;
            st.RebuildLayout();
            InvalidateRect(st.hwnd, nullptr, FALSE);
        }
        return;
    }

    HitTarget nextHover = st.HitTest(x, y);
    if (nextHover != st.hover) {
        st.hover = nextHover;
        InvalidateRect(st.hwnd, nullptr, FALSE);
    }
}

LRESULT CALLBACK ConfigWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        if (!cs || !cs->lpCreateParams) return FALSE;
        auto* st = static_cast<DialogState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        // Must forward to DefWindowProcW so Win32 stores cs->lpszName as the window caption.
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    auto* st = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_SIZE:
            st->RebuildLayout();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_DPICHANGED: {
            st->m.dpi = HIWORD(wParam);
            st->fonts.Create(st->m.dpi);
            const auto& r = *reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            st->RebuildLayout();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_PAINT:
            PaintDialog(hwnd, *st);
            return 0;

        case WM_MOUSEMOVE:
            HandleMouseMove(*st, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_MOUSELEAVE:
            st->trackingMouse = false;
            if (st->hover.kind != HitKind::None) {
                st->hover = {};
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN:
            HandleLButtonDown(*st, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_LBUTTONDBLCLK:
            HandleLButtonDblClk(*st, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_LBUTTONUP:
            if (st->pressed.kind != HitKind::None) {
                HitTarget pressed = st->pressed;
                st->pressed = {};
                if (GetCapture() == hwnd) ReleaseCapture();
                HitTarget upHit = st->HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                if (upHit == pressed) {
                    if (pressed.kind == HitKind::FooterOk) {
                        st->accepted = true;
                        st->closed = true;
                    } else if (pressed.kind == HitKind::FooterCancel) {
                        st->accepted = false;
                        st->closed = true;
                    } else if (pressed.kind == HitKind::TableAdd) {
                        st->AddFileClass();
                    } else if (pressed.kind == HitKind::TableDelete) {
                        st->DeleteSelectedFileClass();
                    } else if (pressed.kind == HitKind::TableRestoreDefaults) {
                        st->RestoreFileClasses();
                    } else if (pressed.kind == HitKind::ConfigAction) {
                        HandleConfigAction(*st, static_cast<ConfigAction>(pressed.subIndex));
                    } else if (pressed.kind == HitKind::ShellCleanup) {
                        st->forceShellUnregister = true;
                        st->draft.shellIntegration = false;
                    } else if (pressed.kind == HitKind::ShortcutAction) {
                        StartShortcutTask(*st, static_cast<ShortcutFolder>(pressed.subIndex));
                    } else if (pressed.kind == HitKind::AboutAction) {
                        if (pressed.index == kUpdateAction) {
                            auto check = std::make_shared<UpdateCheck>();
                            // The worker owns a separate reference so closing Settings does not wait on HTTPS.
                            auto* arg = new std::shared_ptr<UpdateCheck>(check);
                            HANDLE thread = nullptr;
                            if (SetTimer(hwnd, kUpdateTimer, 100, nullptr))
                                thread = CreateThread(nullptr, 0, RunUpdateCheck, arg, 0, nullptr);
                            if (thread) {
                                CloseHandle(thread);
                                st->updateCheck = std::move(check);
                            } else {
                                delete arg;
                                KillTimer(hwnd, kUpdateTimer);
                                MessageBoxW(hwnd, ss::i18n::T(L"about.update_start_failed"),
                                            ss::i18n::T(L"cfg.tab.about"), MB_OK | MB_ICONWARNING);
                            }
                        } else if (pressed.index == 0)
                            ShellExecuteW(hwnd, L"open", ss::i18n::T(L"about.repo_url"), nullptr, nullptr, SW_SHOWNORMAL);
                        else if (pressed.index == 1) {
                            if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, nullptr, st->configPath.c_str(),
                                    nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
                                MessageBoxW(hwnd, ss::i18n::T(L"about.edit_failed"),
                                            ss::i18n::T(L"cfg.tab.about"), MB_OK | MB_ICONWARNING);
                        } else if (CopyTextToClipboard(hwnd, st->mcpPath))
                            st->copiedAboutAction = pressed.index;
                    }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (st->dragSliderRow >= 0 || st->draggingScroll || st->draggingBodyScroll) {
                st->dragSliderRow = -1;
                st->draggingScroll = false;
                st->draggingBodyScroll = false;
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_CAPTURECHANGED:
            st->pressed = {};
            st->dragSliderRow = -1;
            st->draggingScroll = false;
            st->draggingBodyScroll = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_MOUSEWHEEL:
            if (st->activeTab == TabId::FileClasses && st->layout.table.hasScrollbar) {
                st->CommitCellEdit();
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                int steps = (delta > 0) ? -2 : 2;
                int prev = st->tableScroll;
                st->tableScroll += steps;
                st->ClampTableScroll();
                if (st->tableScroll != prev) {
                    st->RebuildLayout();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (st->activeTab != TabId::FileClasses && st->layout.bodyHasScrollbar) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                int stepPx = st->m.RowH() * 2;
                int prev = st->bodyScrollY;
                st->bodyScrollY += (delta > 0) ? -stepPx : stepPx;
                st->ClampBodyScroll();
                if (st->bodyScrollY != prev) {
                    st->RebuildLayout();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case WM_KEYDOWN:
            HandleKeyDown(*st, wParam);
            return 0;

        case WM_CTLCOLOREDIT:
            if (reinterpret_cast<HWND>(lParam) == st->cellEdit) {
                const HDC dc = reinterpret_cast<HDC>(wParam);
                SetTextColor(dc, st->pal.text);
                SetBkColor(dc, st->pal.input);
                SetDCBrushColor(dc, st->pal.input);
                return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
            }
            break;

        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK) {
                if (st->shortcutTask || st->ImportInProgress()) return 0;
                if (st->IsEditingCell()) st->CommitCellEdit();
                st->accepted = true;
                st->closed = true;
                return 0;
            }
            if (LOWORD(wParam) == IDCANCEL) {
                if (st->shortcutTask) return 0;
                if (st->IsEditingCell()) {
                    st->CancelCellEdit();
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    st->accepted = false;
                    st->closed = true;
                }
                return 0;
            }
            break;

        case WM_TIMER:
            if (wParam == kShortcutTimer && st->shortcutTask &&
                st->shortcutTask->done.load(std::memory_order_acquire) && IsWindowEnabled(hwnd)) {
                FinishShortcutTask(*st);
                return 0;
            }
            if (wParam == kConfigTransferTimer && st->configTransfer &&
                st->configTransfer->done.load(std::memory_order_acquire) && IsWindowEnabled(hwnd)) {
                FinishConfigTransfer(*st);
                return 0;
            }
            if (wParam == kUpdateTimer && st->updateCheck &&
                st->updateCheck->done.load(std::memory_order_acquire)) {
                KillTimer(hwnd, kUpdateTimer);
                auto result = std::move(st->updateCheck);
                InvalidateRect(hwnd, nullptr, FALSE);
                const wchar_t* notice = L"about.update_failed";
                UINT icon = MB_ICONWARNING;
                if (result->status == UpdateStatus::Available) {
                    if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", result->releaseUrl.c_str(),
                                                              nullptr, nullptr, SW_SHOWNORMAL)) > 32)
                        return 0;
                    notice = L"about.update_open_failed";
                } else if (result->status == UpdateStatus::Current || result->status == UpdateStatus::NoPackage) {
                    notice = result->status == UpdateStatus::Current ? L"about.up_to_date" : L"about.no_update_asset";
                    icon = MB_ICONINFORMATION;
                }
                MessageBoxW(hwnd, ss::i18n::T(notice), ss::i18n::T(L"cfg.tab.about"), MB_OK | icon);
            }
            return 0;

        case WM_CLOSE:
            if (st->shortcutTask) return 0;
            st->accepted = false;
            st->closed = true;
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            st->hwnd = nullptr;
            st->closed = true;
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

POINT ComputeCenteredOrigin(HWND owner, int winW, int winH) {
    RECT workArea{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    HMONITOR mon = MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        workArea = mi.rcWork;
    }

    RECT anchor = workArea;
    if (owner && IsWindow(owner)) {
        RECT ownerRc{};
        if (GetWindowRect(owner, &ownerRc)) {
            anchor = ownerRc;
        }
    }

    int x = anchor.left + ((anchor.right - anchor.left) - winW) / 2;
    int y = anchor.top + ((anchor.bottom - anchor.top) - winH) / 2;
    x = kClampInt(x, workArea.left, kMaxInt(workArea.left, workArea.right - winW));
    y = kClampInt(y, workArea.top, kMaxInt(workArea.top, workArea.bottom - winH));
    return POINT{x, y};
}

// Native child controls provide Tab navigation, focus and trackbar keyboard input.
// Paint them with the same palette, typeface and metrics as Settings.
enum ReportControl {
    ReportCsv = 100, ReportText, ReportJson,
    ReportSize, ReportDate, ReportName,
    ReportHierarchy, ReportModified, ReportDepth
};

struct ReportDialog {
    ReportOptions options;
    LayoutMetrics m;
    ThemePalette pal;
    GdiFonts fonts;
    bool dark;
};

void LayoutReportDialog(HWND hwnd, const ReportDialog& st, const RECT* suggested = nullptr) {
    const auto& m = st.m;
    RECT frame{0, 0, m.S(460), m.PadTop() * 2 + m.RowH() * 5 + m.FooterH()};
    using AdjustForDpi = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    const auto adjust = std::bit_cast<AdjustForDpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    const auto style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    const auto exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    if (adjust) adjust(&frame, style, FALSE, exStyle, st.m.dpi);
    else AdjustWindowRectEx(&frame, style, FALSE, exStyle);
    const int w = frame.right - frame.left, h = frame.bottom - frame.top;
    const POINT origin = suggested ? POINT{suggested->left, suggested->top}
                                   : ComputeCenteredOrigin(GetWindow(hwnd, GW_OWNER), w, h);
    SetWindowPos(hwnd, nullptr, origin.x, origin.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);

    RECT client{};
    GetClientRect(hwnd, &client);
    const int left = m.PadX() + m.LabelW();
    const int right = client.right - m.PadX();
    const int rowH = m.RowH();
    const auto move = [&](int id, int x, int y, int width, int height) {
        HWND child = GetDlgItem(hwnd, id);
        MoveWindow(child, x, y, width, height, TRUE);
    };
    for (int row = 0; row < 2; ++row) {
        const int y = m.PadTop() + rowH * row + (rowH - m.SegItemH()) / 2;
        for (int i = 0; i < 3; ++i) {
            const int x = left + (right - left) * i / 3;
            move(ReportCsv + row * 3 + i, x, y, left + (right - left) * (i + 1) / 3 - x, m.SegItemH());
        }
    }
    for (int row = 2; row < 4; ++row)
        move(ReportHierarchy + row - 2, left, m.PadTop() + rowH * row, right - left, rowH - 1);
    const int depthWidth = right - left - m.S(32);
    const int depthMid = m.PadTop() + rowH * 4 + rowH / 2;
    move(ReportDepth, left, depthMid - m.CtrlH() / 2, depthWidth, m.CtrlH());
    RECT thumb{};
    SendDlgItemMessageW(hwnd, ReportDepth, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
    move(ReportDepth, left, depthMid - (thumb.top + thumb.bottom) / 2, depthWidth, m.CtrlH());
    const int footerY = client.bottom - (m.FooterH() + m.FooterBtnH()) / 2;
    move(IDCANCEL, right - m.FooterBtnW(), footerY, m.FooterBtnW(), m.FooterBtnH());
    move(IDOK, right - m.FooterBtnW() * 2 - m.FooterBtnGap(), footerY, m.FooterBtnW(), m.FooterBtnH());
}

INT_PTR CALLBACK ReportDialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    using i18n::T;
    auto* st = reinterpret_cast<ReportDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        st = reinterpret_cast<ReportDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        SetWindowTextW(hwnd, T(L"export.title"));
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL,
                     reinterpret_cast<LPARAM>(LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1))));
        const auto button = [&](int id, const wchar_t* caption) {
            return CreateWindowExW(0, L"BUTTON", caption, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                   0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   GetModuleHandleW(nullptr), nullptr);
        };
        const wchar_t* labels[] = {L".csv", L".txt", L".json", T(L"export.sort.size"), T(L"export.sort.modified"),
                                  L"A–Z", T(L"export.hierarchy"), T(L"export.modified")};
        bool created = true;
        for (int id = ReportCsv; id <= ReportModified; ++id)
            if (!button(id, labels[id - ReportCsv])) created = false;
        HWND depth = CreateWindowExW(0, TRACKBAR_CLASSW, T(L"export.depth"),
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_NOTICKS | TBS_FIXEDLENGTH,
                                     0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(ReportDepth),
                                     GetModuleHandleW(nullptr), nullptr);
        if (!button(IDOK, T(L"export.save")) || !button(IDCANCEL, T(L"cfg.btn.cancel")) || !depth || !created) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        SendMessageW(depth, TBM_SETRANGE, FALSE, MAKELPARAM(0, 50));
        SendMessageW(depth, TBM_SETPOS, FALSE, st->options.depth);
        SendMessageW(depth, TBM_SETTHUMBLENGTH, st->m.SliderThumbSize(), 0);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        ApplyWindowChrome(hwnd, st->dark);
        LayoutReportDialog(hwnd, *st);
        return TRUE;
    }
    if (!st) return FALSE;
    switch (msg) {
        case WM_COMMAND: {
            const int id = LOWORD(wp);
            if (id == IDOK || id == IDCANCEL) {
                EndDialog(hwnd, id);
                return TRUE;
            }
            if (id >= ReportCsv && id <= ReportJson) st->options.format = static_cast<ReportFormat>(id - ReportCsv);
            else if (id >= ReportSize && id <= ReportName) st->options.sort = static_cast<ReportSort>(id - ReportSize);
            else if (id == ReportHierarchy) st->options.hierarchy = !st->options.hierarchy;
            else if (id == ReportModified) st->options.modifiedTime = !st->options.modifiedTime;
            else break;
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            return TRUE;
        }
        case WM_HSCROLL: {
            HWND slider = GetDlgItem(hwnd, ReportDepth);
            st->options.depth = static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0));
            // Native trackbars invalidate only their thumb while moving. Our rail also changes.
            InvalidateRect(slider, nullptr, FALSE);
            InvalidateRect(hwnd, nullptr, FALSE);
            return TRUE;
        }
        case WM_DPICHANGED:
            st->m.dpi = HIWORD(wp);
            st->fonts.Create(st->m.dpi);
            SendDlgItemMessageW(hwnd, ReportDepth, TBM_SETTHUMBLENGTH, st->m.SliderThumbSize(), 0);
            LayoutReportDialog(hwnd, *st, reinterpret_cast<const RECT*>(lp));
            InvalidateRect(hwnd, nullptr, FALSE);
            return TRUE;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT client{};
            GetClientRect(hwnd, &client);
            FillSolidRect(dc, client, st->pal.bg);
            const auto& m = st->m;
            const int left = m.PadX(), right = client.right - left;
            const int footerY = client.bottom - m.FooterH();
            FillSolidRect(dc, RECT{0, footerY, client.right, client.bottom}, st->pal.panel);
            DrawLine1px(dc, 0, footerY, client.right, footerY, st->pal.border);
            const wchar_t* rows[] = {L"export.format", L"export.sort", L"export.hierarchy", L"export.modified", L"export.depth"};
            SetBkMode(dc, TRANSPARENT);
            for (int i = 0; i < static_cast<int>(std::size(rows)); ++i) {
                const int y = m.PadTop() + m.RowH() * i;
                DrawTextClipped(dc, st->fonts.ui, st->pal.text, T(rows[i]), -1,
                                RECT{left, y, left + m.LabelW() - m.InlineGap(), y + m.RowH()},
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                if (i + 1 < static_cast<int>(std::size(rows)))
                    DrawLine1px(dc, left, y + m.RowH() - 1, right, y + m.RowH() - 1, st->pal.border);
            }
            const auto depth = st->options.depth ? std::to_wstring(st->options.depth) : L"∞";
            const int y = m.PadTop() + m.RowH() * 4;
            DrawTextClipped(dc, st->fonts.ui, st->pal.textMuted, depth.c_str(), -1,
                            RECT{right - m.S(32), y, right, y + m.RowH()}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            EndPaint(hwnd, &ps);
            return TRUE;
        }
        case WM_DRAWITEM: {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            const int id = item.CtlID;
            const auto& m = st->m;
            const RECT rect = item.rcItem;
            SetBkMode(item.hDC, TRANSPARENT);
            const bool pressed = (item.itemState & ODS_SELECTED) != 0;
            const bool focused = (item.itemState & ODS_FOCUS) != 0;
            if (id == ReportHierarchy || id == ReportModified) {
                FillSolidRect(item.hDC, rect, st->pal.bg);
                const bool checked = id == ReportHierarchy ? st->options.hierarchy : st->options.modifiedTime;
                const int size = m.CheckboxSize();
                const int y = (rect.bottom - size) / 2;
                DrawCheckboxControl(item.hDC, st->pal, m, RECT{0, y, size, y + size}, checked, pressed);
                DrawTextClipped(item.hDC, st->fonts.ui, st->pal.textMuted, T(checked ? L"cfg.enabled" : L"cfg.disabled"), -1,
                                RECT{size + m.InlineGap(), rect.top, rect.right, rect.bottom},
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            } else {
                wchar_t caption[64]{};
                GetWindowTextW(item.hwndItem, caption, static_cast<int>(std::size(caption)));
                const bool selected = id == IDOK || id == ReportCsv + static_cast<int>(st->options.format) ||
                                      id == ReportSize + static_cast<int>(st->options.sort);
                DrawButtonFlat(item.hDC, st->pal, st->fonts.ui, st->dark, rect, caption, selected, focused, true, pressed);
            }
            if (focused && !(item.itemState & ODS_NOFOCUSRECT)) {
                RECT focus = rect;
                InflateRect(&focus, -2, -2);
                DrawFocusRect(item.hDC, &focus);
            }
            return TRUE;
        }
        case WM_NOTIFY: {
            const auto& header = *reinterpret_cast<const NMHDR*>(lp);
            if (header.idFrom != ReportDepth || header.code != NM_CUSTOMDRAW) break;
            const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(lp);
            if (draw.dwDrawStage != CDDS_PREPAINT) break;
            RECT thumb{};
            SendMessageW(header.hwndFrom, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
            RECT bounds{};
            GetClientRect(header.hwndFrom, &bounds);
            FillSolidRect(draw.hdc, bounds, st->pal.bg);
            const int x = (thumb.left + thumb.right) / 2;
            const int y = (thumb.top + thumb.bottom) / 2;
            RECT rail{bounds.left, y - st->m.SliderThumbSize() / 2, bounds.right,
                      y + st->m.SliderThumbSize() / 2};
            DrawSliderRail(draw.hdc, st->pal, st->m, rail, x, st->options.depth != 0,
                           GetCapture() == header.hwndFrom);
            if (GetFocus() == header.hwndFrom && !(SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
                DrawFocusRect(draw.hdc, &bounds);
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
            return TRUE;
        }
    }
    return FALSE;
}

}  // namespace

bool ShowExportOptions(HWND owner, ReportOptions& options, int dpi, bool darkMode) {
    struct EmptyDialogTemplate {
        DLGTEMPLATE dialog;
        WORD menu, windowClass, title;
    };
    alignas(DWORD) const EmptyDialogTemplate layout{
        {WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | WS_CLIPCHILDREN, 0, 0, 0, 0, 0, 0}, 0, 0, 0
    };
    ReportDialog state{options, {dpi > 0 ? dpi : 96}, MakePalette(darkMode), {}, darkMode};
    state.fonts.Create(state.m.dpi);
    const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.dialog, owner, ReportDialogProc,
                                                reinterpret_cast<LPARAM>(&state));
    if (result != IDOK) return false;
    options = state.options;
    return true;
}

bool ShowConfigDialog(HWND owner, ss::AppConfig& cfg, int dpi, bool darkMode, bool& forceShellUnregister) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    constexpr const wchar_t* kClassName = L"NeoSnifferConfigDialogCompact";

    WNDCLASSEXW existing{};
    if (!GetClassInfoExW(hInst, kClassName, &existing)) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = ConfigWndProc;
        wc.hInstance = hInst;
        wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
        wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                   LR_DEFAULTCOLOR | LR_SHARED));
        if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    DialogState state{};
    state.owner = owner;
    state.m.dpi = (dpi > 0) ? dpi : 96;
    state.darkMode = darkMode;
    state.pal = MakePalette(darkMode);
    state.fonts.Create(state.m.dpi);
    state.draft = cfg;
    state.shellRegistration = GetShellRegistration();
    state.configPath = cfg.path;
    state.mcpPath = ResolveMcpExePath(state.mcpPresent);
    state.customColors.fill(RGB(0x4C, 0x9A, 0xFF));
    state.rows = BuildRowsForTab(state.activeTab);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    const DWORD exStyle = WS_EX_DLGMODALFRAME;

    RECT wr{0, 0, state.m.WindowW(), state.m.WindowH()};
    using FnAdjustDpi = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    auto fnAdjust = std::bit_cast<FnAdjustDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (fnAdjust) {
        fnAdjust(&wr, style, FALSE, exStyle, static_cast<UINT>(state.m.dpi));
    } else {
        AdjustWindowRectEx(&wr, style, FALSE, exStyle);
    }
    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;
    POINT origin = ComputeCenteredOrigin(owner, winW, winH);

    const bool hasOwner = (owner != nullptr && IsWindow(owner));
    const bool ownerWasEnabled = hasOwner && (IsWindowEnabled(owner) != FALSE);
    if (ownerWasEnabled) {
        EnableWindow(owner, FALSE);
    }

    HWND hwnd = CreateWindowExW(
        exStyle, kClassName, ss::i18n::T(L"cfg.window_title"), style,
        origin.x, origin.y, winW, winH,
        owner, nullptr, hInst, &state);

    if (!hwnd) {
        if (ownerWasEnabled && IsWindow(owner)) {
            EnableWindow(owner, TRUE);
        }
        return false;
    }

    ApplyWindowChrome(hwnd, state.darkMode);
    state.RebuildLayout();
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetFocus(hwnd);

    // Route cell commit/cancel and column navigation before default dialog actions.
    MSG msg{};
    bool gotQuit = false;
    WPARAM quitCode = 0;

    while (!state.closed) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0) {
            gotQuit = true;
            quitCode = msg.wParam;
            break;
        }
        if (r < 0) break;

        if (msg.hwnd == hwnd || IsChild(hwnd, msg.hwnd)) {
            if (msg.message == WM_KEYDOWN) {
                if (state.cellEdit && msg.hwnd == state.cellEdit && msg.wParam == 'A' &&
                    (GetKeyState(VK_CONTROL) & 0x8000)) {
                    SendMessageW(state.cellEdit, EM_SETSEL, 0, -1);
                    continue;
                }
                if (msg.wParam == VK_ESCAPE) {
                    if (state.shortcutTask) continue;
                    if (state.IsEditingCell()) {
                        state.CancelCellEdit();
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        state.accepted = false;
                        state.closed = true;
                    }
                    continue;
                }
                if (msg.wParam == VK_RETURN) {
                    if (state.IsEditingCell()) {
                        state.CommitCellEdit();
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else if (!state.shortcutTask && !state.ImportInProgress()) {
                        state.accepted = true;
                        state.closed = true;
                    }
                    continue;
                }
                if (msg.wParam == VK_TAB && state.IsEditingCell()) {
                    state.BeginCellEdit(state.editRow, 1 - state.editCol);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    continue;
                }
            }
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (GetCapture() == hwnd) {
        ReleaseCapture();
    }

    if (state.IsEditingCell()) {
        if (state.accepted) {
            state.CommitCellEdit();
        } else {
            state.CancelCellEdit();
        }
    }

    // Restore owner BEFORE DestroyWindow to preserve Z-order / focus cleanly
    if (ownerWasEnabled && IsWindow(owner)) {
        EnableWindow(owner, TRUE);
    }
    if (IsWindow(hwnd)) {
        DestroyWindow(hwnd);
    }
    if (hasOwner && IsWindow(owner)) {
        SetActiveWindow(owner);
    }
    if (gotQuit) {
        PostQuitMessage(static_cast<int>(quitCode));
    }

    if (state.accepted) {
        cfg = state.draft;
        forceShellUnregister = state.forceShellUnregister;
        ss::i18n::Init(cfg.language);
        return true;
    }
    ss::i18n::Init(cfg.language);
    return false;
}

}  // namespace ss::ui
