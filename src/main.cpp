// NeoSniffer — native Win32 UI (main window, tabs, toolbar, treemap view, dialogs).
#include "core.h"
#include "ui_treemap.h"
#include "ui_config.h"
#include "ui_help.h"
#include "ui_live.h"
#include "i18n.h"
#include <windowsx.h>
#include <commctrl.h>
#include <dbt.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <shellscalingapi.h>
#include <ole2.h>
#include <cmath>
#include <chrono>
#include <bit>
#include <atomic>
#include <vector>
#include <string>
#include <string_view>
#include <algorithm>
#include <memory>
#include <initializer_list>
#include <utility>

using namespace ss;

// ---------------------------------------------------------------- constants
static const wchar_t* kMainClass = L"NeoSnifferMainWindow";
static const wchar_t* kViewClass = L"NeoSnifferViewWindow";
static const wchar_t* kCanvasClass = L"NeoSnifferTreemapCanvas";
static const wchar_t* kStartClass = L"NeoSnifferStartWindow";
static const wchar_t* kPopupMenuClass = L"NeoSnifferPopupMenu";
static const wchar_t* kToolbarTipClass = L"NeoSnifferToolbarTip";
static const wchar_t* kLogClass = L"NeoSnifferLogWindow";
static const wchar_t* AppTitle() { return ss::i18n::T(L"app.title"); }
static bool g_isElevated = false;

static bool IsProcessElevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elev{};
    DWORD retLen = 0;
    bool elevated = false;
    if (GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &retLen))
        elevated = (elev.TokenIsElevated != 0);
    CloseHandle(token);
    return elevated;
}

static std::wstring MakeFileFilter(std::initializer_list<std::pair<const wchar_t*, const wchar_t*>> pairs)
{
    std::wstring f;
    for (const auto& p : pairs)
    {
        f += p.first;
        f.push_back(L'\0');
        f += p.second;
        f.push_back(L'\0');
    }
    f.push_back(L'\0');
    return f;
}

// ---------------------------------------------------------------- icon font
static HFONT  g_fontIcon = nullptr;
static bool   g_hasIconFont = false;
static bool   g_toolGlyphCacheValid = false;
static wchar_t g_iconFace[64] = {};

static int CALLBACK EnumFontProcW(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp)
{
    if (lp) *(bool*)lp = true;
    return 0;
}

static void InitIconFont()
{
    const wchar_t* faces[] = { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" };
    g_hasIconFont = false;
    for (const wchar_t* face : faces)
    {
        LOGFONTW lf{};
        lf.lfCharSet = DEFAULT_CHARSET;
        wcsncpy_s(lf.lfFaceName, LF_FACESIZE, face, _TRUNCATE);
        bool found = false;
        HDC dc = GetDC(nullptr);
        if (dc)
        {
            EnumFontFamiliesExW(dc, &lf, EnumFontProcW, (LPARAM)&found, 0);
            ReleaseDC(nullptr, dc);
        }
        if (found)
        {
            wcsncpy_s(g_iconFace, _countof(g_iconFace), face, _TRUNCATE);
            g_hasIconFont = true;
            break;
        }
    }
}

// true when the installed icon font really contains this glyph
static bool HasGlyph(wchar_t ch, HFONT font)
{
    if (!g_hasIconFont || !font) return false;
    HDC dc = GetDC(nullptr);
    if (!dc) return false;
    HGDIOBJ old = SelectObject(dc, font);
    WORD idx = 0;
    wchar_t c = ch;
    bool ok = GetGlyphIndicesW(dc, &c, 1, &idx, GGI_MARK_NONEXISTING_GLYPHS) != GDI_ERROR && idx != 0xFFFF;
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    return ok;
}

// ---------------------------------------------------------------- theme
struct Palette
{
    COLORREF bg = RGB(0x1B, 0x1B, 0x1F);
    COLORREF panel = RGB(0x22, 0x22, 0x27);
    COLORREF panelAlt = RGB(0x2A, 0x2A, 0x31);
    COLORREF toolbar = RGB(0x28, 0x28, 0x2F);
    COLORREF inputBg = RGB(0x2A, 0x2A, 0x31);
    COLORREF hoverBg = RGB(0x31, 0x31, 0x3A);
    COLORREF pressedBg = RGB(0x26, 0x26, 0x2E);
    COLORREF border = RGB(0x39, 0x39, 0x43);
    COLORREF borderStrong = RGB(0x4A, 0x4A, 0x57);
    COLORREF text = RGB(0xEC, 0xEC, 0xF0);
    COLORREF textDim = RGB(0xA8, 0xAA, 0xB4);
    COLORREF textDisabled = RGB(0x62, 0x64, 0x70);
    COLORREF accent = RGB(0x4C, 0x9A, 0xFF);
    COLORREF accentHover = RGB(0x66, 0xA9, 0xFF);
    COLORREF accentPressed = RGB(0x3B, 0x87, 0xEB);
    COLORREF accentTint = RGB(0x1D, 0x30, 0x48);
    COLORREF accentTintHover = RGB(0x24, 0x3C, 0x5B);
    COLORREF accentBorder = RGB(0x35, 0x66, 0xA3);
    COLORREF dangerBg = RGB(0x35, 0x1D, 0x21);
    COLORREF dangerHover = RGB(0x46, 0x24, 0x29);
    COLORREF dangerPressed = RGB(0x2C, 0x17, 0x1B);
    COLORREF dangerBorder = RGB(0x9E, 0x3E, 0x48);
    COLORREF dangerText = RGB(0xF3, 0xB7, 0xBE);
    COLORREF canvas = RGB(0x16, 0x16, 0x1A);
    bool dark = true;
};

static Palette g_pal;
static AppConfig g_cfg;
struct ConfigFileState
{
    bool readable = false;
    bool exists = false;
    BY_HANDLE_FILE_INFORMATION info{};
};
static ConfigFileState g_configFile;
enum class ConfigSave { Saved, Failed, Changed };

static ConfigFileState ReadConfigFileState(const std::wstring& path)
{
    ConfigFileState state;
    HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        state.readable = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        return state;
    }
    state.exists = true;
    state.readable = GetFileInformationByHandle(file, &state.info) != FALSE;
    CloseHandle(file);
    return state;
}

static ConfigSave SaveGuiConfig()
{
    const auto before = ReadConfigFileState(g_cfg.path);
    if (!before.readable || !g_configFile.readable) return ConfigSave::Failed;
    const auto& a = g_configFile.info;
    const auto& b = before.info;
    if (before.exists != g_configFile.exists ||
        (before.exists && (a.dwVolumeSerialNumber != b.dwVolumeSerialNumber ||
         a.nFileIndexHigh != b.nFileIndexHigh || a.nFileIndexLow != b.nFileIndexLow ||
         a.nFileSizeHigh != b.nFileSizeHigh || a.nFileSizeLow != b.nFileSizeLow ||
         CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) != 0)))
        return ConfigSave::Changed;
    if (!g_cfg.Save()) return ConfigSave::Failed;
    g_configFile = ReadConfigFileState(g_cfg.path);
    return ConfigSave::Saved;
}

static const wchar_t* ConfigSaveKey(ConfigSave result)
{
    if (result == ConfigSave::Saved) return L"log.cfg_saved";
    return result == ConfigSave::Changed ? L"log.cfg_changed_externally" : L"log.cfg_save_failed";
}

static bool g_treemapDirect2D = true;
static HFONT g_fontUI = nullptr, g_fontUIBold = nullptr, g_fontTitle = nullptr, g_fontBody = nullptr;
static HFONT g_fontMono = nullptr, g_fontSmall = nullptr;
static HBRUSH g_editBrush = nullptr;
static COLORREF g_editBrushColor = CLR_INVALID;
static HBRUSH g_viewerBrush = nullptr;
static COLORREF g_viewerBrushColor = CLR_INVALID;
static int g_dpi = 96;

static bool QuerySystemDarkMode()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS)
    {
        DWORD val = 0, cb = sizeof(val), type = 0;
        LSTATUS st = RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type,
                                      reinterpret_cast<BYTE*>(&val), &cb);
        RegCloseKey(key);
        if (st == ERROR_SUCCESS && type == REG_DWORD)
            return val == 0;
    }
    return true;
}

static bool EffectiveDarkMode()
{
    return g_cfg.followSystemTheme ? QuerySystemDarkMode() : g_cfg.darkMode;
}

static HBRUSH GetEditBrush(COLORREF color)
{
    if (!g_editBrush || g_editBrushColor != color)
    {
        if (g_editBrush) DeleteObject(g_editBrush);
        g_editBrush = CreateSolidBrush(color);
        g_editBrushColor = color;
    }
    return g_editBrush;
}

static HBRUSH GetViewerBrush(COLORREF color)
{
    if (!g_viewerBrush || g_viewerBrushColor != color)
    {
        if (g_viewerBrush) DeleteObject(g_viewerBrush);
        g_viewerBrush = CreateSolidBrush(color);
        g_viewerBrushColor = color;
    }
    return g_viewerBrush;
}

static void CleanupGlobalGdi()
{
    auto delObj = [](auto& h) { if (h) { DeleteObject(h); h = nullptr; } };
    delObj(g_fontUI);
    delObj(g_fontUIBold);
    delObj(g_fontTitle);
    delObj(g_fontBody);
    delObj(g_fontMono);
    delObj(g_fontSmall);
    delObj(g_fontIcon);
    delObj(g_editBrush);
    g_editBrushColor = CLR_INVALID;
    delObj(g_viewerBrush);
    g_viewerBrushColor = CLR_INVALID;
}

static int S(int v) { return MulDiv(v, g_dpi, 96); }

static void InitTheme(bool dark)
{
    g_pal.dark = dark;
    if (dark)
    {
        g_pal.bg = RGB(0x1B, 0x1B, 0x1F);
        g_pal.panel = RGB(0x22, 0x22, 0x27);
        g_pal.panelAlt = RGB(0x2A, 0x2A, 0x31);
        g_pal.toolbar = RGB(0x28, 0x28, 0x2F);
        g_pal.inputBg = RGB(0x2A, 0x2A, 0x31);
        g_pal.hoverBg = RGB(0x31, 0x31, 0x3A);
        g_pal.pressedBg = RGB(0x26, 0x26, 0x2E);
        g_pal.border = RGB(0x39, 0x39, 0x43);
        g_pal.borderStrong = RGB(0x4A, 0x4A, 0x57);
        g_pal.text = RGB(0xEC, 0xEC, 0xF0);
        g_pal.textDim = RGB(0xA8, 0xAA, 0xB4);
        g_pal.textDisabled = RGB(0x62, 0x64, 0x70);
        g_pal.accent = RGB(0x4C, 0x9A, 0xFF);
        g_pal.accentHover = RGB(0x66, 0xA9, 0xFF);
        g_pal.accentPressed = RGB(0x3B, 0x87, 0xEB);
        g_pal.accentTint = RGB(0x1D, 0x30, 0x48);
        g_pal.accentTintHover = RGB(0x24, 0x3C, 0x5B);
        g_pal.accentBorder = RGB(0x35, 0x66, 0xA3);
        g_pal.dangerBg = RGB(0x35, 0x1D, 0x21);
        g_pal.dangerHover = RGB(0x46, 0x24, 0x29);
        g_pal.dangerPressed = RGB(0x2C, 0x17, 0x1B);
        g_pal.dangerBorder = RGB(0x9E, 0x3E, 0x48);
        g_pal.dangerText = RGB(0xF3, 0xB7, 0xBE);
        g_pal.canvas = RGB(0x16, 0x16, 0x1A);
    }
    else
    {
        g_pal.bg = RGB(0xF4, 0xF5, 0xF8);
        g_pal.panel = RGB(0xFF, 0xFF, 0xFF);
        g_pal.panelAlt = RGB(0xEC, 0xEE, 0xF2);
        g_pal.toolbar = g_pal.panelAlt;
        g_pal.inputBg = RGB(0xFF, 0xFF, 0xFF);
        g_pal.hoverBg = RGB(0xE3, 0xE6, 0xEC);
        g_pal.pressedBg = RGB(0xD7, 0xDC, 0xE5);
        g_pal.border = RGB(0xCF, 0xD4, 0xDC);
        g_pal.borderStrong = RGB(0xB4, 0xBB, 0xC6);
        g_pal.text = RGB(0x1B, 0x1D, 0x22);
        g_pal.textDim = RGB(0x52, 0x58, 0x64);
        g_pal.textDisabled = RGB(0x9B, 0xA2, 0xAE);
        g_pal.accent = RGB(0x1F, 0x6F, 0xEB);
        g_pal.accentHover = RGB(0x19, 0x5F, 0xD0);
        g_pal.accentPressed = RGB(0x16, 0x52, 0xB5);
        g_pal.accentTint = RGB(0xE0, 0xEC, 0xFC);
        g_pal.accentTintHover = RGB(0xCF, 0xE2, 0xFB);
        g_pal.accentBorder = RGB(0x7A, 0xAA, 0xF0);
        g_pal.dangerBg = RGB(0xFC, 0xEC, 0xEE);
        g_pal.dangerHover = RGB(0xF9, 0xDA, 0xDF);
        g_pal.dangerPressed = RGB(0xF4, 0xC7, 0xCE);
        g_pal.dangerBorder = RGB(0xD6, 0x6B, 0x75);
        g_pal.dangerText = RGB(0xA1, 0x24, 0x30);
        g_pal.canvas = RGB(0xE6, 0xE8, 0xEE);
    }
}

static void RebuildFonts()
{
    auto mkHalfPt = [](int halfPt, int weight, const wchar_t* face)
    {
        LOGFONTW lf{};
        lf.lfHeight = -MulDiv(halfPt, g_dpi, 144);
        lf.lfWeight = weight;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcsncpy_s(lf.lfFaceName, face, _TRUNCATE);
        return CreateFontIndirectW(&lf);
    };
    if (g_fontUI) DeleteObject(g_fontUI);
    if (g_fontUIBold) DeleteObject(g_fontUIBold);
    if (g_fontTitle) DeleteObject(g_fontTitle);
    if (g_fontBody) DeleteObject(g_fontBody);
    if (g_fontMono) DeleteObject(g_fontMono);
    if (g_fontSmall) DeleteObject(g_fontSmall);
    g_fontUI = mkHalfPt(18, FW_NORMAL, L"Segoe UI");        // 9 pt
    g_fontUIBold = mkHalfPt(18, FW_SEMIBOLD, L"Segoe UI");  // 9 pt semibold
    g_fontTitle = mkHalfPt(26, FW_SEMIBOLD, L"Segoe UI");   // 13 pt semibold
    g_fontBody = mkHalfPt(20, FW_NORMAL, L"Segoe UI");      // 10 pt
    g_fontMono = mkHalfPt(20, FW_NORMAL, L"Consolas");      // 10 pt
    g_fontSmall = mkHalfPt(17, FW_NORMAL, L"Segoe UI");     // 8.5 pt
    if (g_fontIcon) { DeleteObject(g_fontIcon); g_fontIcon = nullptr; }
    if (g_hasIconFont)
    {
        LOGFONTW lf{};
        lf.lfHeight = -MulDiv(11, g_dpi, 72);
        lf.lfWeight = FW_NORMAL;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcsncpy_s(lf.lfFaceName, LF_FACESIZE, g_iconFace, _TRUNCATE);
        g_fontIcon = CreateFontIndirectW(&lf);
    }
    g_toolGlyphCacheValid = false;
}

static void Fill(HDC dc, const RECT& r, COLORREF c)
{
    if (r.right <= r.left || r.bottom <= r.top) return;
    HBRUSH b = (HBRUSH)GetStockObject(DC_BRUSH);
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, b);
}

static void Frame(HDC dc, const RECT& r, COLORREF c)
{
    if (r.right <= r.left || r.bottom <= r.top) return;
    HBRUSH b = (HBRUSH)GetStockObject(DC_BRUSH);
    SetDCBrushColor(dc, c);
    FrameRect(dc, &r, b);
}

static void FillFrame(HDC dc, const RECT& r, COLORREF fill, COLORREF border, bool drawBorder)
{
    if (r.right <= r.left || r.bottom <= r.top) return;
    Fill(dc, r, fill);
    if (drawBorder) Frame(dc, r, border);
}

static void TextAt(HDC dc, const std::wstring& s, RECT r, COLORREF c, HFONT f, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)
{
    HGDIOBJ old = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt);
    SelectObject(dc, old);
}


// ---------------------------------------------------------------- window chrome (DWM)
// DWMWA_USE_IMMERSIVE_DARK_MODE 20/19, DWMWA_BORDER_COLOR 34,
// DWMWA_CAPTION_COLOR 35, DWMWA_TEXT_COLOR 36
static void ApplyDwmChrome(HWND hwnd, bool aboveToolbar = false)
{
    if (!hwnd) return;
    BOOL dark = g_pal.dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));

    COLORREF border = g_pal.border;
    COLORREF caption = aboveToolbar ? g_pal.toolbar : (g_pal.dark ? RGB(0x18, 0x18, 0x1C) : g_pal.panelAlt);
    COLORREF text = g_pal.text;
    DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
    DwmSetWindowAttribute(hwnd, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36, &text, sizeof(text));
}

// ---------------------------------------------------------------- treemap layout (implemented in ui_treemap.cpp)
struct ScanJob
{
    Tree tree;
    ScanProgress progress;
    std::wstring error;
    std::wstring path;
    ScanOptions opt{};
    bool snapshot = false;
    FileClasses classes;
    bool usedMft = false;
    unsigned classesRevision = 0;
    std::atomic<bool> done{ false };
    bool succeeded = false;
    HANDLE thread = nullptr;

    ~ScanJob()
    {
        if (thread)
        {
            progress.RequestCancel();
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
            thread = nullptr;
        }
    }

    bool Ready() const { return done.load(std::memory_order_acquire); }

    void Join()
    {
        if (thread)
        {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
            thread = nullptr;
        }
    }

    static DWORD WINAPI WorkerProc(LPVOID param)
    {
        auto* job = static_cast<ScanJob*>(param);
        bool ok = !job->progress.CancellationRequested() && (job->snapshot
            ? LoadSnapshot(job->path, job->tree, job->error)
            : ScanPath(job->path, job->opt, job->tree, &job->progress, &job->usedMft));
        if (ok && !job->progress.CancellationRequested())
        {
            job->progress.SetStage(ScanProgress::Stage::PreparingResults);
            job->tree.ApplyGroups(job->classes);
        }
        job->succeeded = ok;
        job->done.store(true, std::memory_order_release);
        return 0;
    }
};

static constexpr UINT kTreeJobReady = WM_APP + 1;

struct TreeJob
{
    HWND notify = nullptr;
    HANDLE thread = nullptr;
    std::atomic<bool> cancelled{false};
    std::atomic<bool> ready{false};
    std::function<void(TreeJob&)> work;
    std::function<void(TreeJob&)> finish;

    ~TreeJob()
    {
        if (thread)
        {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
        }
    }

    static DWORD WINAPI Run(void* param)
    {
        auto& job = *static_cast<TreeJob*>(param);
        job.work(job);
        job.ready.store(true, std::memory_order_release);
        PostMessageW(job.notify, kTreeJobReady, 0, 0);
        return 0;
    }
};

struct CrumbHit
{
    uint32_t node = Node::kNone;
    RECT rect{};
    std::wstring text;
    bool clickable = false;
};

struct ViewState
{
    HWND hwnd = nullptr;
    HWND canvas = nullptr;
    bool canvasTimer = false;
    ss::ui::TreemapRenderer renderer;
    HWND editFilter = nullptr;
    std::wstring path;
    std::wstring title;
    std::wstring status;
    Tree::Removed counts;
    std::shared_ptr<Tree> tree = std::make_shared<Tree>();
    std::shared_ptr<Tree> filtered = std::make_shared<Tree>();
    TreeJob* filterJob = nullptr;
    std::vector<uint32_t> filterSources;
    bool usingFiltered = false;
    bool isSnapshot = false;
    bool scanCancelled = false;
    bool scanFailed = false;
    std::wstring scanError;
    uint32_t focus = 0;
    uint32_t selected = Node::kNone;
    uint32_t hover = Node::kNone;
    std::vector<uint32_t> back, forward;
    std::vector<ss::ui::TreemapBox> boxes;
    int mouseX = -1, mouseY = -1;
    bool trackingMouse = false;
    bool scanning = false;
    bool usedMft = false;
    std::unique_ptr<ScanJob> scanJob;
    std::shared_ptr<ss::ui::DirectoryWatch> watch;
    bool liveStale = false;
    unsigned layoutRevision = 0;
    std::wstring scanStats;
    int mftPercent = -1;
    double scanStartMs = 0.0;
    double lastStatsUpdateMs = 0.0;
    RECT rcProgressBar{};
    RECT rcScanStats{};
    int lastW = -1, lastH = -1;
    bool filterVisible = false;
    bool filterFocused = false;
    std::wstring filterText;
    RECT rcFilterEditBox{};
    RECT rcFilterApply{};
    RECT rcFilterClear{};
    RECT rcFilterPillClear{};
    int filterHoverBtn = 0;      // 1=apply, 2=clear, 3=pillClear
    int filterPressBtn = 0;
    std::vector<CrumbHit> crumbHits;
    int crumbHoverIdx = -1;
    RECT rcStateAction{};
    bool stateActionHover = false;
    bool stateActionPressed = false;

};

static std::vector<std::unique_ptr<ViewState>> g_views;
static std::vector<std::unique_ptr<ScanJob>> g_closedJobs;
static std::vector<std::unique_ptr<TreeJob>> g_treeJobs;
static TreeJob* g_exportJob = nullptr;
static unsigned g_classesRevision = 0;
static unsigned g_layoutRevision = 0;
static int g_activeView = -1;
static HWND g_main = nullptr;
static HWND g_start = nullptr;
static HWND g_log = nullptr;
static bool g_logAttention = false;
static HWND g_settingsButton = nullptr;
static HWND g_toolbarTip = nullptr;
static int g_toolTipId = 0;
static bool g_toolbarOverflowOpen = false;
static bool g_showStart = true;
static int  g_toolHoverId = 0;
static int  g_toolPressId = 0;
static int  g_tabHoverIdx = -1;
static bool g_tabHoverClose = false;
static int  g_tabPressIdx = -1;
static bool g_tabPressClose = false;
static bool g_mainTrackMouse = false;
static bool g_startTrackMouse = false;
static std::wstring g_statusNotice;
static uint64_t g_statusNoticeUntil = 0;
static IContextMenu2* g_shellCm2 = nullptr;
static IContextMenu3* g_shellCm3 = nullptr;

// layout rects (client coords of main window)
static RECT g_rcToolbar, g_rcTabs, g_rcContent, g_rcStatus;
static int g_lastClientW = -1, g_lastClientH = -1;

struct TabHit { int index; bool close; RECT rect; };
static std::vector<TabHit> g_tabHits;

struct ToolHit { int id; RECT rect; const wchar_t* tipKey; bool enabled; };
static std::vector<ToolHit> g_toolHits;
static std::vector<int> g_overflowTools;

enum
{
    CMD_NEW = 1000, CMD_EXPORT, CMD_SNAPSHOT, CMD_EXIT, CMD_CONFIG,
    CMD_BACK, CMD_FWD, CMD_UP, CMD_HOME, CMD_REFRESH, CMD_DETAIL_MINUS, CMD_DETAIL_PLUS,
    CMD_STYLE, CMD_FREE, CMD_UNKNOWN, CMD_MORE, CMD_LOG, CMD_HELP_FILTER, CMD_HELP_TAG,
    CMD_HELP_CLI, CMD_HELP_MCP, CMD_TAG1 = 1022, CMD_TAG2, CMD_TAG3, CMD_TAG4, CMD_TAG0, CMD_STOP,
    CMD_FILTERBAR, CMD_OPEN_FOLDER, CMD_OPEN_SNAPSHOT, CMD_CLOSE_TAB, CMD_COPY_PATH, CMD_HELP
};

enum class LogLevel { Info, Warning, Error };
static void LogLine(const std::wstring& s, LogLevel level = LogLevel::Info);
static void ShowStatusNotice(const std::wstring& s, uint64_t durationMs = 3500);
static void ApplyFilter(ViewState* v);
static void RebuildFilter(ViewState* v);
static void ClearFilter(ViewState* v);
static void RelayoutView(ViewState* v);
static void UpdateViewStatus(ViewState* v);
static void RefreshMain();
static void DoCommand(int cmd);
static void ShowShellContextMenu(HWND owner, const std::wstring& path, POINT screenPt);
static void OpenScannedFile(HWND owner, const std::wstring& path);
static ViewState* OpenScanView(const std::wstring& path, const std::wstring& filter, bool snapshot = false);
static void OpenSnapshotView(const std::wstring& file);
static void BrowseOpenSnapshot(HWND owner);
static void StartBrowseForFolder(HWND owner);
static void ResetStartAdminHintState();
static bool RelaunchElevated(HWND owner, DWORD* outErr = nullptr);
static void SyncShellIntegration(bool enable, bool logSuccess);
static void ApplyThemeToEditWindow(HWND hwnd, HWND edit);
static void RefreshAuxWindows(bool updateText);
static void ApplyEffectiveTheme();
static Tree& EditTree(std::shared_ptr<Tree>& tree)
{
    if (tree.use_count() > 1) tree = std::make_shared<Tree>(*tree);
    return *tree;
}

static void CancelFilter(ViewState* view)
{
    if (!view->filterJob) return;
    view->filterJob->cancelled.store(true, std::memory_order_relaxed);
    view->filterJob = nullptr;
}

static TreeJob* StartTreeJob(std::unique_ptr<TreeJob> job)
{
    auto* pending = job.get();
    pending->notify = g_main;
    g_treeJobs.push_back(std::move(job));
    pending->thread = CreateThread(nullptr, 0, TreeJob::Run, pending, 0, nullptr);
    if (!pending->thread) TreeJob::Run(pending);
    return pending;
}

static void FinishTreeJobs()
{
    for (;;)
    {
        auto it = std::find_if(g_treeJobs.begin(), g_treeJobs.end(),
            [](const auto& job) { return job->ready.load(std::memory_order_acquire); });
        if (it == g_treeJobs.end()) return;
        auto job = std::move(*it);
        g_treeJobs.erase(it);
        if (!job->cancelled.load(std::memory_order_relaxed)) job->finish(*job);
    }
}

