// ============================================================================
// NeoSniffer Unified Help & MCP Guide Dialog (Pure GDI, Sharp Precision Style)
// ============================================================================

#include "ui_help.h"
#include "ui_theme.h"
#include "i18n.h"

#include <windowsx.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cwchar>
#include <initializer_list>
#include <string>
#include <vector>

namespace ss::ui {

bool CopyTextToClipboard(HWND owner, const std::wstring& text)
{
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) return false;
    void* dst = GlobalLock(mem);
    if (!dst)
    {
        GlobalFree(mem);
        return false;
    }
    memcpy(dst, text.c_str(), bytes);
    GlobalUnlock(mem);
    bool copied = false;
    if (OpenClipboard(owner))
    {
        copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem);
        CloseClipboard();
    }
    if (!copied) GlobalFree(mem);
    return copied;
}

std::wstring ResolveMcpExePath(bool& outExists)
{
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)_countof(buf));
    std::wstring dir(buf, n);
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir.resize(slash + 1);
    else dir.clear();
    std::wstring mcp = dir + L"NeoSniffer.Mcp.exe";
    DWORD attr = GetFileAttributesW(mcp.c_str());
    outExists = (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
    return mcp;
}

namespace {

constexpr int kTabCount = static_cast<int>(HelpTab::Count);
constexpr UINT_PTR kCopyResetTimerId = 101;
constexpr const wchar_t* kCodeViewportClass = L"NeoSnifferHelpCodeViewport";

struct HelpPalette
{
    COLORREF bg;
    COLORREF panel;
    COLORREF panelAlt;
    COLORREF codeBg;
    COLORREF border;
    COLORREF borderStrong;
    COLORREF text;
    COLORREF textMuted;
    COLORREF accent;
    COLORREF accentHover;
    COLORREF accentPressed;
    COLORREF accentTint;
    COLORREF accentBorder;
    COLORREF okBg;
    COLORREF okBorder;
    COLORREF okText;
    COLORREF warnBg;
    COLORREF warnBorder;
    COLORREF warnText;
};

HelpPalette MakeHelpPalette(bool dark)
{
    if (dark)
    {
        return HelpPalette{
            kDarkChrome,           // bg
            RGB(0x22, 0x22, 0x27), // panel
            RGB(0x2A, 0x2A, 0x31), // panelAlt
            RGB(0x16, 0x16, 0x1B), // codeBg
            RGB(0x39, 0x39, 0x43), // border
            RGB(0x58, 0x58, 0x66), // borderStrong
            RGB(0xEC, 0xEC, 0xF0), // text
            RGB(0xA8, 0xAA, 0xB4), // textMuted
            RGB(0x4C, 0x9A, 0xFF), // accent
            RGB(0x66, 0xA9, 0xFF), // accentHover
            RGB(0x3B, 0x87, 0xEB), // accentPressed
            RGB(0x1D, 0x30, 0x48), // accentTint
            RGB(0x35, 0x66, 0xA3), // accentBorder
            RGB(0x18, 0x2E, 0x22), // okBg
            RGB(0x2E, 0x6B, 0x49), // okBorder
            RGB(0x6E, 0xE7, 0xA0), // okText
            RGB(0x33, 0x28, 0x16), // warnBg
            RGB(0x8C, 0x67, 0x24), // warnBorder
            RGB(0xF6, 0xC9, 0x67), // warnText
        };
    }
    return HelpPalette{
        kLightChrome,           // bg
        RGB(0xFF, 0xFF, 0xFF), // panel
        RGB(0xEC, 0xEE, 0xF2), // panelAlt
        RGB(0xF0, 0xF2, 0xF6), // codeBg
        RGB(0xCF, 0xD4, 0xDC), // border
        RGB(0x8C, 0x95, 0xA4), // borderStrong
        RGB(0x1B, 0x1D, 0x22), // text
        RGB(0x52, 0x58, 0x64), // textMuted
        RGB(0x1F, 0x6F, 0xEB), // accent
        RGB(0x19, 0x5F, 0xD0), // accentHover
        RGB(0x16, 0x52, 0xB5), // accentPressed
        RGB(0xE0, 0xEC, 0xFC), // accentTint
        RGB(0x7A, 0xAA, 0xF0), // accentBorder
        RGB(0xE8, 0xF7, 0xEE), // okBg
        RGB(0x76, 0xC4, 0x96), // okBorder
        RGB(0x14, 0x6C, 0x3B), // okText
        RGB(0xFE, 0xF6, 0xE6), // warnBg
        RGB(0xE0, 0xB2, 0x5C), // warnBorder
        RGB(0x8A, 0x58, 0x0A), // warnText
    };
}

std::wstring EscapeJsonPath(const std::wstring& path)
{
    std::wstring out;
    out.reserve(path.size() + 16);
    for (wchar_t c : path)
    {
        if (c == L'\\') out += L"\\\\";
        else if (c == L'"') out += L"\\\"";
        else out.push_back(c);
    }
    return out;
}

std::wstring BuildMcpAgentPrompt(const std::wstring& mcpPath, bool en)
{
    if (en)
    {
        return L"Please configure my local read-only NeoSniffer MCP server for disk-space analysis (stdio JSON-RPC 2.0, zero external dependencies; strictly read-only, never modifies or deletes files):\r\n\r\n"
               L"- Server name: neosniffer\r\n"
               L"- Command: " + mcpPath + L"\r\n"
               L"- Args: []\r\n\r\n"
               L"Please follow these steps:\r\n"
               L"1. Check whether the executable exists and whether neosniffer is already registered. Use this client's project or workspace configuration when supported. For Codex, use .codex/config.toml in the trusted project with [mcp_servers.neosniffer] and the command above. Ask which project to use if unclear.\r\n"
               L"2. Ask before adding or changing a global registration. If one already exists, explain that unrelated chats may start their own NeoSniffer processes, and offer to migrate it to the intended project. Preserve other server entries. If you cannot edit the configuration, show me the file and entry to use.\r\n"
               L"3. Tell me where it was configured and whether the client needs a restart or reload. Verify with tool discovery only, then wait for me to choose a drive or folder before scanning.\r\n"
               L"4. Use standard user permissions for directory enumeration. Mention elevation only if I need raw NTFS $MFT access. Present cleanup candidates for manual review.";
    }
    return L"请帮我配置本地的 NeoSniffer 只读磁盘分析 MCP 服务（stdio JSON-RPC 2.0，无外部依赖，所有工具均为只读，不会修改或删除任何文件）：\r\n\r\n"
           L"- 服务名称：neosniffer\r\n"
           L"- 启动命令：" + mcpPath + L"\r\n"
           L"- 启动参数：[]\r\n\r\n"
           L"请按以下方式处理：\r\n"
           L"1. 先检查可执行文件是否存在，以及 neosniffer 是否已注册。客户端支持时，优先使用项目或工作区配置。Codex 使用受信任项目中的 .codex/config.toml，在 [mcp_servers.neosniffer] 下填写上面的启动命令。目标项目不明确时先问我。\r\n"
           L"2. 新增或修改全局注册前先征求我的同意。如果已有全局注册，请说明无关聊天也可能各自启动 NeoSniffer，并建议迁移到目标项目。保留其他 MCP 条目。无法直接编辑时，请给出配置文件位置和应填内容。\r\n"
           L"3. 告诉我配置写到了哪里，以及客户端是否需要重启或重新加载。仅通过工具列表验证接入，等我指定盘符或目录后再扫描。\r\n"
           L"4. 普通用户权限即可枚举目录。仅在我需要 NTFS $MFT 直读时说明提权要求。清理候选只列出供人工复核。";
}

std::wstring BuildMcpConfigJson(const std::wstring& mcpPath)
{
    std::wstring esc = EscapeJsonPath(mcpPath);
    return L"{\r\n"
           L"  \"mcpServers\": {\r\n"
           L"    \"neosniffer\": {\r\n"
           L"      \"command\": \"" + esc + L"\",\r\n"
           L"      \"args\": []\r\n"
           L"    }\r\n"
           L"  }\r\n"
           L"}";
}

void FillRectFast(HDC dc, const RECT& r, COLORREF c)
{
    if (r.right <= r.left || r.bottom <= r.top) return;
    HBRUSH br = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, br);
}

