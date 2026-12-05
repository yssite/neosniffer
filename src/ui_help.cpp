// ============================================================================
// NeoSniffer Unified Help & MCP Guide Dialog (Pure GDI, Sharp Precision Style)
// ============================================================================

#include "ui_help.h"
#include "i18n.h"

#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cwchar>
#include <string>
#include <vector>

namespace ss::ui {
namespace {

constexpr int kTabCount = 5;
constexpr UINT_PTR kCopyResetTimerId = 101;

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
            RGB(0x1B, 0x1B, 0x1F), // bg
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
        RGB(0xF4, 0xF5, 0xF8), // bg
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

void ApplyDwm(HWND hwnd, bool dark)
{
    if (!hwnd) return;
    BOOL val = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &val, sizeof(val))))
        DwmSetWindowAttribute(hwnd, 19, &val, sizeof(val));
    COLORREF border = dark ? RGB(0x39, 0x39, 0x43) : RGB(0xCF, 0xD4, 0xDC);
    COLORREF caption = dark ? RGB(0x18, 0x18, 0x1C) : RGB(0xEC, 0xEE, 0xF2);
    COLORREF text = dark ? RGB(0xEC, 0xEC, 0xF0) : RGB(0x1B, 0x1D, 0x22);
    DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
    DwmSetWindowAttribute(hwnd, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36, &text, sizeof(text));
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text)
{
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem)
    {
        CloseClipboard();
        return false;
    }
    void* dst = GlobalLock(mem);
    if (dst)
    {
        memcpy(dst, text.c_str(), bytes);
        GlobalUnlock(mem);
        SetClipboardData(CF_UNICODETEXT, mem);
    }
    else
    {
        GlobalFree(mem);
    }
    CloseClipboard();
    return true;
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
               L"1. If you can update your MCP configuration directly, add this server now; otherwise tell me where to add it for this client.\r\n"
               L"2. Once configured or connected, do not start scanning automatically — briefly explain how I can use it (e.g. analyzing a drive or folder for largest folders/files, file types, duplicates, or cleanup candidates) and wait for me to specify a target path.\r\n"
               L"3. Permissions note: standard user mode works out of the box via parallel directory enumeration; for faster whole-volume NTFS $MFT direct reading, the MCP host client or terminal must be launched as Administrator (via Windows UAC). Always list candidates for my confirmation before any cleanup or deletion.";
    }
    return L"请帮我配置本地的 NeoSniffer 只读磁盘分析 MCP 服务（stdio JSON-RPC 2.0，无外部依赖，所有工具均为只读，不会修改或删除任何文件）：\r\n\r\n"
           L"- 服务名称：neosniffer\r\n"
           L"- 启动命令：" + mcpPath + L"\r\n"
           L"- 启动参数：[]\r\n\r\n"
           L"请按以下方式处理：\r\n"
           L"1. 如果你支持直接写入 MCP 配置，请将其添加到你的 MCP 设置中；否则请告诉我当前客户端的配置文件位置与添加方式。\r\n"
           L"2. 配置完成或连接就绪后，不要自动开始扫描，先简要告诉我接下来可以怎样向你提问（例如分析指定盘符/目录的大文件、类型分布、重复候选或待清理项），并等待我指定目标路径。\r\n"
           L"3. 权限提示：默认普通用户权限即可通过并行目录枚举正常工作；如需对整盘启用更快的 NTFS $MFT 直读，需要以管理员身份运行承载该 MCP 的客户端或终端（通过系统 UAC 授权）。后续如涉及清理建议，请先列出清单等我确认，严禁自动删除。";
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
    HFONT aboutBrand = nullptr;

    void Destroy()
    {
        auto del = [](HFONT& f) { if (f) { DeleteObject(f); f = nullptr; } };
        del(ui); del(uiBold); del(title); del(heading); del(small); del(mono); del(aboutBrand);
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
        aboutBrand = mk(30, FW_SEMIBOLD, L"Segoe UI"); // 15 pt semibold
    }

    ~HelpFonts() { Destroy(); }
};

struct InteractiveHit
{
    enum class Kind { CopyBtn, Link };
    Kind kind = Kind::CopyBtn;
    int id = 0;
    RECT rect{};
    std::wstring payload;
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

    std::wstring configPath;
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
    static const wchar_t* kZh[kTabCount] = { L"快速上手", L"过滤与标签", L"MCP 接入 AI", L"命令行与快照", L"关于" };
    static const wchar_t* kEn[kTabCount] = { L"Quick Start", L"Filter & Tags", L"MCP for AI", L"CLI & Snapshots", L"About" };
    if (idx < 0 || idx >= kTabCount) return L"";
    return en ? kEn[idx] : kZh[idx];
}