static void ApplyEffectiveTheme()
{
    InitTheme(EffectiveDarkMode());
    RebuildFonts();
    ApplyDwmChrome(g_main, true);
    if (g_start) InvalidateRect(g_start, nullptr, TRUE);
    for (auto& vp : g_views)
        if (vp->hwnd) InvalidateRect(vp->hwnd, nullptr, TRUE);
    if (g_main)
        RedrawWindow(g_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
    RefreshAuxWindows(false);
}

static void ShowConfigDlg(HWND owner)
{
    bool prevShell = g_cfg.shellIntegration;
    bool forceShellUnregister = false;
    if (ss::ui::ShowConfigDialog(owner, g_cfg, g_dpi, g_pal.dark, forceShellUnregister))
    {
        ++g_classesRevision;
        const auto saveResult = SaveGuiConfig();
        ss::i18n::Init(g_cfg.language);
        if (g_settingsButton) SetWindowTextW(g_settingsButton, ss::i18n::T(L"tb.config"));
        g_isElevated = IsProcessElevated();
        InitTheme(EffectiveDarkMode());
        RebuildFonts();
        ApplyDwmChrome(g_main, true);
        if (g_main) SetWindowTextW(g_main, AppTitle());
        // push the new settings into every open view
        for (auto& vp : g_views)
        {
            if (!vp->hwnd) continue;
            if (!vp->scanning)
            {
                if (vp->tree->Valid(vp->tree->root)) EditTree(vp->tree).ApplyGroups(g_cfg.classes);
                if (vp->usingFiltered && vp->filtered->Valid(vp->filtered->root))
                    EditTree(vp->filtered).ApplyGroups(g_cfg.classes);
                if (vp->filterJob) RebuildFilter(vp.get());
                UpdateViewStatus(vp.get());
            }
            if (vp->editFilter) SendMessageW(vp->editFilter, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
            RelayoutView(vp.get());
            InvalidateRect(vp->hwnd, nullptr, TRUE);
        }
        ResetStartAdminHintState();
        if (g_start)
        {
            InvalidateRect(g_start, nullptr, TRUE);
            UpdateWindow(g_start);
        }
        RefreshAuxWindows(true);
        std::wstring message = std::wstring(ss::i18n::T(ConfigSaveKey(saveResult))) + g_cfg.path;
        LogLine(message);
        ShowStatusNotice(message);
        if (forceShellUnregister && saveResult != ConfigSave::Saved)
        {
            g_cfg.shellIntegration = prevShell;
            const wchar_t* error = ss::i18n::T(L"cfg.shell_cleanup_save_failed");
            LogLine(error, LogLevel::Warning);
            MessageBoxW(owner, error, ss::i18n::T(L"cfg.tab.general"), MB_OK | MB_ICONWARNING);
        }
        else if (forceShellUnregister || g_cfg.shellIntegration != prevShell || g_cfg.shellIntegration)
            SyncShellIntegration(g_cfg.shellIntegration, true);
        if (g_main)
            RedrawWindow(g_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        RefreshMain();
    }
    else
    {
        // P1: if the user previewed another language and clicked Cancel, repaint main UI
        // so it reflects the restored language cleanly.
        if (g_start) InvalidateRect(g_start, nullptr, TRUE);
        RefreshMain();
    }
}

static void ShowExportDlg(HWND owner);
static void ShowLogWindow(HWND owner);

// ---------------------------------------------------------------- view helpers
static ViewState* CurrentView()
{
    if (g_activeView < 0 || g_activeView >= (int)g_views.size()) return nullptr;
    return g_views[g_activeView].get();
}

static Tree& ActiveTree(ViewState* v) { return *(v->usingFiltered ? v->filtered : v->tree); }

static bool CanStopScan(const ViewState* v)
{
    return v && v->scanning && v->scanJob && !v->scanJob->progress.CancellationRequested();
}

static int ViewCanvasTop(const ViewState* v) { return v->filterVisible ? S(66) : S(30); }

static bool ViewHasTreemapContent(const ViewState* v)
{
    return v && !v->scanning && !v->scanFailed && !v->scanCancelled && !v->boxes.empty();
}

static double AnimationTimeMs()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

static void SetCanvasTimer(ViewState* v, bool running)
{
    if (!v->canvas || running == v->canvasTimer) return;
    if (running)
        v->canvasTimer = SetTimer(v->canvas, 1, 16, nullptr) != 0;
    else {
        KillTimer(v->canvas, 1);
        v->canvasTimer = false;
    }
}

static void CancelViewAnimation(ViewState* v)
{
    SetCanvasTimer(v, false);
    ss::ui::TreemapAnimCancel(v->hwnd);
}

static void SyncCanvas(ViewState* v, const RECT& rc)
{
    if (!v->canvas) return;
    int top = ViewCanvasTop(v);
    if (!ViewHasTreemapContent(v) || rc.right <= 0 || rc.bottom <= top) {
        ShowWindow(v->canvas, SW_HIDE);
        v->renderer.Reset();
        return;
    }
    SetWindowPos(v->canvas, nullptr, 0, top, rc.right, rc.bottom - top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static RECT ComputeViewLayoutArea(ViewState* v, const RECT& clientRc)
{
    int pad = S(8);
    return RECT{ pad, ViewCanvasTop(v), clientRc.right - pad, clientRc.bottom - pad };
}

static void PositionFilterEdit(ViewState* v, int clientW)
{
    if (!v || !v->editFilter) return;
    int boxL = S(58);
    int boxR = std::max(boxL + S(80), clientW - S(124));
    int editH = S(18);
    int editY = S(5) + (S(26) - editH) / 2;
    SetWindowPos(v->editFilter, nullptr, boxL + S(6), editY,
                 std::max(S(40), boxR - boxL - S(12)), editH, SWP_NOZORDER);
}

static void RelayoutView(ViewState* v)
{
    if (!v) return;
    v->layoutRevision = g_layoutRevision;
    if (v->hwnd) CancelViewAnimation(v);
    v->boxes.clear();
    if (!v->hwnd) return;
    RECT rc;
    GetClientRect(v->hwnd, &rc);
    v->lastW = rc.right;
    v->lastH = rc.bottom;
    PositionFilterEdit(v, rc.right);
    RECT lay = ComputeViewLayoutArea(v, rc);
    double w = lay.right - lay.left;
    double h = lay.bottom - lay.top;
    if (w > 0 && h > 0 && !v->scanning && !v->scanFailed && !v->scanCancelled)
    {
        Tree& t = ActiveTree(v);
        if (t.Valid(v->focus))
        {
            ss::ui::TreemapLayoutOptions opt;
            opt.minElementSizePx = (double)std::max(1, S(std::clamp(g_cfg.minElementSizePx, 3, 64)));
            opt.detailLevel      = std::clamp(g_cfg.initialDetailLevel, 1, 15);
            opt.autoDrill        = true;
            opt.maxDepth         = 9;
            opt.maxBoxes         = 9000;
            opt.sortBySize       = g_cfg.useSorting;
            opt.showFree         = g_cfg.showFreeSpace;
            opt.showUnknown      = g_cfg.showUnknownSpace;
            opt.proportions      = g_cfg.proportions;
            opt.dpi              = g_dpi;

            ss::ui::LayoutTreemap(t, v->focus, lay.left, lay.top, w, h, opt, v->boxes);
        }
    }
    SyncCanvas(v, rc);
}

static void NavigateFocus(ViewState* v, uint32_t newFocus)
{
    if (!v || v->scanning) return;
    Tree& t = ActiveTree(v);
    if (!t.Attached(newFocus)) return;

    uint32_t oldFocus = v->focus;
    std::vector<ss::ui::TreemapBox> oldBoxes;
    if (v->hwnd)
    {
        if (const auto* curAnim = ss::ui::TreemapAnimCurrentBoxes(v->hwnd))
            oldBoxes = *curAnim;
        else
            oldBoxes = v->boxes;
    }

    v->focus = newFocus;
    v->selected = Node::kNone;
    v->hover = Node::kNone;
    v->crumbHoverIdx = -1;
    RelayoutView(v);

    if (v->hwnd)
    {
        int animMs = (!g_cfg.useDynaSmooth || g_cfg.zoomTimeMs <= 0)
            ? 0
            : std::clamp(g_cfg.zoomTimeMs, 30, 1000);
        if (v->canvas && animMs > 0 && !oldBoxes.empty() && !v->boxes.empty())
        {
            RECT rc{};
            GetClientRect(v->hwnd, &rc);
            RECT lay = ComputeViewLayoutArea(v, rc);
            ss::ui::TreemapAnimStart(v->hwnd, t, oldFocus, v->focus, lay,
                                     oldBoxes, v->boxes, AnimationTimeMs(), animMs);
        }
        InvalidateRect(v->hwnd, nullptr, FALSE);
    }
}

static ss::ui::TreemapStyle ViewTreemapStyle()
{
    ss::ui::TreemapStyle st;
    st.dark = g_pal.dark;
    st.bg = g_pal.canvas;
    st.driveColor = g_cfg.driveColor;
    st.folderColor = g_cfg.folderColor;
    st.fileColor = g_cfg.fileColor;
    st.freeColor = g_cfg.freeColor;
    st.unknownColor = g_cfg.unknownColor;
    st.accent = g_pal.accent;
    st.text = g_pal.text;
    st.textDim = g_pal.textDim;
    st.levelContrast = g_cfg.levelContrast;
    st.borderContrast = g_cfg.borderContrast;
    st.fontSize = g_cfg.fontSize;
    st.dpi = g_dpi;
    st.showFileClassColors = (g_cfg.initialStyle == L"File Classes");
    st.classes = &g_cfg.classes.items;
    return st;
}

static ss::ui::TreemapOverlay ViewTreemapOverlay(const ViewState* v)
{
    int64_t totalDisk = 0;
    if (v && !v->scanning)
    {
        const Tree& t = *(v->usingFiltered ? v->filtered : v->tree);
        if (t.Valid(v->focus)) totalDisk = t.nodes[v->focus].disk;
    }
    const bool allowHover = !v->filterFocused;
    return { allowHover ? v->hover : Node::kNone, v->selected, allowHover ? v->mouseX : -1, v->mouseY,
             g_cfg.showTooltipDate, g_cfg.showTooltipAge, totalDisk };
}

static int MeasureStrW(HDC dc, HFONT font, const std::wstring& s)
{
    if (s.empty()) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    SelectObject(dc, old);
    return (int)sz.cx;
}

static void DrawViewButton(HDC dc, const RECT& r, const std::wstring& label,
                           bool primary, bool hover, bool pressed, bool danger = false)
{
    COLORREF bg, border, fg;
    if (danger)
    {
        bg = pressed ? g_pal.dangerPressed
           : hover   ? g_pal.dangerHover
                     : g_pal.dangerBg;
        border = g_pal.dangerBorder;
        fg = (hover || pressed) ? (g_pal.dark ? RGB(255, 255, 255) : g_pal.dangerText) : g_pal.dangerText;
    }
    else if (primary)
    {
        bg = pressed ? g_pal.accentPressed
           : hover   ? g_pal.accentHover
                     : g_pal.accent;
        border = hover ? g_pal.accentHover : bg;
        fg = RGB(255, 255, 255);
    }
    else
    {
        bg = pressed ? g_pal.pressedBg
           : hover   ? g_pal.hoverBg
                     : g_pal.panel;
        border = hover ? g_pal.accent : g_pal.border;
        fg = g_pal.text;
    }
    FillFrame(dc, r, bg, border, true);
    TextAt(dc, label, r, fg, g_fontUI, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void DrawScanProgressBar(HDC mem, const ViewState* v, const RECT& track)
{
    COLORREF trackBg = g_pal.dark ? RGB(0x2A, 0x2A, 0x33) : RGB(0xD8, 0xDC, 0xE4);
    Fill(mem, track, trackBg);
    int barW = track.right - track.left;
    if (barW <= 0) return;
    if (v->mftPercent >= 0)
    {
        Fill(mem, RECT{ track.left, track.top, track.left + MulDiv(barW, v->mftPercent, 100), track.bottom }, g_pal.accent);
        return;
    }
    double elapsed = std::max(0.0, AnimationTimeMs() - v->scanStartMs);
    double t = std::fmod(elapsed, 1350.0) / 1350.0;
    double p = t * t * (3.0 - 2.0 * t);
    double lenFrac = 0.22 + 0.16 * std::sin(t * 3.14159265358979323846);
    double posFrac = -lenFrac + (1.0 + lenFrac) * p;
    int segL = track.left + (int)std::round(barW * posFrac);
    int segR = track.left + (int)std::round(barW * (posFrac + lenFrac));
    RECT seg{ std::max((int)track.left, segL), track.top,
              std::min((int)track.right, segR), track.bottom };
    if (seg.right > seg.left) Fill(mem, seg, g_pal.accent);
}

static void DrawView(ViewState* v, HDC target, RECT rc, const RECT& paintRc)
{
    using ss::i18n::T;
    bool hasCanvas = ViewHasTreemapContent(v) && v->canvas != nullptr;
    if (hasCanvas)
        rc.bottom = std::min<int>(rc.bottom, ViewCanvasTop(v));
    int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) return;

    RECT dirty{};
    if (!IntersectRect(&dirty, &rc, &paintRc)) dirty = rc;
    int paintW = dirty.right - dirty.left;
    int paintH = dirty.bottom - dirty.top;
    if (paintW <= 0 || paintH <= 0) return;

    // Fast path: 60 FPS progress-bar-only repaint during active scan
    if (!hasCanvas && v->scanning &&
        v->rcProgressBar.right > v->rcProgressBar.left &&
        dirty.left >= v->rcProgressBar.left && dirty.top >= v->rcProgressBar.top &&
        dirty.right <= v->rcProgressBar.right && dirty.bottom <= v->rcProgressBar.bottom)
    {
        HDC mem = CreateCompatibleDC(target);
        HBITMAP bmp = CreateCompatibleBitmap(target, paintW, paintH);
        if (mem && bmp)
        {
            HGDIOBJ old = SelectObject(mem, bmp);
            SetViewportOrgEx(mem, -dirty.left, -dirty.top, nullptr);
            DrawScanProgressBar(mem, v, v->rcProgressBar);
            SetViewportOrgEx(mem, 0, 0, nullptr);
            BitBlt(target, dirty.left, dirty.top, paintW, paintH, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
        }
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        return;
    }

    HDC mem = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, paintW, paintH);
    if (!mem || !bmp)
    {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        return;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    SetViewportOrgEx(mem, -dirty.left, -dirty.top, nullptr);

    Fill(mem, dirty, g_pal.bg);
    v->rcFilterEditBox = {};
    v->rcFilterApply = {};
    v->rcFilterClear = {};
    v->rcFilterPillClear = {};
    v->crumbHits.clear();
    v->rcStateAction = {};
    v->rcProgressBar = {};
    v->rcScanStats = {};

    // ---- filter row (hidden by default; toggled from toolbar / Ctrl+L)
    if (v->filterVisible)
    {
        RECT barBg{ 0, 0, W, S(36) };
        Fill(mem, barBg, g_pal.panel);
        Fill(mem, RECT{ 0, S(35), W, S(36) }, g_pal.border);

        TextAt(mem, T(L"view.filter_label"), RECT{ S(10), S(5), S(52), S(31) }, g_pal.textDim, g_fontUI,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        int boxL = S(58);
        int boxR = std::max(boxL + S(80), W - S(124));
        v->rcFilterEditBox = RECT{ boxL, S(5), boxR, S(31) };
        FillFrame(mem, v->rcFilterEditBox, g_pal.inputBg,
                  v->filterFocused ? g_pal.accent : g_pal.border, true);

        v->rcFilterApply = RECT{ boxR + S(6), S(5), boxR + S(74), S(31) };
        DrawViewButton(mem, v->rcFilterApply, T(L"view.filter_btn"), true,
                       v->filterHoverBtn == 1, v->filterPressBtn == 1);

        v->rcFilterClear = RECT{ boxR + S(80), S(5), std::min(W - S(8), boxR + S(112)), S(31) };
        DrawViewButton(mem, v->rcFilterClear, L"×", false,
                       v->filterHoverBtn == 2, v->filterPressBtn == 2);
    }

    // ---- breadcrumb + focus size + active filter pill
    int crumbTop = v->filterVisible ? S(37) : S(2);
    int crumbBot = crumbTop + S(26);
    int rightEdge = W - S(10);

    if (!v->scanning)
    {
        Tree& t = ActiveTree(v);
        // Right side: clear labeled disk/logical size of current focus
        if (t.Valid(v->focus))
        {
            const Node& fn = t.nodes[v->focus];
            std::wstring szLabel = std::wstring(T(L"view.size_disk")) + FmtSize(fn.disk) +
                                   T(L"view.size_logical") + FmtSize(fn.size);
            int szW = MeasureStrW(mem, g_fontSmall, szLabel) + S(6);
            if (rightEdge - szW > S(140))
            {
                RECT szRc{ rightEdge - szW, crumbTop, rightEdge, crumbBot };
                TextAt(mem, szLabel, szRc, g_pal.textDim, g_fontSmall,
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                rightEdge = szRc.left - S(10);
            }
        }

        // Optional active filter pill when filter is active (gives clear visual cue even when bar is hidden)
        if (v->usingFiltered && !v->filterText.empty())
        {
            std::wstring expr = v->filterText;
            if (expr.size() > 26) expr = expr.substr(0, 25) + L"…";
            std::wstring pillTxt = std::wstring(T(L"view.filter_active_prefix")) + expr;
            int pillTextW = MeasureStrW(mem, g_fontSmall, pillTxt);
            int closeW = S(18);
            int pillW = pillTextW + S(12) + closeW;
            if (rightEdge - pillW > S(140))
            {
                RECT pillRc{ rightEdge - pillW, crumbTop + S(3), rightEdge, crumbBot - S(3) };
                FillFrame(mem, pillRc, g_pal.accentTint, g_pal.accentBorder, true);
                RECT pTxtRc{ pillRc.left + S(6), pillRc.top, pillRc.right - closeW, pillRc.bottom };
                TextAt(mem, pillTxt, pTxtRc, g_pal.accent, g_fontSmall,
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                v->rcFilterPillClear = RECT{ pillRc.right - closeW, pillRc.top, pillRc.right, pillRc.bottom };
                Fill(mem, RECT{ v->rcFilterPillClear.left, pillRc.top + 1, v->rcFilterPillClear.left + 1, pillRc.bottom - 1 }, g_pal.accentBorder);
                if (v->filterHoverBtn == 3)
                    Fill(mem, RECT{ v->rcFilterPillClear.left + 1, pillRc.top + 1, pillRc.right - 1, pillRc.bottom - 1 }, g_pal.accentTintHover);
                COLORREF xCol = (v->filterHoverBtn == 3) ? g_pal.text : g_pal.accent;
                TextAt(mem, L"×", v->rcFilterPillClear, xCol, g_fontSmall,
                       DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                rightEdge = pillRc.left - S(10);
            }
        }

        // Left side: interactive ancestor breadcrumb chain
        if (t.Valid(v->focus))
        {
            std::vector<uint32_t> chain;
            uint32_t cur = v->focus;
            for (int g = 0; g < 128 && t.Valid(cur); ++g)
            {
                chain.push_back(cur);
                cur = t.nodes[cur].parent;
            }
            std::reverse(chain.begin(), chain.end());

            struct Seg { uint32_t node; std::wstring text; bool clickable; int w; };
            std::vector<Seg> segs;
            segs.reserve(chain.size());
            for (size_t i = 0; i < chain.size(); ++i)
            {
                std::wstring nm = (i == 0) ? t.Path(chain[i]) : t.Name(chain[i]);
                if (nm.empty()) nm = v->path;
                bool isLast = (i + 1 == chain.size());
                int sw = MeasureStrW(mem, isLast ? g_fontUIBold : g_fontSmall, nm) + S(8);
                segs.push_back({ chain[i], std::move(nm), !isLast, sw });
            }

            int sepW = MeasureStrW(mem, g_fontSmall, L"›") + S(4);
            int avail = std::max(S(40), rightEdge - S(10));
            // Collapse middle segments if the chain exceeds available width
            auto totalWidth = [&](const std::vector<Seg>& s)
            {
                int sum = 0;
                for (size_t i = 0; i < s.size(); ++i)
                    sum += s[i].w + (i ? sepW : 0);
                return sum;
            };
            while (segs.size() > 3 && totalWidth(segs) > avail)
            {
                if (segs[1].node != Node::kNone)
                {
                    segs[1].node = Node::kNone;
                    segs[1].text = L"…";
                    segs[1].clickable = false;
                    segs[1].w = MeasureStrW(mem, g_fontSmall, L"…") + S(6);
                }
                else
                {
                    segs.erase(segs.begin() + 2);
                }
            }

            const int currentWidth = std::min(segs.back().w, std::max(avail / 2, S(48)));
            int x = S(8);
            for (size_t i = 0; i < segs.size(); ++i)
            {
                bool isLast = (i + 1 == segs.size());
                const int limit = isLast ? rightEdge : rightEdge - currentWidth - sepW;
                const int separator = v->crumbHits.empty() ? 0 : sepW;
                if (x + separator + S(8) >= limit && !isLast) continue;
                if (separator > 0)
                {
                    RECT sr{ x, crumbTop, std::min(rightEdge, x + sepW), crumbBot };
                    if (sr.right > sr.left)
                        TextAt(mem, L"›", sr, g_pal.textDim, g_fontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    x += sepW;
                }
                if (x >= rightEdge) break;
                int segRight = std::min(limit, x + segs[i].w);
                RECT r{ x, crumbTop + S(2), segRight, crumbBot - S(2) };
                int hitIdx = (int)v->crumbHits.size();
                bool hot = segs[i].clickable && (hitIdx == v->crumbHoverIdx);
                if (hot)
                    FillFrame(mem, r, g_pal.hoverBg, g_pal.border, false);
                COLORREF fg = isLast ? g_pal.text : (hot ? g_pal.accent : g_pal.textDim);
                HFONT f = isLast ? g_fontUIBold : g_fontSmall;
                RECT tr{ r.left + S(4), r.top, std::max(r.left + S(4), r.right - S(4)), r.bottom };
                TextAt(mem, segs[i].text, tr, fg, f, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                v->crumbHits.push_back({ segs[i].node, r, segs[i].text, segs[i].clickable });
                x = segRight;
            }
        }
        else
        {
            TextAt(mem, v->path, RECT{ S(10), crumbTop, rightEdge, crumbBot }, g_pal.textDim, g_fontSmall,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }

    // ---- non-treemap centered states (scanning / empty filter / failed / cancelled / empty folder)
    if (!hasCanvas)
    {
        int areaTop = ViewCanvasTop(v);
        RECT area{ S(8), areaTop, W - S(8), H - S(8) };
        if (area.right > area.left && area.bottom > area.top)
        {
            Fill(mem, area, g_pal.canvas);
            Frame(mem, area, g_pal.border);
            int cx = (area.left + area.right) / 2;
            int cy = (area.top + area.bottom) / 2;
            int boxW = std::min(S(460), std::max(S(200), (int)(area.right - area.left) - S(40)));
            int bx = cx - boxW / 2;

            if (v->scanning)
            {
                std::wstring title = std::wstring(T(v->isSnapshot ? L"view.loading_prefix" : L"view.scanning_prefix")) + v->path;
                TextAt(mem, title, RECT{ bx, cy - S(66), bx + boxW, cy - S(36) },
                       g_pal.text, g_fontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);

                v->rcScanStats = RECT{ bx, cy - S(32), bx + boxW, cy - S(8) };
                TextAt(mem, v->scanStats, v->rcScanStats, g_pal.textDim, g_fontBody,
                       DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                // Smooth 60 FPS eased indeterminate progress bar
                int barW = std::min(S(360), boxW);
                int barH = std::max(4, S(5));
                v->rcProgressBar = RECT{ cx - barW / 2, cy + S(2), cx + barW / 2, cy + S(2) + barH };
                DrawScanProgressBar(mem, v, v->rcProgressBar);

                int btnW = S(112), btnH = S(30);
                v->rcStateAction = RECT{ cx - btnW / 2, cy + S(24), cx + btnW / 2, cy + S(24) + btnH };
                if (CanStopScan(v))
                    DrawViewButton(mem, v->rcStateAction, T(L"view.stop_btn"), false,
                                   v->stateActionHover, v->stateActionPressed, true);
                else
                {
                    TextAt(mem, T(L"log.scan_stop_req"), v->rcStateAction, g_pal.textDim, g_fontBody,
                           DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    v->rcStateAction = {};
                }
            }
            else if (v->scanCancelled || v->scanFailed)
            {
                const wchar_t* heading = v->scanCancelled ? T(L"view.scan_cancelled_title")
                    : T(v->isSnapshot ? L"view.load_failed_title" : L"view.scan_failed_title");
                TextAt(mem, heading, RECT{ bx, cy - S(56), bx + boxW, cy - S(26) },
                       g_pal.text, g_fontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                std::wstring sub = v->scanError.empty() ? v->path : v->scanError;
                TextAt(mem, sub, RECT{ bx, cy - S(22), bx + boxW, cy + S(2) },
                       g_pal.textDim, g_fontBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
                if (!v->isSnapshot)
                {
                    int btnW = S(112), btnH = S(30);
                    v->rcStateAction = RECT{ cx - btnW / 2, cy + S(16), cx + btnW / 2, cy + S(16) + btnH };
                    DrawViewButton(mem, v->rcStateAction, T(L"view.retry_btn"), true,
                                   v->stateActionHover, v->stateActionPressed);
                }
            }
            else if (v->usingFiltered && !ActiveTree(v).Valid(v->focus))
            {
                TextAt(mem, T(L"view.no_match_title"), RECT{ bx, cy - S(58), bx + boxW, cy - S(28) },
                       g_pal.text, g_fontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                std::wstring expr = std::wstring(T(L"view.filter_active_prefix")) + v->filterText;
                int chipW = std::min(boxW, MeasureStrW(mem, g_fontMono, expr) + S(20));
                RECT chipRc{ cx - chipW / 2, cy - S(22), cx + chipW / 2, cy + S(4) };
                FillFrame(mem, chipRc, g_pal.panelAlt, g_pal.border, true);
                TextAt(mem, expr, RECT{ chipRc.left + S(8), chipRc.top, chipRc.right - S(8), chipRc.bottom },
                       g_pal.text, g_fontMono, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                int btnW = S(120), btnH = S(30);
                v->rcStateAction = RECT{ cx - btnW / 2, cy + S(18), cx + btnW / 2, cy + S(18) + btnH };
                DrawViewButton(mem, v->rcStateAction, T(L"view.no_match_btn"), true,
                               v->stateActionHover, v->stateActionPressed);
            }
            else
            {
                Tree& tree = ActiveTree(v);
                const bool tooSmall = tree.Valid(v->focus) && tree.nodes[v->focus].firstChild != Node::kNone &&
                                      tree.nodes[v->focus].disk > 0;
                TextAt(mem, T(tooSmall ? L"view.tiles_too_small" : L"view.empty_folder"),
                       RECT{ bx, cy - S(16), bx + boxW, cy + S(16) },
                       g_pal.textDim, g_fontBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            }
        }
    }
    else if (!v->canvas)
    {
        Tree& t = ActiveTree(v);
        ss::ui::DrawTreemapFrame(mem, v->hwnd, RECT{ 0, ViewCanvasTop(v), W, H },
                                 t, v->boxes, ViewTreemapStyle(), ViewTreemapOverlay(v));
    }

    SetViewportOrgEx(mem, 0, 0, nullptr);
    BitBlt(target, dirty.left, dirty.top, paintW, paintH, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static uint32_t HitTest(ViewState* v, int x, int y)
{
    const auto* current = ss::ui::TreemapAnimCurrentBoxes(v->hwnd);
    return ss::ui::HitTestTreemap(current ? *current : v->boxes, POINT{ x, y });
}

static std::wstring FormatViewCounts(int64_t files, int64_t folders)
{
    using ss::i18n::T;
    return FmtCount(files) + T(files == 1 ? L"view.status.file" : L"view.status.files") + L" · " +
           FmtCount(folders) + T(folders == 1 ? L"view.status.dir" : L"view.status.dirs");
}

static void FormatViewStatus(ViewState* v)
{
    using ss::i18n::T;
    Tree& t = ActiveTree(v);
    if (!t.Valid(t.root))
    {
        if (v->usingFiltered && !v->filterText.empty())
            v->status = std::wstring(T(L"status.filtered_prefix")) + FormatViewCounts(0, 0);
        else
            v->status = L"";
        return;
    }
    std::wstring mode = v->isSnapshot ? T(L"view.mode.snap")
                      : (v->usedMft ? T(L"view.mode.mft") : T(L"view.mode.enum"));
    std::wstring prefix = (v->usingFiltered && !v->filterText.empty()) ? T(L"status.filtered_prefix") : L"";
    v->status = prefix + FormatViewCounts(v->counts.files, v->counts.folders) + L" · " + mode;
}

static void UpdateViewStatus(ViewState* v)
{
    const Tree& t = ActiveTree(v);
    v->counts = {};
    for (uint32_t n = t.root; t.Valid(n); )
    {
        if (t.nodes[n].IsFile()) v->counts.files++;
        else if (t.nodes[n].IsFolder()) v->counts.folders++;
        if (t.Valid(t.nodes[n].firstChild)) {
            n = t.nodes[n].firstChild;
            continue;
        }
        while (n != t.root && !t.Valid(t.nodes[n].nextSibling))
            n = t.nodes[n].parent;
        if (n == t.root) break;
        n = t.nodes[n].nextSibling;
    }
    FormatViewStatus(v);
}

static void StopLiveWatch(ViewState* v)
{
    if (!v->watch) return;
    v->watch->Stop();
    v->watch.reset();
}

static bool RefreshVolumeSpace(Tree& tree, const ss::ui::DirectoryChanges& changes)
{
    if (!changes.volumeTotal || !tree.Valid(tree.root)) return false;
    bool changed = tree.volumeTotal != changes.volumeTotal || tree.volumeFree != changes.volumeFree;
    tree.volumeTotal = changes.volumeTotal;
    tree.volumeFree = changes.volumeFree;
    const int64_t unknown = changes.volumeTotal - changes.volumeFree - tree.nodes[tree.root].disk;
    uint32_t freeNode = Node::kNone;
    uint32_t unknownNode = Node::kNone;
    for (uint32_t i = tree.nodes[tree.root].firstChild; tree.Valid(i); i = tree.nodes[i].nextSibling)
    {
        if (tree.nodes[i].kind == (uint8_t)Kind::FreeSpace) freeNode = i;
        else if (tree.nodes[i].kind == (uint8_t)Kind::Unknown) unknownNode = i;
    }
    if (!tree.Valid(freeNode))
    {
        freeNode = tree.AddNode(tree.root, L"Free Space", Kind::FreeSpace);
        changed = true;
    }
    tree.nodes[freeNode].size = tree.nodes[freeNode].disk = changes.volumeFree;
    if (unknown > 1024 * 1024 && !tree.Valid(unknownNode))
        unknownNode = tree.AddNode(tree.root, L"Unknown (not yet scanned) Space", Kind::Unknown);
    if (tree.Valid(unknownNode))
    {
        const int64_t bytes = unknown > 1024 * 1024 ? unknown : 0;
        changed |= tree.nodes[unknownNode].disk != bytes;
        tree.nodes[unknownNode].size = tree.nodes[unknownNode].disk = bytes;
    }
    return changed;
}

static void ReconcileLiveView(ViewState* v)
{
    if (!v->watch || v->scanning || !v->tree->Valid(v->tree->root)) return;
    auto changes = v->watch->TakeChanges();
    if (changes.stale && !v->liveStale)
    {
        v->liveStale = true;
        if (v == CurrentView()) InvalidateRect(g_main, &g_rcStatus, FALSE);
    }
    if (changes.removed.empty()) return;

    Tree& raw = EditTree(v->tree);
    const auto removed = raw.Prune(changes.removed);
    const bool volumeChanged = RefreshVolumeSpace(raw, changes);
    if (!removed.files && !removed.folders && !volumeChanged) return;
    if (v == CurrentView()) InvalidateRect(g_main, &g_rcStatus, FALSE);

    if (v->filterJob) RebuildFilter(v);

    // A filter matches files and their ancestors. Removing entries can only
    // remove matches, so the projection can retain its existing node IDs.
    const auto visibleRemoved = v->usingFiltered ? EditTree(v->filtered).Prune(changes.removed, true) : removed;
    if (!visibleRemoved.files && !visibleRemoved.folders && (!volumeChanged || v->usingFiltered)) return;
    v->counts.files -= visibleRemoved.files;
    v->counts.folders -= visibleRemoved.folders;
    Tree& active = ActiveTree(v);
    if (v->usingFiltered && active.Valid(active.root) && active.nodes[active.root].firstChild == Node::kNone)
    {
        active.Clear();
        v->filterSources.clear();
        v->counts = {};
    }
    while (active.Valid(v->focus) && !active.Attached(v->focus))
        v->focus = active.nodes[v->focus].parent;
    if (!active.Valid(v->focus)) v->focus = active.root;
    if (!active.Attached(v->selected)) v->selected = Node::kNone;
    std::erase_if(v->back, [&](uint32_t i) { return !active.Attached(i); });
    std::erase_if(v->forward, [&](uint32_t i) { return !active.Attached(i); });
    v->hover = Node::kNone;
    v->mouseX = -1;
    v->crumbHits.clear();
    v->crumbHoverIdx = -1;
    FormatViewStatus(v);
    RelayoutView(v);
    InvalidateRect(v->hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------- scanning thread
// The future publishes the whole result after background I/O and classification.
static void StartScan(ViewState* v, const std::wstring& path, bool snapshot = false)
{
    if (!v || v->scanning) return;
    using ss::i18n::T;

    StopLiveWatch(v);
    v->liveStale = false;
    v->path = path;
    LogLine(std::wstring(T(snapshot ? L"log.snap_start" : L"log.scan_start")) + path);
    CancelFilter(v);
    v->tree = std::make_shared<Tree>();
    v->filtered = std::make_shared<Tree>();
    v->filterSources.clear();
    v->usingFiltered = false;
    v->isSnapshot = snapshot;
    v->scanCancelled = false;
    v->scanFailed = false;
    v->scanError.clear();
    v->back.clear();
    v->forward.clear();
    v->scanning = true;
    v->usedMft = false;
    v->status = T(snapshot ? L"view.status.loading" : L"view.status.scanning");
    v->title = std::wstring(T(snapshot ? L"view.title.snapshot" : L"view.title.scanning")) + path;
    v->focus = 0;
    v->selected = Node::kNone;
    v->hover = Node::kNone;
    v->crumbHoverIdx = -1;
    v->stateActionHover = false;
    v->stateActionPressed = false;
    v->scanStartMs = AnimationTimeMs();
    v->lastStatsUpdateMs = 0.0;
    v->rcProgressBar = {};
    v->rcScanStats = {};
    v->boxes.clear();
    v->scanStats = snapshot ? L"" : T(L"view.scan.preparing");
    v->mftPercent = -1;
    if (v->hwnd)
    {
        CancelViewAnimation(v);
        RECT rc{};
        GetClientRect(v->hwnd, &rc);
        SyncCanvas(v, rc);
        InvalidateRect(v->hwnd, nullptr, FALSE);
    }

    ScanOptions opt;
    opt.mode = g_cfg.useMftScanner ? ScanOptions::Auto : ScanOptions::Fast;
    opt.scanAds = g_cfg.scanAds;

    v->scanJob = std::make_unique<ScanJob>();
    ScanJob* job = v->scanJob.get();
    job->classesRevision = g_classesRevision;
    job->path = path;
    job->opt = opt;
    job->snapshot = snapshot;
    job->classes = g_cfg.classes;
    if (!snapshot)
    {
        v->watch = ss::ui::DirectoryWatch::Start(path);
        v->liveStale = !v->watch;
    }
    job->thread = CreateThread(nullptr, 0, ScanJob::WorkerProc, job, 0, nullptr);
    if (!job->thread)
    {
        StopLiveWatch(v);
        v->scanJob.reset();
        v->scanning = false;
        v->scanFailed = true;
        v->title = v->path;
        v->status = T(snapshot ? L"view.load_failed_title" : L"view.status.scan_failed");
        LogLine(v->status + L" · " + v->path + L" · " + T(L"log.scan_worker_failed"), LogLevel::Error);
    }
    if (v->scanning) SetTimer(v->hwnd, 1, 16, nullptr);
    RefreshMain();
}

static std::wstring DescribeScanIssue(const ScanDiagnostic& diagnostic)
{
    using ss::i18n::T;
    const wchar_t* key = nullptr;
    switch (diagnostic.issue)
    {
        case ScanIssue::None: return {};
        case ScanIssue::EmptyTarget: key = L"scan.issue.empty"; break;
        case ScanIssue::NonNtfs: key = L"scan.issue.non_ntfs"; break;
        case ScanIssue::LocalVolumeRequired: key = L"scan.issue.local_volume"; break;
        case ScanIssue::OpenVolume: key = L"scan.issue.open_volume"; break;
        case ScanIssue::VolumeData: key = L"scan.issue.volume_data"; break;
        case ScanIssue::RecordLayout: key = L"scan.issue.record_layout"; break;
        case ScanIssue::MftRuns: key = L"scan.issue.mft_runs"; break;
        case ScanIssue::MftCoverage: key = L"scan.issue.mft_coverage"; break;
        case ScanIssue::MftRead: key = L"scan.issue.mft_read"; break;
        case ScanIssue::MftRecord: key = L"scan.issue.mft_record"; break;
        case ScanIssue::MftAttributeList: key = L"scan.issue.mft_attrlist"; break;
        case ScanIssue::MftExtension: key = L"scan.issue.mft_extension"; break;
        case ScanIssue::MftRoot: key = L"scan.issue.mft_root"; break;
        case ScanIssue::MftScope: key = L"scan.issue.mft_scope"; break;
        case ScanIssue::MftTotals: key = L"scan.issue.mft_totals"; break;
        case ScanIssue::DirectoryOpen: key = L"scan.issue.dir_open"; break;
        case ScanIssue::DirectoryRead: key = L"scan.issue.dir_read"; break;
    }
    std::wstring reason = T(key);
    if (diagnostic.record >= 0)
        reason += L" · " + std::wstring(T(L"log.mft_record")) + std::to_wstring(diagnostic.record);
    if (diagnostic.error != ERROR_SUCCESS)
    {
        reason += L" (Win32 " + std::to_wstring(diagnostic.error) + L")";
        wchar_t systemMessage[512]{};
        if (FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS |
                           FORMAT_MESSAGE_MAX_WIDTH_MASK, nullptr, diagnostic.error, 0,
                           systemMessage, _countof(systemMessage), nullptr))
            reason += L" " + Trim(systemMessage);
    }
    return reason;
}

static void FinishScan(ViewState* v)
{
    if (!v || !v->scanJob || !v->scanJob->Ready()) return;
    using ss::i18n::T;
    v->scanning = false;
    if (v->hwnd) KillTimer(v->hwnd, 1);

    auto job = std::move(v->scanJob);
    job->Join();
    bool ok = job->succeeded;
    const bool cancelled = job->progress.CancellationRequested();
    if (!cancelled && !v->isSnapshot)
    {
        const auto& issue = job->progress.mftIssue;
        if (issue.issue != ScanIssue::None)
        {
            const bool expected = issue.issue == ScanIssue::NonNtfs || issue.issue == ScanIssue::LocalVolumeRequired ||
                (issue.issue == ScanIssue::OpenVolume && !g_isElevated &&
                 (issue.error == ERROR_ACCESS_DENIED || issue.error == ERROR_PRIVILEGE_NOT_HELD));
            LogLine(std::wstring(T(L"log.mft_fallback")) + DescribeScanIssue(issue) + L" · " + job->path,
                    expected ? LogLevel::Info : LogLevel::Warning);
        }
        if (job->progress.incompleteDirectories)
        {
            LogLine(std::wstring(T(L"log.dir_partial")) + FmtCount(job->progress.incompleteDirectories) +
                    L" · " + DescribeScanIssue({ScanIssue::DirectoryRead, job->progress.firstDirectoryError}) +
                    L" · " + T(L"log.dir_first") + job->progress.firstIncompleteDirectory + L" · " + job->path,
                    LogLevel::Warning);
        }
    }

    if (ok && !cancelled && job->tree.Valid(job->tree.root))
    {
        v->tree = std::make_shared<Tree>(std::move(job->tree));
        v->usedMft = job->usedMft;
        if (job->classesRevision != g_classesRevision) v->tree->ApplyGroups(g_cfg.classes);
        v->focus = v->tree->root;
        v->title = v->tree->Path(v->tree->root);
        UpdateViewStatus(v);
        if (v->isSnapshot) LogLine(std::wstring(T(L"log.snap_loaded")) + v->path);
        else LogLine(std::wstring(T(L"log.scan_done")) + v->title + L"  (" + v->status + L")");
        if (!v->filterText.empty())
        {
            ApplyFilter(v);
            return;
        }
    }
    else
    {
        StopLiveWatch(v);
        v->scanCancelled = cancelled;
        v->scanFailed = !cancelled;
        if (!cancelled)
            v->scanError = v->isSnapshot ? job->error : DescribeScanIssue(job->progress.directoryIssue);
        v->title = v->path;
        v->status = T(cancelled ? L"view.status.scan_cancelled"
            : v->isSnapshot ? L"view.load_failed_title" : L"view.status.scan_failed");
        LogLine(v->status + (v->scanError.empty() ? L"" : L" · " + v->scanError) + L" · " + v->path,
                cancelled ? LogLevel::Info : LogLevel::Error);
    }
    RelayoutView(v);
    if (v->hwnd) InvalidateRect(v->hwnd, nullptr, FALSE);
    RefreshMain();
}

static void RetireScanJob(ViewState* v)
{
    CancelFilter(v);
    if (!v->scanJob) return;
    v->scanJob->progress.RequestCancel();
    g_closedJobs.push_back(std::move(v->scanJob));
    v->scanning = false;
}

static void DrawCanvasGdi(HDC dc, ViewState* v, const RECT& area, const Tree& tree,
                          const ss::ui::TreemapStyle& style, const ss::ui::TreemapOverlay& overlay)
{
    int width = area.right;
    int height = area.bottom - area.top;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bitmap = mem ? CreateCompatibleBitmap(dc, width, height) : nullptr;
    HGDIOBJ previous = bitmap ? SelectObject(mem, bitmap) : nullptr;
    HDC target = previous ? mem : dc;
    POINT origin{};
    SetViewportOrgEx(target, 0, -area.top, &origin);
    ss::ui::DrawTreemapFrame(target, v->hwnd, area, tree, v->boxes, style, overlay);
    SetViewportOrgEx(target, origin.x, origin.y, nullptr);
    if (previous) {
        BitBlt(dc, 0, 0, width, height, mem, 0, 0, SRCCOPY);
        SelectObject(mem, previous);
    }
    if (bitmap) DeleteObject(bitmap);
    if (mem) DeleteDC(mem);
}

static LRESULT CALLBACK CanvasProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    auto* v = reinterpret_cast<ViewState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg)
    {
        case WM_NCCREATE:
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (wp == 1) {
                if (v && v->canvasTimer) InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            bool nextFrame = false;
            auto present = ss::ui::TreemapPresent::Occluded;
            if (v && !v->scanning && rc.right > 0 && rc.bottom > 0 &&
                IsWindowVisible(hwnd) && !IsIconic(GetAncestor(hwnd, GA_ROOT))) {
                const bool wasAnimating = ss::ui::TreemapAnimCurrentBoxes(v->hwnd) != nullptr;
                nextFrame = ss::ui::TreemapAnimTick(v->hwnd, AnimationTimeMs());
                if (wasAnimating && !nextFrame && v->mouseX >= 0)
                    v->hover = HitTest(v, v->mouseX, v->mouseY);
                int top = ViewCanvasTop(v);
                RECT area{ 0, top, rc.right, top + rc.bottom };
                const Tree& tree = ActiveTree(v);
                auto style = ViewTreemapStyle();
                auto overlay = ViewTreemapOverlay(v);
                present = g_treemapDirect2D
                    ? v->renderer.Draw(hwnd, dc, v->hwnd, area, tree, v->boxes, style, overlay)
                    : ss::ui::TreemapPresent::Fallback;
                if (present == ss::ui::TreemapPresent::Fallback)
                    DrawCanvasGdi(dc, v, area, tree, style, overlay);
            }
            EndPaint(hwnd, &ps);
            bool vsynced = present == ss::ui::TreemapPresent::Presented;
            if (v) SetCanvasTimer(v, nextFrame && !vsynced);
            // EndDraw presents at the display refresh. Keep one paint pending during zoom.
            if (nextFrame && vsynced) InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_DESTROY:
            if (v) {
                SetCanvasTimer(v, false);
                v->renderer.Reset();
                v->canvas = nullptr;
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- filter edit subclass
static LRESULT CALLBACK FilterEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                               UINT_PTR, DWORD_PTR refData)
{
    auto* v = reinterpret_cast<ViewState*>(refData);
    switch (msg)
    {
        case WM_KEYDOWN:
            if (wp == VK_F1) { DoCommand(CMD_HELP_FILTER); return 0; }
            if (wp == VK_F6 && g_settingsButton) { SetFocus(g_settingsButton); return 0; }
            if (wp == VK_RETURN && v)
            {
                ApplyFilter(v);
                return 0;
            }
            if (wp == VK_ESCAPE && v)
            {
                if (v->filterText.empty() && GetWindowTextLengthW(hwnd) == 0)
                {
                    v->filterVisible = false;
                    ShowWindow(hwnd, SW_HIDE);
                    RelayoutView(v);
                    RefreshMain();
                }
                if (v->hwnd) SetFocus(v->hwnd);
                return 0;
            }
            if (wp == 'L' && (GetKeyState(VK_CONTROL) & 0x8000))
            {
                DoCommand(CMD_FILTERBAR);
                return 0;
            }
            break;
        case WM_CHAR:
            if (wp == VK_RETURN || wp == VK_ESCAPE) return 0; // suppress beep
            break;
        case WM_SETFOCUS:
            if (v)
            {
                v->filterFocused = true;
                if (v->hwnd) InvalidateRect(v->hwnd, nullptr, FALSE);
            }
            break;
        case WM_KILLFOCUS:
            if (v)
            {
                v->filterFocused = false;
                if (v->hwnd) InvalidateRect(v->hwnd, nullptr, FALSE);
            }
            break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- view window proc
static LRESULT CALLBACK ViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    ViewState* v = (ViewState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg)
    {
        case WM_CREATE:
        {
            CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
            if (!cs || !cs->lpCreateParams) return -1;
            v = (ViewState*)cs->lpCreateParams;
            v->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)v);
            v->editFilter = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                            S(64), S(10), 100, S(18), hwnd, (HMENU)1,
                                            GetModuleHandleW(nullptr), nullptr);
            SendMessageW(v->editFilter, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
            SendMessageW(v->editFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"*.iso;>1gb;>2weeks;:red");
            SetWindowSubclass(v->editFilter, FilterEditSubclassProc, 1, reinterpret_cast<DWORD_PTR>(v));
            ShowWindow(v->editFilter, SW_HIDE);
            v->canvas = CreateWindowExW(0, kCanvasClass, L"", WS_CHILD, 0, 0, 0, 0,
                                        hwnd, nullptr, cs->hInstance, v);
            return 0;
        }
        case WM_SIZE:
        {
            if (v)
            {
                RelayoutView(v);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (v)
            {
                if (rc.right != v->lastW || rc.bottom != v->lastH) RelayoutView(v);
                DrawView(v, dc, rc, ps.rcPaint);
            }
            EndPaint(hwnd, &ps);
            if (v && v->canvas && ViewHasTreemapContent(v)) InvalidateRect(v->canvas, nullptr, FALSE);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_SHOWWINDOW:
            if (!wp && v && v->canvas) {
                CancelViewAnimation(v);
                v->renderer.Reset();
            }
            break;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            return SendMessageW(GetParent(hwnd), msg, wp, lp);

        case WM_XBUTTONUP:
            return SendMessageW(GetParent(hwnd), msg, wp, lp);

        case WM_CTLCOLOREDIT:
        {
            HDC dc = (HDC)wp;
            COLORREF bg = g_pal.inputBg;
            SetTextColor(dc, g_pal.text);
            SetBkColor(dc, bg);
            return (LRESULT)GetEditBrush(bg);
        }

        case WM_SETCURSOR:
            if (v && LOWORD(lp) == HTCLIENT)
            {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                bool hand = false;
                if (v->filterVisible && (PtInRect(&v->rcFilterApply, pt) || PtInRect(&v->rcFilterClear, pt)))
                    hand = true;
                else if (v->rcFilterPillClear.right > v->rcFilterPillClear.left && PtInRect(&v->rcFilterPillClear, pt))
                    hand = true;
                else if (v->rcStateAction.right > v->rcStateAction.left && PtInRect(&v->rcStateAction, pt))
                    hand = true;
                else
                {
                    for (const auto& c : v->crumbHits)
                        if (c.clickable && PtInRect(&c.rect, pt)) { hand = true; break; }
                }
                if (hand)
                {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;

        case WM_MOUSEMOVE:
        {
            if (!v) return 0;
            if (!v->trackingMouse)
            {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                v->trackingMouse = true;
            }
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            POINT pt{ x, y };

            // Header / filter / breadcrumb / state-button hover tracking
            int nextFilterHover = 0;
            if (v->filterVisible && PtInRect(&v->rcFilterApply, pt)) nextFilterHover = 1;
            else if (v->filterVisible && PtInRect(&v->rcFilterClear, pt)) nextFilterHover = 2;
            else if (v->rcFilterPillClear.right > v->rcFilterPillClear.left && PtInRect(&v->rcFilterPillClear, pt)) nextFilterHover = 3;

            int nextCrumbHover = -1;
            for (size_t i = 0; i < v->crumbHits.size(); ++i)
                if (v->crumbHits[i].clickable && PtInRect(&v->crumbHits[i].rect, pt)) { nextCrumbHover = (int)i; break; }

            bool nextActionHover = (v->rcStateAction.right > v->rcStateAction.left) && (PtInRect(&v->rcStateAction, pt) != 0);

            if (nextFilterHover != v->filterHoverBtn || nextCrumbHover != v->crumbHoverIdx || nextActionHover != v->stateActionHover)
            {
                v->filterHoverBtn = nextFilterHover;
                v->crumbHoverIdx = nextCrumbHover;
                v->stateActionHover = nextActionHover;
                InvalidateRect(hwnd, nullptr, FALSE);
            }

            if (!ViewHasTreemapContent(v)) return 0;
            int canvasTop = ViewCanvasTop(v);
            if (y < canvasTop)
            {
                if (v->hover != Node::kNone || v->mouseX != -1)
                {
                    v->hover = Node::kNone;
                    v->mouseX = -1;
                    InvalidateRect(v->canvas ? v->canvas : hwnd, nullptr, FALSE);
                }
                return 0;
            }
            bool moved = (x != v->mouseX || y != v->mouseY);
            v->mouseX = x; v->mouseY = y;
            uint32_t hit = HitTest(v, x, y);
            if (hit != v->hover || (moved && hit != Node::kNone)) {
                v->hover = hit;
                InvalidateRect(v->canvas ? v->canvas : hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (v)
            {
                v->trackingMouse = false;
                bool headerDirty = (v->filterHoverBtn != 0 || v->crumbHoverIdx != -1 || v->stateActionHover);
                v->filterHoverBtn = 0;
                v->crumbHoverIdx = -1;
                v->stateActionHover = false;
                if (headerDirty) InvalidateRect(hwnd, nullptr, FALSE);
                if (v->hover != Node::kNone || v->mouseX != -1)
                {
                    v->hover = Node::kNone;
                    v->mouseX = -1;
                    InvalidateRect(v->canvas ? v->canvas : hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case WM_LBUTTONDOWN:
        {
            if (!v) return 0;
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            POINT pt{ x, y };

            // Click inside filter edit border focuses the edit control
            if (v->filterVisible && PtInRect(&v->rcFilterEditBox, pt) && v->editFilter)
            {
                SetFocus(v->editFilter);
                return 0;
            }
            SetFocus(hwnd);

            if (v->filterVisible && PtInRect(&v->rcFilterApply, pt))
            {
                v->filterPressBtn = 1;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (v->filterVisible && PtInRect(&v->rcFilterClear, pt))
            {
                v->filterPressBtn = 2;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (v->rcFilterPillClear.right > v->rcFilterPillClear.left && PtInRect(&v->rcFilterPillClear, pt))
            {
                v->filterPressBtn = 3;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (v->rcStateAction.right > v->rcStateAction.left && PtInRect(&v->rcStateAction, pt))
            {
                v->stateActionPressed = true;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            // Clickable breadcrumb ancestor
            for (const auto& c : v->crumbHits)
            {
                if (c.clickable && PtInRect(&c.rect, pt))
                {
                    Tree& t = ActiveTree(v);
                    if (t.Valid(c.node) && c.node != v->focus)
                    {
                        v->back.push_back(v->focus);
                        v->forward.clear();
                        NavigateFocus(v, c.node);
                        RefreshMain();
                    }
                    return 0;
                }
            }

            int canvasTop = ViewCanvasTop(v);
            if (!ViewHasTreemapContent(v) || y < canvasTop) return 0;
            uint32_t nextSel = HitTest(v, x, y);
            if (nextSel != v->selected)
            {
                v->selected = nextSel;
                InvalidateRect(v->canvas ? v->canvas : hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP:
        {
            if (!v) return 0;
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (v->filterPressBtn != 0)
            {
                int pressed = v->filterPressBtn;
                v->filterPressBtn = 0;
                if (GetCapture() == hwnd) ReleaseCapture();
                if (pressed == 1 && PtInRect(&v->rcFilterApply, pt))
                    ApplyFilter(v);
                else if (pressed == 2 && PtInRect(&v->rcFilterClear, pt))
                    ClearFilter(v);
                else if (pressed == 3 && PtInRect(&v->rcFilterPillClear, pt))
                    ClearFilter(v);
                else
                    InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (v->stateActionPressed)
            {
                v->stateActionPressed = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                if (PtInRect(&v->rcStateAction, pt))
                {
                    if (v->scanning) DoCommand(CMD_STOP);
                    else if (v->scanCancelled || v->scanFailed) StartScan(v, v->path);
                    else if (v->usingFiltered) ClearFilter(v);
                }
                else
                {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (v && (v->filterPressBtn != 0 || v->stateActionPressed))
            {
                v->filterPressBtn = 0;
                v->stateActionPressed = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDBLCLK:
        {
            if (!v || !ViewHasTreemapContent(v)) return 0;
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (y < ViewCanvasTop(v)) return 0;
            uint32_t hit = HitTest(v, x, y);
            Tree& t = ActiveTree(v);
            if (!t.Valid(hit)) return 0;
            if (t.nodes[hit].IsFolder())
            {
                v->back.push_back(v->focus);
                v->forward.clear();
                NavigateFocus(v, hit);
                RefreshMain();
            }
            else if (!v->isSnapshot && t.nodes[hit].IsFile())
            {
                v->hover = Node::kNone;
                v->mouseX = -1;
                HWND canvas = v->canvas ? v->canvas : hwnd;
                InvalidateRect(canvas, nullptr, FALSE);
                UpdateWindow(canvas);
                OpenScannedFile(g_main, t.Path(hit));
            }
            return 0;
        }
        case WM_RBUTTONUP:
        {
            if (!v || v->scanning) return 0;
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            Tree& t = ActiveTree(v);
            if (pt.y < ViewCanvasTop(v))
            {
                if (v->isSnapshot) return 0;
                for (const auto& segment : v->crumbHits)
                {
                    if (!PtInRect(&segment.rect, pt) || !t.Valid(segment.node) ||
                        !t.nodes[segment.node].IsFolder()) continue;
                    POINT screen = pt;
                    ClientToScreen(hwnd, &screen);
                    ShowShellContextMenu(g_main, t.Path(segment.node), screen);
                    break;
                }
                return 0;
            }
            if (!ViewHasTreemapContent(v)) return 0;
            uint32_t hit = HitTest(v, pt.x, pt.y);
            if (!t.Valid(hit) || t.nodes[hit].IsVirtual()) return 0;
            v->selected = hit;
            v->hover = Node::kNone;      // the tooltip must disappear under the menu
            v->mouseX = -1;
            InvalidateRect(v->canvas ? v->canvas : hwnd, nullptr, FALSE);
            UpdateWindow(v->canvas ? v->canvas : hwnd);

            std::wstring nodePath = t.Path(hit);
            POINT screen = pt;
            ClientToScreen(hwnd, &screen);
            ShowShellContextMenu(g_main, nodePath, screen);
            return 0;
        }
        case WM_TIMER:
            if (v && wp == 1 && v->scanJob)
            {
                if (v->scanJob->Ready())
                {
                    FinishScan(v);
                }
                else
                {
                    if (v->rcProgressBar.right > v->rcProgressBar.left)
                        InvalidateRect(hwnd, &v->rcProgressBar, FALSE);
                    else
                        InvalidateRect(hwnd, nullptr, FALSE);

                    double now = AnimationTimeMs();
                    auto& progress = v->scanJob->progress;
                    bool cancelling = progress.CancellationRequested();
                    if (v->lastStatsUpdateMs == 0.0 || now - v->lastStatsUpdateMs >= 80.0)
                    {
                        v->lastStatsUpdateMs = now;
                        using ss::i18n::T;
                        using Stage = ScanProgress::Stage;
                        std::wstring stats;
                        int percent = -1;
                        const Stage stage = progress.GetStage();
                        if (!cancelling)
                        {
                            switch (stage)
                            {
                                case Stage::Preparing:
                                    if (!v->isSnapshot) stats = T(L"view.scan.preparing");
                                    break;
                                case Stage::ReadingMft:
                                {
                                    const auto done = InterlockedCompareExchange64(&progress.mftBytesDone, 0, 0);
                                    const auto total = InterlockedCompareExchange64(&progress.mftBytesTotal, 0, 0);
                                    stats = T(L"view.scan.mft");
                                    if (done > 0 && total > 0)
                                    {
                                        percent = std::min(100, (int)(100.0 * done / total));
                                        stats += L" · " + std::to_wstring(percent) + L"%";
                                    }
                                    break;
                                }
                                case Stage::BuildingTree:
                                    stats = T(L"view.scan.building");
                                    break;
                                case Stage::Enumerating:
                                {
                                    const auto files = InterlockedCompareExchange64(&progress.files, 0, 0);
                                    const auto dirs = InterlockedCompareExchange64(&progress.dirs, 0, 0);
                                    const auto bytes = InterlockedCompareExchange64(&progress.bytes, 0, 0);
                                    stats = files == 0 && dirs == 0 ? T(L"view.scan.enumerating") :
                                            FormatViewCounts(files, dirs) + L" · " + FmtSize(bytes);
                                    break;
                                }
                                case Stage::PreparingResults:
                                    stats = T(L"view.scan.results");
                                    break;
                            }
                        }
                        v->mftPercent = percent;
                        const std::wstring nextStatus = cancelling ? T(L"log.scan_stop_req") :
                                                        !stats.empty() ? stats : T(L"view.status.loading");
                        if (stats != v->scanStats)
                        {
                            v->scanStats = std::move(stats);
                            InvalidateRect(hwnd, &v->rcScanStats, FALSE);
                        }
                        if (nextStatus != v->status)
                        {
                            v->status = nextStatus;
                            if (g_main) InvalidateRect(g_main, &g_rcStatus, FALSE);
                        }
                    }
                }
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, 1);
            if (v) {
                StopLiveWatch(v);
                if (v->editFilter) RemoveWindowSubclass(v->editFilter, FilterEditSubclassProc, 1);
                CancelViewAnimation(v);
                v->hwnd = nullptr;
            }
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- start page
struct DriveRow
{
    std::wstring root, label, fs, freeTotal;
    int64_t totalBytes = 0;
    int64_t freeBytes = 0;
    int64_t usedBytes = 0;
    bool ready = false;
    RECT rect{};
};

static std::vector<DriveRow> g_driveRows;
static int g_startHover = -1;
static int g_startSelected = 0;
static int g_startScrollY = 0;
static int g_startContentH = 0;

static std::vector<DriveRow> ReadDriveRows(const std::vector<DriveRow>& previous, DWORD refreshMask)
{
    const DWORD mask = GetLogicalDrives();
    if (!mask) return previous;
    std::vector<DriveRow> rows;
    for (int i = 0; i < 26; ++i)
    {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        if (!(refreshMask & (1u << i)))
        {
            const auto cached = std::find_if(previous.begin(), previous.end(),
                [&](const DriveRow& row) { return row.root == root; });
            if (cached != previous.end())
            {
                rows.push_back(*cached);
                continue;
            }
        }
        UINT type = GetDriveTypeW(root);
        if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN) continue;
        wchar_t label[MAX_PATH] = {}, fs[MAX_PATH] = {};
        GetVolumeInformationW(root, label, MAX_PATH, nullptr, nullptr, nullptr, fs, MAX_PATH);
        ULARGE_INTEGER avail{}, total{}, freeAll{};
        BOOL gotSpace = GetDiskFreeSpaceExW(root, &avail, &total, &freeAll);
        DriveRow r;
        r.root = root;
        r.label = label;
        r.fs = fs;
        if (gotSpace && total.QuadPart > 0)
        {
            r.ready = true;
            r.totalBytes = (int64_t)total.QuadPart;
            r.freeBytes = (int64_t)freeAll.QuadPart;
            r.usedBytes = std::max<int64_t>(0, r.totalBytes - r.freeBytes);
            r.freeTotal = FmtSize(r.freeBytes) + L" / " + FmtSize(r.totalBytes);
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

static constexpr UINT_PTR kDriveRefreshTimer = 11;
struct DriveRefresh
{
    DWORD mask;
    std::vector<DriveRow> rows;
    std::atomic<bool> ready{false};

    static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context)
    {
        // The callback retains its own reference if the window closes during I/O.
        std::unique_ptr<std::shared_ptr<DriveRefresh>> ref(static_cast<std::shared_ptr<DriveRefresh>*>(context));
        auto& job = **ref;
        DWORD previousMode = 0;
        const BOOL modeChanged = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previousMode);
        job.rows = ReadDriveRows(job.rows, job.mask);
        if (modeChanged) SetThreadErrorMode(previousMode, nullptr);
        job.ready.store(true, std::memory_order_release);
    }
};

static std::shared_ptr<DriveRefresh> g_driveRefresh;
static DWORD g_pendingDriveMask = 0;

static void QueueDriveRefresh(HWND hwnd, DWORD mask, UINT delay)
{
    g_pendingDriveMask |= mask;
    SetTimer(hwnd, kDriveRefreshTimer, delay, nullptr);
}

static void UpdateDriveRows(HWND hwnd)
{
    if (g_driveRefresh)
    {
        if (!g_driveRefresh->ready.load(std::memory_order_acquire)) return;
        const wchar_t selected = g_startSelected >= 0 && g_startSelected < (int)g_driveRows.size()
            ? g_driveRows[g_startSelected].root.front() : 0;
        g_driveRows = std::move(g_driveRefresh->rows);
        g_driveRefresh.reset();
        const auto row = std::find_if(g_driveRows.begin(), g_driveRows.end(),
            [selected](const DriveRow& r) { return r.root.front() == selected; });
        g_startSelected = row != g_driveRows.end() ? (int)(row - g_driveRows.begin())
                        : g_driveRows.empty() ? -1 : 0;
        g_startHover = -1;
        if (g_start)
        {
            if (GetCapture() == g_start) ReleaseCapture();
            InvalidateRect(g_start, nullptr, FALSE);
            UpdateWindow(g_start);
        }
    }

    if (g_pendingDriveMask)
    {
        auto job = std::make_shared<DriveRefresh>();
        job->mask = std::exchange(g_pendingDriveMask, 0);
        job->rows = g_driveRows;
        auto* ref = new std::shared_ptr<DriveRefresh>(job);
        if (TrySubmitThreadpoolCallback(DriveRefresh::Run, ref, nullptr))
        {
            g_driveRefresh = std::move(job);
            SetTimer(hwnd, kDriveRefreshTimer, 80, nullptr);
            return;
        }
        delete ref;
    }
    KillTimer(hwnd, kDriveRefreshTimer);
}

static RECT g_browseRect = { 0, 0, 0, 0 };
static RECT g_openSnapRect = { 0, 0, 0, 0 };
static bool g_browseHover = false;
static bool g_openSnapHover = false;
static RECT g_adminRestartRect = { 0, 0, 0, 0 };
static RECT g_adminAlwaysRect  = { 0, 0, 0, 0 };
static RECT g_adminDismissRect = { 0, 0, 0, 0 };
static bool g_adminRestartHover = false;
static bool g_adminAlwaysHover  = false;
static bool g_adminDismissHover = false;
static int g_startPressBtn = 0; // 1=browse, 2=openSnap, 3=adminRestart, 4=adminDismiss, 5=adminAlways

static void ResetStartAdminHintState()
{
    g_adminRestartHover = false;
    g_adminAlwaysHover = false;
    g_adminDismissHover = false;
    if (g_cfg.hideAdminHint || g_isElevated)
    {
        g_adminRestartRect = { 0, 0, 0, 0 };
        g_adminAlwaysRect = { 0, 0, 0, 0 };
        g_adminDismissRect = { 0, 0, 0, 0 };
    }
    else if (g_cfg.alwaysRunAsAdmin)
    {
        g_adminAlwaysRect = { 0, 0, 0, 0 };
    }
}

static void RestartAsAdmin(bool enableAlwaysAdmin = false)
{
    bool prevAlways = g_cfg.alwaysRunAsAdmin;
    if (enableAlwaysAdmin && !prevAlways)
    {
        g_cfg.alwaysRunAsAdmin = true;
        const auto result = SaveGuiConfig();
        if (result != ConfigSave::Saved)
        {
            g_cfg.alwaysRunAsAdmin = false;
            const std::wstring message = std::wstring(ss::i18n::T(ConfigSaveKey(result))) + g_cfg.path;
            LogLine(message);
            ShowStatusNotice(message);
            return;
        }
    }
    DWORD err = ERROR_SUCCESS;
    if (RelaunchElevated(g_main, &err))
    {
        if (g_main) PostMessageW(g_main, WM_CLOSE, 0, 0);
        return;
    }
    if (enableAlwaysAdmin && !prevAlways)
    {
        g_cfg.alwaysRunAsAdmin = false;
        SaveGuiConfig();
    }
    g_adminRestartHover = false;
    g_adminAlwaysHover = false;
    if (g_start) InvalidateRect(g_start, nullptr, FALSE);
    if (err == ERROR_CANCELLED)
    {
        LogLine(ss::i18n::T(L"log.runas_cancelled"));
        ShowStatusNotice(ss::i18n::T(L"log.runas_cancelled"));
    }
    else
    {
        std::wstring m = std::wstring(ss::i18n::T(L"log.runas_failed")) + std::to_wstring(err) + L")";
        LogLine(m);
        ShowStatusNotice(m);
    }
}

static void BrowseOpenSnapshot(HWND owner)
{
    using ss::i18n::T;
    std::vector<wchar_t> fileBuf(4096, L'\0');
    std::wstring filter = MakeFileFilter({
        { T(L"dlg.snap_open_filter"), L"*.ssx;*.sns;*.du" },
        { T(L"dlg.snap_filter_ssx"),  L"*.ssx" },
        { T(L"dlg.snap_filter_sns"),  L"*.sns" },
        { T(L"dlg.snap_filter_du"),   L"*.du" },
        { T(L"dlg.export_filter_all"), L"*.*" },
    });
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrTitle = T(L"dlg.snap_open_title");
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = (DWORD)fileBuf.size();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn))
    {
        OpenSnapshotView(fileBuf.data());
    }
}

static void StartBrowseForFolder(HWND owner)
{
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dlg))) || !dlg)
        return;
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts)))
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(ss::i18n::T(L"start.browse_title"));
    if (SUCCEEDED(dlg->Show(owner)))
    {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item)
        {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path)
            {
                OpenScanView(path, L"");
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
}

static void DrawStart(HDC target, const RECT& rc)
{
    using ss::i18n::T;
    if (rc.right <= 0 || rc.bottom <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, rc.right, rc.bottom);
    if (!dc || !bmp)
    {
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        return;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);

    int rowH = S(34);
    int totalH = S(82) + S(26) + (int)g_driveRows.size() * (rowH + 1) + S(14) + S(28) + S(20);
    const bool drawAdmin = !g_isElevated && !g_cfg.hideAdminHint && rc.right > S(272);
    int adminTextH = 0;
    if (drawAdmin)
    {
        // Allow for the scrollbar and dismiss button when measuring the body.
        RECT measure{ 0, 0, rc.right - S(113), 0 };
        HGDIOBJ oldFont = SelectObject(dc, g_fontUI);
        adminTextH = DrawTextW(dc, T(L"start.admin_desc"), -1, &measure,
                              DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, oldFont);
        totalH += S(16) + S(58) + adminTextH;
    }
    g_startContentH = totalH;
    int maxScroll = std::max(0, g_startContentH - (int)rc.bottom);
    g_startScrollY = std::clamp(g_startScrollY, 0, maxScroll);
    bool hasScroll = maxScroll > 0;
    int sbReserve = hasScroll ? S(12) : 0;
    int rightEdge = std::max(S(20), (int)rc.right - S(20) - sbReserve);

    Fill(dc, rc, g_pal.bg);
    TextAt(dc, T(L"start.title"),
           RECT{ S(20), S(16) - g_startScrollY, rightEdge, S(42) - g_startScrollY },
           g_pal.text, g_fontTitle);
    TextAt(dc, T(L"start.hint"),
           RECT{ S(20), S(44) - g_startScrollY, rightEdge, S(64) - g_startScrollY },
           g_pal.textDim, g_fontBody);

    int listTop = S(76) - g_startScrollY;
    RECT hdr{ S(20), listTop, rightEdge, listTop + S(26) };
    Fill(dc, hdr, g_pal.panelAlt);
    Frame(dc, RECT{ hdr.left, hdr.bottom - 1, hdr.right, hdr.bottom }, g_pal.border);

    int tableW = rightEdge - S(20);
    bool showUsageCol = tableW >= S(560);
    int c1L = S(28),  c1R = std::min(S(102), rightEdge);
    int c2L = S(108), c2R = std::min(S(268), rightEdge);
    int c3L = S(276), c3R = std::min(S(356), rightEdge);
    int c4L = S(366), c4R = showUsageCol ? std::min(S(680), rightEdge - S(196)) : c3R;
    int c5L = showUsageCol ? (c4R + S(16)) : (c3R + S(12));
    int c5R = std::max(c5L, rightEdge - S(10));

    if (c1L < c1R) TextAt(dc, T(L"start.col.drive"), RECT{ c1L, hdr.top, c1R, hdr.bottom }, g_pal.textDim, g_fontSmall);
    if (c2L < c2R) TextAt(dc, T(L"start.col.label"), RECT{ c2L, hdr.top, c2R, hdr.bottom }, g_pal.textDim, g_fontSmall);
    if (c3L < c3R) TextAt(dc, T(L"start.col.fs"),    RECT{ c3L, hdr.top, c3R, hdr.bottom }, g_pal.textDim, g_fontSmall);
    if (showUsageCol && c4L < c4R) TextAt(dc, T(L"start.col.usage"), RECT{ c4L, hdr.top, c4R, hdr.bottom }, g_pal.textDim, g_fontSmall);
    if (c5L < c5R) TextAt(dc, T(L"start.col.space"), RECT{ c5L, hdr.top, c5R, hdr.bottom }, g_pal.textDim, g_fontSmall,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    int y = hdr.bottom;
    for (size_t i = 0; i < g_driveRows.size(); ++i)
    {
        const DriveRow& dr = g_driveRows[i];
        RECT r{ S(20), y, rightEdge, y + rowH };
        g_driveRows[i].rect = r;
        if (r.bottom > 0 && r.top < rc.bottom)
        {
            bool selected = ((int)i == g_startSelected);
            bool hovered  = ((int)i == g_startHover);
            if (selected)
            {
                Fill(dc, r, g_pal.accentTint);
                Fill(dc, RECT{ r.left, r.top, r.left + S(2), r.bottom }, g_pal.accent);
            }
            else if (hovered)
            {
                Fill(dc, r, g_pal.hoverBg);
            }

            COLORREF mainFg = dr.ready ? g_pal.text : g_pal.textDim;
            if (c1L < c1R) TextAt(dc, dr.root, RECT{ c1L, r.top, c1R, r.bottom }, mainFg, selected ? g_fontUIBold : g_fontUI);
            if (c2L < c2R) TextAt(dc, dr.label, RECT{ c2L, r.top, c2R, r.bottom }, mainFg, g_fontUI);
            if (c3L < c3R) TextAt(dc, dr.fs, RECT{ c3L, r.top, c3R, r.bottom }, g_pal.textDim, g_fontSmall);

            if (showUsageCol && c4L < c4R && dr.ready && dr.totalBytes > 0)
            {
                double pct = std::clamp((double)dr.usedBytes / (double)dr.totalBytes, 0.0, 1.0);
                int pctW = S(36);
                int barR = std::max(c4L + S(24), c4R - pctW - S(6));
                int barH = std::max(4, S(6));
                int barY = r.top + (rowH - barH) / 2;
                RECT track{ c4L, barY, barR, barY + barH };
                Fill(dc, track, g_pal.dark ? RGB(0x32, 0x32, 0x38) : RGB(0xDC, 0xE0, 0xE7));
                int fillW = (int)std::round((barR - c4L) * pct);
                if (fillW > 0)
                {
                    COLORREF barCol = (pct >= 0.92) ? (g_pal.dark ? RGB(0xEF, 0x44, 0x44) : RGB(0xDC, 0x26, 0x26))
                                    : (pct >= 0.80) ? (g_pal.dark ? RGB(0xF5, 0x9E, 0x0B) : RGB(0xD9, 0x77, 0x06))
                                                    : g_pal.accent;
                    Fill(dc, RECT{ c4L, barY, c4L + fillW, barY + barH }, barCol);
                }
                wchar_t pBuf[16]{};
                _snwprintf_s(pBuf, _countof(pBuf), _TRUNCATE, L"%d%%", (int)std::round(pct * 100.0));
                TextAt(dc, pBuf, RECT{ barR + S(6), r.top, c4R, r.bottom }, g_pal.textDim, g_fontSmall,
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }

            if (c5L < c5R)
            {
                std::wstring sp = dr.ready ? dr.freeTotal : std::wstring(T(L"start.drive_unready"));
                TextAt(dc, sp, RECT{ c5L, r.top, c5R, r.bottom }, g_pal.textDim, g_fontUI,
                       DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
            Frame(dc, RECT{ r.left, r.bottom, r.right, r.bottom + 1 }, g_pal.border);
        }
        y = r.bottom + 1;
    }

    // Action buttons under the drive list: Browse Folder... + Open Snapshot...
    const wchar_t* browseLabel = T(L"start.browse");
    const wchar_t* snapLabel   = T(L"start.open_snap");
    int browseW = std::max(S(112), MeasureStrW(dc, g_fontUI, browseLabel) + S(28));
    int snapW   = std::max(S(112), MeasureStrW(dc, g_fontUI, snapLabel) + S(28));
    int btnTop = y + S(14);
    int btnH = S(28);
    g_browseRect   = RECT{ S(20), btnTop, S(20) + browseW, btnTop + btnH };
    g_openSnapRect = RECT{ g_browseRect.right + S(8), btnTop, g_browseRect.right + S(8) + snapW, btnTop + btnH };

    DrawViewButton(dc, g_browseRect, browseLabel, false, g_browseHover, g_startPressBtn == 1);
    DrawViewButton(dc, g_openSnapRect, snapLabel, false, g_openSnapHover, g_startPressBtn == 2);

    // Non-administrator hint card (Start page only, when not elevated and not dismissed)
    g_adminRestartRect = { 0, 0, 0, 0 };
    g_adminAlwaysRect  = { 0, 0, 0, 0 };
    g_adminDismissRect = { 0, 0, 0, 0 };
    if (drawAdmin)
    {
        int cardTop = g_browseRect.bottom + S(16);
        int cardH = S(58) + adminTextH;
        RECT card{ S(20), cardTop, rightEdge, cardTop + cardH };
        if (card.right - card.left > S(220))
        {
            FillFrame(dc, card, g_pal.accentTint, g_pal.accentBorder, true);
            Fill(dc, RECT{ card.left, card.top, card.left + S(3), card.bottom }, g_pal.accent);

            int dismissSize = S(26);
            int dismissY = card.top + S(6);
            g_adminDismissRect = RECT{ card.right - S(10) - dismissSize, dismissY,
                                       card.right - S(10), dismissY + dismissSize };
            if (g_adminDismissHover || g_startPressBtn == 4)
            {
                FillFrame(dc, g_adminDismissRect, g_pal.accentTintHover, g_pal.accentBorder, true);
            }
            COLORREF dismissFg = (g_adminDismissHover || g_startPressBtn == 4)
                ? g_pal.text
                : (g_pal.dark ? RGB(0x9E, 0xC5, 0xF8) : RGB(0x4A, 0x6F, 0xA5));
            {
                int cx = (g_adminDismissRect.left + g_adminDismissRect.right) / 2;
                int cy = (g_adminDismissRect.top + g_adminDismissRect.bottom) / 2;
                int rad = std::max(3, S(4));
                LOGBRUSH lb{ BS_SOLID, dismissFg, 0 };
                HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND, std::max(1, S(1)), &lb, 0, nullptr);
                if (pen)
                {
                    HGDIOBJ oldp = SelectObject(dc, pen);
                    MoveToEx(dc, cx - rad, cy - rad, nullptr);
                    LineTo(dc, cx + rad, cy + rad);
                    MoveToEx(dc, cx + rad, cy - rad, nullptr);
                    LineTo(dc, cx - rad, cy + rad);
                    SelectObject(dc, oldp);
                    DeleteObject(pen);
                }
            }

            int textL = card.left + S(15);
            int textR = std::max(textL, (int)(g_adminDismissRect.left - S(10)));
            int titleTop = card.top + S(7);
            int descTop = card.top + S(28);
            int line2Top = descTop + adminTextH + S(2);
            int line2Bot = card.bottom - S(7);

            const wchar_t* titleTxt = T(L"start.admin_title");
            const wchar_t* descTxt  = T(L"start.admin_desc");
            TextAt(dc, titleTxt, RECT{ textL, titleTop, textR, descTop }, g_pal.text, g_fontUIBold,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            COLORREF descCol = g_pal.dark ? RGB(0xB4, 0xC6, 0xDC) : g_pal.textDim;
            TextAt(dc, descTxt, RECT{ textL, descTop, textR, descTop + adminTextH }, descCol, g_fontUI,
                   DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

            auto drawLink = [&](const wchar_t* txt, RECT& outRect, int xStart, bool hover, bool press)
            {
                int w = MeasureStrW(dc, g_fontUI, txt);
                int r = std::min(textR, xStart + w);
                if (r <= xStart) return;
                outRect = RECT{ xStart, line2Top, r, line2Bot };
                COLORREF col = press
                    ? (g_pal.dark ? RGB(0x52, 0x9E, 0xF5) : RGB(0x09, 0x3D, 0x94))
                    : hover
                    ? (g_pal.dark ? RGB(0xA6, 0xD4, 0xFF) : RGB(0x0D, 0x4F, 0xB8))
                    : (g_pal.dark ? RGB(0x76, 0xB9, 0xFF) : g_pal.accent);
                TextAt(dc, txt, outRect, col, g_fontUI,
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                if (hover || press)
                {
                    int ulY = outRect.bottom - S(2);
                    Fill(dc, RECT{ outRect.left, ulY, outRect.right, ulY + 1 }, col);
                }
            };

            drawLink(T(L"start.admin_restart"), g_adminRestartRect, textL,
                     g_adminRestartHover, g_startPressBtn == 3);
            if (!g_cfg.alwaysRunAsAdmin && g_adminRestartRect.right > g_adminRestartRect.left)
            {
                int alwaysL = g_adminRestartRect.right + S(16);
                if (alwaysL + S(40) < textR)
                {
                    drawLink(T(L"start.admin_always"), g_adminAlwaysRect, alwaysL,
                             g_adminAlwaysHover, g_startPressBtn == 5);
                }
            }
        }
    }

    if (hasScroll)
    {
        int trackTop = S(6);
        int trackBot = std::max(trackTop + 1, (int)rc.bottom - S(6));
        int trackH = trackBot - trackTop;
        int minThumb = std::min(S(24), trackH);
        int thumbH = std::clamp(MulDiv(trackH, (int)rc.bottom, std::max(1, g_startContentH)), minThumb, trackH);
        int thumbTop = trackTop + MulDiv(trackH - thumbH, g_startScrollY, std::max(1, maxScroll));
        RECT track{ rc.right - S(9), trackTop, rc.right - S(3), trackBot };
        RECT thumb{ track.left, thumbTop, track.right, thumbTop + thumbH };
        Fill(dc, track, g_pal.panel);
        Fill(dc, thumb, g_pal.border);
    }

    BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK StartProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
        case WM_CREATE: QueueDriveRefresh(GetParent(hwnd), 0x03FFFFFFu, USER_TIMER_MINIMUM); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            DrawStart(dc, rc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT)
            {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                bool hand = PtInRect(&g_browseRect, pt) || PtInRect(&g_openSnapRect, pt) ||
                            (g_adminRestartRect.right > g_adminRestartRect.left && PtInRect(&g_adminRestartRect, pt)) ||
                            (g_adminAlwaysRect.right > g_adminAlwaysRect.left && PtInRect(&g_adminAlwaysRect, pt)) ||
                            (g_adminDismissRect.right > g_adminDismissRect.left && PtInRect(&g_adminDismissRect, pt));
                if (hand)
                {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        case WM_MOUSEMOVE:
        {
            if (!g_startTrackMouse)
            {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                g_startTrackMouse = true;
            }
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            POINT pt{ x, y };
            auto updateBtnHover = [&](const RECT& r, bool& state)
            {
                bool over = (r.right > r.left && r.bottom > r.top) && (PtInRect(&r, pt) != 0);
                if (over != state)
                {
                    state = over;
                    RECT inv = r;
                    InflateRect(&inv, S(2), S(2));
                    InvalidateRect(hwnd, &inv, FALSE);
                }
            };
            updateBtnHover(g_browseRect, g_browseHover);
            updateBtnHover(g_openSnapRect, g_openSnapHover);
            updateBtnHover(g_adminRestartRect, g_adminRestartHover);
            updateBtnHover(g_adminAlwaysRect, g_adminAlwaysHover);
            updateBtnHover(g_adminDismissRect, g_adminDismissHover);
            int hover = -1;
            for (size_t i = 0; i < g_driveRows.size(); ++i)
                if (PtInRect(&g_driveRows[i].rect, pt)) { hover = (int)i; break; }
            if (hover != g_startHover)
            {
                if (g_startHover >= 0 && g_startHover < (int)g_driveRows.size())
                    InvalidateRect(hwnd, &g_driveRows[g_startHover].rect, FALSE);
                g_startHover = hover;
                if (hover >= 0) InvalidateRect(hwnd, &g_driveRows[hover].rect, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_startTrackMouse = false;
            if (g_startHover != -1 || g_browseHover || g_openSnapHover || g_adminRestartHover || g_adminAlwaysHover || g_adminDismissHover)
            {
                g_startHover = -1;
                g_browseHover = false;
                g_openSnapHover = false;
                g_adminRestartHover = false;
                g_adminAlwaysHover = false;
                g_adminDismissHover = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
        {
            SetFocus(hwnd);
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (PtInRect(&g_browseRect, pt)) { g_startPressBtn = 1; SetCapture(hwnd); InvalidateRect(hwnd, &g_browseRect, FALSE); return 0; }
            if (PtInRect(&g_openSnapRect, pt)) { g_startPressBtn = 2; SetCapture(hwnd); InvalidateRect(hwnd, &g_openSnapRect, FALSE); return 0; }
            if (g_adminRestartRect.right > g_adminRestartRect.left && PtInRect(&g_adminRestartRect, pt)) { g_startPressBtn = 3; SetCapture(hwnd); InvalidateRect(hwnd, &g_adminRestartRect, FALSE); return 0; }
            if (g_adminAlwaysRect.right > g_adminAlwaysRect.left && PtInRect(&g_adminAlwaysRect, pt)) { g_startPressBtn = 5; SetCapture(hwnd); InvalidateRect(hwnd, &g_adminAlwaysRect, FALSE); return 0; }
            if (g_adminDismissRect.right > g_adminDismissRect.left && PtInRect(&g_adminDismissRect, pt)) { g_startPressBtn = 4; SetCapture(hwnd); InvalidateRect(hwnd, &g_adminDismissRect, FALSE); return 0; }
            for (size_t i = 0; i < g_driveRows.size(); ++i)
            {
                if (PtInRect(&g_driveRows[i].rect, pt))
                {
                    if ((int)i != g_startSelected)
                    {
                        g_startSelected = (int)i;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    return 0;
                }
            }
            return 0;
        }
        case WM_LBUTTONUP:
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (g_startPressBtn != 0)
            {
                int pressed = g_startPressBtn;
                g_startPressBtn = 0;
                if (GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
                if (pressed == 1 && PtInRect(&g_browseRect, pt))
                {
                    StartBrowseForFolder(g_main);
                    return 0;
                }
                if (pressed == 2 && PtInRect(&g_openSnapRect, pt))
                {
                    BrowseOpenSnapshot(g_main);
                    return 0;
                }
                if (pressed == 3 && g_adminRestartRect.right > g_adminRestartRect.left && PtInRect(&g_adminRestartRect, pt))
                {
                    RestartAsAdmin(false);
                    return 0;
                }
                if (pressed == 5 && g_adminAlwaysRect.right > g_adminAlwaysRect.left && PtInRect(&g_adminAlwaysRect, pt))
                {
                    RestartAsAdmin(true);
                    return 0;
                }
                if (pressed == 4 && g_adminDismissRect.right > g_adminDismissRect.left && PtInRect(&g_adminDismissRect, pt))
                {
                    g_cfg.hideAdminHint = true;
                    SaveGuiConfig();
                    g_adminRestartHover = false;
                    g_adminAlwaysHover = false;
                    g_adminDismissHover = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (g_startPressBtn != 0)
            {
                g_startPressBtn = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDBLCLK:
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (size_t i = 0; i < g_driveRows.size(); ++i)
            {
                if (PtInRect(&g_driveRows[i].rect, pt))
                {
                    g_startSelected = (int)i;
                    if (g_driveRows[i].ready) OpenScanView(g_driveRows[i].root, L"");
                    return 0;
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
        {
            if (wp == VK_UP && !g_driveRows.empty())
            {
                g_startSelected = (g_startSelected <= 0) ? 0 : (g_startSelected - 1);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_DOWN && !g_driveRows.empty())
            {
                g_startSelected = std::min((int)g_driveRows.size() - 1, g_startSelected + 1);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_RETURN && g_startSelected >= 0 && g_startSelected < (int)g_driveRows.size())
            {
                if (g_driveRows[g_startSelected].ready) OpenScanView(g_driveRows[g_startSelected].root, L"");
                return 0;
            }
            return SendMessageW(GetParent(hwnd), msg, wp, lp);
        }
        case WM_SYSKEYDOWN:
            return SendMessageW(GetParent(hwnd), msg, wp, lp);
        case WM_MOUSEWHEEL:
        {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int maxScroll = std::max(0, g_startContentH - (int)rc.bottom);
            if (maxScroll > 0)
            {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                int prev = g_startScrollY;
                g_startScrollY = std::clamp(g_startScrollY + (delta > 0 ? -S(48) : S(48)), 0, maxScroll);
                if (g_startScrollY != prev) InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_SIZE: InvalidateRect(hwnd, nullptr, FALSE); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- main window chrome
struct ToolDef
{
    int id;
    const wchar_t* textKey;
    const wchar_t* tipKey;
    wchar_t glyph;
    int group;
    bool iconOnly = false;
};

static constexpr ToolDef kTools[] = {
    { CMD_NEW,          L"tb.new",          L"tb.new.tip",          0xE710, 0 },
    { CMD_BACK,         L"tb.back",         L"tb.back.tip",         0xE72B, 1, true },
    { CMD_FWD,          L"tb.fwd",          L"tb.fwd.tip",          0xE72A, 1, true },
    { CMD_UP,           L"tb.up",           L"tb.up.tip",           0xE74A, 1, true },
    { CMD_HOME,         L"tb.home",         L"tb.home.tip",         0xE80F, 1, true },
    { CMD_REFRESH,      L"tb.refresh",      L"tb.refresh.tip",      0xE72C, 2, true },
    { CMD_FILTERBAR,    L"tb.filter",       L"tb.filter.tip",       0xE71C, 3 },
    { CMD_DETAIL_MINUS, L"tb.detail",       L"tb.detail_minus.tip", 0,      3 },
    { CMD_STYLE,        L"tb.style",        L"tb.style.tip",        0xE8FD, 4 },
    { CMD_FREE,         L"tb.free",         L"tb.free.tip",         0xE9D9, 4 },
    { CMD_UNKNOWN,      L"tb.unknown",      L"tb.unknown.tip",      0xE7BA, 4 },
    { CMD_EXPORT,       L"tb.export",       L"tb.export.tip",       0xE74E, 5 },
    { CMD_SNAPSHOT,     L"tb.snapshot",     L"tb.snapshot",         0xE722, 5 },
    { CMD_LOG,          L"tb.log",          L"tb.log.tip",          0xE8A5, 6 },
    { CMD_HELP,         L"tb.help",         L"tb.help.tip",         0xE897, 6 },
};

static constexpr ToolDef kStopTool{ CMD_STOP, L"tb.stop", L"tb.stop.tip", 0xE71A, 2 };

static void HideToolbarTip(HWND owner)
{
    KillTimer(owner, 10);
    g_toolTipId = 0;
    if (g_toolbarTip) ShowWindow(g_toolbarTip, SW_HIDE);
}

static void ArmToolbarTip(HWND owner, int id)
{
    HideToolbarTip(owner);
    if (id && !g_toolbarOverflowOpen)
    {
        g_toolTipId = id;
        SetTimer(owner, 10, 500, nullptr);
    }
}

static void LayoutMain(HWND hwnd)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    int tbH = S(40), tabH = S(30), stH = S(24);
    HideToolbarTip(hwnd);
    g_rcToolbar = { 0, 0, rc.right, tbH };
    if (g_settingsButton)
        SetWindowPos(g_settingsButton, nullptr, rc.right - S(44), S(6), S(36), tbH - S(12),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    g_rcTabs = { 0, tbH, rc.right, tbH + tabH };
    g_rcStatus = { 0, rc.bottom - stH, rc.right, rc.bottom };
    g_rcContent = { 0, tbH + tabH, rc.right, rc.bottom - stH };

    if (g_start)
        SetWindowPos(g_start, nullptr, g_rcContent.left, g_rcContent.top,
                     g_rcContent.right - g_rcContent.left, g_rcContent.bottom - g_rcContent.top,
                     SWP_NOZORDER);
    for (auto& v : g_views)
        if (v->hwnd)
            SetWindowPos(v->hwnd, nullptr, g_rcContent.left, g_rcContent.top,
                         g_rcContent.right - g_rcContent.left, g_rcContent.bottom - g_rcContent.top,
                         SWP_NOZORDER);
}

static bool IsToolEnabled(int id)
{
    ViewState* v = g_showStart ? nullptr : CurrentView();
    bool hasView = (v != nullptr && !v->scanning && !v->scanFailed && !v->scanCancelled && v->tree->Valid(v->tree->root));
    bool hasActiveFocus = false;
    bool hasParent = false;
    bool notAtRoot = false;
    if (v && !v->scanning && !v->scanFailed && !v->scanCancelled)
    {
        Tree& t = ActiveTree(v);
        hasActiveFocus = t.Valid(v->focus);
        hasParent = hasActiveFocus && t.Valid(t.nodes[v->focus].parent);
        notAtRoot = hasActiveFocus && t.Valid(t.root) && v->focus != t.root;
    }
    switch (id)
    {
        case CMD_NEW:
        case CMD_STYLE:
        case CMD_FREE:
        case CMD_UNKNOWN:
        case CMD_MORE:
        case CMD_CONFIG:
        case CMD_LOG:
        case CMD_HELP:         return true;
        case CMD_BACK:         return v != nullptr && !v->scanning && !v->back.empty();
        case CMD_FWD:          return v != nullptr && !v->scanning && !v->forward.empty();
        case CMD_UP:           return hasParent;
        case CMD_HOME:         return notAtRoot;
        case CMD_REFRESH:      return v != nullptr && !v->scanning && !v->isSnapshot;
        case CMD_STOP:         return CanStopScan(v);
        case CMD_FILTERBAR:    return v != nullptr && !v->scanning && v->tree->Valid(v->tree->root);
        case CMD_DETAIL_MINUS: return hasActiveFocus && g_cfg.initialDetailLevel > 1;
        case CMD_DETAIL_PLUS:  return hasActiveFocus && g_cfg.initialDetailLevel < 15;
        case CMD_EXPORT:       return hasView && !v->filterJob && !g_exportJob;
        case CMD_SNAPSHOT:     return hasView;
        default:               return false;
    }
}

static bool IsToolActive(int id)
{
    ViewState* v = g_showStart ? nullptr : CurrentView();
    switch (id)
    {
        case CMD_FILTERBAR: return v != nullptr && (v->filterVisible || (!v->filterText.empty() && v->usingFiltered));
        case CMD_STYLE:     return g_cfg.initialStyle == L"File Classes";
        case CMD_FREE:      return g_cfg.showFreeSpace;
        case CMD_UNKNOWN:   return g_cfg.showUnknownSpace;
        default:            return false;
    }
}

static COLORREF DisabledFg()
{
    return g_pal.textDisabled;
}

static void DrawToolbarButton(HDC dc, RECT r, int id, const wchar_t* label, wchar_t glyph,
                              bool iconOnly, bool enabled, bool hot, bool pressed)
{
    const bool active = enabled && IsToolActive(id);
    const bool stop = id == CMD_STOP;
    if (stop)
        FillFrame(dc, r, pressed ? g_pal.dangerPressed : hot ? g_pal.dangerHover : g_pal.dangerBg,
                  g_pal.dangerBorder, true);
    else if (active || pressed || hot)
        FillFrame(dc, r, pressed ? g_pal.pressedBg : active
                  ? (hot ? g_pal.accentTintHover : g_pal.accentTint) : g_pal.hoverBg,
                  active ? g_pal.accentBorder : g_pal.border, true);

    const COLORREF fg = !enabled ? DisabledFg() : stop ? g_pal.dangerText : g_pal.text;
    const COLORREF iconFg = enabled && !stop && (active || hot) ? g_pal.accent : fg;
    if (glyph)
    {
        RECT icon = r;
        if (!iconOnly)
        {
            icon.left += S(8);
            icon.right = icon.left + S(15);
        }
        TextAt(dc, std::wstring(1, glyph), icon, iconFg, g_fontIcon,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    if (!iconOnly || !glyph)
    {
        if (!iconOnly)
        {
            r.left += glyph ? S(8) + S(15) + S(5) : S(8);
            r.right -= S(8);
        }
        TextAt(dc, label, r, fg, g_fontUI, (iconOnly ? DT_CENTER : DT_LEFT) |
               DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

static void DrawToolbar(HDC dc)
{
    using ss::i18n::T;
    Fill(dc, g_rcToolbar, g_pal.toolbar);
    g_toolHits.clear();
    g_overflowTools.clear();

    constexpr size_t count = _countof(kTools);
    static bool glyphOk[count]{};
    static bool stopGlyphOk = false;
    if (!g_toolGlyphCacheValid)
    {
        for (size_t i = 0; i < count; ++i)
            glyphOk[i] = g_hasIconFont && kTools[i].glyph && HasGlyph(kTools[i].glyph, g_fontIcon);
        stopGlyphOk = g_hasIconFont && HasGlyph(kStopTool.glyph, g_fontIcon);
        g_toolGlyphCacheValid = true;
    }

    const ViewState* view = g_showStart ? nullptr : CurrentView();
    const int top = g_rcToolbar.top + S(6);
    const int bottom = g_rcToolbar.bottom - S(6);
    const int gap = S(4);
    const int separator = S(10);
    const int moreWidth = S(32);
    const int cell = bottom - top;
    const int valueWidth = S(24);
    const int detailWidth = cell * 2 + valueWidth - 2;
    const int detailCaption = MeasureStrW(dc, g_fontUI, T(L"tb.detail")) + S(8);
    const int limit = std::max(S(8), (int)g_rcToolbar.right - S(52));
    struct Item
    {
        const ToolDef* tool = nullptr;
        const wchar_t* label = nullptr;
        wchar_t glyph = 0;
        int fullWidth = 0;
        int compactWidth = 0;
        bool compact = false;
        bool visible = true;
    };
    Item items[count];
    for (size_t i = 0; i < count; ++i)
    {
        auto& item = items[i];
        const bool stop = kTools[i].id == CMD_REFRESH && view && view->scanning;
        item.tool = stop ? &kStopTool : &kTools[i];
        item.label = T(item.tool->textKey);
        item.glyph = (stop ? stopGlyphOk : glyphOk[i]) ? item.tool->glyph : 0;
        const int textWidth = MeasureStrW(dc, g_fontUI, item.label);
        if (item.tool->id == CMD_DETAIL_MINUS)
        {
            item.fullWidth = detailWidth + detailCaption;
            item.compactWidth = detailWidth;
        }
        else
        {
            item.fullWidth = S(16) + (item.glyph
                ? S(15) + (item.tool->iconOnly ? 0 : S(5) + textWidth) : textWidth);
            item.compactWidth = item.glyph ? S(29) : item.fullWidth;
        }
    }

    bool overflow = false;
    auto toolbarRight = [&] {
        int x = S(8), group = -1;
        for (const auto& item : items)
        {
            if (!item.visible) continue;
            if (group != -1) x += item.tool->group == group ? gap : separator;
            x += item.compact ? item.compactWidth : item.fullWidth;
            group = item.tool->group;
        }
        return overflow ? x + (group == -1 ? 0 : gap) + moreWidth : x;
    };
    auto moveToMore = [&](int id) {
        if (toolbarRight() <= limit) return;
        for (auto& item : items)
        {
            if (item.tool->id != id) continue;
            item.visible = false;
            overflow = true;
            break;
        }
    };
    for (int id : { CMD_LOG, CMD_HELP, CMD_SNAPSHOT, CMD_EXPORT }) moveToMore(id);
    for (int id : { CMD_UNKNOWN, CMD_FREE, CMD_STYLE, CMD_DETAIL_MINUS, CMD_NEW, CMD_FILTERBAR, CMD_STOP })
    {
        if (toolbarRight() <= limit) break;
        for (auto& item : items)
            if (item.tool->id == id) item.compact = true;
    }
    for (int id : { CMD_UNKNOWN, CMD_FREE, CMD_STYLE, CMD_DETAIL_MINUS, CMD_HOME,
                    CMD_FWD, CMD_UP, CMD_BACK, CMD_REFRESH, CMD_FILTERBAR, CMD_NEW })
        moveToMore(id);

    int x = S(8), group = -1;
    auto draw = [&](int id, RECT r, const wchar_t* label, const wchar_t* tip, wchar_t glyph, bool iconOnly) {
        const bool enabled = IsToolEnabled(id);
        DrawToolbarButton(dc, r, id, label, glyph, iconOnly, enabled,
                          enabled && id == g_toolHoverId, enabled && id == g_toolPressId);
        if (g_logAttention && (id == CMD_LOG || (id == CMD_MORE &&
                std::find(g_overflowTools.begin(), g_overflowTools.end(), CMD_LOG) != g_overflowTools.end())))
        {
            const COLORREF orange = g_pal.dark ? RGB(255, 190, 92) : RGB(164, 87, 0);
            Fill(dc, RECT{r.right - S(6), r.top + S(2), r.right - S(2), r.top + S(6)}, orange);
            if (id == CMD_LOG) tip = L"log.notice";
        }
        g_toolHits.push_back({ id, r, tip, enabled });
    };
    for (const auto& item : items)
    {
        const auto& tool = *item.tool;
        if (!item.visible)
        {
            g_overflowTools.push_back(tool.id);
            if (tool.id == CMD_DETAIL_MINUS) g_overflowTools.push_back(CMD_DETAIL_PLUS);
            continue;
        }
        if (group != -1)
        {
            if (group == tool.group) x += gap;
            else
            {
                const int line = x + separator / 2;
                Fill(dc, RECT{ line, top + S(4), line + 1, bottom - S(4) }, g_pal.border);
                x += separator;
            }
        }
        group = tool.group;
        const int width = item.compact ? item.compactWidth : item.fullWidth;
        RECT r{ x, top, x + width, bottom };
        x = r.right;

        if (tool.id == CMD_DETAIL_MINUS)
        {
            const bool enabled = IsToolEnabled(CMD_DETAIL_MINUS) || IsToolEnabled(CMD_DETAIL_PLUS);
            if (!item.compact)
            {
                RECT caption = r;
                caption.right = caption.left + detailCaption;
                TextAt(dc, item.label, caption, enabled ? g_pal.textDim : DisabledFg(), g_fontUI);
                r.left = caption.right;
            }
            RECT minus{ r.left, top, r.left + cell, bottom };
            RECT value{ minus.right - 1, top, minus.right - 1 + valueWidth, bottom };
            RECT plus{ value.right - 1, top, r.right, bottom };
            FillFrame(dc, minus, g_pal.panel, g_pal.border, true);
            FillFrame(dc, plus, g_pal.panel, g_pal.border, true);
            FillFrame(dc, value, g_pal.toolbar, g_pal.border, true);
            TextAt(dc, std::to_wstring(g_cfg.initialDetailLevel), value,
                   enabled ? g_pal.text : DisabledFg(), g_fontUI, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            // The shared frame belongs to the value cell. Each step has its own hit region.
            --minus.right;
            ++plus.left;
            draw(CMD_DETAIL_MINUS, minus, T(L"tb.detail_minus"), tool.tipKey, 0, true);
            draw(CMD_DETAIL_PLUS, plus, T(L"tb.detail_plus"), L"tb.detail_plus.tip", 0, true);
            continue;
        }
        draw(tool.id, r, item.label, tool.tipKey, item.glyph, tool.iconOnly || (item.compact && item.glyph));
    }
    if (overflow)
    {
        if (group != -1) x += gap;
        draw(CMD_MORE, RECT{ x, top, std::min(x + moreWidth, limit), bottom },
             L"⋯", L"tb.more", 0, true);
    }
    if (!g_settingsButton)
    {
        const int right = g_rcToolbar.right - S(8);
        draw(CMD_CONFIG, RECT{ right - S(36), top, right, bottom }, L"⚙", L"tb.config.tip", 0, true);
    }
    Frame(dc, RECT{ 0, g_rcToolbar.bottom - 1, g_rcToolbar.right, g_rcToolbar.bottom }, g_pal.border);
}

static LRESULT CALLBACK ToolbarTipProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg != WM_PAINT) return DefWindowProcW(hwnd, msg, wp, lp);
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    RECT r{};
    GetClientRect(hwnd, &r);
    FillFrame(dc, r, g_pal.panel, g_pal.borderStrong, true);
    InflateRect(&r, -S(10), -S(6));
    const wchar_t* key = g_toolTipId == CMD_CONFIG ? L"tb.config.tip" : nullptr;
    for (const auto& hit : g_toolHits)
        if (hit.id == g_toolTipId) key = hit.tipKey;
    if (key) TextAt(dc, ss::i18n::T(key), r, g_pal.text, g_fontUI, DT_WORDBREAK | DT_NOPREFIX);
    EndPaint(hwnd, &ps);
    return 0;
}

static void ShowToolbarTip(HWND owner)
{
    KillTimer(owner, 10);
    if (!IsWindowEnabled(owner) || GetCapture()) return;
    POINT cursor{};
    GetCursorPos(&cursor);
    const HWND hovered = WindowFromPoint(cursor);
    RECT anchor{};
    const wchar_t* key = nullptr;
    if (g_toolTipId == CMD_CONFIG && g_settingsButton)
    {
        GetWindowRect(g_settingsButton, &anchor);
        if (hovered == g_settingsButton ||
            (GetForegroundWindow() == owner && GetFocus() == g_settingsButton)) key = L"tb.config.tip";
    }
    else
    {
        if (hovered != owner) return;
        POINT local = cursor;
        ScreenToClient(owner, &local);
        for (const auto& hit : g_toolHits)
        {
            if (hit.id != g_toolTipId || !PtInRect(&hit.rect, local)) continue;
            anchor = hit.rect;
            MapWindowPoints(owner, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
            key = hit.tipKey;
            break;
        }
    }
    if (!key) return;
    MONITORINFO monitor{ sizeof(monitor) };
    if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    HDC dc = GetDC(owner);
    if (!dc) return;
    HGDIOBJ previous = SelectObject(dc, g_fontUI);
    RECT text{ 0, 0, std::max(1L, std::min((LONG)S(315), monitor.rcWork.right - monitor.rcWork.left - S(20))), 0 };
    DrawTextW(dc, ss::i18n::T(key), -1, &text, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, previous);
    ReleaseDC(owner, dc);

    if (!g_toolbarTip)
        g_toolbarTip = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
            kToolbarTipClass, L"", WS_POPUP, 0, 0, 0, 0, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_toolbarTip) return;
    const int w = text.right + 2 * S(10) + S(1);
    const int h = text.bottom + 2 * S(6);
    const int x = std::clamp<int>(anchor.left + (anchor.right - anchor.left - w) / 2, monitor.rcWork.left,
                                  std::max<int>(monitor.rcWork.left, monitor.rcWork.right - w));
    const int below = anchor.bottom + S(5);
    const int y = below + h <= monitor.rcWork.bottom ? below : std::max<int>(monitor.rcWork.top, anchor.top - h - S(5));
    SetWindowPos(g_toolbarTip, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_toolbarTip, nullptr, FALSE);
}

static LRESULT CALLBACK SettingsButtonProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
{
    HWND owner = GetParent(hwnd);
    switch (msg)
    {
        case WM_MOUSEMOVE:
            if (g_toolHoverId != CMD_CONFIG)
            {
                TRACKMOUSEEVENT leave{ sizeof(leave), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&leave);
                g_toolHoverId = CMD_CONFIG;
                InvalidateRect(hwnd, nullptr, FALSE);
                ArmToolbarTip(owner, CMD_CONFIG);
            }
            break;
        case WM_MOUSELEAVE:
            if (g_toolHoverId == CMD_CONFIG) g_toolHoverId = 0;
            if (g_toolTipId == CMD_CONFIG) HideToolbarTip(owner);
            InvalidateRect(hwnd, nullptr, FALSE);
            break;
        case WM_SETFOCUS:
            if (!(GetKeyState(VK_LBUTTON) & 0x8000)) ArmToolbarTip(owner, CMD_CONFIG);
            break;
        case WM_LBUTTONDOWN:
        case WM_KILLFOCUS:
            HideToolbarTip(owner);
            break;
        case WM_KEYDOWN:
            if (wp == VK_F6 || wp == VK_ESCAPE)
            {
                const ViewState* view = g_showStart ? nullptr : CurrentView();
                SetFocus(view ? view->hwnd : owner);
                return 0;
            }
            if (wp == VK_RETURN)
            {
                DoCommand(CMD_CONFIG);
                return 0;
            }
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, SettingsButtonProc, 1);
            break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static std::wstring TabShortName(const std::wstring& pathOrTitle)
{
    if (pathOrTitle.empty()) return ss::i18n::T(L"tab.new_view");
    std::wstring s = pathOrTitle;
    // Strip trailing slash unless it's a drive root like "C:\"
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    if (s.size() <= 3 && s.size() >= 2 && s[1] == L':') return s;
    size_t pos = s.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos + 1 < s.size())
        s = s.substr(pos + 1);
    if (s.size() > 26) s = s.substr(0, 25) + L"…";
    return s;
}

static std::wstring TabTitle(int i)
{
    if (i == 0) return ss::i18n::T(L"tab.start");
    auto& v = g_views[i - 1];
    std::wstring base = TabShortName(!v->path.empty() ? v->path : v->title);
    if (v->scanning) return L"⟳ " + base;
    return base;
}

static std::wstring TabFullPath(int i)
{
    if (i <= 0 || i > (int)g_views.size()) return L"";
    return g_views[i - 1]->path;
}

static void DrawTabs(HDC dc)
{
    Fill(dc, g_rcTabs, g_pal.panelAlt);
    g_tabHits.clear();
    int x = 0;
    int count = 1 + (int)g_views.size();
    int totalAvail = std::max(S(120), (int)(g_rcTabs.right - g_rcTabs.left));
    int startTitleW = MeasureStrW(dc, g_fontUI, TabTitle(0)) + S(28);
    int maxViewTabW = (count > 1) ? std::clamp((totalAvail - startTitleW) / (count - 1), S(96), S(240)) : S(240);

    for (int i = 0; i < count; ++i)
    {
        bool closable = (i != 0);
        std::wstring title = TabTitle(i);
        int textW = MeasureStrW(dc, g_fontUIBold, title);
        int w = closable ? std::min(maxViewTabW, std::max(S(96), textW + S(46))) : startTitleW;
        if (x + w > g_rcTabs.right && i > 0) w = std::max(0, (int)g_rcTabs.right - x);
        if (w <= S(16)) break;

        RECT r{ x, g_rcTabs.top, x + w, g_rcTabs.bottom };
        bool active = (i == 0 && g_showStart) || (i > 0 && !g_showStart && g_activeView == i - 1);
        bool hovered = (!active && g_tabHoverIdx == i);
        COLORREF tabBg = active ? g_pal.panel
                       : hovered ? g_pal.hoverBg
                                 : g_pal.panelAlt;
        Fill(dc, r, tabBg);

        if (closable)
        {
            TextAt(dc, title, RECT{ r.left + S(10), r.top, r.right - S(26), r.bottom },
                   active ? g_pal.text : (hovered ? g_pal.text : g_pal.textDim),
                   active ? g_fontUIBold : g_fontUI,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            RECT closeBtn{ r.right - S(23), r.top + S(6), r.right - S(5), r.bottom - S(6) };
            bool closeHot = (g_tabHoverIdx == i && g_tabHoverClose);
            bool closePress = (g_tabPressIdx == i && g_tabPressClose);
            if (closeHot || closePress)
            {
                COLORREF cbBg = closePress ? g_pal.dangerBg : g_pal.hoverBg;
                COLORREF cbBd = closePress ? g_pal.dangerBorder : g_pal.borderStrong;
                FillFrame(dc, closeBtn, cbBg, cbBd, true);
            }
            int cx = (closeBtn.left + closeBtn.right) / 2;
            int cy = (closeBtn.top + closeBtn.bottom) / 2;
            int rad = std::max(3, S(3));
            HPEN pen = CreatePen(PS_SOLID, std::max(1, S(1)), closeHot ? g_pal.text : g_pal.textDim);
            if (pen)
            {
                HGDIOBJ oldp = SelectObject(dc, pen);
                MoveToEx(dc, cx - rad, cy - rad, nullptr);
                LineTo(dc, cx + rad + 1, cy + rad + 1);
                MoveToEx(dc, cx + rad, cy - rad, nullptr);
                LineTo(dc, cx - rad - 1, cy + rad + 1);
                SelectObject(dc, oldp);
                DeleteObject(pen);
            }
            g_tabHits.push_back({ i, true, closeBtn });
        }
        else
        {
            TextAt(dc, title, r, active ? g_pal.text : (hovered ? g_pal.text : g_pal.textDim),
                   active ? g_fontUIBold : g_fontUI, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (active)
        {
            RECT line{ r.left, r.bottom - S(2), r.right, r.bottom };
            Fill(dc, line, g_pal.accent);
        }
        Frame(dc, RECT{ r.right - 1, r.top + S(5), r.right, r.bottom - S(5) }, g_pal.border);
        g_tabHits.push_back({ i, false, r });
        x = r.right;
    }
    Frame(dc, RECT{ 0, g_rcTabs.bottom - 1, g_rcTabs.right, g_rcTabs.bottom }, g_pal.border);
}

static void DrawStatus(HDC dc)
{
    using ss::i18n::T;
    Fill(dc, g_rcStatus, g_pal.panelAlt);
    Frame(dc, RECT{ 0, g_rcStatus.top, g_rcStatus.right, g_rcStatus.top + 1 }, g_pal.border);

    ViewState* v = g_showStart ? nullptr : CurrentView();
    std::wstring left;
    if (v && (v->scanning || v->scanFailed || v->scanCancelled))
    {
        left = v->status;
    }
    else if (v && v->filterJob)
    {
        left = T(L"view.status.filtering");
    }
    else if (g_exportJob)
    {
        left = T(L"view.status.exporting");
    }
    else if (g_tabHoverIdx > 0)
    {
        left = TabFullPath(g_tabHoverIdx);
    }
    else if (!g_statusNotice.empty() && GetTickCount64() < g_statusNoticeUntil)
    {
        left = g_statusNotice;
    }

    if (left.empty())
    {
        if (g_showStart) left = T(L"status.ready");
        else if (v) left = v->liveStale ? T(L"status.live_stale") : v->status;
    }

    std::wstring right;
    const int maxRightW = std::max(0, (int)g_rcStatus.right - S(132));
    if (v && !v->scanning && v->tree->Valid(v->tree->root))
    {
        const Tree& source = *v->tree;
        const Node& root = source.nodes[source.root];
        right = std::wstring(T(v->isSnapshot ? L"status.snapshot_allocated" : L"status.scan_allocated")) +
                FmtSize(root.disk);
        if (v->usingFiltered && !v->filterText.empty())
        {
            const Tree& filtered = ActiveTree(v);
            const int64_t matchedDisk = filtered.Valid(filtered.root) ? filtered.nodes[filtered.root].disk : 0;
            right += L" · ";
            right += T(L"status.matched_allocated") + FmtSize(matchedDisk);
        }

        if (!v->isSnapshot && root.kind == (uint8_t)Kind::Drive && source.volumeTotal > 0)
        {
            std::wstring withVolume = right + L"   |   " + T(L"status.volume_free") + FmtSize(source.volumeFree) +
                                      T(L"status.volume_total") + FmtSize(source.volumeTotal);
            if (MeasureStrW(dc, g_fontSmall, withVolume) <= maxRightW)
                right = std::move(withVolume);
        }
    }

    const int rightW = right.empty() ? 0 : std::min(maxRightW, MeasureStrW(dc, g_fontSmall, right) + S(2));
    const int rightEdge = g_rcStatus.right - S(12);
    const int leftEdge = rightEdge - rightW;
    TextAt(dc, left, RECT{ S(10), g_rcStatus.top, std::max(S(10), leftEdge - (rightW ? S(10) : 0)), g_rcStatus.bottom },
           g_pal.textDim, g_fontSmall, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (rightW > 0)
    {
        TextAt(dc, right, RECT{ leftEdge, g_rcStatus.top, rightEdge, g_rcStatus.bottom },
               g_pal.textDim, g_fontSmall, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
}

static void PaintMain(HWND hwnd, HDC dc, const RECT& paintRc)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    RECT dirty{};
    if (!IntersectRect(&dirty, &rc, &paintRc)) dirty = rc;
    int paintW = dirty.right - dirty.left;
    int paintH = dirty.bottom - dirty.top;
    if (paintW <= 0 || paintH <= 0) return;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, paintW, paintH);
    if (!mem || !bmp)
    {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        return;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    SetViewportOrgEx(mem, -dirty.left, -dirty.top, nullptr);
    Fill(mem, dirty, g_pal.bg);
    RECT hit{};
    if (IntersectRect(&hit, &dirty, &g_rcToolbar)) DrawToolbar(mem);
    if (IntersectRect(&hit, &dirty, &g_rcTabs))    DrawTabs(mem);
    if (IntersectRect(&hit, &dirty, &g_rcStatus))  DrawStatus(mem);
    SetViewportOrgEx(mem, 0, 0, nullptr);
    BitBlt(dc, dirty.left, dirty.top, paintW, paintH, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// ---------------------------------------------------------------- custom dropdown menu panel
// Replaces Win32 MF_OWNERDRAW / TrackPopupMenu for app menus: eliminates raw pointer
// itemData hazards, system white border, GDI brush leaks, and menu-loop hangs.
struct PopupMenuItem
{
    int cmd = 0;
    std::wstring label;
    std::wstring accel;
    bool separator = false;
    bool checked = false;
    bool enabled = true;
};

struct PopupMenuState
{
    const std::vector<PopupMenuItem>* items = nullptr;
    std::vector<RECT> itemRects;
    int hoverIdx = -1;
    int width = 0;
    int height = 0;
    bool trackingMouse = false;
};

static int PopupMenuItemAt(const PopupMenuState& st, int y)
{
    if (!st.items) return -1;
    for (size_t i = 0; i < st.itemRects.size() && i < st.items->size(); ++i)
    {
        const RECT& r = st.itemRects[i];
        if (y >= r.top && y < r.bottom)
        {
            if ((*st.items)[i].separator || !(*st.items)[i].enabled) return -1;
            return (int)i;
        }
    }
    return -1;
}

static int PopupMenuNextItem(const PopupMenuState& st, int cur, int dir)
{
    if (!st.items || st.items->empty()) return -1;
    int n = (int)st.items->size();
    int start = (cur < 0 || cur >= n) ? (dir > 0 ? -1 : n) : cur;
    for (int step = 0; step < n; ++step)
    {
        int idx = (start + dir * (step + 1)) % n;
        if (idx < 0) idx += n;
        if (!(*st.items)[idx].separator && (*st.items)[idx].enabled) return idx;
    }
    return -1;
}

static LRESULT CALLBACK PopupMenuProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE)
    {
        auto* cs = (CREATESTRUCTW*)lp;
        if (!cs || !cs->lpCreateParams) return FALSE;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    auto* st = (PopupMenuState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg)
    {
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            if (rc.right > 0 && rc.bottom > 0)
            {
                HDC mem = CreateCompatibleDC(dc);
                HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
                if (mem && bmp)
                {
                    HGDIOBJ old = SelectObject(mem, bmp);
                    Fill(mem, rc, g_pal.panel);
                    Frame(mem, rc, g_pal.borderStrong);
                    if (st->items)
                    {
                        for (size_t i = 0; i < st->items->size() && i < st->itemRects.size(); ++i)
                        {
                            const PopupMenuItem& it = (*st->items)[i];
                            const RECT& r = st->itemRects[i];
                            if (it.separator)
                            {
                                int y = (r.top + r.bottom) / 2;
                                Fill(mem, RECT{ r.left + S(10), y, r.right - S(10), y + 1 }, g_pal.border);
                                continue;
                            }
                            bool hot = ((int)i == st->hoverIdx && it.enabled);
                            if (hot)
                            {
                                RECT hi{ r.left + S(3), r.top + S(1), r.right - S(3), r.bottom - S(1) };
                                Fill(mem, hi, g_pal.accent);
                            }
                            COLORREF fg = !it.enabled ? g_pal.textDisabled : (hot ? RGB(255, 255, 255) : g_pal.text);
                            if (it.checked)
                            {
                                RECT ck{ r.left + S(8), r.top, r.left + S(24), r.bottom };
                                TextAt(mem, L"✓", ck, hot ? RGB(255, 255, 255) : g_pal.accent, g_fontUIBold,
                                       DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                            }
                            RECT tr{ r.left + S(28), r.top, r.right - S(14), r.bottom };
                            TextAt(mem, it.label, tr, fg, g_fontUI, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                            if (!it.accel.empty())
                            {
                                COLORREF afg = !it.enabled ? g_pal.textDisabled : (hot ? RGB(255, 255, 255) : g_pal.textDim);
                                RECT ar{ r.left + S(28), r.top, r.right - S(14), r.bottom };
                                TextAt(mem, it.accel, ar, afg, g_fontSmall, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                            }
                        }
                    }
                    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
                    SelectObject(mem, old);
                }
                if (bmp) DeleteObject(bmp);
                if (mem) DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE:
        {
            if (!st->trackingMouse)
            {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                st->trackingMouse = true;
            }
            int idx = PopupMenuItemAt(*st, GET_Y_LPARAM(lp));
            if (idx != st->hoverIdx)
            {
                st->hoverIdx = idx;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            st->trackingMouse = false;
            if (st->hoverIdx != -1)
            {
                st->hoverIdx = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Displays a custom-drawn dropdown menu panel with full keyboard + mouse support.
// Returns selected command ID (> 0), or 0 if dismissed.
static int TrackCustomPopupMenu(HWND owner, const std::vector<PopupMenuItem>& items,
                                POINT screenPt, HWND /*menuBarHwnd*/, int /*currentMenuIdx*/,
                                int* /*switchMenuIdx*/)
{
    if (items.empty()) return 0;

    PopupMenuState st{};
    st.items = &items;

    int maxLabelW = S(100);
    int maxAccelW = 0;
    HDC dc = GetDC(owner);
    if (dc)
    {
        HGDIOBJ old = SelectObject(dc, g_fontUI);
        for (const auto& it : items)
        {
            if (it.separator) continue;
            SIZE sz{};
            if (!it.label.empty())
            {
                GetTextExtentPoint32W(dc, it.label.c_str(), (int)it.label.size(), &sz);
                if (sz.cx > maxLabelW) maxLabelW = sz.cx;
            }
        }
        SelectObject(dc, g_fontSmall);
        for (const auto& it : items)
        {
            if (it.separator || it.accel.empty()) continue;
            SIZE sz{};
            GetTextExtentPoint32W(dc, it.accel.c_str(), (int)it.accel.size(), &sz);
            if (sz.cx > maxAccelW) maxAccelW = sz.cx;
        }
        SelectObject(dc, old);
        ReleaseDC(owner, dc);
    }

    int itemH = S(26);
    int sepH = S(9);
    int padY = S(4);
    st.width = S(28) + maxLabelW + (maxAccelW > 0 ? S(24) + maxAccelW : 0) + S(18);
    int y = padY;
    st.itemRects.reserve(items.size());
    for (const auto& it : items)
    {
        int h = it.separator ? sepH : itemH;
        st.itemRects.push_back(RECT{ 1, y, st.width - 1, y + h });
        y += h;
    }
    st.height = y + padY;

    // Clamp to nearest monitor work area
    RECT work{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    HMONITOR mon = MonitorFromPoint(screenPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    if (GetMonitorInfoW(mon, &mi)) work = mi.rcWork;
    int px = screenPt.x;
    int py = screenPt.y;
    if (px + st.width > work.right) px = std::max((int)work.left, (int)work.right - st.width);
    if (py + st.height > work.bottom) py = std::max((int)work.top, (int)work.bottom - st.height);
    if (px < work.left) px = work.left;
    if (py < work.top) py = work.top;

    HWND popup = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                 kPopupMenuClass, L"", WS_POPUP | WS_CLIPSIBLINGS,
                                 px, py, st.width, st.height, owner, nullptr,
                                 GetModuleHandleW(nullptr), &st);
    if (!popup) return 0;
    {
        DWORD cornerPref = 1; // DWMWCP_DONOTROUND
        DwmSetWindowAttribute(popup, 33, &cornerPref, sizeof(cornerPref));
    }

    ShowWindow(popup, SW_SHOWNOACTIVATE);
    UpdateWindow(popup);

    int chosenCmd = 0;
    bool done = false;
    bool gotQuit = false;
    WPARAM quitCode = 0;

    MSG msg{};
    while (!done)
    {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0) { gotQuit = true; quitCode = msg.wParam; break; }
        if (r < 0) break;

        if (!IsWindow(popup) || (owner && !IsWindow(owner))) break;

        switch (msg.message)
        {
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
            {
                if (msg.wParam == VK_ESCAPE)
                {
                    done = true;
                    continue;
                }
                if (msg.wParam == VK_DOWN)
                {
                    st.hoverIdx = PopupMenuNextItem(st, st.hoverIdx, +1);
                    InvalidateRect(popup, nullptr, FALSE);
                    continue;
                }
                if (msg.wParam == VK_UP)
                {
                    st.hoverIdx = PopupMenuNextItem(st, st.hoverIdx, -1);
                    InvalidateRect(popup, nullptr, FALSE);
                    continue;
                }
                if (msg.wParam == VK_RETURN || msg.wParam == VK_SPACE)
                {
                    if (st.hoverIdx >= 0 && st.hoverIdx < (int)items.size() &&
                        !items[st.hoverIdx].separator && items[st.hoverIdx].enabled)
                    {
                        chosenCmd = items[st.hoverIdx].cmd;
                    }
                    done = true;
                    continue;
                }
                continue;
            }
            case WM_LBUTTONDOWN:
            case WM_RBUTTONDOWN:
            case WM_NCLBUTTONDOWN:
            case WM_NCRBUTTONDOWN:
            {
                POINT sp{};
                GetCursorPos(&sp);
                RECT pr{};
                GetWindowRect(popup, &pr);
                if (PtInRect(&pr, sp))
                {
                    POINT cl = sp;
                    ScreenToClient(popup, &cl);
                    int idx = PopupMenuItemAt(st, cl.y);
                    if (idx >= 0)
                    {
                        chosenCmd = items[idx].cmd;
                        done = true;
                    }
                    continue;
                }
                done = true;
                if (msg.message == WM_NCLBUTTONDOWN || msg.message == WM_NCRBUTTONDOWN)
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                continue;
            }
            case WM_LBUTTONUP:
            {
                POINT sp{};
                GetCursorPos(&sp);
                RECT pr{};
                GetWindowRect(popup, &pr);
                if (PtInRect(&pr, sp))
                {
                    POINT cl = sp;
                    ScreenToClient(popup, &cl);
                    int idx = PopupMenuItemAt(st, cl.y);
                    if (idx >= 0)
                    {
                        chosenCmd = items[idx].cmd;
                        done = true;
                        continue;
                    }
                }
                break;
            }
            case WM_ACTIVATEAPP:
                if (msg.wParam == FALSE) done = true;
                break;
            case WM_CANCELMODE:
            case WM_CLOSE:
                done = true;
                break;
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (IsWindow(popup)) DestroyWindow(popup);
    if (gotQuit) PostQuitMessage((int)quitCode);
    return chosenCmd;
}

// ---------------------------------------------------------------- log window
static HWND g_logEdit = nullptr;
static std::vector<std::wstring> g_logLines;

static void ShowStatusNotice(const std::wstring& s, uint64_t durationMs)
{
    g_statusNotice = s;
    g_statusNoticeUntil = GetTickCount64() + durationMs;
    if (g_main) InvalidateRect(g_main, &g_rcStatus, FALSE);
}

static void LogLine(const std::wstring& s, LogLevel level)
{
    using ss::i18n::T;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[32];
    _snwprintf_s(buf, 32, _TRUNCATE, L"%02d:%02d:%02d  ", st.wHour, st.wMinute, st.wSecond);
    const wchar_t* levelKey = level == LogLevel::Error ? L"log.level.error" :
        level == LogLevel::Warning ? L"log.level.warning" : L"log.level.info";
    std::wstring line = std::wstring(buf) + L"[" + T(levelKey) + L"] " + s;
    bool trimmed = false;
    g_logLines.push_back(line);
    if (g_logLines.size() > 4000)
    {
        g_logLines.erase(g_logLines.begin(), g_logLines.begin() + 1000);
        trimmed = true;
    }
    if (g_logEdit)
    {
        if (trimmed || GetWindowTextLengthW(g_logEdit) == 0)
        {
            std::wstring all;
            all.reserve(g_logLines.size() * 64);
            for (auto& l : g_logLines) { all += l; all += L"\r\n"; }
            SetWindowTextW(g_logEdit, all.c_str());
        }
        else
        {
            std::wstring append = line + L"\r\n";
            int len = GetWindowTextLengthW(g_logEdit);
            SendMessageW(g_logEdit, EM_SETSEL, (WPARAM)len, (LPARAM)len);
            SendMessageW(g_logEdit, EM_REPLACESEL, FALSE, (LPARAM)append.c_str());
        }
        const int end = GetWindowTextLengthW(g_logEdit);
        SendMessageW(g_logEdit, EM_SETSEL, (WPARAM)end, (LPARAM)end);
        SendMessageW(g_logEdit, EM_SCROLLCARET, 0, 0);
    }
    if (level != LogLevel::Info && (!g_log || !IsWindowVisible(g_log) || IsIconic(g_log)))
    {
        g_logAttention = true;
        if (g_main) InvalidateRect(g_main, &g_rcToolbar, FALSE);
        ShowStatusNotice(T(L"log.notice"), 6500);
    }
}

static const wchar_t* kViewerFontProperty = L"NeoSnifferViewerFont";

static UINT ViewerDpi(HWND hwnd)
{
    using GetDpiFn = UINT (WINAPI*)(HWND);
    static const auto getDpi = std::bit_cast<GetDpiFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    UINT dpi = getDpi ? getDpi(hwnd) : 0;
    return dpi ? dpi : g_dpi;
}

static int ViewerPad(HWND hwnd)
{
    return MulDiv(8, ViewerDpi(hwnd), 96);
}

static void UpdateViewerFont(HWND hwnd, HWND edit)
{
    if (!edit) return;
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(10, ViewerDpi(hwnd), 72);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Consolas");
    HFONT old = reinterpret_cast<HFONT>(GetPropW(hwnd, kViewerFontProperty));
    HFONT font = CreateFontIndirectW(&lf);
    if (font) {
        if (SetPropW(hwnd, kViewerFontProperty, font)) {
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            if (old) DeleteObject(old);
        } else {
            DeleteObject(font);
        }
    }
    int pad = ViewerPad(hwnd);
    SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(pad, pad));
}

static void DestroyViewerFont(HWND hwnd, HWND edit)
{
    if (edit) SendMessageW(edit, WM_SETFONT, 0, FALSE);
    if (HANDLE font = RemovePropW(hwnd, kViewerFontProperty)) DeleteObject(font);
}

static void ResizeViewerForDpi(HWND hwnd, HWND edit, const RECT& r)
{
    UpdateViewerFont(hwnd, edit);
    SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(hwnd, WM_SIZE, 0, 0);
}

static LRESULT CALLBACK LogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
        case WM_CREATE:
        {
            g_logEdit = CreateWindowExW(0, L"EDIT", L"",
                                        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
                                            ES_READONLY | ES_AUTOVSCROLL,
                                        0, 0, 100, 100, hwnd, (HMENU)1, GetModuleHandleW(nullptr), nullptr);
            if (g_logEdit)
            {
                SendMessageW(g_logEdit, EM_SETLIMITTEXT, 0, 0);
                SetWindowTheme(g_logEdit, g_pal.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
                UpdateViewerFont(hwnd, g_logEdit);
            }
            LogLine(ss::i18n::T(L"log.opened"));
            return 0;
        }
        case WM_SIZE:
        {
            if (g_logEdit)
            {
                RECT rc;
                GetClientRect(hwnd, &rc);
                int pad = ViewerPad(hwnd);
                int w = std::max(0, (int)rc.right - (pad + 1) * 2);
                int h = std::max(0, (int)rc.bottom - (pad + 1) * 2);
                SetWindowPos(g_logEdit, nullptr, pad + 1, pad + 1, w, h, SWP_NOZORDER);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_DPICHANGED:
            ResizeViewerForDpi(hwnd, g_logEdit, *reinterpret_cast<const RECT*>(lp));
            return 0;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC:
        {
            HDC dc = (HDC)wp;
            COLORREF bg = g_pal.panel;
            SetTextColor(dc, g_pal.text);
            SetBkColor(dc, bg);
            return (LRESULT)GetViewerBrush(bg);
        }
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            Fill(dc, rc, g_pal.bg);
            int pad = ViewerPad(hwnd);
            if (rc.right > pad * 2 + 2 && rc.bottom > pad * 2 + 2)
                Frame(dc, RECT{ pad, pad, rc.right - pad, rc.bottom - pad }, g_pal.border);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE: ShowWindow(hwnd, SW_HIDE); return 0;
        case WM_DESTROY:
            DestroyViewerFont(hwnd, g_logEdit);
            g_log = nullptr;
            g_logEdit = nullptr;
            return 0;
        case WM_ERASEBKGND:
            return 1;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ShowLogWindow(HWND owner)
{
    g_logAttention = false;
    if (g_main) InvalidateRect(g_main, &g_rcToolbar, FALSE);
    if (g_statusNotice == ss::i18n::T(L"log.notice")) ShowStatusNotice(L"");
    if (g_log && IsWindow(g_log))
    {
        ApplyThemeToEditWindow(g_log, g_logEdit);
        ShowWindow(g_log, IsIconic(g_log) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(g_log);
        return;
    }
    g_log = CreateWindowExW(WS_EX_TOOLWINDOW, kLogClass, ss::i18n::T(L"log.title"),
                            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, S(900), S(420),
                            owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (g_log)
    {
        ApplyDwmChrome(g_log);
        ShowWindow(g_log, SW_SHOW);
        UpdateWindow(g_log);
    }
}




// ---------------------------------------------------------------- shell context menu
static bool NeedsLaunchConfirmation(const std::wstring& path)
{
    // Include items whose default Shell action can run code or modify the system.
    static constexpr std::wstring_view extensions[] = {
        L".exe", L".com", L".scr", L".bat", L".cmd", L".ps1", L".psm1",
        L".vbs", L".vbe", L".js", L".jse", L".ws", L".wsf", L".wsh", L".hta",
        L".lnk", L".url", L".pif", L".cpl", L".msc", L".reg", L".msi", L".msp",
        L".application", L".appref-ms", L".msix", L".msixbundle", L".appx", L".appxbundle"
    };
    const auto last = path.find_last_not_of(L" .");
    const auto dot = path.rfind(L'.', last);
    const auto slash = path.find_last_of(L"\\/");
    if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash))
    {
        const std::wstring extension = Lowercase(path.substr(dot, last - dot + 1));
        if (std::find(std::begin(extensions), std::end(extensions), extension) != std::end(extensions))
            return true;
    }
    DWORD binaryType = 0;
    return GetBinaryTypeW(path.c_str(), &binaryType);
}

static void OpenScannedFile(HWND owner, const std::wstring& path)
{
    using ss::i18n::T;
    const std::wstring filePath = ToLongPath(path);
    const DWORD attrs = GetFileAttributesW(filePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))
    {
        ShowStatusNotice(T(L"view.open_file_unavailable"));
        return;
    }
    if (NeedsLaunchConfirmation(filePath))
    {
        std::wstring question = T(g_isElevated ? L"view.open_file_confirm_elevated" : L"view.open_file_confirm");
        question += L"\n\n" + path;
        if (MessageBoxW(owner, question.c_str(), T(L"view.open_file_title"),
                        MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
            return;
    }
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_FLAG_NO_UI;
    launch.hwnd = owner;
    launch.lpVerb = L"open";
    launch.lpFile = path.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&launch) && GetLastError() != ERROR_CANCELLED)
    {
        const std::wstring message = T(L"view.open_file_failed");
        ShowStatusNotice(message);
        LogLine(message + L" " + path);
    }
}

// The original shows the *system* shell menu for the right-clicked element; do the same
// instead of a hand-rolled popup.
static void ShowShellContextMenu(HWND owner, const std::wstring& path, POINT screenPt)
{
    if (!owner || path.empty()) return;
    auto logFailure = [&](const wchar_t* key, HRESULT hr) {
        wchar_t code[16]{};
        swprintf_s(code, _countof(code), L"0x%08lX", static_cast<unsigned long>(hr));
        LogLine(std::wstring(ss::i18n::T(key)) + path + L" (" + code + L")", LogLevel::Warning);
    };
    PIDLIST_ABSOLUTE pidl = nullptr;
    HRESULT hr = SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr);
    if (FAILED(hr) || !pidl)
    {
        logFailure(L"log.shell_menu_failed", FAILED(hr) ? hr : E_FAIL);
        return;
    }

    IShellFolder* parent = nullptr;
    PCUITEMID_CHILD child = nullptr;
    bool shown = false;
    hr = SHBindToParent(pidl, IID_IShellFolder, (void**)&parent, &child);
    if (SUCCEEDED(hr) && parent && child)
    {
        IContextMenu* cm = nullptr;
        hr = parent->GetUIObjectOf(owner, 1, &child, IID_IContextMenu, nullptr, (void**)&cm);
        if (SUCCEEDED(hr) && cm)
        {
            IContextMenu2* cm2 = nullptr;
            IContextMenu3* cm3 = nullptr;
            cm->QueryInterface(IID_IContextMenu3, (void**)&cm3);
            if (!cm3) cm->QueryInterface(IID_IContextMenu2, (void**)&cm2);

            HMENU menu = CreatePopupMenu();
            hr = menu ? cm->QueryContextMenu(menu, 0, 1, 0x7FFF, CMF_NORMAL) : E_FAIL;
            if (SUCCEEDED(hr))
            {
                shown = true;
                g_shellCm2 = cm2;
                g_shellCm3 = cm3;
                SetForegroundWindow(owner);
                int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                              screenPt.x, screenPt.y, 0, owner, nullptr);
                PostMessageW(owner, WM_NULL, 0, 0);
                g_shellCm2 = nullptr;
                g_shellCm3 = nullptr;

                if (cmd >= 1 && cmd <= 0x7FFF)
                {
                    CMINVOKECOMMANDINFOEX info{};
                    info.cbSize = sizeof(info);
                    info.fMask = CMIC_MASK_UNICODE | CMIC_MASK_ASYNCOK | CMIC_MASK_PTINVOKE;
                    info.hwnd = owner;
                    info.lpVerb = MAKEINTRESOURCEA(cmd - 1);
                    info.lpVerbW = MAKEINTRESOURCEW(cmd - 1);
                    info.ptInvoke = screenPt;
                    info.nShow = SW_SHOWNORMAL;
                    HRESULT invoked = cm->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&info));
                    if (FAILED(invoked) && invoked != HRESULT_FROM_WIN32(ERROR_CANCELLED) && invoked != E_ABORT)
                        logFailure(L"log.shell_command_failed", invoked);
                }
            }
            if (menu) DestroyMenu(menu);
            if (cm3) cm3->Release();
            if (cm2) cm2->Release();
            cm->Release();
        }
    }
    if (parent) parent->Release();
    CoTaskMemFree(pidl);
    if (!shown) logFailure(L"log.shell_menu_failed", FAILED(hr) ? hr : E_FAIL);
}


// ---------------------------------------------------------------- elevation / shell integration

static const wchar_t* ExtractCmdLineArgs(const wchar_t* cmd)
{
    if (!cmd) return L"";
    while (*cmd == L' ' || *cmd == L'\t') ++cmd;
    if (*cmd == L'"')
    {
        ++cmd;
        while (*cmd && *cmd != L'"') ++cmd;
        if (*cmd == L'"') ++cmd;
    }
    else
    {
        while (*cmd && *cmd != L' ' && *cmd != L'\t') ++cmd;
    }
    while (*cmd == L' ' || *cmd == L'\t') ++cmd;
    return cmd;
}

static bool RelaunchElevated(HWND owner, DWORD* outErr)
{
    if (outErr) *outErr = ERROR_SUCCESS;
    std::wstring exe(4096, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, exe.data(), (DWORD)exe.size());
    if (n == 0 || n >= exe.size())
    {
        if (outErr) *outErr = GetLastError() ? GetLastError() : ERROR_GEN_FAILURE;
        return false;
    }
    exe.resize(n);

    const wchar_t* args = ExtractCmdLineArgs(GetCommandLineW());
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = (args && args[0] != L'\0') ? args : nullptr;
    sei.nShow = SW_SHOWNORMAL;
    SetLastError(0);
    if (!ShellExecuteExW(&sei))
    {
        if (outErr) *outErr = GetLastError();
        return false;
    }
    return true;
}

namespace ss::ui {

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

static void SyncShellIntegration(bool enable, bool logSuccess)
{
    ss::ui::ShellIntegrationStatus st = ss::ui::ApplyShellIntegration(enable);
    if (!st.ok)
    {
        std::wstring msg = std::wstring(ss::i18n::T(L"log.shell_reg_failed")) +
                           std::to_wstring(st.errorCode) + L")";
        if (!st.detail.empty()) msg += L" [" + st.detail + L"]";
        LogLine(msg, LogLevel::Warning);
        // P1: notify user explicitly when interactive registration/removal fails.
        if (logSuccess && g_main && IsWindow(g_main))
        {
            MessageBoxW(g_main, msg.c_str(), ss::i18n::T(L"app.title"), MB_OK | MB_ICONWARNING);
        }
    }
    else if (logSuccess)
    {
        const wchar_t* message = ss::i18n::T(enable ? L"log.shell_reg_ok" : L"log.shell_unreg_ok");
        LogLine(message);
        if (!enable) ShowStatusNotice(message);
    }
}

// ---------------------------------------------------------------- commands
static void RefreshMain()
{
    if (!g_main) return;
    InvalidateRect(g_main, nullptr, FALSE);
    ViewState* v = CurrentView();
    if (v && v->hwnd) { InvalidateRect(v->hwnd, nullptr, FALSE); }
}

static ViewState* NewViewObject()
{
    auto v = std::make_unique<ViewState>();
    ViewState* raw = v.get();
    g_views.push_back(std::move(v));
    return raw;
}

static void ShowView(int index)
{
    g_showStart = index < 0;
    if (g_start) ShowWindow(g_start, g_showStart ? SW_SHOW : SW_HIDE);
    for (int i = 0; i < (int)g_views.size(); ++i)
        if (g_views[i]->hwnd) ShowWindow(g_views[i]->hwnd, (!g_showStart && i == index) ? SW_SHOW : SW_HIDE);
    g_activeView = index;
    LayoutMain(g_main);
    if (index >= 0 && index < (int)g_views.size() && g_views[index]->layoutRevision != g_layoutRevision)
    {
        RelayoutView(g_views[index].get());
        InvalidateRect(g_views[index]->hwnd, nullptr, FALSE);
    }
    if (g_showStart && g_start)
        SetFocus(g_start);
    else if (index >= 0 && index < (int)g_views.size() && g_views[index]->hwnd)
        SetFocus(g_views[index]->hwnd);
    RefreshMain();
}

static ViewState* OpenScanView(const std::wstring& path, const std::wstring& filter, bool snapshot)
{
    ViewState* v = NewViewObject();
    v->path = path;
    v->hwnd = CreateWindowExW(0, kViewClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                              0, 0, 100, 100, g_main, nullptr, GetModuleHandleW(nullptr), v);
    if (!v->hwnd)
    {
        g_views.pop_back();
        return nullptr;
    }
    if (v->editFilter && !filter.empty())
    {
        SetWindowTextW(v->editFilter, filter.c_str());
        v->filterText = filter;
    }
    StartScan(v, path, snapshot);
    ShowView((int)g_views.size() - 1);
    return v;
}

static void OpenSnapshotView(const std::wstring& file)
{
    OpenScanView(file, L"", true);
}

static void CloseView(int index)
{
    if (index < 0 || index >= (int)g_views.size()) return;
    ViewState* v = g_views[index].get();
    RetireScanJob(v);
    if (v->hwnd) DestroyWindow(v->hwnd);
    g_views.erase(g_views.begin() + index);
    if (g_showStart || g_views.empty()) { ShowView(-1); return; }
    int next = g_activeView == index ? std::min(index, (int)g_views.size() - 1)
                                    : g_activeView - (index < g_activeView);
    ShowView(next);
}


static void ClearFilter(ViewState* v)
{
    if (!v || v->scanning) return;
    if (v->editFilter) SetWindowTextW(v->editFilter, L"");
    v->filterText.clear();
    CancelFilter(v);
    v->usingFiltered = false;
    v->filtered = std::make_shared<Tree>();
    v->filterSources.clear();
    v->back.clear();
    v->forward.clear();
    v->selected = Node::kNone;
    v->hover = Node::kNone;
    v->mouseX = -1;
    v->focus = v->tree->Valid(v->tree->root) ? v->tree->root : 0;
    UpdateViewStatus(v);
    RelayoutView(v);
    RefreshMain();
}

static void ApplyFilter(ViewState* v)
{
    if (!v || v->scanning) return;
    wchar_t buf[1024] = {};
    if (v->editFilter) GetWindowTextW(v->editFilter, buf, _countof(buf));
    v->filterText = Trim(buf);
    RebuildFilter(v);
    LogLine(std::wstring(ss::i18n::T(L"log.filter_applied")) + v->filterText);
}

static void PublishFilter(ViewState* v, std::shared_ptr<Tree> result, std::vector<uint32_t> sources)
{
    v->back.clear();
    v->forward.clear();
    v->selected = Node::kNone;
    v->hover = Node::kNone;
    v->mouseX = -1;
    v->usingFiltered = (bool)result;
    v->filtered = result ? std::move(result) : std::make_shared<Tree>();
    v->filterSources = std::move(sources);
    v->focus = ActiveTree(v).root;
    UpdateViewStatus(v);
    RelayoutView(v);
    RefreshMain();
}

static void RebuildFilter(ViewState* v)
{
    CancelFilter(v);
    auto fx = FilterExpr::Parse(v->filterText);
    if (fx.empty())
    {
        PublishFilter(v, nullptr, {});
        return;
    }

    auto job = std::make_unique<TreeJob>();
    auto output = std::make_shared<Tree>();
    auto sources = std::make_shared<std::vector<uint32_t>>();
    job->work = [input = std::shared_ptr<const Tree>(v->tree), output, sources,
                 fx = std::move(fx), classes = g_cfg.classes](TreeJob& task)
    {
        if (!ProjectFilter(*input, input->root, fx, classes, *output, sources.get(), &task.cancelled) ||
            output->nodes[output->root].firstChild == Node::kNone)
        {
            output->Clear();
            sources->clear();
        }
    };
    job->finish = [output, sources](TreeJob& task)
    {
        for (const auto& view : g_views)
        {
            if (view->filterJob != &task) continue;
            view->filterJob = nullptr;
            PublishFilter(view.get(), output, std::move(*sources));
            break;
        }
    };
    v->filterJob = StartTreeJob(std::move(job));
    RefreshMain();
}

static bool UsesTagFilter(const ViewState* v)
{
    if (!v->usingFiltered) return false;
    auto filter = FilterExpr::Parse(v->filterText);
    return std::any_of(filter.terms.begin(), filter.terms.end(),
        [](const FilterTerm& term) { return term.target == FilterTerm::Tag; });
}

static void CopyTextToClipboard(HWND owner, const std::wstring& text)
{
    if (text.empty()) return;
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem)
    {
        void* p = GlobalLock(mem);
        if (p)
        {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        }
        else
        {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

static void DoCommand(int cmd)
{
    if (g_main) HideToolbarTip(g_main);
    ViewState* v = g_showStart ? nullptr : CurrentView();
    switch (cmd)
    {
        case CMD_MORE:
        {
            const auto button = std::find_if(g_toolHits.begin(), g_toolHits.end(),
                                             [](const ToolHit& hit) { return hit.id == CMD_MORE; });
            if (button == g_toolHits.end()) break;
            POINT anchor{ button->rect.left, button->rect.bottom + S(4) };
            ClientToScreen(g_main, &anchor);
            std::vector<PopupMenuItem> entries;
            for (int id : g_overflowTools)
            {
                const wchar_t* key = nullptr;
                if (id == CMD_DETAIL_MINUS) key = L"tb.detail_less";
                else if (id == CMD_DETAIL_PLUS) key = L"tb.detail_more";
                else
                {
                    for (const auto& tool : kTools)
                        if (id == tool.id) key = tool.textKey;
                }
                if (key) entries.push_back({ id, ss::i18n::T(key),
                                             id == CMD_LOG && g_logAttention ? L"!" : L"", false,
                                             IsToolActive(id), IsToolEnabled(id) });
            }
            g_toolbarOverflowOpen = true;
            const int chosen = TrackCustomPopupMenu(g_main, entries, anchor, nullptr, -1, nullptr);
            g_toolbarOverflowOpen = false;
            if (chosen && IsToolEnabled(chosen)) DoCommand(chosen);
            break;
        }
        case CMD_NEW:
            ShowView(-1);
            if (!g_start)
            {
                g_start = CreateWindowExW(0, kStartClass, L"", WS_CHILD | WS_VISIBLE, 0, 0, 100, 100,
                                          g_main, nullptr, GetModuleHandleW(nullptr), nullptr);
            }
            LayoutMain(g_main);
            ShowView(-1);
            break;
        case CMD_OPEN_FOLDER:
            StartBrowseForFolder(g_main);
            break;
        case CMD_OPEN_SNAPSHOT:
            BrowseOpenSnapshot(g_main);
            break;
        case CMD_CLOSE_TAB:
            if (!g_showStart && g_activeView >= 0 && g_activeView < (int)g_views.size())
                CloseView(g_activeView);
            break;
        case CMD_COPY_PATH:
            if (v && !v->scanning)
            {
                Tree& t = ActiveTree(v);
                uint32_t target = (t.Valid(v->selected) && !t.nodes[v->selected].IsVirtual())
                                ? v->selected
                                : (t.Valid(v->focus) ? v->focus : Node::kNone);
                if (t.Valid(target))
                {
                    std::wstring p = t.Path(target);
                    if (!p.empty())
                    {
                        CopyTextToClipboard(g_main, p);
                        ShowStatusNotice(std::wstring(ss::i18n::T(L"status.path_copied")) + p);
                    }
                }
            }
            break;
        case CMD_EXIT: PostMessageW(g_main, WM_CLOSE, 0, 0); break;
        case CMD_CONFIG: ShowConfigDlg(g_main); break;
        case CMD_EXPORT: ShowExportDlg(g_main); break;
        case CMD_SNAPSHOT:
        {
            using ss::i18n::T;
            if (!v || v->scanning || !v->tree->Valid(v->tree->root)) { LogLine(T(L"log.snap_none")); break; }
            std::vector<wchar_t> fileBuf(4096, L'\0');
            std::wstring filter = MakeFileFilter({
                { T(L"dlg.snap_filter_ssx"), L"*.ssx" },
                { T(L"dlg.snap_filter_du"),  L"*.du" },
            });
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = g_main;
            ofn.lpstrFilter = filter.c_str();
            ofn.lpstrFile = fileBuf.data();
            ofn.nMaxFile = (DWORD)fileBuf.size();
            ofn.lpstrDefExt = L"ssx";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            if (GetSaveFileNameW(&ofn))
            {
                bool native = false;
                if (SaveSnapshot(*v->tree, fileBuf.data(), native))
                {
                    std::wstring msg = std::wstring(T(L"log.snap_saved")) + std::wstring(fileBuf.data());
                    LogLine(msg);
                    ShowStatusNotice(msg);
                }
                else
                {
                    LogLine(std::wstring(T(L"log.snap_save_failed")) + L" · " + fileBuf.data(), LogLevel::Error);
                    ShowStatusNotice(T(L"log.snap_save_failed"));
                }
            }
            break;
        }
        case CMD_BACK:
            if (v && !v->scanning && !v->back.empty())
            {
                Tree& t = ActiveTree(v);
                uint32_t target = v->back.back();
                v->back.pop_back();
                if (t.Valid(target))
                {
                    v->forward.push_back(v->focus);
                    NavigateFocus(v, target);
                    RefreshMain();
                }
            }
            break;
        case CMD_FWD:
            if (v && !v->scanning && !v->forward.empty())
            {
                Tree& t = ActiveTree(v);
                uint32_t target = v->forward.back();
                v->forward.pop_back();
                if (t.Valid(target))
                {
                    v->back.push_back(v->focus);
                    NavigateFocus(v, target);
                    RefreshMain();
                }
            }
            break;
        case CMD_UP:
            if (v && !v->scanning)
            {
                Tree& t = ActiveTree(v);
                if (t.Valid(v->focus) && t.Valid(t.nodes[v->focus].parent))
                {
                    v->back.push_back(v->focus);
                    v->forward.clear();
                    NavigateFocus(v, t.nodes[v->focus].parent);
                    RefreshMain();
                }
            }
            break;
        case CMD_HOME:
            if (v && !v->scanning)
            {
                Tree& t = ActiveTree(v);
                if (t.Valid(t.root) && v->focus != t.root)
                {
                    v->back.push_back(v->focus);
                    v->forward.clear();
                    NavigateFocus(v, t.root);
                    RefreshMain();
                }
            }
            break;
        case CMD_REFRESH:
            if (v && !v->scanning && !v->isSnapshot) { StartScan(v, v->path); }
            break;
        case CMD_FILTERBAR:
            if (v && !v->scanning && v->tree->Valid(v->tree->root))
            {
                v->filterVisible = !v->filterVisible;
                v->hover = Node::kNone;
                v->mouseX = -1;
                if (v->editFilter)
                {
                    ShowWindow(v->editFilter, v->filterVisible ? SW_SHOW : SW_HIDE);
                    if (v->filterVisible)
                    {
                        SetFocus(v->editFilter);
                        SendMessageW(v->editFilter, EM_SETSEL, 0, -1);
                    }
                    else if (v->hwnd)
                    {
                        SetFocus(v->hwnd);
                    }
                }
                RelayoutView(v);
                InvalidateRect(v->hwnd, nullptr, TRUE);
                RefreshMain();
            }
            break;
        case CMD_STOP:
            if (CanStopScan(v))
            {
                v->scanJob->progress.RequestCancel();
                v->status = ss::i18n::T(L"log.scan_stop_req");
                LogLine(ss::i18n::T(L"log.scan_stop_req"));
                RefreshMain();
            }
            break;
        case CMD_DETAIL_PLUS:
            if (g_cfg.initialDetailLevel < 15)
            {
                g_cfg.initialDetailLevel = std::min(15, g_cfg.initialDetailLevel + 1);
                ++g_layoutRevision;
                if (v) RelayoutView(v);
                RefreshMain();
                LogLine(std::wstring(ss::i18n::T(L"log.detail_level")) + std::to_wstring(g_cfg.initialDetailLevel));
            }
            break;
        case CMD_DETAIL_MINUS:
            if (g_cfg.initialDetailLevel > 1)
            {
                g_cfg.initialDetailLevel = std::max(1, g_cfg.initialDetailLevel - 1);
                ++g_layoutRevision;
                if (v) RelayoutView(v);
                RefreshMain();
                LogLine(std::wstring(ss::i18n::T(L"log.detail_level")) + std::to_wstring(g_cfg.initialDetailLevel));
            }
            break;
        case CMD_STYLE:
            g_cfg.initialStyle = (g_cfg.initialStyle == L"File Classes") ? L"Flat Colors" : L"File Classes";
            if (v) RelayoutView(v);
            RefreshMain();
            LogLine(std::wstring(ss::i18n::T(L"log.style")) + g_cfg.initialStyle);
            break;
        case CMD_FREE:
            g_cfg.showFreeSpace = !g_cfg.showFreeSpace;
            ++g_layoutRevision;
            if (v) RelayoutView(v);
            RefreshMain();
            break;
        case CMD_UNKNOWN:
            g_cfg.showUnknownSpace = !g_cfg.showUnknownSpace;
            ++g_layoutRevision;
            if (v) RelayoutView(v);
            RefreshMain();
            break;
        case CMD_LOG: ShowLogWindow(g_main); break;
        case CMD_HELP:        ss::ui::ShowHelpDialog(g_main, ss::ui::HelpTab::QuickStart, g_dpi, g_pal.dark); break;
        case CMD_HELP_FILTER: ss::ui::ShowHelpDialog(g_main, ss::ui::HelpTab::Filter,     g_dpi, g_pal.dark); break;
        case CMD_HELP_TAG:    ss::ui::ShowHelpDialog(g_main, ss::ui::HelpTab::Filter,     g_dpi, g_pal.dark); break;
        case CMD_HELP_CLI:    ss::ui::ShowHelpDialog(g_main, ss::ui::HelpTab::Cli,        g_dpi, g_pal.dark); break;
        case CMD_HELP_MCP:    ss::ui::ShowHelpDialog(g_main, ss::ui::HelpTab::Mcp,        g_dpi, g_pal.dark); break;
        case CMD_TAG1: case CMD_TAG2: case CMD_TAG3: case CMD_TAG4:
            if (v && !v->scanning)
            {
                Tree& t = EditTree(v->usingFiltered ? v->filtered : v->tree);
                if (t.Valid(v->selected))
                {
                    uint8_t tag = (uint8_t)(cmd - CMD_TAG1 + 1);
                    auto& selected = t.nodes[v->selected];
                    selected.tag = (selected.tag == tag) ? 0 : tag;
                    if (v->usingFiltered) EditTree(v->tree).nodes[v->filterSources[v->selected]].tag = selected.tag;
                    if (v->filterJob || UsesTagFilter(v)) RebuildFilter(v);
                    else RefreshMain();
                }
            }
            break;
        case CMD_TAG0:
            if (v && !v->scanning)
            {
                for (auto& n : EditTree(v->tree).nodes) n.tag = 0;
                if (v->filterJob || UsesTagFilter(v)) RebuildFilter(v);
                else
                {
                    for (auto& n : EditTree(v->filtered).nodes) n.tag = 0;
                    RefreshMain();
                }
            }
            break;
    }
}

// ---------------------------------------------------------------- main proc
static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    // Forward menu messages ONLY while a Shell IContextMenu is actively tracking.
    if (g_shellCm3 && (msg == WM_INITMENUPOPUP || msg == WM_DRAWITEM ||
                       msg == WM_MEASUREITEM || msg == WM_MENUCHAR))
    {
        LRESULT lr = 0;
        if (SUCCEEDED(g_shellCm3->HandleMenuMsg2(msg, wp, lp, &lr)))
            return lr;
    }
    else if (g_shellCm2 && (msg == WM_INITMENUPOPUP || msg == WM_DRAWITEM || msg == WM_MEASUREITEM))
    {
        if (SUCCEEDED(g_shellCm2->HandleMenuMsg(msg, wp, lp)))
            return (msg == WM_INITMENUPOPUP) ? 0 : TRUE;
    }

    switch (msg)
    {
        case WM_CREATE:
        {
            g_main = hwnd;
            g_settingsButton = CreateWindowExW(0, WC_BUTTONW, ss::i18n::T(L"tb.config"),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(CMD_CONFIG)), GetModuleHandleW(nullptr), nullptr);
            if (g_settingsButton) SetWindowSubclass(g_settingsButton, SettingsButtonProc, 1, 0);
            SetTimer(hwnd, 9, 400, nullptr);
            return 0;
        }
        case WM_DRAWITEM:
        {
            const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (!item || item->CtlID != CMD_CONFIG) break;
            Fill(item->hDC, item->rcItem, g_pal.toolbar);
            const wchar_t glyph = g_hasIconFont && HasGlyph(0xE713, g_fontIcon) ? 0xE713 : 0;
            DrawToolbarButton(item->hDC, item->rcItem, CMD_CONFIG, L"⚙", glyph, true, true,
                              g_toolHoverId == CMD_CONFIG, (item->itemState & ODS_SELECTED) != 0);
            if ((item->itemState & ODS_FOCUS) && !(item->itemState & ODS_NOFOCUSRECT))
                Frame(item->hDC, item->rcItem, g_pal.accent);
            return TRUE;
        }
        case WM_MOVE:
        case WM_CANCELMODE:
            HideToolbarTip(hwnd);
            break;
        case WM_ACTIVATEAPP:
            if (!wp) HideToolbarTip(hwnd);
            break;
        case WM_SIZE:
            LayoutMain(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_WINDOWPOSCHANGED:
        {
            LRESULT r = DefWindowProcW(hwnd, msg, wp, lp);
            RECT crc;
            if (GetClientRect(hwnd, &crc) &&
                (crc.right != g_lastClientW || crc.bottom != g_lastClientH))
            {
                g_lastClientW = crc.right;
                g_lastClientH = crc.bottom;
                LayoutMain(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return r;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT crc;
            GetClientRect(hwnd, &crc);
            if (g_lastClientW != crc.right || g_lastClientH != crc.bottom)
            {
                g_lastClientW = crc.right;
                g_lastClientH = crc.bottom;
                LayoutMain(hwnd);
            }
            PaintMain(hwnd, dc, ps.rcPaint);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case kTreeJobReady:
            FinishTreeJobs();
            return 0;
        case WM_COMMAND:
            DoCommand(LOWORD(wp));
            return 0;
        case WM_TIMER:
            if (wp == kDriveRefreshTimer) { UpdateDriveRows(hwnd); return 0; }
            if (wp == 10) { ShowToolbarTip(hwnd); return 0; }
            if (wp == 9)
            {
                std::erase_if(g_closedJobs, [](const auto& job) { return job->Ready(); });
                FinishTreeJobs();
                if (!g_main) return 0;
                for (const auto& view : g_views) ReconcileLiveView(view.get());
                RECT crc;
                if (GetClientRect(hwnd, &crc) &&
                    (crc.right != g_lastClientW || crc.bottom != g_lastClientH))
                {
                    g_lastClientW = crc.right;
                    g_lastClientH = crc.bottom;
                    LayoutMain(hwnd);
                }
                if (!g_statusNotice.empty() && GetTickCount64() >= g_statusNoticeUntil)
                {
                    g_statusNotice.clear();
                    InvalidateRect(hwnd, &g_rcStatus, FALSE);
                }
                return 0;
            }
            break;
        case WM_DEVICECHANGE:
            if ((wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) && lp)
            {
                const auto* header = reinterpret_cast<const DEV_BROADCAST_HDR*>(lp);
                if (header->dbch_devicetype == DBT_DEVTYP_VOLUME && header->dbch_size >= sizeof(DEV_BROADCAST_VOLUME))
                {
                    const auto* volume = reinterpret_cast<const DEV_BROADCAST_VOLUME*>(lp);
                    if (volume->dbcv_unitmask) QueueDriveRefresh(hwnd, volume->dbcv_unitmask, 160);
                }
            }
            break;
        case WM_SETTINGCHANGE:
            if (g_cfg.followSystemTheme && lp && _wcsicmp((const wchar_t*)lp, L"ImmersiveColorSet") == 0)
            {
                bool sysDark = QuerySystemDarkMode();
                if (sysDark != g_pal.dark) ApplyEffectiveTheme();
            }
            break;
        case WM_DROPFILES:
        {
            HDROP hDrop = (HDROP)wp;
            UINT count = DragQueryFileW(hDrop, 0xFFFFFFFFu, nullptr, 0);
            for (UINT i = 0; i < count; ++i)
            {
                UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
                if (len == 0 || len > 4000) continue;
                std::wstring p(len + 1, L'\0');
                DragQueryFileW(hDrop, i, p.data(), len + 1);
                p.resize(len);
                DWORD attrs = GetFileAttributesW(p.c_str());
                if (attrs == INVALID_FILE_ATTRIBUTES) continue;
                if (attrs & FILE_ATTRIBUTE_DIRECTORY)
                {
                    OpenScanView(p, L"");
                }
                else
                {
                    std::wstring low = Lowercase(p);
                    if (low.ends_with(L".ssx") || low.ends_with(L".sns") || low.ends_with(L".du"))
                        OpenSnapshotView(p);
                }
            }
            DragFinish(hDrop);
            return 0;
        }
        case WM_XBUTTONUP:
        {
            WORD btn = GET_XBUTTON_WPARAM(wp);
            if (btn == XBUTTON1) { DoCommand(CMD_BACK); return TRUE; }
            if (btn == XBUTTON2) { DoCommand(CMD_FWD); return TRUE; }
            return 0;
        }
        case WM_LBUTTONDOWN:
        {
            HideToolbarTip(hwnd);
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (const auto& t : g_toolHits)
            {
                if (PtInRect(&t.rect, p))
                {
                    if (!t.enabled) return 0;
                    g_toolPressId = t.id;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, &g_rcToolbar, FALSE);
                    return 0;
                }
            }
            for (const auto& t : g_tabHits)
            {
                if (!PtInRect(&t.rect, p)) continue;
                if (t.close)
                {
                    g_tabPressIdx = t.index;
                    g_tabPressClose = true;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, &g_rcTabs, FALSE);
                    return 0;
                }
                ShowView(t.index == 0 ? -1 : t.index - 1);
                return 0;
            }
            return 0;
        }
        case WM_LBUTTONUP:
        {
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (g_toolPressId != 0)
            {
                int pressed = g_toolPressId;
                g_toolPressId = 0;
                if (GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, &g_rcToolbar, FALSE);
                for (const auto& t : g_toolHits)
                {
                    if (t.id == pressed && t.enabled && PtInRect(&t.rect, p))
                    {
                        DoCommand(pressed);
                        break;
                    }
                }
                return 0;
            }
            if (g_tabPressIdx >= 0)
            {
                int idx = g_tabPressIdx;
                bool wasClose = g_tabPressClose;
                g_tabPressIdx = -1;
                g_tabPressClose = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, &g_rcTabs, FALSE);
                if (wasClose)
                {
                    for (const auto& t : g_tabHits)
                    {
                        if (t.close && t.index == idx && PtInRect(&t.rect, p))
                        {
                            if (idx > 0) CloseView(idx - 1);
                            break;
                        }
                    }
                }
                return 0;
            }
            return 0;
        }
        case WM_MBUTTONUP:
        {
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (PtInRect(&g_rcTabs, p))
            {
                for (const auto& t : g_tabHits)
                {
                    if (!t.close && t.index > 0 && PtInRect(&t.rect, p))
                    {
                        CloseView(t.index - 1);
                        return 0;
                    }
                }
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (g_toolPressId != 0 || g_tabPressIdx >= 0)
            {
                g_toolPressId = 0;
                g_tabPressIdx = -1;
                g_tabPressClose = false;
                InvalidateRect(hwnd, &g_rcToolbar, FALSE);
                InvalidateRect(hwnd, &g_rcTabs, FALSE);
            }
            return 0;
        case WM_MOUSEMOVE:
        {
            if (!g_mainTrackMouse)
            {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                g_mainTrackMouse = true;
            }
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            int nextHover = 0;
            if (PtInRect(&g_rcToolbar, p))
            {
                for (const auto& t : g_toolHits)
                {
                    if (PtInRect(&t.rect, p)) { nextHover = t.id; break; }
                }
            }
            int nextTabHover = -1;
            bool nextTabClose = false;
            if (PtInRect(&g_rcTabs, p))
            {
                for (const auto& t : g_tabHits)
                {
                    if (PtInRect(&t.rect, p))
                    {
                        nextTabHover = t.index;
                        nextTabClose = t.close;
                        break;
                    }
                }
            }
            if (nextHover != g_toolHoverId)
            {
                g_toolHoverId = nextHover;
                ArmToolbarTip(hwnd, nextHover);
                InvalidateRect(hwnd, &g_rcToolbar, FALSE);
            }
            if (nextTabHover != g_tabHoverIdx || nextTabClose != g_tabHoverClose)
            {
                g_tabHoverIdx = nextTabHover;
                g_tabHoverClose = nextTabClose;
                InvalidateRect(hwnd, &g_rcTabs, FALSE);
                InvalidateRect(hwnd, &g_rcStatus, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_mainTrackMouse = false;
            if (g_toolHoverId != CMD_CONFIG || !g_settingsButton)
            {
                g_toolHoverId = 0;
                HideToolbarTip(hwnd);
                InvalidateRect(hwnd, &g_rcToolbar, FALSE);
            }
            if (g_tabHoverIdx != -1)
            {
                g_tabHoverIdx = -1;
                g_tabHoverClose = false;
                InvalidateRect(hwnd, &g_rcTabs, FALSE);
                InvalidateRect(hwnd, &g_rcStatus, FALSE);
            }
            return 0;
        case WM_DPICHANGED:
        {
            int newDpi = HIWORD(wp);
            g_dpi = newDpi > 0 ? newDpi : 96;
            RebuildFonts();
            for (auto& vp : g_views)
            {
                if (vp->editFilter) SendMessageW(vp->editFilter, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
            }
            RefreshAuxWindows(false);
            RECT* r = (RECT*)lp;
            if (r)
                SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            LayoutMain(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_SYSKEYDOWN:
        {
            if (lp & (1 << 29)) // Alt held
            {
                if (wp == VK_LEFT)  { DoCommand(CMD_BACK); return 0; }
                if (wp == VK_RIGHT) { DoCommand(CMD_FWD);  return 0; }
                if (wp == VK_UP)    { DoCommand(CMD_UP);   return 0; }
                if (wp == VK_DOWN && !g_overflowTools.empty()) { DoCommand(CMD_MORE); return 0; }
            }
            break;
        }
        case WM_KEYDOWN:
        {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (ctrl)
            {
                switch (wp)
                {
                    case 'N': DoCommand(CMD_NEW); return 0;
                    case 'O': DoCommand(CMD_OPEN_FOLDER); return 0;
                    case 'W': DoCommand(CMD_CLOSE_TAB); return 0;
                    case 'C': DoCommand(CMD_COPY_PATH); return 0;
                    case VK_OEM_COMMA: DoCommand(CMD_CONFIG); return 0;
                    case VK_TAB:
                    {
                        int total = 1 + (int)g_views.size();
                        if (total > 1)
                        {
                            int cur = g_showStart ? 0 : (g_activeView + 1);
                            int next = (cur + (shift ? -1 : 1) + total) % total;
                            ShowView(next == 0 ? -1 : next - 1);
                        }
                        return 0;
                    }
                    case VK_HOME: DoCommand(CMD_HOME); return 0;
                    case VK_UP: DoCommand(CMD_UP); return 0;
                    case VK_OEM_PLUS: case VK_ADD: DoCommand(CMD_DETAIL_PLUS); return 0;
                    case VK_OEM_MINUS: case VK_SUBTRACT: DoCommand(CMD_DETAIL_MINUS); return 0;
                    case 'F': DoCommand(CMD_FREE); return 0;
                    case 'L': DoCommand(CMD_FILTERBAR); return 0;
                    case 'U': DoCommand(CMD_UNKNOWN); return 0;
                    case 'T': DoCommand(CMD_STYLE); return 0;
                    case '1': DoCommand(CMD_TAG1); return 0;
                    case '2': DoCommand(CMD_TAG2); return 0;
                    case '3': DoCommand(CMD_TAG3); return 0;
                    case '4': DoCommand(CMD_TAG4); return 0;
                    case '0': DoCommand(CMD_TAG0); return 0;
                }
            }
            if (wp == VK_F5) { DoCommand(CMD_REFRESH); return 0; }
            if (wp == VK_F1) { DoCommand(CMD_HELP); return 0; }
            if (wp == VK_F6 && g_settingsButton) { SetFocus(g_settingsButton); return 0; }
            if (wp == VK_BACK) { DoCommand(shift ? CMD_FWD : CMD_BACK); return 0; }
            if (wp == VK_ESCAPE)
            {
                if (ViewState* v = g_showStart ? nullptr : CurrentView(); v && v->scanning)
                {
                    DoCommand(CMD_STOP);
                    return 0;
                }
            }
            if (wp == VK_RETURN)
            {
                if (ViewState* v = g_showStart ? nullptr : CurrentView(); v && ViewHasTreemapContent(v))
                {
                    Tree& t = ActiveTree(v);
                    if (t.Valid(v->selected) && t.nodes[v->selected].IsFolder())
                    {
                        v->back.push_back(v->focus);
                        v->forward.clear();
                        NavigateFocus(v, v->selected);
                        RefreshMain();
                        return 0;
                    }
                }
            }
            return 0;
        }
        case WM_CLOSE:
            for (auto& v : g_views) RetireScanJob(v.get());
            if (g_log && IsWindow(g_log)) DestroyWindow(g_log);
            DestroyWindow(hwnd);
            g_views.clear();
            g_activeView = -1;
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 9);
            KillTimer(hwnd, kDriveRefreshTimer);
            g_driveRefresh.reset();
            HideToolbarTip(hwnd);
            if (g_toolbarTip) DestroyWindow(g_toolbarTip);
            g_toolbarTip = nullptr;
            g_settingsButton = nullptr;
            g_start = nullptr;
            g_main = nullptr;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- dialogs
static void ApplyThemeToEditWindow(HWND hwnd, HWND edit)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    ApplyDwmChrome(hwnd);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (edit && IsWindow(edit))
    {
        SetWindowTheme(edit, g_pal.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        UpdateViewerFont(hwnd, edit);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int pad = ViewerPad(hwnd);
        int w = std::max(0, (int)rc.right - (pad + 1) * 2);
        int h = std::max(0, (int)rc.bottom - (pad + 1) * 2);
        SetWindowPos(edit, nullptr, pad + 1, pad + 1, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    RedrawWindow(hwnd, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
}

static void RefreshAuxWindows(bool updateText)
{
    if (g_log && IsWindow(g_log))
    {
        if (updateText) SetWindowTextW(g_log, ss::i18n::T(L"log.title"));
        ApplyThemeToEditWindow(g_log, g_logEdit);
    }
}

static void StartExport(ViewState* v, const ExportConfig& cfg, const std::wstring& path, bool automatic)
{
    const std::shared_ptr<const Tree> tree = v->usingFiltered ? v->filtered : v->tree;
    if (v->filterJob || g_exportJob || !tree->Valid(tree->root)) return;
    auto job = std::make_unique<TreeJob>();
    auto result = std::make_shared<ExportResult>();
    job->work = [tree, result, cfg, path, classes = g_cfg.classes](TreeJob&)
    {
        *result = ExportRun(*tree, tree->root, cfg, classes, path, nullptr);
    };
    job->finish = [result, path, automatic](TreeJob&)
    {
        using ss::i18n::T;
        g_exportJob = nullptr;
        RefreshMain();
        const wchar_t* log = automatic
            ? (result->ok ? L"log.auto_export_done" : L"log.auto_export_failed")
            : (result->ok ? L"log.export_done" : L"log.export_failed");
        LogLine(std::wstring(T(log)) + path, result->ok ? LogLevel::Info : LogLevel::Error);
        if (!automatic && g_main)
        {
            auto msg = std::wstring(T(result->ok ? L"export.done_msg" : L"export.fail_msg")) + path;
            MessageBoxW(g_main, msg.c_str(), T(L"export.title"),
                        MB_OK | (result->ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
    };
    g_exportJob = StartTreeJob(std::move(job));
    RefreshMain();
}

static void ShowExportDlg(HWND owner)
{
    using ss::i18n::T;
    ViewState* v = CurrentView();
    if (!v || v->scanning || !v->tree->Valid(v->tree->root))
    {
        MessageBoxW(owner, T(L"export.no_view"), T(L"export.title"), MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (g_cfg.exports.empty()) return;

    std::vector<PopupMenuItem> items;
    items.reserve(g_cfg.exports.size());
    for (size_t i = 0; i < g_cfg.exports.size(); ++i)
        items.push_back({ (int)(i + 1), g_cfg.exports[i].name, L"", false, false, true });

    POINT pt{ 0, 0 };
    GetCursorPos(&pt);                 // open where the user clicked, not at the window corner
    int sel = TrackCustomPopupMenu(owner, items, pt, nullptr, -1, nullptr);
    if (sel <= 0 || (size_t)(sel - 1) >= g_cfg.exports.size()) return;
    const ExportConfig cfg = g_cfg.exports[(size_t)(sel - 1)];

    std::wstring defName = cfg.preferredFileName + cfg.preferredExtension;
    std::vector<wchar_t> fileBuf(4096, L'\0');
    wcsncpy_s(fileBuf.data(), fileBuf.size(), defName.c_str(), _TRUNCATE);

    std::wstring filter = MakeFileFilter({
        { T(L"dlg.export_filter_txt"), L"*.txt" },
        { T(L"dlg.export_filter_csv"), L"*.csv" },
        { T(L"dlg.export_filter_all"), L"*.*" },
    });

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = (DWORD)fileBuf.size();
    ofn.lpstrDefExt = L"txt";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;

    // Re-fetch current view safely after modal file dialog
    v = g_showStart ? nullptr : CurrentView();
    if (!v || v->scanning) return;
    StartExport(v, cfg, fileBuf.data(), false);
}

// ---------------------------------------------------------------- startup / command line
struct CmdRequest { bool load; std::wstring target; std::wstring filter, exportName, exportPath; };

static void DoAutoExport(ViewState* v, const std::wstring& name, const std::wstring& path)
{
    using ss::i18n::T;
    for (auto& e : g_cfg.exports)
    {
        if (_wcsicmp(e.name.c_str(), name.c_str()) != 0) continue;
        StartExport(v, e, path, true);
        return;
    }
    std::wstring warn = std::wstring(T(L"export.cfg_not_found")) + name;
    MessageBoxW(g_main, warn.c_str(), T(L"export.title"), MB_OK | MB_ICONWARNING);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int show)
{
    (void)cmdLine;
    bool oleInited = SUCCEEDED(OleInitialize(nullptr));
    {
        using SetCtxFn = BOOL (WINAPI*)(void*);
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto setCtx = user32 ? std::bit_cast<SetCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")) : nullptr;
        if (setCtx) setCtx((void*)-4);   // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        else SetProcessDPIAware();
    }
    InitCommonControls();

    HDC screen = GetDC(nullptr);
    if (screen)
    {
        g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
        ReleaseDC(nullptr, screen);
    }
    if (g_dpi <= 0) g_dpi = 96;

    g_cfg = AppConfig::Default();
    std::wstring exeBuf(4096, L'\0');
    DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf.data(), (DWORD)exeBuf.size());
    std::wstring exeDir = (exeLen > 0 && exeLen < exeBuf.size()) ? exeBuf.substr(0, exeLen) : L"";
    size_t slash = exeDir.find_last_of(L'\\');
    if (slash != std::wstring::npos) exeDir = exeDir.substr(0, slash);
    std::wstring newCfgPath = exeDir.empty() ? L"NeoSnifferConfig.xml" : (exeDir + L"\\NeoSnifferConfig.xml");
    std::wstring legacyCfgPath = exeDir.empty() ? L"SpaceSnifferConfig.xml" : (exeDir + L"\\SpaceSnifferConfig.xml");
    g_configFile = ReadConfigFileState(newCfgPath);
    if (!g_cfg.Load(newCfgPath))
    {
        g_cfg.Load(legacyCfgPath);
        g_cfg.path = newCfgPath;
    }
    g_treemapDirect2D = g_cfg.treemapDirect2D;
    // first run (or migrated from legacy config): persist to NeoSnifferConfig.xml
    if (!g_configFile.exists) SaveGuiConfig();

    g_isElevated = IsProcessElevated();
    bool startupRunasFailed = false;
    DWORD startupRunasErr = ERROR_SUCCESS;
    if (g_cfg.alwaysRunAsAdmin && !g_isElevated)
    {
        if (RelaunchElevated(nullptr, &startupRunasErr))
        {
            if (oleInited) OleUninitialize();
            return 0;
        }
        // P1: UAC cancelled or elevation failed -> continue cleanly as non-elevated.
        startupRunasFailed = true;
    }

    ss::i18n::Init(g_cfg.language);
    InitIconFont();
    InitTheme(EffectiveDarkMode());
    RebuildFonts();

    HICON hIconBig = LoadIconW(inst, MAKEINTRESOURCEW(1));
    HICON hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                      LR_DEFAULTCOLOR | LR_SHARED);
    if (!hIconSm) hIconSm = hIconBig;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = inst;
    wc.hIcon = hIconBig;
    wc.hIconSm = hIconSm;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kMainClass;
    RegisterClassExW(&wc);

    wc.hIcon = nullptr;
    wc.hIconSm = nullptr;
    wc.lpfnWndProc = ViewProc;
    wc.lpszClassName = kViewClass;
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);

    wc.lpfnWndProc = CanvasProc;
    wc.lpszClassName = kCanvasClass;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);

    wc.lpfnWndProc = StartProc;
    wc.lpszClassName = kStartClass;
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);

    wc.lpfnWndProc = PopupMenuProc;
    wc.lpszClassName = kPopupMenuClass;
    wc.style = CS_DROPSHADOW;
    wc.hbrBackground = nullptr;
    RegisterClassExW(&wc);

    wc.lpfnWndProc = ToolbarTipProc;
    wc.lpszClassName = kToolbarTipClass;
    RegisterClassExW(&wc);

    wc.hIcon = hIconBig;
    wc.hIconSm = hIconSm;
    wc.lpfnWndProc = LogProc;
    wc.lpszClassName = kLogClass;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int winW = std::min((int)(work.right - work.left) - S(40), S(1240));
    int winH = std::min((int)(work.bottom - work.top) - S(40), S(800));
    int winX = work.left + ((work.right - work.left) - winW) / 2;
    int winY = work.top + ((work.bottom - work.top) - winH) / 2;
    HWND main = CreateWindowExW(0, kMainClass, AppTitle(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                winX, winY, winW, winH, nullptr, nullptr, inst, nullptr);
    if (!main)
    {
        CleanupGlobalGdi();
        if (oleInited) OleUninitialize();
        return 1;
    }

    if (hIconBig) SendMessageW(main, WM_SETICON, ICON_BIG, (LPARAM)hIconBig);
    if (hIconSm)  SendMessageW(main, WM_SETICON, ICON_SMALL, (LPARAM)hIconSm);

    ApplyDwmChrome(main, true);
    DragAcceptFiles(main, TRUE);
    ShowWindow(main, show);
    UpdateWindow(main);
    {
        RECT crc;
        GetClientRect(main, &crc);
        g_lastClientW = crc.right;
        g_lastClientH = crc.bottom;
    }

    // start page
    g_start = CreateWindowExW(0, kStartClass, L"", WS_CHILD | WS_VISIBLE, 0, 0, 100, 100, main, nullptr, inst, nullptr);
    LayoutMain(main);
    ShowView(-1);
    LogLine(ss::i18n::T(L"log.started"));
    if (startupRunasFailed)
    {
        if (startupRunasErr == ERROR_CANCELLED)
            LogLine(ss::i18n::T(L"log.runas_cancelled"));
        else
            LogLine(std::wstring(ss::i18n::T(L"log.runas_failed")) + std::to_wstring(startupRunasErr) + L")");
    }
    if (g_cfg.shellIntegration)
        SyncShellIntegration(true, false);

    // ---- command line ----
    std::vector<std::wstring> args;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv)
        {
            for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
            LocalFree(argv);
        }
    }
    auto sanitizeCliPath = [](std::wstring s) -> std::wstring
    {
        // Explorer expands "%V" for a drive root as "C:\", and CommandLineToArgvW
        // parses the trailing \" as a literal quote (yielding C:"). Restore the backslash.
        if (!s.empty() && s.back() == L'"')
            s.back() = L'\\';
        return s;
    };
    bool autoClose = false;
    std::vector<CmdRequest> requests;
    for (size_t i = 0; i < args.size(); ++i)
    {
        std::wstring a = Lowercase(args[i]);
        if (a == L"scan" || a == L"path") { if (i + 1 < args.size()) { CmdRequest r{}; r.load = false; r.target = sanitizeCliPath(args[++i]); requests.push_back(r); } }
        else if (a == L"load") { if (i + 1 < args.size()) { CmdRequest r{}; r.load = true; r.target = sanitizeCliPath(args[++i]); requests.push_back(r); } }
        else if (a == L"filter") { if (i + 1 < args.size() && !requests.empty()) requests.back().filter = args[++i]; else if (i + 1 < args.size()) ++i; }
        else if (a == L"export")
        {
            if (i + 2 < args.size() && !requests.empty()) { requests.back().exportName = args[++i]; requests.back().exportPath = args[++i]; }
            else i = std::min(args.size(), i + 2);
        }
        else if (a == L"autoclose") autoClose = true;
        else if (a == L"help" || a == L"/?" || a == L"-h")
        {
            ss::ui::ShowHelpDialog(main, ss::ui::HelpTab::Cli, g_dpi, g_pal.dark);
        }
        else if (!a.empty() && a[0] != L'-' && a[0] != L'/')
        {
            CmdRequest r{};
            std::wstring p = sanitizeCliPath(args[i]);
            DWORD attrs = GetFileAttributesW(p.c_str());
            r.load = attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
            r.target = std::move(p);
            requests.push_back(r);
        }
    }
    bool quitting = false;
    for (auto& r : requests)
    {
        ViewState* opened = OpenScanView(r.target, r.filter, r.load);
        if (opened && !r.exportName.empty())
        {
            HWND viewWindow = opened->hwnd;
            bool exportStarted = false;
            while (g_main)
            {
                auto view = std::find_if(g_views.begin(), g_views.end(),
                    [viewWindow](const auto& v) { return v->hwnd == viewWindow; });
                if (view == g_views.end()) break;
                if (!g_exportJob && !(*view)->scanning && !(*view)->filterJob)
                {
                    if (exportStarted) break;
                    DoAutoExport(view->get(), r.exportName, r.exportPath);
                    if (!g_exportJob) break;
                    exportStarted = true;
                }
                MsgWaitForMultipleObjects(0, nullptr, FALSE, INFINITE, QS_ALLINPUT);
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
                {
                    if (m.message == WM_QUIT)
                    {
                        PostQuitMessage((int)m.wParam);
                        quitting = true;
                        break;
                    }
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
                if (quitting) break;
            }
        }
        if (quitting || !g_main) break;
    }
    if (autoClose && g_main && !quitting)
    {
        PostMessageW(main, WM_CLOSE, 0, 0);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    for (auto& v : g_views) RetireScanJob(v.get());
    g_views.clear();
    SaveGuiConfig();
    CleanupGlobalGdi();
    if (oleInited) OleUninitialize();
    // Windows have closed. Let any remaining synchronous filesystem calls unwind.
    g_closedJobs.clear();
    g_treeJobs.clear();
    return 0;
}