void FrameRectFast(HDC dc, const RECT& r, COLORREF c)
{
    if (r.right <= r.left || r.bottom <= r.top) return;
    HBRUSH br = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, c);
    FrameRect(dc, &r, br);
}

void DrawTextBox(HDC dc, HFONT font, COLORREF col, const std::wstring& txt, RECT r, UINT flags)
{
    if (txt.empty() || r.right <= r.left || r.bottom <= r.top) return;
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, col);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, txt.c_str(), static_cast<int>(txt.size()), &r, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

int MeasureWrappedHeight(HDC dc, HFONT font, const std::wstring& txt, int width)
{
    if (txt.empty() || width <= 8) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    RECT r{ 0, 0, width, 0 };
    DrawTextW(dc, txt.c_str(), static_cast<int>(txt.size()), &r, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
    SelectObject(dc, old);
    return r.bottom;
}

int MeasureTextW(HDC dc, HFONT font, const std::wstring& txt)
{
    if (txt.empty()) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, txt.c_str(), static_cast<int>(txt.size()), &sz);
    SelectObject(dc, old);
    return static_cast<int>(sz.cx);
}

struct HelpFonts
{
    HFONT ui = nullptr;
    HFONT uiBold = nullptr;
    HFONT title = nullptr;
    HFONT heading = nullptr;
    HFONT small = nullptr;
    HFONT mono = nullptr;

    void Destroy()
    {
        auto del = [](HFONT& f) { if (f) { DeleteObject(f); f = nullptr; } };
        del(ui); del(uiBold); del(title); del(heading); del(small); del(mono);
    }

    void Create(int dpi)
    {
        Destroy();
        auto mk = [&](int halfPt, int weight, const wchar_t* face) {
            LOGFONTW lf{};
            lf.lfHeight = -MulDiv(halfPt, dpi, 144);
            lf.lfWeight = weight;
            lf.lfCharSet = DEFAULT_CHARSET;
            lf.lfQuality = CLEARTYPE_QUALITY;
            wcsncpy_s(lf.lfFaceName, LF_FACESIZE, face, _TRUNCATE);
            return CreateFontIndirectW(&lf);
        };
        ui         = mk(19, FW_NORMAL,   L"Segoe UI"); // 9.5 pt
        uiBold     = mk(19, FW_SEMIBOLD, L"Segoe UI"); // 9.5 pt semibold
        title      = mk(24, FW_SEMIBOLD, L"Segoe UI"); // 12 pt semibold
        heading    = mk(21, FW_SEMIBOLD, L"Segoe UI"); // 10.5 pt semibold
        small      = mk(17, FW_NORMAL,   L"Segoe UI"); // 8.5 pt
        mono       = mk(18, FW_NORMAL,   L"Consolas"); // 9 pt mono
    }

    ~HelpFonts() { Destroy(); }
};

struct InteractiveHit
{
    int id = 0;
    RECT rect{};
    std::wstring payload;
};

struct CodeEdit
{
    HWND viewport = nullptr;
    HWND window = nullptr;
    RECT rect{};
    HFONT font = nullptr;
    std::wstring text;
    bool textChanged = false;
};

struct HelpState
{
    HWND hwnd = nullptr;
    int dpi = 96;
    bool dark = true;
    bool en = false;
    HelpPalette pal{};
    HelpFonts fonts;
    HelpTab activeTab = HelpTab::QuickStart;

    std::wstring mcpPath;
    bool mcpExists = false;
    std::wstring mcpPrompt;
    std::wstring mcpJson;

    RECT clientRc{};
    RECT navRc{};
    RECT titleRc{};
    RECT bodyRc{};
    RECT footerRc{};
    RECT closeBtnRc{};
    RECT scrollTrackRc{};
    RECT scrollThumbRc{};
    bool hasScrollbar = false;
    int contentH = 0;
    int scrollY = 0;

    int hoverNav = -1;
    bool hoverClose = false;
    bool pressClose = false;
    int hoverHitId = -1;
    int pressHitId = -1;
    int copiedHitId = -1;
    bool hoverScrollThumb = false;
    bool draggingScroll = false;
    int dragStartY = 0;
    int dragStartScrollY = 0;
    bool trackingMouse = false;
    bool closed = false;

    std::vector<InteractiveHit> hits;
    CodeEdit codeEdits[2]{};
    int codeEditCount = 0;

    int S(int px) const { return MulDiv(px, dpi, 96); }
    int NavW() const { return S(160); }
    int NavItemH() const { return S(30); }
    int PageHeaderH() const { return S(38); }
    int FooterH() const { return S(48); }
    int ScrollbarW() const { return S(8); }

    RECT NavItemRect(int idx) const
    {
        int top = navRc.top + S(10) + idx * NavItemH();
        return RECT{ navRc.left, top, navRc.right, top + NavItemH() };
    }

    int MaxScroll() const
    {
        int viewH = bodyRc.bottom - bodyRc.top;
        return std::max(0, contentH - viewH);
    }

    void ClampScroll()
    {
        scrollY = std::clamp(scrollY, 0, MaxScroll());
    }

    void UpdateChromeRects()
    {
        GetClientRect(hwnd, &clientRc);
        int cw = clientRc.right;
        int ch = clientRc.bottom;
        int navW = NavW();
        int footH = FooterH();
        int headH = PageHeaderH();
        navRc = RECT{ 0, 0, navW, ch - footH };
        titleRc = RECT{ navW + 1, 0, cw, headH };
        bodyRc = RECT{ navW + 1, headH + 1, cw, ch - footH - 1 };
        footerRc = RECT{ 0, ch - footH, cw, ch };
        int btnW = S(84), btnH = S(26);
        int by = footerRc.top + (footH - btnH) / 2;
        closeBtnRc = RECT{ cw - S(16) - btnW, by, cw - S(16), by + btnH };
    }

    void UpdateScrollbarRects()
    {
        int viewH = bodyRc.bottom - bodyRc.top;
        hasScrollbar = (contentH > viewH && viewH > 0);
        ClampScroll();
        if (!hasScrollbar)
        {
            scrollTrackRc = {};
            scrollThumbRc = {};
            return;
        }
        int sbW = ScrollbarW();
        scrollTrackRc = RECT{ bodyRc.right - sbW, bodyRc.top, bodyRc.right, bodyRc.bottom };
        int trackH = std::max(1, (int)(scrollTrackRc.bottom - scrollTrackRc.top));
        int minThumb = std::min(S(24), trackH);
        int thumbH = std::clamp(MulDiv(trackH, viewH, std::max(1, contentH)), minThumb, trackH);
        int thumbTop = scrollTrackRc.top + MulDiv(trackH - thumbH, scrollY, std::max(1, MaxScroll()));
        scrollThumbRc = RECT{ scrollTrackRc.left + 1, thumbTop, scrollTrackRc.right - 1, thumbTop + thumbH };
    }
};

const wchar_t* TabLabel(int idx, bool en)
{
    static const wchar_t* kZh[kTabCount] = { L"快速上手", L"过滤与标签", L"MCP 接入 AI", L"命令行", L"导出与快照" };
    static const wchar_t* kEn[kTabCount] = { L"Quick Start", L"Filter & Tags", L"MCP for AI", L"Command Line", L"Export & Snapshots" };
    if (idx < 0 || idx >= kTabCount) return L"";
    return en ? kEn[idx] : kZh[idx];
}

const wchar_t* TabHeading(int idx, bool en)
{
    static const wchar_t* kZh[kTabCount] = { L"快速上手与快捷键", L"过滤器语法与颜色标签", L"MCP 接入 AI Agent", L"命令行自动化", L"导出与快照" };
    static const wchar_t* kEn[kTabCount] = { L"Quick Start & Shortcuts", L"Filter DSL & Color Tags", L"MCP Server for AI Agents", L"Command Line", L"Export & Snapshots" };
    if (idx < 0 || idx >= kTabCount) return L"";
    return en ? kEn[idx] : kZh[idx];
}