const wchar_t* TabHeading(int idx, bool en)
{
    static const wchar_t* kZh[kTabCount] = { L"快速上手与快捷键", L"过滤器语法与颜色标签", L"MCP 接入 AI Agent", L"命令行自动化与快照格式", L"关于 NeoSniffer" };
    static const wchar_t* kEn[kTabCount] = { L"Quick Start & Shortcuts", L"Filter DSL & Color Tags", L"MCP Server for AI Agents", L"Command Line & Snapshots", L"About NeoSniffer" };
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

    if (doDraw) st.hits.clear();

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
            st.hits.push_back({ InteractiveHit::Kind::CopyBtn, hitId, btnRc, expr });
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
            st.hits.push_back({ InteractiveHit::Kind::CopyBtn, hitId, btnRc, bodyText });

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
            DrawTextBox(dc, bf, p.text, bodyText,
                        RECT{ codeRc.left + boxPad, codeRc.top + boxPad, codeRc.right - boxPad, codeRc.bottom - boxPad },
                        DT_LEFT | DT_TOP | DT_WORDBREAK);
        }
        y += cardH + st.S(12);
    };

    switch (st.activeTab)
    {
        case HelpTab::QuickStart:
        {
            drawHeading(en ? L"Navigation & Interaction" : L"视图导航与鼠标交互");
            drawKvRow(en ? L"Double-click / Enter" : L"双击 / Enter",
                      en ? L"Drill into the selected folder tile" : L"进入选中的文件夹视图", false);
            drawKvRow(en ? L"Backspace / Side buttons" : L"Backspace / 鼠标侧键",
                      en ? L"Navigate Back / Forward (Shift+Backspace or Alt+Left/Right)" : L"后退 / 前进（Shift+Backspace 或 Alt+左右方向键）", false);
            drawKvRow(en ? L"Alt+Up / Ctrl+Home" : L"Alt+Up / Ctrl+Home",
                      en ? L"Go up one level or jump back to the scan root" : L"返回上一级目录或直接回到扫描根目录", false);
            drawKvRow(en ? L"Right-click tile" : L"右键区块",
                      en ? L"Open native Windows Explorer context menu" : L"弹出系统原生资源管理器右键菜单", false);
            drawKvRow(en ? L"Drag & Drop" : L"直接拖放",
                      en ? L"Drop any folder or .ssx / .sns / .du snapshot onto the window" : L"将文件夹或 .ssx / .sns / .du 快照拖入窗口直接打开", false);
            drawKvRow(en ? L"Middle-click / Ctrl+W" : L"中键标签 / Ctrl+W",
                      en ? L"Close tab without switching the active view" : L"快速关闭标签页（中键后台标签不打断当前视图）", false);

            drawHeading(en ? L"Keyboard Shortcuts" : L"常用快捷键");
            drawKvRow(L"Ctrl+N / Ctrl+O", en ? L"New Start tab / Browse folder to scan" : L"新建开始页 / 浏览文件夹并扫描");
            drawKvRow(L"Ctrl+L",          en ? L"Toggle filter bar (Enter applies, Esc returns focus)" : L"显示或隐藏过滤栏（Enter 应用，Esc 返回画布）");
            drawKvRow(L"Ctrl++ / Ctrl+-", en ? L"Increase or decrease treemap detail level (1..15)" : L"增减树图细节层级（1..15 级）");
            drawKvRow(L"Ctrl+T / F / U",  en ? L"Toggle File Classes / Free Space / Unknown Space" : L"切换 文件类着色 / 剩余空间 / 未知空间");
            drawKvRow(L"Ctrl+1..4 / 0",   en ? L"Tag selected item Red/Yellow/Green/Blue; Ctrl+0 clears all" : L"给选中项打红/黄/绿/蓝标签；Ctrl+0 清除全部标签");
            drawKvRow(L"Ctrl+C / Ctrl+,", en ? L"Copy selected path / Open Settings" : L"复制选中项完整路径 / 打开设置窗口");
            drawKvRow(L"F5 / Esc / F1",   en ? L"Rescan active view / Stop scan / Open Help" : L"刷新重新扫描 / 停止当前扫描 / 打开帮助");

            drawHeading(en ? L"Space Accounting Semantics" : L"空间口径说明");
            drawKvRow(en ? L"Allocated (Disk)" : L"磁盘占用",
                      en ? L"Actual cluster/compressed bytes on disk — used for treemap area and sorting" : L"文件实际占用的簇/压缩字节数，决定树图面积与排序", false);
            drawKvRow(en ? L"Logical Size" : L"逻辑大小",
                      en ? L"Uncompressed file content length (shown alongside Disk size)" : L"文件未压缩内容长度（在面包屑与悬浮提示中并列展示）", false);
            drawKvRow(en ? L"Free Space" : L"剩余空间",
                      en ? L"Available volume capacity (Ctrl+F); excluded from scanned file totals" : L"驱动器可用容量（Ctrl+F 显隐），不计入已扫描文件总计", false);
            drawKvRow(en ? L"Unknown Space" : L"未知空间",
                      en ? L"System-reserved or protected space not readable without admin rights (Ctrl+U)" : L"系统保留或非管理员无权访问的空间差额（Ctrl+U 显隐）", false);
            break;
        }
        case HelpTab::Filter:
        {
            drawParagraph(en
                ? L"Combine multiple conditions with semicolons (AND). Prefix any condition with | to negate (NOT). Wildcards * and ? are supported."
                : L"多个条件用分号 ; 分隔（逻辑“与”），条件前加 | 表示取反（逻辑“非”），支持通配符 * 和 ?。",
                p.text);

            drawHeading(en ? L"Syntax Reference" : L"过滤语法速查");
            drawKvRow(L"*.mkv;*.mp4",      en ? L"Match filenames with wildcards (* and ?)" : L"按文件名通配符匹配");
            drawKvRow(L">100mb  d<16k",    en ? L"By allocated disk size (s>1gb = logical size)" : L"按磁盘占用大小筛选（前缀 s> 表示逻辑大小）");
            drawKvRow(L">30days  c>1month",en ? L"By file age (m = modified, c = created, a = accessed)" : L"按时间年龄筛选（m 修改 / c 创建 / a 访问）");
            drawKvRow(L":red  :tag:all",   en ? L"By color tag (:tag:red+yellow matches either)" : L"按颜色标签筛选（:tag:red+yellow 匹配任一）");
            drawKvRow(L":attr:a+h-s",      en ? L"By Win32 attributes (a s r h c e o t ni sp ads)" : L"按文件属性筛选（a 存档 / h 隐藏 / s 系统 / c 压缩等）");
            drawKvRow(L":class:Video/Movies", en ? L"By File Class name configured in Settings" : L"按设置中定义的文件类名称筛选");
            drawKvRow(L"\\temp  \\*cache*", en ? L"Match folder name along the path" : L"按路径中的文件夹名称匹配");

            drawHeading(en ? L"Quick Examples (Click to Copy)" : L"实用示例（点击复制）");
            drawCopyExampleRow(L">100mb;>30days",          en ? L"Large files older than 30 days" : L"超过 100 MB 且超过 30 天未修改的大文件");
            drawCopyExampleRow(L"*.mp4;*.mkv;*.avi",       en ? L"Video files" : L"常见视频文件");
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
                en ? L"Paste into Claude Code, Cursor, Codex, Windsurf, Cline, or any MCP-capable agent to configure the server and explain how to use it."
                   : L"直接粘贴到 Claude Code、Cursor、Codex、Windsurf、Cline 等 AI Agent 对话框，即可引导 Agent 自动接入并说明用法。",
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
            drawHeading(en ? L"Command Line Arguments" : L"命令行参数");
            drawKvRow(L"scan \"<path>\"",             en ? L"Open a scan view for the given drive or folder" : L"打开指定驱动器或文件夹的扫描视图");
            drawKvRow(L"load \"<file>\"",             en ? L"Open a saved snapshot (.ssx / .sns / .du)" : L"打开已保存的快照文件（.ssx / .sns / .du）");
            drawKvRow(L"filter \"<expr>\"",           en ? L"Apply a filter to the preceding scan or load" : L"对前一个 scan / load 视图应用过滤条件");
            drawKvRow(L"export \"<name>\" \"<out>\"", en ? L"Export using a template name (case-sensitive)" : L"按导出模板名导出结果（模板名区分大小写）");
            drawKvRow(L"autoclose",                   en ? L"Exit automatically once export finishes" : L"导出完成后自动退出程序");
            drawKvRow(L"help",                        en ? L"Open this Help dialog" : L"打开本帮助窗口");

            drawHeading(en ? L"Automation Example" : L"自动化导出示例");
            drawCopyExampleRow(L"NeoSniffer.exe scan \"C:\\\" filter \">100mb\" export \"Summary\" \"report.txt\" autoclose",
                               en ? L"Batch export >100 MB summary" : L"静默导出大于 100 MB 的汇总报告");

            drawHeading(en ? L"Snapshot Formats" : L"支持的快照格式");
            drawKvRow(L".ssx (SSX1)", en ? L"Compact NeoSniffer binary snapshot with full metadata & timestamps" : L"NeoSniffer 紧凑二进制快照，完整保留元数据与时间戳");
            drawKvRow(L".sns",        en ? L"Legacy SpaceSniffer binary snapshot (read-compatible)" : L"兼容读取原版 SpaceSniffer 二进制快照");
            drawKvRow(L".du",         en ? L"Portable UTF-8 text snapshot (read & write)" : L"便携 UTF-8 文本格式快照（支持读写）");
            break;
        }
        case HelpTab::About:
        {
            if (doDraw)
            {
                DrawTextBox(dc, st.fonts.aboutBrand, p.text, L"NeoSniffer", RECT{ innerL, y, innerR, y + st.S(30) },
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            y += st.S(32);
            if (doDraw)
            {
                DrawTextBox(dc, st.fonts.small, p.textMuted, ss::i18n::T(L"about.license"),
                            RECT{ innerL, y, innerR, y + st.S(18) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            y += st.S(24);
            if (doDraw) FillRectFast(dc, RECT{ innerL, y, innerR, y + 1 }, p.border);
            y += st.S(14);

            drawParagraph(ss::i18n::T(L"about.body"), p.text);

            drawHeading(en ? L"Project & Environment" : L"项目与环境");
            // Clickable repository link row
            {
                const int hitId = nextHitId++;
                const int rowH = st.S(28);
                std::wstring lbl = ss::i18n::T(L"about.repo_label");
                std::wstring url = ss::i18n::T(L"about.repo_url");
                if (doDraw)
                {
                    int lblW = MeasureTextW(dc, st.fonts.ui, lbl);
                    int urlW = MeasureTextW(dc, st.fonts.ui, url);
                    DrawTextBox(dc, st.fonts.ui, p.textMuted, lbl, RECT{ innerL, y, innerL + lblW, y + rowH },
                                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    RECT urlRc{ innerL + lblW, y, std::min(innerR, innerL + lblW + urlW), y + rowH };
                    COLORREF lc = (st.hoverHitId == hitId) ? p.accentHover : p.accent;
                    DrawTextBox(dc, st.fonts.ui, lc, url, urlRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                    FillRectFast(dc, RECT{ urlRc.left, urlRc.bottom - st.S(4), urlRc.right, urlRc.bottom - st.S(3) }, lc);
                    st.hits.push_back({ InteractiveHit::Kind::Link, hitId, urlRc, url });
                }
                y += rowH + st.S(4);
            }

            if (!st.configPath.empty())
                drawKvRow(en ? L"Config XML" : L"配置文件", st.configPath, false, true);
            drawKvRow(en ? L"MCP Binary" : L"MCP 程序", st.mcpPath, false, true);
            break;
        }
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

    // Measure content height first so scrollbar state is always exact
    st.contentH = RenderTabContent(mem, st, false);
    st.UpdateScrollbarRects();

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
                        if (h.kind == InteractiveHit::Kind::CopyBtn)
                        {
                            if (CopyTextToClipboard(hwnd, h.payload))
                            {
                                st->copiedHitId = h.id;
                                SetTimer(hwnd, kCopyResetTimerId, 1800, nullptr);
                            }
                        }
                        else if (h.kind == InteractiveHit::Kind::Link)
                        {
                            ShellExecuteW(hwnd, L"open", h.payload.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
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

void ShowHelpDialog(HWND owner, HelpTab initialTab, int dpi, bool darkMode, const std::wstring& configPath)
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

    HelpState st{};
    st.dpi = (dpi > 0) ? dpi : 96;
    st.dark = darkMode;
    st.en = (ss::i18n::Current() == ss::i18n::Lang::En);
    st.pal = MakeHelpPalette(darkMode);
    st.fonts.Create(st.dpi);
    st.activeTab = initialTab;
    st.configPath = configPath;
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

    ApplyDwm(dlg, st.dark);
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
        if (msg.hwnd == dlg && msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
        {
            st.closed = true;
            continue;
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
