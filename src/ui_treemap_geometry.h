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

inline RECT TreemapPixelRect(const TreemapBox& box)
{
    return { RoundInt(box.x), RoundInt(box.y), RoundInt(box.x + box.w), RoundInt(box.y + box.h) };
}

} // namespace ss::ui::geometry