void DrawButton(HDC dc, const HelpState& st, const RECT& r, const std::wstring& label,
                bool primary, bool hovered, bool pressed, bool copiedSuccess = false)
{
    const auto& p = st.pal;
    COLORREF bg, bd, fg;
    if (copiedSuccess)
    {
        bg = p.okBg;
        bd = p.okBorder;
        fg = p.okText;
    }
    else if (primary)
    {
        bg = pressed ? p.accentPressed : hovered ? p.accentHover : p.accent;
        bd = hovered ? p.accentHover : bg;
        fg = RGB(255, 255, 255);
    }
    else
    {
        bg = pressed ? p.panelAlt : hovered ? p.panelAlt : p.panel;
        bd = hovered ? p.accent : p.border;
        fg = p.text;
    }
    FillRectFast(dc, r, bg);
    FrameRectFast(dc, r, bd);
    DrawTextBox(dc, st.fonts.small, fg, label, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

LRESULT CALLBACK CodeViewportProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT)
        return SendMessageW(GetParent(hwnd), msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void PositionChild(HWND window, HWND parent, const RECT& rect)
{
    RECT actual{};
    GetWindowRect(window, &actual);
    MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&actual), 2);
    if (!EqualRect(&actual, &rect))
        SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
}

void UpdateCodeEdits(HelpState& st)
{
    for (int i = 0; i < static_cast<int>(_countof(st.codeEdits)); ++i)
    {
        auto& edit = st.codeEdits[i];
        RECT visible{};
        if (i >= st.codeEditCount || !IntersectRect(&visible, &edit.rect, &st.bodyRc))
        {
            if (edit.viewport && IsWindowVisible(edit.viewport)) ShowWindow(edit.viewport, SW_HIDE);
            continue;
        }

        if (!edit.viewport)
            edit.viewport = CreateWindowExW(WS_EX_CONTROLPARENT, kCodeViewportClass, nullptr,
                WS_CHILD | WS_CLIPCHILDREN,
                0, 0, 0, 0, st.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!edit.viewport) continue;
        if (!edit.window)
        {
            edit.window = CreateWindowExW(0, L"EDIT", nullptr,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL,
                0, 0, 0, 0, edit.viewport, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!edit.window) continue;
        }
        if (edit.textChanged)
        {
            SetWindowTextW(edit.window, edit.text.c_str());
            edit.textChanged = false;
        }
        if (reinterpret_cast<HFONT>(SendMessageW(edit.window, WM_GETFONT, 0, 0)) != edit.font)
        {
            SendMessageW(edit.window, WM_SETFONT, reinterpret_cast<WPARAM>(edit.font), TRUE);
            SendMessageW(edit.window, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        }
        // Clip through the edit's parent so a scrolled preview never draws over the footer or title.
        RECT relative = edit.rect;
        OffsetRect(&relative, -visible.left, -visible.top);
        PositionChild(edit.window, edit.viewport, relative);
        PositionChild(edit.viewport, st.hwnd, visible);
        if (!IsWindowVisible(edit.viewport)) ShowWindow(edit.viewport, SW_SHOWNOACTIVATE);
    }
}

// Unified layout + render pass for the scrollable body pane (when doDraw == false, only computes contentH).
int RenderTabContent(HDC dc, HelpState& st, bool doDraw)
{
    const auto& p = st.pal;
    const bool en = st.en;
    const int padX = st.S(16);
    const int sbW = st.hasScrollbar ? st.ScrollbarW() + st.S(4) : 0;
    const int innerL = st.bodyRc.left + padX;
    const int innerR = std::max(innerL + st.S(120), (int)st.bodyRc.right - padX - sbW);
    const int innerW = innerR - innerL;
    int y = st.bodyRc.top + st.S(14) - (doDraw ? st.scrollY : 0);
    const int yStart = y;
    int nextHitId = 1;

    if (doDraw)
    {
        st.hits.clear();
        st.codeEditCount = 0;
    }

    auto drawHeading = [&](const std::wstring& text)
    {
        if (y != yStart) y += st.S(14);
        int h = st.S(24);
        if (doDraw)
        {
            DrawTextBox(dc, st.fonts.heading, p.text, text, RECT{ innerL, y, innerR, y + h },
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            FillRectFast(dc, RECT{ innerL, y + h - 1, innerR, y + h }, p.border);
        }
        y += h + st.S(8);
    };

    auto drawParagraph = [&](const std::wstring& text, COLORREF col)
    {
        int h = MeasureWrappedHeight(dc, st.fonts.ui, text, innerW);
        if (doDraw)
            DrawTextBox(dc, st.fonts.ui, col, text, RECT{ innerL, y, innerR, y + h }, DT_LEFT | DT_TOP | DT_WORDBREAK);
        y += h + st.S(8);
    };

    struct Shortcut { const wchar_t* keys; const wchar_t* zh; const wchar_t* en; };
    auto drawShortcuts = [&](int left, int right, const std::wstring& title,
                             std::initializer_list<Shortcut> shortcuts)
    {
        int rowY = y;
        const int headingH = st.S(25);
        if (doDraw)
            DrawTextBox(dc, st.fonts.heading, p.text, title, { left, rowY, right, rowY + headingH },
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        rowY += headingH;
        for (const auto& item : shortcuts)
        {
            const std::wstring action = en ? item.en : item.zh;
            const int chipW = MeasureTextW(dc, st.fonts.small, item.keys) + st.S(12);
            const int actionR = right - chipW - st.S(8);
            const int actionH = MeasureWrappedHeight(dc, st.fonts.ui, action, actionR - left);
            const int rowH = std::max(st.S(27), actionH + st.S(8));
            if (doDraw)
            {
                int actionY = rowY + (rowH - actionH) / 2;
                DrawTextBox(dc, st.fonts.ui, p.text, action,
                            { left, actionY, actionR, actionY + actionH }, DT_LEFT | DT_TOP | DT_WORDBREAK);
                const int chipY = rowY + (rowH - st.S(20)) / 2;
                const RECT chip{ right - chipW, chipY, right, chipY + st.S(20) };
                FillRectFast(dc, chip, p.panelAlt);
                FrameRectFast(dc, chip, p.border);
                DrawTextBox(dc, st.fonts.small, p.text, item.keys, chip, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                FillRectFast(dc, { left, rowY + rowH - 1, right, rowY + rowH }, p.border);
            }
            rowY += rowH;
        }
        return rowY;
    };

    auto drawKvRow = [&](const std::wstring& key, const std::wstring& desc, bool monoKey = true, bool pathDesc = false)
    {
        const int keyColW = pathDesc ? st.S(104) : std::min(st.S(186), innerW * 40 / 100);
        const int descL = innerL + keyColW + st.S(12);
        const int descW = std::max(st.S(80), innerR - descL);
        int textH = pathDesc ? st.S(18) : MeasureWrappedHeight(dc, st.fonts.ui, desc, descW);
        int rowH = std::max(st.S(28), textH + st.S(10));
        if (doDraw)
        {
            int chipH = st.S(20);
            int chipY = y + (rowH - chipH) / 2;
            HFONT kf = monoKey ? st.fonts.mono : st.fonts.uiBold;
            int chipW = std::min(keyColW, MeasureTextW(dc, kf, key) + st.S(12));
            RECT chipRc{ innerL, chipY, innerL + chipW, chipY + chipH };
            FillRectFast(dc, chipRc, p.panelAlt);
            FrameRectFast(dc, chipRc, p.border);
            DrawTextBox(dc, kf, p.text, key, RECT{ chipRc.left + st.S(5), chipRc.top, chipRc.right - st.S(5), chipRc.bottom },
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            UINT descFlags = pathDesc ? (DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS)
                                      : (DT_LEFT | DT_VCENTER | DT_WORDBREAK);
            DrawTextBox(dc, pathDesc ? st.fonts.mono : st.fonts.ui, p.textMuted, desc,
                        RECT{ descL, y + st.S(4), innerR, y + rowH - st.S(4) }, descFlags);
            FillRectFast(dc, RECT{ innerL, y + rowH - 1, innerR, y + rowH }, p.border);
        }
        y += rowH;
    };

    auto drawCopyExampleRow = [&](const std::wstring& expr, const std::wstring& desc)
    {
        const int hitId = nextHitId++;
        const int btnW = st.S(68);
        const int btnH = st.S(22);
        const int rowH = st.S(32);
        if (doDraw)
        {
            RECT btnRc{ innerR - btnW, y + (rowH - btnH) / 2, innerR, y + (rowH + btnH) / 2 };
            int exprMaxW = std::min(st.S(210), (innerR - btnW - st.S(20) - innerL) / 2);
            int chipW = std::min(exprMaxW, MeasureTextW(dc, st.fonts.mono, expr) + st.S(12));
            RECT chipRc{ innerL, y + st.S(5), innerL + chipW, y + rowH - st.S(5) };
            FillRectFast(dc, chipRc, p.codeBg);
            FrameRectFast(dc, chipRc, p.border);
            DrawTextBox(dc, st.fonts.mono, p.accent, expr, RECT{ chipRc.left + st.S(5), chipRc.top, chipRc.right - st.S(5), chipRc.bottom },
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            RECT descRc{ chipRc.right + st.S(10), y, btnRc.left - st.S(10), y + rowH };
            DrawTextBox(dc, st.fonts.ui, p.textMuted, desc, descRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            bool copied = (st.copiedHitId == hitId);
            std::wstring lbl = copied ? (en ? L"Copied ✓" : L"已复制 ✓") : (en ? L"Copy" : L"复制");
            DrawButton(dc, st, btnRc, lbl, false, st.hoverHitId == hitId, st.pressHitId == hitId, copied);
            st.hits.push_back({ hitId, btnRc, expr });
            FillRectFast(dc, RECT{ innerL, y + rowH - 1, innerR, y + rowH }, p.border);
        }
        y += rowH;
    };

    auto drawCopyCard = [&](const std::wstring& cardTitle, const std::wstring& cardSub,
                            const std::wstring& btnLabel, const std::wstring& bodyText,
                            bool primaryBtn, bool monoBody)
    {
        const int hitId = nextHitId++;
        const int cardPad = st.S(12);
        const int headerH = st.S(26);
        const int boxPad = st.S(10);
        const int bodyW = std::max(st.S(80), innerW - cardPad * 2 - boxPad * 2);
        HFONT bf = monoBody ? st.fonts.mono : st.fonts.small;
        int bodyTextH = MeasureWrappedHeight(dc, bf, bodyText, bodyW);
        int subH = cardSub.empty() ? 0 : (MeasureWrappedHeight(dc, st.fonts.small, cardSub, innerW - cardPad * 2) + st.S(6));
        int codeBoxH = bodyTextH + boxPad * 2;
        int cardH = cardPad + headerH + st.S(6) + subH + codeBoxH + cardPad;

        if (doDraw)
        {
            RECT cardRc{ innerL, y, innerR, y + cardH };
            FillRectFast(dc, cardRc, p.panel);
            FrameRectFast(dc, cardRc, primaryBtn ? p.accentBorder : p.border);
            if (primaryBtn)
                FillRectFast(dc, RECT{ cardRc.left, cardRc.top, cardRc.left + st.S(3), cardRc.bottom }, p.accent);

            bool copied = (st.copiedHitId == hitId);
            std::wstring effectiveLbl = copied ? (en ? L"Copied ✓" : L"已复制 ✓") : btnLabel;
            int btnW = std::max(st.S(108), MeasureTextW(dc, st.fonts.small, effectiveLbl) + st.S(24));
            int btnH = st.S(24);
            RECT btnRc{ cardRc.right - cardPad - btnW, cardRc.top + cardPad, cardRc.right - cardPad, cardRc.top + cardPad + btnH };
            DrawButton(dc, st, btnRc, effectiveLbl, primaryBtn, st.hoverHitId == hitId, st.pressHitId == hitId, copied);
            st.hits.push_back({ hitId, btnRc, bodyText });

            RECT titleR{ cardRc.left + cardPad + (primaryBtn ? st.S(3) : 0), cardRc.top + cardPad, btnRc.left - st.S(10), cardRc.top + cardPad + headerH };
            DrawTextBox(dc, st.fonts.heading, p.text, cardTitle, titleR, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            int curY = cardRc.top + cardPad + headerH + st.S(4);
            if (!cardSub.empty())
            {
                DrawTextBox(dc, st.fonts.small, p.textMuted, cardSub,
                            RECT{ cardRc.left + cardPad + (primaryBtn ? st.S(3) : 0), curY, cardRc.right - cardPad, curY + subH },
                            DT_LEFT | DT_TOP | DT_WORDBREAK);
                curY += subH;
            }
            RECT codeRc{ cardRc.left + cardPad, curY, cardRc.right - cardPad, curY + codeBoxH };
            FillRectFast(dc, codeRc, p.codeBg);
            FrameRectFast(dc, codeRc, p.border);
            const RECT textRc{ codeRc.left + boxPad, codeRc.top + boxPad, codeRc.right - boxPad, codeRc.bottom - boxPad };
            if (st.codeEditCount < static_cast<int>(_countof(st.codeEdits)))
            {
                auto& edit = st.codeEdits[st.codeEditCount++];
                edit.rect = textRc;
                edit.font = bf;
                if (edit.text != bodyText)
                {
                    edit.text = bodyText;
                    edit.textChanged = true;
                }
            }
            DrawTextBox(dc, bf, p.text, bodyText, textRc, DT_LEFT | DT_TOP | DT_WORDBREAK);
        }
        y += cardH + st.S(12);
    };

    switch (st.activeTab)
    {
        case HelpTab::QuickStart:
        {
            const int mid = innerL + innerW / 2;
            const int gutter = st.S(12);
            int navEnd = drawShortcuts(innerL, mid - gutter, en ? L"Navigation" : L"导航", {
                { L"Alt + ←", L"后退（也可按 Backspace）", L"Back (also Backspace)" },
                { L"Alt + →", L"前进", L"Forward" },
                { L"Alt + ↑", L"返回上一级", L"Go up one folder" },
                { L"Ctrl + Home", L"回到扫描根目录", L"Go to scan root" },
                { L"Enter", L"打开选中的驱动器或文件夹", L"Open selected drive or folder" },
            });
            int scanEnd = drawShortcuts(mid + gutter, innerR, en ? L"Scans & Tabs" : L"扫描与标签页", {
                { L"Ctrl + N", L"新建扫描", L"New scan" },
                { L"Ctrl + O", L"选取文件夹并扫描", L"Browse for a folder" },
                { L"F5", L"重新扫描", L"Rescan" },
                { L"Esc", L"停止当前扫描", L"Stop active scan" },
                { L"Ctrl + W", L"关闭当前标签页", L"Close active tab" },
                { L"Ctrl + Tab", L"下一个标签页", L"Next tab" },
                { L"Ctrl + Shift + Tab", L"上一个标签页", L"Previous tab" },
            });
            y = std::max(navEnd, scanEnd) + st.S(16);
            int mapEnd = drawShortcuts(innerL, mid - gutter, en ? L"Treemap" : L"树图", {
                { L"Ctrl + F", L"打开并聚焦过滤器", L"Focus filter" },
                { L"Ctrl + +", L"增加细节层级", L"Increase detail" },
                { L"Ctrl + −", L"减少细节层级", L"Decrease detail" },
                { L"Ctrl + T", L"切换类型着色", L"Toggle type colors" },
                { L"Ctrl + Shift + F", L"切换可用空间", L"Toggle free space" },
                { L"Ctrl + U", L"切换未知空间", L"Toggle unknown space" },
                { L"Ctrl + 1–4", L"为选中项切换颜色标签", L"Toggle a color tag" },
                { L"Ctrl + 0", L"清除所有颜色标签", L"Clear all tags" },
            });
            int toolsEnd = drawShortcuts(mid + gutter, innerR, en ? L"Tools" : L"工具", {
                { L"Ctrl + C", L"复制所选路径", L"Copy selected path" },
                { L"Ctrl + ,", L"打开设置", L"Open Settings" },
                { L"F1", L"打开帮助", L"Open Help" },
                { L"F6", L"聚焦设置按钮", L"Focus the Settings button" },
                { L"Alt + ↓", L"显示工具栏更多命令", L"Open toolbar overflow" },
            });
            y = std::max(mapEnd, toolsEnd);
            drawHeading(en ? L"Mouse & Drag-and-Drop" : L"鼠标与拖放");
            drawParagraph(en
                ? L"Double-click to open. Right-click a tile or breadcrumb in a live scan for the Explorer menu. Middle-click a tab to close it. Mouse side buttons go back or forward."
                : L"双击打开。实时扫描中右键点击区块或路径栏即可打开资源管理器菜单。中键点击可关闭标签页，鼠标侧键用于前进或后退。", p.textMuted);
            drawParagraph(en
                ? L"Drop a folder onto the window to scan it, or drop a snapshot to open it."
                : L"将文件夹拖入窗口即可扫描，拖入快照文件即可打开。", p.textMuted);
            drawHeading(en ? L"Folder corners and file types" : L"目录折角与文件类型");
            drawParagraph(en
                ? L"A corner marks the type using the most disk space below a folder. Hover for the breakdown. In the status bar, hover to preview, click to pin, or press Esc to clear. Ctrl+click adds a filter. Press Enter to apply."
                : L"折角标出目录及其子目录中占用磁盘空间最多的文件类型。悬停查看明细。悬停底部图例可预览，单击锁定，按 Esc 清除。Ctrl+单击可添加过滤条件，按 Enter 应用。", p.textMuted);
            drawHeading(en ? L"Space Accounting Semantics" : L"空间口径说明");
            drawKvRow(en ? L"Allocated (Disk)" : L"磁盘占用",
                      en ? L"Actual cluster/compressed bytes on disk — used for treemap area and sorting" : L"文件实际占用的簇/压缩字节数，决定树图面积与排序", false);
            drawKvRow(en ? L"Logical Size" : L"逻辑大小",
                      en ? L"Uncompressed file content length (shown alongside Disk size)" : L"文件未压缩内容长度（在面包屑与悬浮提示中并列展示）", false);
            drawKvRow(en ? L"Free Space" : L"剩余空间",
                      en ? L"Available volume capacity, excluded from scanned file totals" : L"驱动器可用容量，不计入已扫描文件总计", false);
            drawKvRow(en ? L"Unknown Space" : L"未知空间",
                      en ? L"Used volume space the scan could not account for, including reserved or inaccessible space" : L"卷上已使用但扫描未能计入的空间，包括系统保留或无法访问的部分", false);
            break;
        }
        case HelpTab::Filter:
        {
            drawParagraph(en ? L"Compatible with SpaceSniffer filter syntax." : L"兼容 SpaceSniffer 过滤语法。", p.textMuted);
            drawParagraph(en
                ? L"Ctrl + F opens the filter, Ctrl + L toggles the bar. Press Enter to apply, or click Clear to reset the filter. Esc returns focus to the treemap."
                : L"按 Ctrl + F 打开过滤器，按 Ctrl + L 显示或隐藏过滤栏。按 Enter 应用过滤，点「清除」还原结果。按 Esc 返回树图。", p.text);
            drawParagraph(en
                ? L"Combine multiple conditions with semicolons (AND). Prefix any condition with | to negate (NOT). Wildcards * and ? are supported."
                : L"多个条件用分号 ; 分隔（逻辑“与”），条件前加 | 表示取反（逻辑“非”），支持通配符 * 和 ?。",
                p.text);

            drawHeading(en ? L"Syntax Reference" : L"过滤语法速查");
            drawKvRow(L"*.mkv",            en ? L"Match filenames with wildcards (* and ?)" : L"按文件名通配符匹配");
            drawKvRow(L">100mb  d<16k",    en ? L"By allocated disk size (s>1gb = logical size)" : L"按磁盘占用大小筛选（前缀 s> 表示逻辑大小）");
            drawKvRow(L">30days  c>1month",en ? L"By file age (m = modified, c = created, a = accessed)" : L"按时间年龄筛选（m 修改 / c 创建 / a 访问）");
            drawKvRow(L":red  :tag:all",   en ? L"By color tag (:tag:red+yellow matches either)" : L"按颜色标签筛选（:tag:red+yellow 匹配任一）");
            drawKvRow(L":attr:a+h-s",      en ? L"By Win32 attributes (a s r h c e o t ni sp ads)" : L"按文件属性筛选（a 存档 / h 隐藏 / s 系统 / c 压缩等）");
            drawKvRow(L":class:Video/Movies", en ? L"By File Class name configured in Settings" : L"按设置中定义的文件类名称筛选");
            drawKvRow(L":unclassified", en ? L"Files outside all configured types" : L"未匹配任何分类的文件");
            drawKvRow(L"\\temp  \\*cache*", en ? L"Match folder name along the path" : L"按路径中的文件夹名称匹配");

            drawHeading(en ? L"Quick Examples (Click to Copy)" : L"实用示例（点击复制）");
            drawCopyExampleRow(L">100mb;>30days",          en ? L"Large files older than 30 days" : L"超过 100 MB 且超过 30 天未修改的大文件");
            drawCopyExampleRow(L"*.mp4",                   en ? L"MP4 video files" : L"MP4 视频文件");
            drawCopyExampleRow(L"|*.exe;|*.dll;\\*temp*",  en ? L"Temp folders excluding executables" : L"排查临时目录（排除 exe 与 dll）");
            drawCopyExampleRow(L":red",                    en ? L"Only items tagged Red (including descendants)" : L"仅查看标红元素（含子项）");

            drawHeading(en ? L"Color Tags" : L"颜色标签");
            int swatchRowH = st.S(30);
            if (doDraw)
            {
                struct TagSpec { COLORREF col; const wchar_t* zh; const wchar_t* en; };
                const TagSpec tags[4] = {
                    { RGB(0xEF, 0x44, 0x44), L"Ctrl+1 红色", L"Ctrl+1 Red" },
                    { RGB(0xF5, 0xB8, 0x2E), L"Ctrl+2 黄色", L"Ctrl+2 Yellow" },
                    { RGB(0x34, 0xC7, 0x59), L"Ctrl+3 绿色", L"Ctrl+3 Green" },
                    { RGB(0x3B, 0x82, 0xF6), L"Ctrl+4 蓝色", L"Ctrl+4 Blue" },
                };
                int cx = innerL;
                int sz = st.S(12);
                for (const auto& tg : tags)
                {
                    RECT sq{ cx, y + (swatchRowH - sz) / 2, cx + sz, y + (swatchRowH + sz) / 2 };
                    FillRectFast(dc, sq, tg.col);
                    FrameRectFast(dc, sq, p.borderStrong);
                    std::wstring lbl = en ? tg.en : tg.zh;
                    int lw = MeasureTextW(dc, st.fonts.ui, lbl);
                    DrawTextBox(dc, st.fonts.ui, p.text, lbl, RECT{ sq.right + st.S(6), y, sq.right + st.S(6) + lw, y + swatchRowH },
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    cx = sq.right + st.S(6) + lw + st.S(18);
                }
            }
            y += swatchRowH + st.S(4);
            drawParagraph(en
                ? L"Press the same shortcut again to toggle off, or Ctrl+0 to clear all tags in the active view. Child items inherit ancestor tags for :tag: filtering without visual clutter."
                : L"再次按同色快捷键可取消标记，Ctrl+0 清除当前视图全部标签。子项会自动继承父目录标签参与 :tag: 过滤，但画面仅在直接标记项显示角标。",
                p.textMuted);
            break;
        }
        case HelpTab::Mcp:
        {
            // Status banner showing live NeoSniffer.Mcp.exe detection
            {
                int bannerH = st.S(48);
                if (doDraw)
                {
                    RECT br{ innerL, y, innerR, y + bannerH };
                    FillRectFast(dc, br, st.mcpExists ? p.okBg : p.warnBg);
                    FrameRectFast(dc, br, st.mcpExists ? p.okBorder : p.warnBorder);
                    FillRectFast(dc, RECT{ br.left, br.top, br.left + st.S(3), br.bottom }, st.mcpExists ? p.okText : p.warnText);
                    std::wstring stTitle = st.mcpExists
                        ? (en ? L"Local MCP server detected (strictly read-only)" : L"已检测到本地 MCP 服务（严格只读，安全无写入）")
                        : (en ? L"NeoSniffer.Mcp.exe not found beside NeoSniffer.exe" : L"未在同目录检测到 NeoSniffer.Mcp.exe（请与主程序放在同一目录）");
                    DrawTextBox(dc, st.fonts.uiBold, st.mcpExists ? p.okText : p.warnText, stTitle,
                                RECT{ br.left + st.S(12), br.top + st.S(6), br.right - st.S(12), br.top + st.S(24) },
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                    DrawTextBox(dc, st.fonts.mono, p.textMuted, st.mcpPath,
                                RECT{ br.left + st.S(12), br.top + st.S(24), br.right - st.S(12), br.bottom - st.S(5) },
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
                }
                y += bannerH + st.S(12);
            }

            // Card 1: One-click copyable AI Agent prompt
            drawCopyCard(
                en ? L"One-Click Setup Prompt for AI Agents" : L"发给 AI Agent 的一键配置提示词",
                en ? L"Paste into your MCP client to set up NeoSniffer for the projects that need it."
                   : L"粘贴到支持 MCP 的客户端，优先为需要磁盘分析的项目接入 NeoSniffer。",
                en ? L"Copy Agent Prompt" : L"复制 Agent 提示词",
                st.mcpPrompt,
                true,
                false);

            // Card 2: Standard MCP JSON config
            drawCopyCard(
                en ? L"Standard MCP JSON Configuration" : L"标准 MCP JSON 配置（手动配置用）",
                en ? L"Compatible with Claude Desktop, Cursor (.cursor/mcp.json), Windsurf, Cline, and other stdio MCP clients."
                   : L"适用于 Claude Desktop、Cursor（.cursor/mcp.json）、Windsurf、Cline 等标准 stdio MCP 客户端。",
                en ? L"Copy JSON Config" : L"复制 JSON 配置",
                st.mcpJson,
                false,
                true);

            // Card 3: 11 read-only tools summary
            drawHeading(en ? L"Available Read-Only Tools (11)" : L"可用只读工具速览（共 11 个）");
            drawKvRow(L"volume_info",        en ? L"Query filesystem, cluster size, total/free space, and $MFT capability" : L"查询卷文件系统、簇大小、容量、可用空间与 $MFT 能力");
            drawKvRow(L"scan",               en ? L"Scan a drive or folder, cache result (2-entry LRU), return top 10 children" : L"扫描驱动器或目录并缓存结果，返回汇总与前 10 大子项");
            drawKvRow(L"list_children",      en ? L"List direct children of a folder sorted by allocated disk size" : L"按磁盘占用降序列出目录直接子项");
            drawKvRow(L"largest_files",      en ? L"Find the largest files under the scanned target" : L"列出占用空间最大的文件");
            drawKvRow(L"largest_folders",    en ? L"Find the largest folders under the scanned target" : L"列出占用空间最大的目录");
            drawKvRow(L"search",             en ? L"Search files using SpaceSniffer-compatible filter syntax" : L"使用兼容 SpaceSniffer 的过滤器语法检索文件");
            drawKvRow(L"tree",               en ? L"Render an indented directory tree with depth/node limits" : L"输出缩进目录树（支持深度与节点上限）");
            drawKvRow(L"file_types",         en ? L"Aggregate file counts and disk usage by extension" : L"按扩展名聚合统计文件数量与占用");
            drawKvRow(L"duplicates",         en ? L"List same-name, same-size candidate files for manual review" : L"列出同名同大小的候选重复文件（不比较内容）");
            drawKvRow(L"cleanup_candidates", en ? L"Surface cache/temp/old candidate files for manual confirmation" : L"按路径、扩展名与年龄筛出待人工核对的清理候选项");
            drawKvRow(L"export_report",      en ? L"Return formatted Summary / CSV report text via stdio" : L"按内置模板生成 Summary / CSV 报告文本返回");
            break;
        }
        case HelpTab::Cli:
        {
            drawParagraph(en ? L"Compatible with SpaceSniffer command syntax." : L"兼容 SpaceSniffer 命令行语法。", p.textMuted);
            drawHeading(en ? L"Command Line Arguments" : L"命令行参数");
            drawKvRow(L"nogui",                       en ? L"Run without a window and redirect logs to the terminal or a file" : L"不打开窗口，将日志重定向到终端或文件");
            drawKvRow(L"scan \"<path>\"",             en ? L"Scan the given drive or folder" : L"扫描指定驱动器或文件夹");
            drawKvRow(L"load \"<file>\"",             en ? L"Open a saved snapshot (.ssx / .sns / .du)" : L"打开已保存的快照文件（.ssx / .sns / .du）");
            drawKvRow(L"filter \"<expr>\"",           en ? L"Apply a filter to the preceding scan or load" : L"对前一个 scan / load 视图应用过滤条件");
            drawKvRow(L"export \"<name>\" \"<out>\"", en ? L"Export from the preceding scan or load using its template name and an output path" : L"按模板名称将前一个 scan / load 的结果导出到指定路径");
            drawKvRow(L"autoclose",                   en ? L"Close the GUI after queued tasks finish" : L"排队的任务完成后自动关闭窗口");
            drawKvRow(L"help",                        en ? L"Print English command help in the terminal" : L"在终端显示英文命令帮助");
            y += st.S(8);
            drawParagraph(en
                ? L"Use the English names Summary, Simple file list, File report, First level, and CSV in every UI language."
                : L"内置模板始终使用英文名称 Summary、Simple file list、File report、First level 和 CSV。",
                p.textMuted);

            drawCopyCard(en ? L"Export a Filtered Report in PowerShell" : L"在 PowerShell 中导出筛选报告",
                         en ? L"Scan C:\\Users and save a summary for items over 100 MB. Out-Host waits for the command to finish."
                            : L"扫描 C:\\Users，保存占用超过 100 MB 的项目汇总。Out-Host 会等待命令执行完毕。",
                         en ? L"Copy Command" : L"复制命令",
                         L".\\NeoSniffer.exe nogui scan \"C:\\Users\" filter \">100mb\" export Summary report.txt | Out-Host",
                         false, true);
            break;
        }
        case HelpTab::Output:
        {
            drawHeading(en ? L"Export a Report" : L"导出报告");
            drawParagraph(en
                ? L"Choose Export to set the file format, sorting, tree structure, modification time, and directory depth. The report starts at the scan or snapshot root and honors the active filter. Explorer opens the destination folder when the report is ready."
                : L"点击「导出…」可设置格式、排序、树状结构、修改时间和目录深度。报告从扫描或快照的根目录开始，应用当前过滤条件，完成后会在资源管理器中打开保存目录。",
                p.textMuted);
            drawKvRow(L".csv", en ? L"Spreadsheet-ready table" : L"用于电子表格的逗号分隔表格");
            drawKvRow(L".txt", en ? L"Plain text, with tab-separated fields" : L"使用制表符分隔字段的纯文本");
            drawKvRow(L".json", en ? L"Structured data with nested children or a flat list" : L"供程序读取的结构化数据，支持嵌套目录和扁平列表");
            drawKvRow(en ? L"Tree structure" : L"树状结构",
                      en ? L"Sort within each folder. Turn it off to sort all exported items together."
                         : L"在每个目录内分别排序。关闭后对所有导出项目统一排序。", false);
            drawKvRow(en ? L"Directory depth" : L"目录深度",
                      en ? L"∞ includes all levels. 1 exports only the root’s immediate children."
                         : L"∞ 包含全部层级。1 仅导出根目录的直接子项。", false);

            drawHeading(en ? L"Save or Open a Snapshot" : L"保存或打开快照");
            drawParagraph(en
                ? L"Choose Snapshot to save the entire scan before filtering. Open a snapshot from Start or by dropping it onto the window to browse the saved result."
                : L"点击「快照」保存过滤前的完整扫描结果。在开始页打开快照，或将快照文件拖入窗口，即可浏览保存的结果。",
                p.textMuted);
            drawHeading(en ? L"Snapshot Formats" : L"支持的快照格式");
            drawKvRow(L".ssx", en ? L"Native format, compressed by default on Windows 10/11. Choose Legacy Compatible to share with older versions."
                                   : L"原生格式，在 Windows 10/11 默认压缩。需要用旧版打开时，选择「兼容旧版」。");
            drawKvRow(L".du",  en ? L"Readable UTF-8 text. Reads and writes one size per item (allocated bytes)." : L"可阅读的 UTF-8 文本。支持读写，每项仅保存磁盘占用。");
            drawKvRow(L".sns", en ? L"Legacy SpaceSniffer format. Open for browsing." : L"旧版 SpaceSniffer 格式。支持打开浏览。");
            break;
        }
        case HelpTab::Count:
            break;

    }

    return (y - yStart) + st.S(16);
}

void PaintHelpDialog(HWND hwnd, HelpState& st)
{
    PAINTSTRUCT ps{};
    HDC paintDc = BeginPaint(hwnd, &ps);
    if (!paintDc) return;

    const int cw = st.clientRc.right;
    const int ch = st.clientRc.bottom;
    if (cw <= 0 || ch <= 0)
    {
        EndPaint(hwnd, &ps);
        return;
    }

    HDC mem = CreateCompatibleDC(paintDc);
    HBITMAP bmp = CreateCompatibleBitmap(paintDc, cw, ch);
    if (!mem || !bmp)
    {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return;
    }
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    // Remeasure wrapped text if the first pass changes the available width.
    const bool hadScrollbar = st.hasScrollbar;
    st.contentH = RenderTabContent(mem, st, false);
    st.UpdateScrollbarRects();
    if (st.hasScrollbar != hadScrollbar)
    {
        st.contentH = RenderTabContent(mem, st, false);
        st.UpdateScrollbarRects();
    }

    const auto& p = st.pal;
    FillRectFast(mem, st.clientRc, p.bg);

    // Sidebar
    FillRectFast(mem, st.navRc, p.panel);
    FillRectFast(mem, RECT{ st.navRc.right, st.navRc.top, st.navRc.right + 1, st.navRc.bottom }, p.border);
    for (int i = 0; i < kTabCount; ++i)
    {
        RECT ir = st.NavItemRect(i);
        bool active = (static_cast<int>(st.activeTab) == i);
        bool hovered = (st.hoverNav == i);
        if (active)
        {
            FillRectFast(mem, ir, p.bg);
            FillRectFast(mem, RECT{ ir.left, ir.top, ir.left + st.S(2), ir.bottom }, p.accent);
        }
        else if (hovered)
        {
            FillRectFast(mem, ir, p.panelAlt);
        }
        COLORREF fg = active ? p.text : (hovered ? p.text : p.textMuted);
        DrawTextBox(mem, active ? st.fonts.uiBold : st.fonts.ui, fg, TabLabel(i, st.en),
                    RECT{ ir.left + st.S(14), ir.top, ir.right - st.S(8), ir.bottom },
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // Page title bar
    DrawTextBox(mem, st.fonts.title, p.text, TabHeading(static_cast<int>(st.activeTab), st.en),
                RECT{ st.titleRc.left + st.S(16), st.titleRc.top, st.titleRc.right - st.S(16), st.titleRc.bottom },
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    FillRectFast(mem, RECT{ st.titleRc.left, st.titleRc.bottom, st.titleRc.right, st.titleRc.bottom + 1 }, p.border);

    // Clipped scrollable body
    int saved = SaveDC(mem);
    IntersectClipRect(mem, st.bodyRc.left, st.bodyRc.top, st.bodyRc.right, st.bodyRc.bottom);
    RenderTabContent(mem, st, true);
    if (st.hasScrollbar)
    {
        FillRectFast(mem, st.scrollTrackRc, p.panel);
        FillRectFast(mem, RECT{ st.scrollTrackRc.left, st.scrollTrackRc.top, st.scrollTrackRc.left + 1, st.scrollTrackRc.bottom }, p.border);
        FillRectFast(mem, st.scrollThumbRc, (st.draggingScroll || st.hoverScrollThumb) ? p.borderStrong : p.border);
    }
    if (saved) RestoreDC(mem, saved);

    // Footer bar
    FillRectFast(mem, st.footerRc, p.panel);
    FillRectFast(mem, RECT{ st.footerRc.left, st.footerRc.top - 1, st.footerRc.right, st.footerRc.top }, p.border);
    std::wstring footHint = st.en
        ? L"NeoSniffer · Press Esc to close"
        : L"NeoSniffer · 按 Esc 关闭窗口";
    DrawTextBox(mem, st.fonts.small, p.textMuted, footHint,
                RECT{ st.S(16), st.footerRc.top, st.closeBtnRc.left - st.S(12), st.footerRc.bottom },
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawButton(mem, st, st.closeBtnRc, st.en ? L"Close" : L"关闭", true, st.hoverClose, st.pressClose);

    BitBlt(paintDc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
    UpdateCodeEdits(st);
}

LRESULT CALLBACK HelpDialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        if (!cs || !cs->lpCreateParams) return FALSE;
        auto* st = reinterpret_cast<HelpState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* st = reinterpret_cast<HelpState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!st) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg)
    {
        case WM_ERASEBKGND: return 1;
        case WM_SIZE:
            st->UpdateChromeRects();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_PAINT:
            PaintHelpDialog(hwnd, *st);
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, st->pal.text);
            SetBkColor(dc, st->pal.codeBg);
            SetDCBrushColor(dc, st->pal.codeBg);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_TIMER:
            if (wp == kCopyResetTimerId)
            {
                KillTimer(hwnd, kCopyResetTimerId);
                st->copiedHitId = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED:
        {
            st->dpi = HIWORD(wp);
            st->fonts.Create(st->dpi);
            const RECT* nr = reinterpret_cast<const RECT*>(lp);
            if (nr)
                SetWindowPos(hwnd, nullptr, nr->left, nr->top,
                             nr->right - nr->left, nr->bottom - nr->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            st->UpdateChromeRects();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEWHEEL:
        {
            if (st->hasScrollbar)
            {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                int prev = st->scrollY;
                st->scrollY -= (delta > 0 ? st->S(48) : -st->S(48));
                st->ClampScroll();
                if (st->scrollY != prev) InvalidateRect(hwnd, nullptr, FALSE);
            }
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
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (st->draggingScroll && st->hasScrollbar)
            {
                int trackH = std::max(1, (int)(st->scrollTrackRc.bottom - st->scrollTrackRc.top));
                int thumbH = st->scrollThumbRc.bottom - st->scrollThumbRc.top;
                int avail = std::max(1, trackH - thumbH);
                int dy = pt.y - st->dragStartY;
                st->scrollY = st->dragStartScrollY + MulDiv(dy, st->MaxScroll(), avail);
                st->ClampScroll();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            int newNav = -1;
            for (int i = 0; i < kTabCount; ++i)
            {
                RECT ir = st->NavItemRect(i);
                if (PtInRect(&ir, pt)) { newNav = i; break; }
            }
            bool newClose = PtInRect(&st->closeBtnRc, pt) != 0;
            bool newSb = st->hasScrollbar && PtInRect(&st->scrollThumbRc, pt) != 0;
            int newHit = -1;
            if (PtInRect(&st->bodyRc, pt))
            {
                for (const auto& h : st->hits)
                {
                    if (PtInRect(&h.rect, pt)) { newHit = h.id; break; }
                }
            }
            if (newNav != st->hoverNav || newClose != st->hoverClose || newSb != st->hoverScrollThumb || newHit != st->hoverHitId)
            {
                st->hoverNav = newNav;
                st->hoverClose = newClose;
                st->hoverScrollThumb = newSb;
                st->hoverHitId = newHit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            st->trackingMouse = false;
            if (st->hoverNav != -1 || st->hoverClose || st->hoverScrollThumb || st->hoverHitId != -1)
            {
                st->hoverNav = -1;
                st->hoverClose = false;
                st->hoverScrollThumb = false;
                st->hoverHitId = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT)
            {
                if (st->hoverNav >= 0 || st->hoverClose || st->hoverHitId >= 0)
                {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        case WM_LBUTTONDOWN:
        {
            SetFocus(hwnd);
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (int i = 0; i < kTabCount; ++i)
            {
                RECT ir = st->NavItemRect(i);
                if (PtInRect(&ir, pt))
                {
                    if (static_cast<int>(st->activeTab) != i)
                    {
                        st->activeTab = static_cast<HelpTab>(i);
                        st->scrollY = 0;
                        st->hoverHitId = -1;
                        st->pressHitId = -1;
                        st->copiedHitId = -1;
                        KillTimer(hwnd, kCopyResetTimerId);
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    return 0;
                }
            }
            if (st->hasScrollbar && PtInRect(&st->scrollThumbRc, pt))
            {
                st->draggingScroll = true;
                st->dragStartY = pt.y;
                st->dragStartScrollY = st->scrollY;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (st->hasScrollbar && PtInRect(&st->scrollTrackRc, pt))
            {
                int page = std::max(st->S(60), (int)(st->bodyRc.bottom - st->bodyRc.top) - st->S(40));
                st->scrollY += (pt.y < st->scrollThumbRc.top) ? -page : page;
                st->ClampScroll();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (PtInRect(&st->closeBtnRc, pt))
            {
                st->pressClose = true;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (PtInRect(&st->bodyRc, pt))
            {
                for (const auto& h : st->hits)
                {
                    if (PtInRect(&h.rect, pt))
                    {
                        st->pressHitId = h.id;
                        SetCapture(hwnd);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
            }
            return 0;
        }
        case WM_LBUTTONUP:
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (st->draggingScroll)
            {
                st->draggingScroll = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (st->pressClose)
            {
                st->pressClose = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                if (PtInRect(&st->closeBtnRc, pt)) st->closed = true;
                else InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (st->pressHitId != -1)
            {
                int pressed = st->pressHitId;
                st->pressHitId = -1;
                if (GetCapture() == hwnd) ReleaseCapture();
                for (const auto& h : st->hits)
                {
                    if (h.id == pressed && PtInRect(&h.rect, pt))
                    {
                        if (CopyTextToClipboard(hwnd, h.payload))
                        {
                            st->copiedHitId = h.id;
                            SetTimer(hwnd, kCopyResetTimerId, 1800, nullptr);
                        }
                        break;
                    }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return 0;
        }
        case WM_CLOSE:
            st->closed = true;
            return 0;
        case WM_NCDESTROY:
            KillTimer(hwnd, kCopyResetTimerId);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            st->hwnd = nullptr;
            st->closed = true;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

void ShowHelpDialog(HWND owner, HelpTab initialTab, int dpi, bool darkMode)
{
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    constexpr const wchar_t* kClassName = L"NeoSnifferHelpDialog";

    WNDCLASSEXW existing{};
    if (!GetClassInfoExW(hInst, kClassName, &existing))
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = HelpDialogProc;
        wc.hInstance = hInst;
        wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
        wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                   LR_DEFAULTCOLOR | LR_SHARED));
        if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
    }
    if (!GetClassInfoExW(hInst, kCodeViewportClass, &existing))
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = CodeViewportProc;
        wc.hInstance = hInst;
        wc.lpszClassName = kCodeViewportClass;
        RegisterClassExW(&wc);
    }

    HelpState st{};
    st.dpi = (dpi > 0) ? dpi : 96;
    st.dark = darkMode;
    st.en = (ss::i18n::Current() == ss::i18n::Lang::En);
    st.pal = MakeHelpPalette(darkMode);
    st.fonts.Create(st.dpi);
    st.activeTab = initialTab;
    st.mcpPath = ResolveMcpExePath(st.mcpExists);
    st.mcpPrompt = BuildMcpAgentPrompt(st.mcpPath, st.en);
    st.mcpJson = BuildMcpConfigJson(st.mcpPath);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    const DWORD exStyle = WS_EX_DLGMODALFRAME;
    RECT wr{ 0, 0, st.S(780), st.S(580) };
    using FnAdjustDpi = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    auto fnAdjust = std::bit_cast<FnAdjustDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (fnAdjust) fnAdjust(&wr, style, FALSE, exStyle, static_cast<UINT>(st.dpi));
    else AdjustWindowRectEx(&wr, style, FALSE, exStyle);

    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    RECT work{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    HMONITOR mon = MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    if (GetMonitorInfoW(mon, &mi)) work = mi.rcWork;
    RECT anchor = work;
    if (owner && IsWindow(owner)) GetWindowRect(owner, &anchor);
    int x = std::clamp((int)(anchor.left + ((anchor.right - anchor.left) - winW) / 2),
                       (int)work.left, std::max((int)work.left, (int)work.right - winW));
    int y = std::clamp((int)(anchor.top + ((anchor.bottom - anchor.top) - winH) / 2),
                       (int)work.top, std::max((int)work.top, (int)work.bottom - winH));

    bool hasOwner = (owner != nullptr && IsWindow(owner));
    bool ownerWasEnabled = hasOwner && (IsWindowEnabled(owner) != FALSE);
    if (ownerWasEnabled) EnableWindow(owner, FALSE);

    const wchar_t* winTitle = st.en ? L"Help - NeoSniffer" : L"帮助 - NeoSniffer";
    HWND dlg = CreateWindowExW(exStyle, kClassName, winTitle, style,
                               x, y, winW, winH, owner, nullptr, hInst, &st);
    if (!dlg)
    {
        if (ownerWasEnabled && IsWindow(owner)) EnableWindow(owner, TRUE);
        return;
    }

    ApplyWindowChrome(dlg, st.dark);
    st.UpdateChromeRects();
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);
    SetFocus(dlg);

    MSG msg{};
    bool gotQuit = false;
    WPARAM quitCode = 0;
    while (!st.closed)
    {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0) { gotQuit = true; quitCode = msg.wParam; break; }
        if (r < 0) break;
        const bool inEdit = IsChild(dlg, msg.hwnd) != FALSE;
        if (inEdit && msg.message == WM_MOUSEWHEEL) msg.hwnd = dlg;
        if ((msg.hwnd == dlg || inEdit) && msg.message == WM_KEYDOWN)
        {
            if (msg.wParam == VK_ESCAPE)
            {
                st.closed = true;
                continue;
            }
            if (inEdit && msg.wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000))
            {
                SendMessageW(msg.hwnd, EM_SETSEL, 0, -1);
                continue;
            }
            if (msg.wParam == VK_TAB && IsDialogMessageW(dlg, &msg)) continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (ownerWasEnabled && IsWindow(owner)) EnableWindow(owner, TRUE);
    if (IsWindow(dlg)) DestroyWindow(dlg);
    if (hasOwner && IsWindow(owner)) SetActiveWindow(owner);
    if (gotQuit) PostQuitMessage(static_cast<int>(quitCode));
}

} // namespace ss::ui
