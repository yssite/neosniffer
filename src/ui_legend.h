#pragma once
#include "ui_types.h"

namespace ss::ui {

struct LegendStyle
{
    HFONT font;
    int dpi;
    COLORREF text, dim, hover, active, accent, border;
};

struct TypeLegend
{
    static constexpr int More = -3;
    struct Hit { int group; RECT rect; };
    std::vector<Hit> hits;
    int hover = NoType, pinned = NoType, pressed = NoType;
    bool suppressPreview = false;

    int Highlight() const { return !suppressPreview && hover >= -1 ? hover : pinned; }
    void Leave() { hover = NoType; suppressPreview = false; }
    void Reset() { hits.clear(); Leave(); pressed = NoType; }
    int HitTest(POINT point) const;
    void Draw(HDC dc, RECT area, const LegendStyle& style, const AppConfig& cfg, FolderTypes folder);
    std::wstring Tip(FolderTypes folder, int64_t disk, const FileClasses& classes) const;
    int Choose(HWND owner, FolderTypes folder, const FileClasses& classes) const;
};

std::wstring TypeFilterTerm(int group, const FileClasses& classes);

} // namespace ss::ui
