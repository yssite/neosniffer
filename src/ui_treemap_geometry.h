#pragma once
#include "ui_treemap.h"
#include <algorithm>

// Shared by layout, hit testing, animation, and both renderers.
namespace ss::ui::geometry {

struct RectD
{
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
};

inline int ScalePx(int px, int dpi)
{
    return MulDiv(px, (dpi > 0) ? dpi : 96, 96);
}

inline int RoundInt(double v)
{
    return (v >= 0.0) ? static_cast<int>(v + 0.5) : static_cast<int>(v - 0.5);
}

// Header height by depth
//   - depth == 1: S(19) for top-level containers.
//   - depth == 2: S(18) for second-level containers.
//   - depth >= 3: S(17) to save vertical space in nested containers.
//   Scale with DPI, keeping at least 14 px for 7 pt header text.
inline int ContainerHeaderHeight(int depth, int dpi)
{
    int basePx = (depth <= 1) ? 19 : ((depth == 2) ? 18 : 17);
    return std::max(14, ScalePx(basePx, dpi));
}

// Colored rim width, excluding the outer 1 px border.
//   - depth <= 2: S(2) to distinguish the outer levels.
//   - depth >= 3: 1 px to leave room for nested children.
inline int ContainerRimPad(int depth, int dpi)
{
    if (depth <= 2) return std::max(2, ScalePx(2, dpi));
    return std::max(1, ScalePx(1, dpi));
}

// The fold is paint-only. Keep a legible minimum even when a folder has
// collapsed to a single tile. A plurality gets a smaller mark than a majority.
inline int TypeFoldSide(int w, int h, int depth, int dpi, bool tagged, bool mixed)
{
    if (w < ScalePx(tagged ? 35 : 20, dpi) || h < ScalePx(14, dpi)) return 0;
    const bool compact = w < ScalePx(56, dpi) || h < ScalePx(20, dpi);
    const double side = compact ? (mixed ? 4.5 : 6.3)
                      : depth <= 2 ? (mixed ? 6.75 : 8.25)
                                   : (mixed ? 5.25 : 6.75);
    return std::min(h - 4, std::max(5, RoundInt(side * dpi / 96.0)));
}

inline RECT TreemapPixelRect(const TreemapBox& box)
{
    return { RoundInt(box.x), RoundInt(box.y), RoundInt(box.x + box.w), RoundInt(box.y + box.h) };
}

} // namespace ss::ui::geometry
