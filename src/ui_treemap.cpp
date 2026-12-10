#include "ui_treemap.h"
#include "i18n.h"
#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>

namespace ss::ui {
namespace {

struct ReleaseCom
{
    void operator()(IUnknown* object) const { object->Release(); }
};

template<typename T>
using ComPtr = std::unique_ptr<T, ReleaseCom>;

// ============================================================================
// Math and geometry helpers independent of Windows min/max macros.
// ============================================================================

template <typename T>
inline T MinVal(T a, T b) { return (a < b) ? a : b; }

template <typename T>
inline T MaxVal(T a, T b) { return (a > b) ? a : b; }

template <typename T>
inline T ClampVal(T v, T lo, T hi) { return (v < lo) ? lo : ((v > hi) ? hi : v); }


inline int FloorInt(double v)
{
    int i = static_cast<int>(v);
    return (v < static_cast<double>(i)) ? (i - 1) : i;
}

inline int RoundInt(double v)
{
    return (v >= 0.0) ? static_cast<int>(v + 0.5) : static_cast<int>(v - 0.5);
}

inline BYTE ClampByte(int v)
{
    return static_cast<BYTE>(ClampVal(v, 0, 255));
}

inline double SqrtD(double x)
{
    if (x <= 0.0) return 0.0;
    double g = (x >= 1.0) ? x : 1.0;
    for (int i = 0; i < 12; ++i) {
        g = 0.5 * (g + x / g);
    }
    return g;
}

inline int ScalePx(int px, int dpi)
{
    return MulDiv(px, (dpi > 0) ? dpi : 96, 96);
}

inline int RectW(const RECT& r) { return r.right - r.left; }
inline int RectH(const RECT& r) { return r.bottom - r.top; }

inline bool RectIntersects(const RECT& a, const RECT& b)
{
    return a.left < b.right && a.right > b.left &&
           a.top < b.bottom && a.bottom > b.top;
}

// ============================================================================
// Tree node, path, and time helpers. Node names are accessed without heap allocation.
// ============================================================================

struct WStrSpan
{
    const wchar_t* data = nullptr;
    size_t         len  = 0;
};

inline WStrSpan GetNodeNameSpan(const ss::Tree& tree, uint32_t node)
{
    if (!tree.Valid(node)) return {};
    const ss::Node& n = tree.nodes[node];
    size_t off = static_cast<size_t>(n.nameOff);
    size_t len = static_cast<size_t>(n.nameLen);
    if (off + len > tree.names.size()) return {};
    return { tree.names.data() + off, len };
}

template <typename TStr>
inline std::wstring ToWString(const TStr& s)
{
    if constexpr (requires { std::wstring(s); }) {
        return std::wstring(s);
    } else if constexpr (requires { s.data(); s.size(); }) {
        return std::wstring(s.data(), s.size());
    } else {
        return std::wstring();
    }
}

template <typename K>
inline bool IsKindDrive(K k)
{
    if constexpr (std::is_integral_v<K>) return static_cast<ss::Kind>(k) == ss::Kind::Drive;
    else if constexpr (requires { K::Drive; }) return k == K::Drive;
    else return false;
}

template <typename K>
inline bool IsKindFolder(K k)
{
    if constexpr (std::is_integral_v<K>) return static_cast<ss::Kind>(k) == ss::Kind::Folder;
    else if constexpr (requires { K::Folder; }) return k == K::Folder;
    else return false;
}

template <typename K>
inline bool IsKindFree(K k)
{
    if constexpr (std::is_integral_v<K>) return static_cast<ss::Kind>(k) == ss::Kind::FreeSpace;
    else if constexpr (requires { K::FreeSpace; }) return k == K::FreeSpace;
    else return false;
}

template <typename K>
inline bool IsKindUnknown(K k)
{
    if constexpr (std::is_integral_v<K>) {
        auto sk = static_cast<ss::Kind>(k);
        return sk == ss::Kind::Unknown || sk == ss::Kind::Missing;
    } else if constexpr (requires { K::Unknown; }) {
        return k == K::Unknown;
    } else {
        return false;
    }
}

inline std::wstring GetNodeFullPath(const ss::Tree& tree, uint32_t node)
{
    return ToWString(tree.Path(node));
}

template <typename F>
inline uint64_t ToFileTimeU64(const F& ft)
{
    if constexpr (requires { ft.dwLowDateTime; ft.dwHighDateTime; }) {
        return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) |
               static_cast<uint64_t>(ft.dwLowDateTime);
    } else if constexpr (requires { static_cast<int64_t>(ft); }) {
        int64_t s = static_cast<int64_t>(ft);
        if (s <= 0) return 0;
        uint64_t raw = static_cast<uint64_t>(s);
        if (raw >= 10000000000000000ULL) return raw;
        if (raw >= 100000000000ULL)      return raw * 10000ULL + 116444736000000000ULL;
        return raw * 10000000ULL + 116444736000000000ULL;
    } else {
        return 0;
    }
}

template <typename TNode>
inline uint64_t GetNodeModTime(const TNode& n)
{
    if constexpr (requires { n.modified; }) return ToFileTimeU64(n.modified);
    else if constexpr (requires { n.mtime; }) return ToFileTimeU64(n.mtime);
    else return 0;
}

// ============================================================================
// Container geometry shared by layout and rendering.
// ============================================================================

// Header height by depth
//   - depth == 1: S(19) for top-level containers.
//   - depth == 2: S(18) for second-level containers.
//   - depth >= 3: S(17) to save vertical space in nested containers.
//   Scale with DPI, keeping at least 14 px for 7 pt header text.
inline int ContainerHeaderHeight(int depth, int dpi)
{
    int basePx = (depth <= 1) ? 19 : ((depth == 2) ? 18 : 17);
    return MaxVal(14, ScalePx(basePx, dpi));
}

// Colored rim width, excluding the outer 1 px border.
//   - depth <= 2: S(2) to distinguish the outer levels.
//   - depth >= 3: 1 px to leave room for nested children.
inline int ContainerRimPad(int depth, int dpi)
{
    if (depth <= 2) return MaxVal(2, ScalePx(2, dpi));
    return MaxVal(1, ScalePx(1, dpi));
}

struct ContainerGeometry
{
    RECT headerRect;     // Header strip inside the outer border
    RECT childWellRect;  // Inset child area with a 1 px inner seam
};

// Derive the header and child area from the outer box.
//   - The outer 1 px border separates adjacent containers.
//   - The header occupies the next headerH pixels and uses a darker fill.
//   - A 1 px inset below the header and the side and bottom rim leave a visible frame.
//   - Children stay inside childWellRect, whose edge forms the inner seam.
inline ContainerGeometry ComputeContainerGeometry(const RECT& outer, int depth, int dpi)
{
    int headerH = ContainerHeaderHeight(depth, dpi);
    int rimPad  = ContainerRimPad(depth, dpi);
    int sideIn  = 1 + rimPad;            // Outer border plus colored rim
    int topIn   = 1 + headerH + 1;       // Top border, header, and inner inset

    int hdrBot = MinVal(outer.bottom - 1, outer.top + 1 + headerH);
    RECT hdr{ outer.left + 1, outer.top + 1, outer.right - 1, hdrBot };
    RECT well{
        outer.left + sideIn,
        outer.top + topIn,
        outer.right - sideIn,
        outer.bottom - sideIn
    };
    return { hdr, well };
}

// ============================================================================
// Nested squarified layout
// ============================================================================

struct RectD
{
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
};

inline double NodeWeight(const ss::Tree& t, uint32_t n)
{
    const ss::Node& nd = t.nodes[n];
    return static_cast<double>(nd.disk > 0 ? nd.disk : nd.size);
}

void SquarifyLayout(const ss::Tree& t, const std::vector<uint32_t>& items, double total,
                    double ax, double ay, double aw, double ah, int proportions,
                    std::vector<RectD>& out)
{
    const size_t n = items.size();
    out.clear();
    if (n == 0 || aw <= 0.0 || ah <= 0.0 || total <= 0.0) return;

    // Warp aspect ratio inside virtual layout coordinates and map back linearly so
    // every box stays strictly within [ax, ax+aw] x [ay, ay+ah] with zero overflow/clipping.
    int propClamped = ClampVal(proportions, -60, 60);
    double warp = (propClamped == 0) ? 1.0 : std::pow(2.0, static_cast<double>(propClamped) / 100.0);
    double vw = aw / warp;
    double vh = ah * warp;
    const double area = vw * vh;
    std::vector<double> a(n);
    for (size_t i = 0; i < n; ++i) {
        a[i] = NodeWeight(t, items[i]) / total * area;
    }

    size_t idx = 0;
    double x = 0.0, y = 0.0, w = vw, h = vh;
    while (idx < n) {
        double side = MinVal(w, h);
        if (side <= 0.001) break;

        size_t rowEnd = idx;
        double rowSum = 0.0;
        double worstNow = 1e300;
        double curMx = 0.0;
        double curMn = 1e300;

        while (rowEnd < n) {
            double s = rowSum + a[rowEnd];
            double mx = MaxVal(curMx, a[rowEnd]);
            double mn = MinVal(curMn, a[rowEnd]);
            double worst = (mn <= 0.0 || s <= 0.0)
                ? 1e300
                : MaxVal(side * side * mx / (s * s), (s * s) / (side * side * mn));
            if (rowEnd > idx && worst > worstNow) break;
            rowSum = s;
            curMx = mx;
            curMn = mn;
            worstNow = worst;
            ++rowEnd;
        }
        if (rowEnd == idx) rowEnd = idx + 1;
        if (rowSum <= 0.0) break;

        bool vertical = (w >= h);
        double strip = vertical ? (rowSum / h) : (rowSum / w);
        if (strip < 0.0) strip = 0.0;
        double cursor = vertical ? y : x;
        for (size_t k = idx; k < rowEnd; ++k) {
            double extent = (strip > 0.0) ? (a[k] / strip) : 0.0;
            if (vertical) out.push_back({ ax + x * warp, ay + cursor / warp, strip * warp, extent / warp });
            else          out.push_back({ ax + cursor * warp, ay + y / warp, extent * warp, strip / warp });
            cursor += extent;
        }
        if (vertical) { x += strip; w -= strip; }
        else          { y += strip; h -= strip; }
        idx = rowEnd;
        if (w <= 0.5 || h <= 0.5) break;
    }
    while (out.size() < n) out.push_back({ 0.0, 0.0, 0.0, 0.0 });
}

void CollectNestedBoxes(const ss::Tree& t, uint32_t node, int depth,
                        double x, double y, double w, double h,
                        const TreemapLayoutOptions& opt,
                        std::vector<TreemapBox>& outBoxes)
{
    if (!t.Valid(node) || depth >= opt.maxDepth) return;
    if (static_cast<int>(outBoxes.size()) >= opt.maxBoxes) return;

    const int dpi = (opt.dpi > 0) ? opt.dpi : 96;
    const double minSz = MaxVal(1.0, opt.minElementSizePx);

    // At positive depth this node has a container box.
    // Reserve its header and rim before subdividing the remaining area.
    double cx = x, cy = y, cw = w, ch = h;
    if (depth > 0) {
        bool beyondBudget = (depth >= opt.detailLevel);
        if (beyondBudget) {
            if (!opt.autoDrill) return;
            if (w < static_cast<double>(ScalePx(88, dpi)) ||
                h < static_cast<double>(ScalePx(58, dpi))) {
                return;
            }
        }
        int headerH = ContainerHeaderHeight(depth, dpi);
        int rimPad  = ContainerRimPad(depth, dpi);
        double sideIn = static_cast<double>(1 + rimPad);
        double topIn  = static_cast<double>(1 + headerH + 1);
        cx = x + sideIn;
        cy = y + topIn;
        cw = w - sideIn * 2.0;
        ch = h - topIn - sideIn;

        double minChildW = MaxVal(minSz * 2.0, static_cast<double>(ScalePx(22, dpi)));
        double minChildH = MaxVal(minSz * 2.0, static_cast<double>(ScalePx(16, dpi)));
        if (cw < minChildW || ch < minChildH) return;
    } else {
        if (cw < minSz * 2.0 || ch < minSz * 2.0) return;
    }

    std::vector<uint32_t> kids;
    double total = 0.0;
    size_t guard = 0;
    const size_t maxNodes = t.nodes.size();
    for (uint32_t c = t.nodes[node].firstChild;
         c != ss::Node::kNone && t.Valid(c) && guard++ < maxNodes;
         c = t.nodes[c].nextSibling) {
        uint8_t k = t.nodes[c].kind;
        if (IsKindFree(k) && !opt.showFree) continue;
        if (IsKindUnknown(k) && !opt.showUnknown) continue;
        double wgt = NodeWeight(t, c);
        if (wgt <= 0.0) continue;
        kids.push_back(c);
        total += wgt;
    }
    if (kids.empty() || total <= 0.0) return;

    if (opt.sortBySize) {
        std::sort(kids.begin(), kids.end(), [&](uint32_t a, uint32_t b) {
            return NodeWeight(t, a) > NodeWeight(t, b);
        });
    }

    std::vector<RectD> rects;
    SquarifyLayout(t, kids, total, cx, cy, cw, ch, opt.proportions, rects);

    for (size_t i = 0; i < kids.size() && i < rects.size(); ++i) {
        if (static_cast<int>(outBoxes.size()) >= opt.maxBoxes) break;
        const RectD& r = rects[i];
        if (r.w < minSz || r.h < minSz) continue;

        TreemapBox box{};
        box.node  = kids[i];
        box.x     = r.x;
        box.y     = r.y;
        box.w     = r.w;
        box.h     = r.h;
        box.depth = depth + 1;
        outBoxes.push_back(box);

        // Only directories subdivide. A directory without visible children is drawn as a leaf.
        if (t.nodes[kids[i]].IsFolder() && t.nodes[kids[i]].firstChild != ss::Node::kNone) {
            CollectNestedBoxes(t, kids[i], depth + 1, r.x, r.y, r.w, r.h, opt, outBoxes);
        }
    }
}

// ============================================================================
// Rendering colors, fonts, labels, and containers
// ============================================================================

struct HslColor
{
    double h; // 0..1
    double s; // 0..1
    double l; // 0..1
};

inline HslColor RgbToHsl(COLORREF c)
{
    double r = GetRValue(c) / 255.0;
    double g = GetGValue(c) / 255.0;
    double b = GetBValue(c) / 255.0;
    double cmax = MaxVal(r, MaxVal(g, b));
    double cmin = MinVal(r, MinVal(g, b));
    double delta = cmax - cmin;

    HslColor out{ 0.0, 0.0, 0.5 * (cmax + cmin) };
    if (delta > 1e-6) {
        out.s = (out.l > 0.5) ? (delta / (2.0 - cmax - cmin))
                              : (delta / (cmax + cmin));
        if (cmax == r) {
            out.h = (g - b) / delta + ((g < b) ? 6.0 : 0.0);
        } else if (cmax == g) {
            out.h = (b - r) / delta + 2.0;
        } else {
            out.h = (r - g) / delta + 4.0;
        }
        out.h /= 6.0;
    }
    return out;
}

inline double HueToRgb(double p, double q, double t)
{
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5)       return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

inline COLORREF HslToRgb(HslColor c)
{
    double s = ClampVal(c.s, 0.0, 1.0);
    double l = ClampVal(c.l, 0.0, 1.0);
    double r = l, g = l, b = l;
    if (s > 1e-6) {
        double q = (l < 0.5) ? (l * (1.0 + s)) : (l + s - l * s);
        double p = 2.0 * l - q;
        r = HueToRgb(p, q, c.h + 1.0 / 3.0);
        g = HueToRgb(p, q, c.h);
        b = HueToRgb(p, q, c.h - 1.0 / 3.0);
    }
    return RGB(ClampByte(RoundInt(r * 255.0)),
               ClampByte(RoundInt(g * 255.0)),
               ClampByte(RoundInt(b * 255.0)));
}

inline COLORREF BlendColor(COLORREF a, COLORREF b, double t)
{
    t = ClampVal(t, 0.0, 1.0);
    double inv = 1.0 - t;
    int r  = RoundInt(GetRValue(a) * inv + GetRValue(b) * t);
    int g  = RoundInt(GetGValue(a) * inv + GetGValue(b) * t);
    int bl = RoundInt(GetBValue(a) * inv + GetBValue(b) * t);
    return RGB(ClampByte(r), ClampByte(g), ClampByte(bl));
}

// sRGB-to-linear luminance lookup table initialized once.
inline double SrgbByteToLinear(int ch)
{
    static double table[256];
    static bool initialized = false;
    if (!initialized) {
        for (int i = 0; i < 256; ++i) {
            double c = i / 255.0;
            if (c <= 0.04045) {
                table[i] = c / 12.92;
            } else {
                double x = (c + 0.055) / 1.055;
                double x2 = x * x;
                double s2 = SqrtD(x);
                double s4 = SqrtD(s2);
                double s8 = SqrtD(s4);
                double s16 = SqrtD(s8);
                double s32 = SqrtD(s16);
                double s64 = SqrtD(s32);
                double s128 = SqrtD(s64);
                table[i] = x2 * s4 * s8 * s64 * s128; // x^2.3984375 ≈ x^2.4
            }
        }
        initialized = true;
    }
    return table[ClampVal(ch, 0, 255)];
}

inline double RelativeLuminance(COLORREF c)
{
    return 0.2126 * SrgbByteToLinear(GetRValue(c)) +
           0.7152 * SrgbByteToLinear(GetGValue(c)) +
           0.0722 * SrgbByteToLinear(GetBValue(c));
}

inline double ContrastRatio(COLORREF c1, COLORREF c2)
{
    double y1 = RelativeLuminance(c1);
    double y2 = RelativeLuminance(c2);
    double hi = MaxVal(y1, y2);
    double lo = MinVal(y1, y2);
    return (hi + 0.05) / (lo + 0.05);
}

constexpr COLORREF TileText(bool dark) { return dark ? RGB(246, 248, 252) : RGB(19, 24, 33); }
constexpr COLORREF TileSizeText(bool dark) { return dark ? RGB(222, 231, 244) : RGB(44, 55, 70); }

// Keep the configured hue and bring only out-of-range fills into the theme's
// tonal range. The dimmer, smaller size text sets the 4.5:1 contrast floor.
inline COLORREF FitTileContrast(COLORREF fill, bool dark)
{
    static const double darkMax = (RelativeLuminance(TileSizeText(true)) + 0.05) / 4.5 - 0.05;
    static const double lightMin = (RelativeLuminance(TileSizeText(false)) + 0.05) * 4.5 - 0.05;
    auto fits = [dark](COLORREF color) {
        double luminance = RelativeLuminance(color);
        return dark ? luminance <= darkMax : luminance >= lightMin;
    };
    if (fits(fill)) return fill;

    const COLORREF neutral = dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
    double low = 0.0, high = 1.0;
    COLORREF best = neutral;
    for (int i = 0; i < 7; ++i)
    {
        double mid = (low + high) * 0.5;
        COLORREF candidate = BlendColor(fill, neutral, mid);
        if (fits(candidate))
        {
            best = candidate;
            high = mid;
        }
        else low = mid;
    }
    return best;
}

inline COLORREF ComputeBoxColor(const ss::Node& node, int depth, const TreemapStyle& style)
{
    bool isDrive   = IsKindDrive(node.kind);
    bool isFolder  = IsKindFolder(node.kind);
    bool isFree    = IsKindFree(node.kind);
    bool isUnknown = IsKindUnknown(node.kind);

    COLORREF base = style.fileColor;
    bool usedClassColor = false;
    if (isDrive) {
        base = style.driveColor;
    } else if (isFolder) {
        base = style.folderColor;
    } else if (isFree) {
        base = style.freeColor;
    } else if (isUnknown) {
        base = style.unknownColor;
    } else {
        base = style.fileColor;
        if (style.showFileClassColors && style.classes != nullptr) {
            int g = static_cast<int>(node.group);
            if (g >= 0 && static_cast<size_t>(g) < style.classes->size()) {
                base = (*style.classes)[static_cast<size_t>(g)].color;
                usedClassColor = true;
            }
        }
    }

    HslColor hsl = RgbToHsl(base);
    if (style.dark) {
        if (isFolder || isDrive) {
            hsl.l = ClampVal(hsl.l * 0.62, 0.20, 0.34);
            hsl.s = ClampVal(hsl.s * 1.04, 0.0, 0.65);
        } else if (isFree || isUnknown) {
            hsl.l = ClampVal(hsl.l * 0.93, 0.23, 0.36);
            hsl.s = ClampVal(hsl.s * 0.96, 0.0, 0.55);
        } else {
            hsl.s *= 0.88;
            hsl.l = ClampVal(hsl.l * (usedClassColor ? 0.70 : 0.76), 0.24, 0.40);
        }
    } else {
        if (isFolder || isDrive) {
            hsl.l = ClampVal(hsl.l * 1.30, 0.59, 0.73);
            hsl.s = ClampVal(hsl.s * 0.87, 0.0, 0.68);
        } else if (isFree) {
            hsl.l = ClampVal(hsl.l * 1.85, 0.56, 0.69);
            hsl.s = ClampVal(hsl.s * 1.10, 0.0, 0.55);
        } else if (isUnknown) {
            hsl.l = ClampVal(hsl.l * 1.90, 0.60, 0.74);
            hsl.s = ClampVal(hsl.s * 1.10, 0.0, 0.55);
        } else {
            hsl.l = ClampVal(hsl.l * (usedClassColor ? 1.28 : 1.21), 0.64, 0.80);
            hsl.s *= 0.90;
        }
    }

    int lc = ClampVal(style.levelContrast, 0, 50);
    int levels = ClampVal(depth - 1, 0, 16);
    if (lc > 0 && (isFolder || isDrive)) {
        const double contrast = static_cast<double>(lc) / 50.0;
        const double strength = (style.dark ? 0.57 : 0.67) * contrast / (0.12 + contrast);
        hsl.l += (style.dark ? 0.26 : -0.31) * strength;
        const COLORREF inner = FitTileContrast(HslToRgb(hsl), style.dark);
        const COLORREF outer = style.dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
        // Start with a readable inner shade. Moving toward the theme surface
        // for outer levels preserves contrast without clipping adjacent bands.
        return BlendColor(inner, outer, strength / (1.0 + levels * (style.dark ? 0.55 : 0.90)));
    }
    if (lc > 0 && levels > 0) {
        const double contrast = static_cast<double>(lc) / 50.0;
        const double strength = MinVal(0.60, levels * (0.08 + 0.08 * contrast));
        const double ceiling = style.dark ? 0.43 : 0.93;
        hsl.l += strength * MaxVal(0.0, ceiling - hsl.l);
    }

    return FitTileContrast(HslToRgb(hsl), style.dark);
}

// ============================================================================
// Cached GDI resources include four font sizes, ASCII and CJK widths, and DIBs.
// Fonts, device contexts, and bitmaps are released by the cache destructor.
// The cache avoids creating fonts each frame.
// ============================================================================

constexpr int kFontTierCount = 4; // 0: 10pt, 1: 9pt, 2: 8pt, 3: 7pt

struct GdiCache
{
    int cachedDpi      = 0;
    int cachedBasePt   = 0;

    std::array<HFONT, kFontTierCount> regFont{};
    std::array<HFONT, kFontTierCount> semiFont{};
    std::array<int,   kFontTierCount> fontH{};
    std::array<int,   kFontTierCount> regEllipsisW{};
    std::array<int,   kFontTierCount> semiEllipsisW{};
    std::array<int,   kFontTierCount> regCjkW{};
    std::array<int,   kFontTierCount> semiCjkW{};
    std::array<int,   kFontTierCount> min3FloorW{};
    std::array<std::array<uint8_t, 128>, kFontTierCount> regCharW{};
    std::array<std::array<uint8_t, 128>, kFontTierCount> semiCharW{};

    HFONT fontTipTitle = nullptr;
    HFONT fontTipBody  = nullptr;
    std::array<HFONT, 2 * kFontTierCount + 2> writeFonts{};
    std::array<ComPtr<IDWriteTextFormat>, 2 * kFontTierCount + 2> writeFormats;
    int   hTipTitle    = 18;
    int   hTipBody     = 15;

    // 1x1 32-bit DIB for blending a translucent solid color.
    HDC       alphaDc     = nullptr;
    HBITMAP   alphaBmp    = nullptr;
    HGDIOBJ   alphaOld    = nullptr;
    uint32_t* alphaBits   = nullptr;

    // Reusable premultiplied DIB for antialiased tag dots and tooltip shadows.
    HDC       scratchDc   = nullptr;
    HBITMAP   scratchBmp  = nullptr;
    HGDIOBJ   scratchOld  = nullptr;
    uint32_t* scratchBits = nullptr;
    int       scratchW    = 0;
    int       scratchH    = 0;

    ~GdiCache()
    {
        DestroyFonts();
        if (alphaDc) {
            if (alphaOld) SelectObject(alphaDc, alphaOld);
            if (alphaBmp) DeleteObject(alphaBmp);
            DeleteDC(alphaDc);
            alphaDc = nullptr;
            alphaBmp = nullptr;
            alphaOld = nullptr;
            alphaBits = nullptr;
        }
        if (scratchDc) {
            if (scratchOld) SelectObject(scratchDc, scratchOld);
            if (scratchBmp) DeleteObject(scratchBmp);
            DeleteDC(scratchDc);
            scratchDc = nullptr;
            scratchBmp = nullptr;
            scratchOld = nullptr;
            scratchBits = nullptr;
        }
    }

    void DestroyFonts()
    {
        writeFonts.fill(nullptr);
        for (auto& format : writeFormats) format.reset();
        auto del = [](HFONT& f) {
            if (f) { DeleteObject(f); f = nullptr; }
        };
        for (int i = 0; i < kFontTierCount; ++i) {
            del(regFont[i]);
            del(semiFont[i]);
        }
        del(fontTipTitle);
        del(fontTipBody);
    }

    static HFONT MakeFont(int pt, int dpi, int weight)
    {
        return CreateFontW(
            -MulDiv(pt, dpi, 72), 0, 0, 0,
            weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe UI");
    }

    static int MeasureFontHeight(HDC dc, HFONT font, int fallback)
    {
        if (!font) return fallback;
        HGDIOBJ old = SelectObject(dc, font);
        TEXTMETRICW tm{};
        int h = GetTextMetricsW(dc, &tm) ? static_cast<int>(tm.tmHeight) : fallback;
        SelectObject(dc, old);
        return MaxVal(1, h);
    }

    static void FillCharWidthTable(HDC dc, HFONT font, int fallbackAvg,
                                   std::array<uint8_t, 128>& outAscii,
                                   int& outCjkW, int& outEllipsisW)
    {
        HGDIOBJ old = SelectObject(dc, font);
        int widths[128]{};
        if (GetCharWidth32W(dc, 0, 127, widths)) {
            for (int c = 0; c < 128; ++c) {
                int w = (widths[c] > 0) ? widths[c] : fallbackAvg;
                outAscii[static_cast<size_t>(c)] = static_cast<uint8_t>(ClampVal(w, 1, 255));
            }
        } else {
            TEXTMETRICW tm{};
            int avg = GetTextMetricsW(dc, &tm) ? MaxVal(3, static_cast<int>(tm.tmAveCharWidth)) : fallbackAvg;
            for (int c = 0; c < 128; ++c) {
                outAscii[static_cast<size_t>(c)] = static_cast<uint8_t>(ClampVal(avg, 1, 255));
            }
        }
        SIZE cjkSz{};
        wchar_t cjkSample = L'中';
        if (GetTextExtentPoint32W(dc, &cjkSample, 1, &cjkSz) && cjkSz.cx > 0) {
            outCjkW = static_cast<int>(cjkSz.cx);
        } else {
            outCjkW = fallbackAvg * 2;
        }
        SIZE ellSz{};
        if (GetTextExtentPoint32W(dc, L"...", 3, &ellSz) && ellSz.cx > 0) {
            outEllipsisW = static_cast<int>(ellSz.cx);
        } else {
            outEllipsisW = MaxVal(6, fallbackAvg);
        }
        SelectObject(dc, old);
    }

    void EnsureFonts(HDC dc, int dpi, int cfgFontPt)
    {
        dpi = (dpi > 0) ? dpi : 96;
        int basePt = (cfgFontPt > 0) ? ClampVal(cfgFontPt, 7, 24) : 9;
        if (dpi == cachedDpi && basePt == cachedBasePt && regFont[0] != nullptr) {
            return;
        }
        DestroyFonts();

        // The default 9 pt setting uses 10/9/8/7 pt. User settings shift all tiers, with a 7 pt minimum.
        int shift = ClampVal(basePt - 9, -2, 6);
        const int tierPts[kFontTierCount] = {
            MaxVal(7, 10 + shift),
            MaxVal(7,  9 + shift),
            MaxVal(7,  8 + shift),
            MaxVal(7,  7 + shift)
        };

        for (int i = 0; i < kFontTierCount; ++i) {
            int pt = tierPts[i];
            regFont[i]  = MakeFont(pt, dpi, FW_NORMAL);
            semiFont[i] = MakeFont(pt, dpi, FW_SEMIBOLD);
            int fallbackH = MaxVal(9, ScalePx(pt + 5, dpi));
            fontH[i] = MeasureFontHeight(dc, regFont[i], fallbackH);
            int fallbackAvg = MaxVal(4, ScalePx(pt - 2, dpi));
            FillCharWidthTable(dc, regFont[i],  fallbackAvg, regCharW[i],  regCjkW[i],  regEllipsisW[i]);
            FillCharWidthTable(dc, semiFont[i], fallbackAvg, semiCharW[i], semiCjkW[i], semiEllipsisW[i]);
            // Fast reject threshold based on the width of three narrow characters.
            min3FloorW[i] = MaxVal(6, static_cast<int>(regCharW[i]['i']) * 3);
        }

        fontTipTitle = MakeFont(11, dpi, FW_SEMIBOLD);
        fontTipBody  = MakeFont(9,  dpi, FW_NORMAL);
        hTipTitle    = MeasureFontHeight(dc, fontTipTitle, ScalePx(19, dpi));
        hTipBody     = MeasureFontHeight(dc, fontTipBody,  ScalePx(15, dpi));

        cachedDpi    = dpi;
        cachedBasePt = basePt;
    }

    bool EnsureWriteFormats()
    {
        if (writeFormats.front()) return true;
        static auto factory = [] {
            IDWriteFactory* ptr = nullptr;
            DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                reinterpret_cast<IUnknown**>(&ptr));
            return ComPtr<IDWriteFactory>(ptr);
        }();
        if (!factory) return false;

        for (int i = 0; i < kFontTierCount; ++i) {
            writeFonts[2 * i] = regFont[i];
            writeFonts[2 * i + 1] = semiFont[i];
        }
        writeFonts[2 * kFontTierCount] = fontTipTitle;
        writeFonts[2 * kFontTierCount + 1] = fontTipBody;

        DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        decltype(writeFormats) formats;
        for (size_t i = 0; i < formats.size(); ++i) {
            LOGFONTW font{};
            if (!GetObjectW(writeFonts[i], sizeof(font), &font)) return false;
            IDWriteTextFormat* rawFormat = nullptr;
            if (FAILED(factory->CreateTextFormat(font.lfFaceName, nullptr,
                    static_cast<DWRITE_FONT_WEIGHT>(font.lfWeight), DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(-font.lfHeight),
                    L"", &rawFormat))) return false;
            formats[i].reset(rawFormat);
            IDWriteInlineObject* rawSign = nullptr;
            if (FAILED(factory->CreateEllipsisTrimmingSign(rawFormat, &rawSign))) return false;
            ComPtr<IDWriteInlineObject> sign(rawSign);
            if (FAILED(rawFormat->SetTrimming(&trim, sign.get())) ||
                FAILED(rawFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP))) return false;
        }
        writeFormats = std::move(formats);
        return true;
    }

    bool EnsureAlphaPixel()
    {
        if (alphaDc && alphaBmp && alphaBits) return true;
        alphaDc = CreateCompatibleDC(nullptr);
        if (!alphaDc) return false;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = 1;
        bmi.bmiHeader.biHeight      = -1;
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        alphaBmp = CreateDIBSection(alphaDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!alphaBmp || !bits) {
            if (alphaBmp) { DeleteObject(alphaBmp); alphaBmp = nullptr; }
            DeleteDC(alphaDc);
            alphaDc = nullptr;
            return false;
        }
        alphaBits = static_cast<uint32_t*>(bits);
        alphaOld  = SelectObject(alphaDc, alphaBmp);
        return true;
    }

    bool EnsureScratch(int w, int h)
    {
        if (w <= 0 || h <= 0) return false;
        if (scratchDc && scratchBmp && scratchBits && w <= scratchW && h <= scratchH) {
            return true;
        }
        int nw = MaxVal(w, scratchW);
        int nh = MaxVal(h, scratchH);
        if (!scratchDc) {
            scratchDc = CreateCompatibleDC(nullptr);
            if (!scratchDc) return false;
        } else if (scratchBmp) {
            SelectObject(scratchDc, scratchOld);
            DeleteObject(scratchBmp);
            scratchBmp  = nullptr;
            scratchOld  = nullptr;
            scratchBits = nullptr;
        }
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = nw;
        bmi.bmiHeader.biHeight      = -nh;
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        scratchBmp = CreateDIBSection(scratchDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!scratchBmp || !bits) {
            if (scratchBmp) { DeleteObject(scratchBmp); scratchBmp = nullptr; }
            scratchW = 0;
            scratchH = 0;
            return false;
        }
        scratchBits = static_cast<uint32_t*>(bits);
        scratchOld  = SelectObject(scratchDc, scratchBmp);
        scratchW    = nw;
        scratchH    = nh;
        return true;
    }
};

inline GdiCache& GetGdiCache()
{
    static GdiCache cache;
    return cache;
}

// Estimate text width in O(length) using the cached glyph widths.
inline int EstimateTextWidthPx(const GdiCache& cache, int tier, bool semibold,
                               const wchar_t* s, size_t len)
{
    if (!s || len == 0) return 0;
    const auto& tbl = semibold ? cache.semiCharW[tier] : cache.regCharW[tier];
    const int cjkW  = semibold ? cache.semiCjkW[tier]  : cache.regCjkW[tier];
    int sum = 0;
    for (size_t i = 0; i < len; ++i) {
        wchar_t ch = s[i];
        sum += (ch < 128) ? static_cast<int>(tbl[static_cast<size_t>(ch)]) : cjkW;
    }
    return sum;
}

// ----------------------------------------------------------------------------
// Choose among the 10, 9, 8, and 7 pt label fonts.
//   1. Skip boxes below 9 px tall.
//   2. Try to fit the full name from the largest font to the smallest.
//      A smaller font can preserve a full name such as cas_18.cas.
//   3. If the full name never fits, try truncation from largest to smallest.
//      At 10, 9, and 8 pt, reserve space for three characters and the ellipsis.
//      At 7 pt, allow truncation when the first min(3, len) characters fit.
//   4. Return -1 when the smallest font still cannot fit the minimum label.
// ----------------------------------------------------------------------------
inline int SelectLabelFontTier(const GdiCache& cache, bool semibold,
                               const wchar_t* s, size_t len,
                               int availW, int availH, int minTier = 0)
{
    if (!s || len == 0 || availH < 9 || availW < cache.min3FloorW[kFontTierCount - 1]) {
        return -1;
    }
    minTier = ClampVal(minTier, 0, kFontTierCount - 1);

    auto heightFits = [&](int t) -> bool {
        if (t == kFontTierCount - 1) return availH >= 9;
        return availH >= cache.fontH[t] - 1;
    };

    // Pass A finds the largest font that fits the full name.
    for (int t = minTier; t < kFontTierCount; ++t) {
        if (!heightFits(t)) continue;
        if (EstimateTextWidthPx(cache, t, semibold, s, len) <= availW) {
            return t;
        }
    }

    // Pass B finds the largest font that can show a meaningful truncated label.
    const size_t prefixLen = MinVal<size_t>(3, len);
    for (int t = minTier; t < kFontTierCount; ++t) {
        if (!heightFits(t)) continue;
        int w3 = EstimateTextWidthPx(cache, t, semibold, s, prefixLen);
        int ellW = semibold ? cache.semiEllipsisW[t] : cache.regEllipsisW[t];
        int needW = (t < kFontTierCount - 1 && len > prefixLen) ? (w3 + ellW) : w3;
        if (needW <= availW) {
            return t;
        }
    }
    return -1;
}

// ============================================================================
// GDI fill and blend primitives using cached resources.
// ============================================================================

struct FastBrushState
{
    HBRUSH   brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    COLORREF last  = CLR_INVALID;

    inline void Fill(HDC dc, const RECT& r, COLORREF color)
    {
        if (r.right <= r.left || r.bottom <= r.top) return;
        if (color != last) {
            SetDCBrushColor(dc, color);
            last = color;
        }
        FillRect(dc, &r, brush);
    }
};

inline void FillRectSolid(HDC dc, const RECT& r, COLORREF color)
{
    if (r.right <= r.left || r.bottom <= r.top) return;
    HBRUSH brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, brush);
}

inline void FillRectAlpha(HDC dc, const RECT& r, COLORREF color, BYTE alpha)
{
    if (r.right <= r.left || r.bottom <= r.top || alpha == 0) return;
    if (alpha == 255) {
        FillRectSolid(dc, r, color);
        return;
    }
    GdiCache& cache = GetGdiCache();
    if (!cache.EnsureAlphaPixel()) return;

    *cache.alphaBits = (static_cast<uint32_t>(GetRValue(color)) << 16) |
                       (static_cast<uint32_t>(GetGValue(color)) << 8)  |
                        static_cast<uint32_t>(GetBValue(color));

    BLENDFUNCTION bf{};
    bf.BlendOp             = AC_SRC_OVER;
    bf.BlendFlags          = 0;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat         = 0;
    AlphaBlend(dc, r.left, r.top, RectW(r), RectH(r),
               cache.alphaDc, 0, 0, 1, 1, bf);
}

inline void DrawSolidFrame(HDC dc, const RECT& r, COLORREF color, int thick)
{
    int w = RectW(r);
    int h = RectH(r);
    if (w <= 0 || h <= 0 || thick <= 0) return;
    int t = MinVal(thick, MinVal(w, h));
    if (w <= 2 * t || h <= 2 * t) {
        FillRectSolid(dc, r, color);
        return;
    }
    HBRUSH brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    RECT top    { r.left,      r.top,        r.right,    r.top + t    };
    RECT bottom { r.left,      r.bottom - t, r.right,    r.bottom     };
    RECT left   { r.left,      r.top + t,    r.left + t, r.bottom - t };
    RECT right  { r.right - t, r.top + t,    r.right,    r.bottom - t };
    FillRect(dc, &top, brush);
    FillRect(dc, &bottom, brush);
    FillRect(dc, &left, brush);
    FillRect(dc, &right, brush);
}

inline void DrawAlphaFrame1px(HDC dc, const RECT& r, COLORREF color, BYTE alpha)
{
    int w = RectW(r);
    int h = RectH(r);
    if (w <= 0 || h <= 0 || alpha == 0) return;
    if (w <= 2 || h <= 2) {
        FillRectAlpha(dc, r, color, alpha);
        return;
    }
    RECT top    { r.left,      r.top,        r.right,    r.top + 1    };
    RECT bottom { r.left,      r.bottom - 1, r.right,    r.bottom     };
    RECT left   { r.left,      r.top + 1,    r.left + 1, r.bottom - 1 };
    RECT right  { r.right - 1, r.top + 1,    r.right,    r.bottom - 1 };
    FillRectAlpha(dc, top, color, alpha);
    FillRectAlpha(dc, bottom, color, alpha);
    FillRectAlpha(dc, left, color, alpha);
    FillRectAlpha(dc, right, color, alpha);
}

// Inset outlines with fractional widths for hover (1.5 px) and selection (2.5 px).
inline void DrawFractionalInnerStroke(HDC dc, const RECT& r, COLORREF color,
                                      double pxAt96, int dpi)
{
    double scaled = pxAt96 * static_cast<double>(dpi) / 96.0;
    int fullPx = FloorInt(scaled);
    double frac = scaled - static_cast<double>(fullPx);
    if (fullPx > 0) {
        DrawSolidFrame(dc, r, color, fullPx);
    }
    if (frac > 0.05) {
        RECT inner{ r.left + fullPx, r.top + fullPx, r.right - fullPx, r.bottom - fullPx };
        if (inner.right > inner.left && inner.bottom > inner.top) {
            DrawAlphaFrame1px(dc, inner, color, ClampByte(RoundInt(frac * 255.0)));
        }
    }
}

// Square tag badges shared by GDI and Direct2D.
inline COLORREF TagBadgeColor(int tag)
{
    switch (tag) {
        case 1:  return RGB(0xEF, 0x44, 0x44); // Red
        case 2:  return RGB(0xF5, 0xB8, 0x2E); // Yellow
        case 3:  return RGB(0x34, 0xC7, 0x59); // Green
        case 4:  return RGB(0x3B, 0x82, 0xF6); // Blue
        default: return RGB(0x00, 0x00, 0x00);
    }
}

// ============================================================================
// Reusable snapped boxes and an open-addressed node lookup table.
// ============================================================================

struct SnappedBox
{
    uint32_t node;
    int      depth;
    RECT     rc;                // Pixel-aligned bounds
    COLORREF fill;              // Base fill for a container or leaf
    COLORREF headerBg;          // Darker fill used by the container header
    bool     hasDrawnChildren;  // Whether the container has visible children this frame
};

struct FlatNodeMap
{
    std::vector<uint32_t> keys;
    std::vector<uint32_t> vals;
    uint32_t mask = 0;

    static constexpr uint32_t kEmpty = 0xFFFFFFFFu;

    static inline uint32_t HashU32(uint32_t x)
    {
        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;
        return x;
    }

    void Reset(size_t expectedCount)
    {
        size_t cap = 64;
        while (cap < expectedCount * 2 + 8) cap <<= 1;
        keys.assign(cap, kEmpty);
        vals.resize(cap);
        mask = static_cast<uint32_t>(cap - 1);
    }

    inline void Insert(uint32_t key, uint32_t val)
    {
        uint32_t slot = HashU32(key) & mask;
        while (keys[slot] != kEmpty && keys[slot] != key) {
            slot = (slot + 1) & mask;
        }
        keys[slot] = key;
        vals[slot] = val;
    }

    inline bool Find(uint32_t key, uint32_t& outVal) const
    {
        if (keys.empty()) return false;
        uint32_t slot = HashU32(key) & mask;
        while (keys[slot] != kEmpty) {
            if (keys[slot] == key) {
                outVal = vals[slot];
                return true;
            }
            slot = (slot + 1) & mask;
        }
        return false;
    }
};

struct RenderScratch
{
    std::vector<SnappedBox> items;
    FlatNodeMap             nodeToItem;
};

inline RenderScratch& GetRenderScratch()
{
    static RenderScratch scratch;
    return scratch;
}

// ============================================================================
// Middle-ellipsized tooltip paths and time formatting.
// ============================================================================

inline std::wstring TruncateMiddlePath(HDC dc, HFONT font, const wchar_t* value, int length, int maxW)
{
    if (!value || length <= 0) return {};
    std::wstring s(value, static_cast<size_t>(length));
    if (maxW <= 0 || !dc || !font) return s;

    HGDIOBJ old = SelectObject(dc, font);
    auto measureW = [&](const std::wstring& txt) -> int {
        SIZE sz{};
        if (txt.empty() || !GetTextExtentPoint32W(dc, txt.c_str(), static_cast<int>(txt.size()), &sz))
            return 0;
        return static_cast<int>(sz.cx);
    };

    if (measureW(s) <= maxW) {
        SelectObject(dc, old);
        return s;
    }

    size_t lastSlash = s.find_last_of(L"\\/");
    std::wstring tail = (lastSlash != std::wstring::npos && lastSlash + 1 < s.size())
        ? s.substr(lastSlash)
        : s.substr(s.size() > 16 ? s.size() - 16 : 0);
    std::wstring prefix;
    size_t firstSlash = s.find_first_of(L"\\/");
    if (firstSlash != std::wstring::npos && firstSlash < lastSlash) {
        prefix = s.substr(0, firstSlash + 1);
    }
    std::wstring cand = prefix + L"…" + tail;
    if (measureW(cand) <= maxW) {
        size_t p = prefix.size();
        while (p < lastSlash) {
            size_t next = s.find_first_of(L"\\/", p);
            if (next == std::wstring::npos || next >= lastSlash) break;
            std::wstring grow = s.substr(0, next + 1) + L"…" + tail;
            if (measureW(grow) <= maxW) {
                cand = std::move(grow);
                p = next + 1;
            } else {
                break;
            }
        }
    }
    SelectObject(dc, old);
    return cand;
}

inline void AppendPaddedNum(std::wstring& out, unsigned int val, int width)
{
    wchar_t buf[16];
    int n = 0;
    do {
        buf[n++] = static_cast<wchar_t>(L'0' + (val % 10));
        val /= 10;
    } while (val > 0 && n < 16);
    for (int i = n; i < width; ++i) out.push_back(L'0');
    for (int i = n - 1; i >= 0; --i) out.push_back(buf[i]);
}

inline std::wstring FormatFileTimeDate(uint64_t ftU64)
{
    FILETIME ftUtc{};
    ftUtc.dwLowDateTime  = static_cast<DWORD>(ftU64 & 0xFFFFFFFFULL);
    ftUtc.dwHighDateTime = static_cast<DWORD>(ftU64 >> 32);
    FILETIME ftLocal{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&ftUtc, &ftLocal) || !FileTimeToSystemTime(&ftLocal, &st)) {
        return {};
    }
    std::wstring s;
    s.reserve(20);
    AppendPaddedNum(s, st.wYear, 4);   s.push_back(L'-');
    AppendPaddedNum(s, st.wMonth, 2);  s.push_back(L'-');
    AppendPaddedNum(s, st.wDay, 2);    s.push_back(L' ');
    AppendPaddedNum(s, st.wHour, 2);   s.push_back(L':');
    AppendPaddedNum(s, st.wMinute, 2); s.push_back(L':');
    AppendPaddedNum(s, st.wSecond, 2);
    return s;
}

inline std::wstring FormatFileTimeAge(uint64_t ftU64)
{
    using ss::i18n::T;
    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    uint64_t nowU64 = (static_cast<uint64_t>(nowFt.dwHighDateTime) << 32) |
                      static_cast<uint64_t>(nowFt.dwLowDateTime);
    if (nowU64 <= ftU64) return T(L"tip.age.just_now");

    uint64_t sec = (nowU64 - ftU64) / 10000000ULL;
    if (sec < 60)       return T(L"tip.age.just_now");
    if (sec < 3600)     return std::to_wstring(sec / 60) + T(L"tip.age.min");
    if (sec < 86400)    return std::to_wstring(sec / 3600) + T(L"tip.age.hour");
    uint64_t days = sec / 86400;
    if (days < 30)      return std::to_wstring(days) + T(L"tip.age.day");
    if (days < 365)     return std::to_wstring(days / 30) + T(L"tip.age.month");
    uint64_t years  = days / 365;
    uint64_t months = (days % 365) / 30;
    if (months > 0) {
        return std::to_wstring(years) + T(L"tip.age.year_space") + std::to_wstring(months) + T(L"tip.age.month");
    }
    return std::to_wstring(years) + T(L"tip.age.year");
}

inline int MeasureTextWidth(HDC dc, HFONT font, const std::wstring& s)
{
    if (s.empty()) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &sz);
    SelectObject(dc, old);
    return static_cast<int>(sz.cx);
}

// ============================================================================
// Focus zoom animation
//
// Transition rules
//   - Skip when disabled, a layout is empty, or either layout exceeds 3,000 boxes.
//     The box limit prevents dropped frames on large layouts.
//   - Use cubic ease-out (1 - (1 - t)^3).
//   - Match boxes by tree node index.
//       1. Interpolate matching nodes between their old and new rectangles.
//       2. For nodes entering the layout:
//          The old focus starts at the full canvas when navigating to its parent.
//          Descendants start inside the closest ancestor visible in the old layout.
//          Children of a parent already in the old layout expand with that parent.
//          Other top-level siblings expand from their own centers.
//       3. For nodes leaving the layout:
//          Shrink toward the nearest visible ancestor or the old parent's center.
//          Fade opacity linearly using 1 - t.
//   - Interpolate precomputed tracks without laying out again, then release the session.
// ============================================================================

constexpr size_t kAnimMaxBoxes = 3000;

struct AnimTrack
{
    uint32_t node = ss::Node::kNone;
    int      depth = 1;
    RectD    start{};
    RectD    end{};
};

struct AnimSession
{
    HWND     hwnd       = nullptr;
    double startMs = 0;
    int durationMs = ss::kDefaultZoomTimeMs;
    double   easeT      = 0.0;

    std::vector<AnimTrack>  activeTracks; // Matched and entering nodes
    std::vector<AnimTrack>  exitTracks;   // Exiting nodes
    std::vector<TreemapBox> currentBoxes; // Reusable interpolated boxes for the current frame
};

inline std::vector<AnimSession>& GetAnimSessions()
{
    static std::vector<AnimSession> sessions;
    return sessions;
}

inline AnimSession* FindAnimSession(HWND hwnd)
{
    if (!hwnd) return nullptr;
    auto& sessions = GetAnimSessions();
    for (auto& s : sessions) {
        if (s.hwnd == hwnd) return &s;
    }
    return nullptr;
}

inline void EraseAnimSession(HWND hwnd)
{
    if (!hwnd) return;
    auto& sessions = GetAnimSessions();
    for (size_t i = 0; i < sessions.size(); ++i) {
        if (sessions[i].hwnd == hwnd) {
            sessions.erase(sessions.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

inline RectD BoxToRectD(const TreemapBox& b)
{
    return { b.x, b.y, b.w, b.h };
}

inline RectD MapProportional(const RectD& childNew, const RectD& parentNew, const RectD& parentStart)
{
    if (parentNew.w <= 1e-3 || parentNew.h <= 1e-3) {
        return { parentStart.x + parentStart.w * 0.5, parentStart.y + parentStart.h * 0.5, 0.0, 0.0 };
    }
    double rx = (childNew.x - parentNew.x) / parentNew.w;
    double ry = (childNew.y - parentNew.y) / parentNew.h;
    double rw = childNew.w / parentNew.w;
    double rh = childNew.h / parentNew.h;
    return {
        parentStart.x + rx * parentStart.w,
        parentStart.y + ry * parentStart.h,
        rw * parentStart.w,
        rh * parentStart.h
    };
}

inline RectD CollapseToCenter(const RectD& r)
{
    return { r.x + r.w * 0.5, r.y + r.h * 0.5, 0.0, 0.0 };
}

inline double LerpD(double a, double b, double t)
{
    return a + (b - a) * t;
}

inline void UpdateAnimCurrentBoxes(AnimSession& sess, double easeT)
{
    sess.easeT = easeT;
    sess.currentBoxes.resize(sess.activeTracks.size());
    for (size_t i = 0; i < sess.activeTracks.size(); ++i) {
        const AnimTrack& tr = sess.activeTracks[i];
        TreemapBox& dst = sess.currentBoxes[i];
        dst.node  = tr.node;
        dst.depth = tr.depth;
        dst.x     = LerpD(tr.start.x, tr.end.x, easeT);
        dst.y     = LerpD(tr.start.y, tr.end.y, easeT);
        dst.w     = MaxVal(0.0, LerpD(tr.start.w, tr.end.w, easeT));
        dst.h     = MaxVal(0.0, LerpD(tr.start.h, tr.end.h, easeT));
    }
}

} // anonymous namespace

// ============================================================================
// Public layout and rendering functions
// ============================================================================

void LayoutTreemap(const ss::Tree& tree, uint32_t focusNode,
                   double x, double y, double w, double h,
                   const TreemapLayoutOptions& opt,
                   std::vector<TreemapBox>& outBoxes)
{
    outBoxes.clear();
    if (!tree.Valid(focusNode) || w <= 0.0 || h <= 0.0) return;
    CollectNestedBoxes(tree, focusNode, 0, x, y, w, h, opt, outBoxes);
}

namespace {

D2D1_RECT_F FloatRect(const RECT& r)
{
    return D2D1::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                       static_cast<float>(r.right), static_cast<float>(r.bottom));
}

struct TreemapPaint
{
    HDC dc;
    ID2D1RenderTarget* target = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    FastBrushState gdiBrush;
    HFONT font = nullptr;
    COLORREF textColor = CLR_INVALID;
    IDWriteTextFormat* format = nullptr;

    void SetBrush(COLORREF color, BYTE alpha = 255)
    {
        brush->SetColor(D2D1::ColorF(GetRValue(color) / 255.0f, GetGValue(color) / 255.0f,
                                    GetBValue(color) / 255.0f, alpha / 255.0f));
    }

    void Fill(const RECT& r, COLORREF color)
    {
        if (target) {
            SetBrush(color);
            target->FillRectangle(FloatRect(r), brush);
        } else {
            gdiBrush.Fill(dc, r, color);
        }
    }

    void FillAlpha(const RECT& r, COLORREF color, BYTE alpha)
    {
        if (target) {
            SetBrush(color, alpha);
            target->FillRectangle(FloatRect(r), brush);
        } else {
            FillRectAlpha(dc, r, color, alpha);
        }
    }

    void Stroke(const RECT& r, COLORREF color, double width, int dpi)
    {
        if (!target) {
            DrawFractionalInnerStroke(dc, r, color, width, dpi);
            return;
        }
        float half = static_cast<float>(width * dpi / 192.0);
        if (RectW(r) <= 4 * half || RectH(r) <= 4 * half) {
            Fill(r, color);
            return;
        }
        auto rect = FloatRect(r);
        rect.left += half;
        rect.top += half;
        rect.right -= half;
        rect.bottom -= half;
        SetBrush(color);
        target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target->DrawRectangle(rect, brush, 2 * half);
        target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }

    void Tag(int x, int y, int diameter, COLORREF color, COLORREF rim)
    {
        RECT outer{ x, y, x + diameter, y + diameter };
        Fill(outer, rim);
        if (diameter > 2) {
            RECT inner{ x + 1, y + 1, x + diameter - 1, y + diameter - 1 };
            Fill(inner, color);
        }
    }

    void TooltipSurface(const RECT& r, int border, int shadow,
                        COLORREF background, COLORREF outline, COLORREF accentBar,
                        int accentW, bool dark)
    {
        // Sharp 0px precision card with identical 3-step elevation shadow in both GDI and Direct2D
        const int pads[3]   = { shadow * 2, shadow, MaxVal(1, shadow / 2) };
        const int offYs[3]  = { shadow * 2, shadow, MaxVal(1, shadow / 2) };
        const BYTE alphas[3] = { static_cast<BYTE>(dark ? 22 : 10),
                                 static_cast<BYTE>(dark ? 34 : 16),
                                 static_cast<BYTE>(dark ? 48 : 22) };
        for (int s = 0; s < 3; ++s) {
            int p = pads[s];
            int oy = offYs[s];
            RECT sr{ r.left - p / 2, r.top + oy, r.right + p, r.bottom + oy + p / 2 };
            FillAlpha(sr, RGB(0, 0, 0), alphas[s]);
        }
        Fill(r, outline);
        RECT inner{ r.left + border, r.top + border, r.right - border, r.bottom - border };
        Fill(inner, background);
        if (accentW > 0) {
            RECT bar{ inner.left, inner.top, MinVal(inner.right, inner.left + accentW), inner.bottom };
            Fill(bar, accentBar);
        }
    }

    void Font(HFONT value)
    {
        if (value == font || !value) return;
        font = value;
        if (!target) {
            SelectObject(dc, value);
            return;
        }
        auto& cache = GetGdiCache();
        auto it = std::find(cache.writeFonts.begin(), cache.writeFonts.end(), value);
        format = it == cache.writeFonts.end() ? nullptr
            : cache.writeFormats[it - cache.writeFonts.begin()].get();
    }

    void TextColor(COLORREF value)
    {
        if (value == textColor) return;
        textColor = value;
        if (!target) SetTextColor(dc, value);
    }

    void Text(const wchar_t* value, int length, RECT r, UINT flags)
    {
        if (!target) {
            DrawTextW(dc, value, length, &r, flags);
            return;
        }
        if (!format || !length || r.right <= r.left || r.bottom <= r.top) return;
        format->SetTextAlignment(flags & DT_CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER
            : flags & DT_RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
        format->SetParagraphAlignment(flags & DT_VCENTER ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        SetBrush(textColor);

        if (flags & DT_PATH_ELLIPSIS) {
            std::wstring clipped = TruncateMiddlePath(dc, font, value, length, RectW(r));
            target->DrawText(clipped.c_str(), static_cast<UINT32>(clipped.size()), format, FloatRect(r), brush,
                             D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_GDI_CLASSIC);
            return;
        }
        if (!(flags & DT_END_ELLIPSIS)) {
            DWRITE_TRIMMING prev{};
            IDWriteInlineObject* rawSign = nullptr;
            format->GetTrimming(&prev, &rawSign);
            ComPtr<IDWriteInlineObject> sign(rawSign);
            DWRITE_TRIMMING none{ DWRITE_TRIMMING_GRANULARITY_NONE, 0, 0 };
            format->SetTrimming(&none, nullptr);
            target->DrawText(value, length, format, FloatRect(r), brush,
                             D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_GDI_CLASSIC);
            format->SetTrimming(&prev, sign.get());
            return;
        }
        target->DrawText(value, length, format, FloatRect(r), brush,
                         D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_GDI_CLASSIC);
    }
};

RECT TreemapPixelRect(const TreemapBox& box)
{
    return { RoundInt(box.x), RoundInt(box.y), RoundInt(box.x + box.w), RoundInt(box.y + box.h) };
}

void DrawTreemap(TreemapPaint& paint, const RECT& area, const ss::Tree& tree,
                 const std::vector<TreemapBox>& boxes, const TreemapStyle& style,
                 uint32_t hoverNode, uint32_t selectedNode)
{
    paint.Fill(area, style.bg);
    if (boxes.empty()) return;

    const int dpi = (style.dpi > 0) ? style.dpi : 96;
    GdiCache& cache = GetGdiCache();

    // Filter visible boxes, snap shared edges, and reuse the rendering scratch buffer.
    RenderScratch& scratch = GetRenderScratch();
    auto& items = scratch.items;
    items.clear();
    items.reserve(boxes.size());

    for (size_t i = 0; i < boxes.size(); ++i) {
        const TreemapBox& b = boxes[i];
        if (!tree.Valid(b.node)) continue;
        if (!(b.w > 0.0 && b.h > 0.0 && b.w < 1e7 && b.h < 1e7 &&
              b.x > -1e7 && b.x < 1e7 && b.y > -1e7 && b.y < 1e7)) {
            continue;
        }

        RECT rc = TreemapPixelRect(b);
        if (rc.right <= rc.left || rc.bottom <= rc.top) continue;
        if (!RectIntersects(rc, area)) continue;

        int depth = MaxVal(1, b.depth);
        const ss::Node& n = tree.nodes[b.node];
        COLORREF fill = ComputeBoxColor(n, depth, style);

        SnappedBox sb{};
        sb.node             = b.node;
        sb.depth            = depth;
        sb.rc               = rc;
        sb.fill             = fill;
        sb.headerBg         = BlendColor(fill, style.dark ? RGB(0, 0, 0) : RGB(255, 255, 255),
                                         style.dark ? 0.18 : 0.12);
        sb.hasDrawnChildren = false;
        items.push_back(sb);
    }

    if (items.empty()) return;

    // Stable depth sort draws parents first.
    std::stable_sort(items.begin(), items.end(), [](const SnappedBox& a, const SnappedBox& b) {
        return a.depth < b.depth;
    });

    // Mark containers with visible children in one pass using the reusable node lookup.
    scratch.nodeToItem.Reset(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        scratch.nodeToItem.Insert(items[i].node, static_cast<uint32_t>(i));
    }
    for (size_t i = 0; i < items.size(); ++i) {
        uint32_t parentNode = tree.nodes[items[i].node].parent;
        if (parentNode == ss::Node::kNone) continue;
        uint32_t parentIdx = 0;
        if (scratch.nodeToItem.Find(parentNode, parentIdx)) {
            items[parentIdx].hasDrawnChildren = true;
        }
    }

    // ------------------------------------------------------------------------
    // Pass 1 draws fills, borders, headers, and the 1 px inner seam.
    // Two fills draw an ordinary box: one for the border and one for its interior.
    // This avoids four separate edge draws.
    // ------------------------------------------------------------------------
    const int bc = ClampVal(style.borderContrast, 0, 50);
    const double outerSeamStr = (bc <= 0) ? 0.0 : (0.34 + 0.50 * (static_cast<double>(bc) / 50.0));
    const double innerSeamStr = (bc <= 0) ? 0.22 : MinVal(0.90, outerSeamStr + 0.14);
    const COLORREF seamTarget = style.dark ? RGB(0x0A, 0x0B, 0x0F) : RGB(0x4D, 0x5C, 0x70);

    int hoverItemIdx = -1;
    int selectedItemIdx = -1;

    for (size_t i = 0; i < items.size(); ++i) {
        const SnappedBox& sb = items[i];
        if (sb.node == hoverNode && hoverNode != ss::Node::kNone) {
            hoverItemIdx = static_cast<int>(i);
        }
        if (sb.node == selectedNode && selectedNode != ss::Node::kNone) {
            selectedItemIdx = static_cast<int>(i);
        }

        int w = RectW(sb.rc);
        int h = RectH(sb.rc);

        if (bc > 0 && w >= 3 && h >= 3) {
            const double seam = (style.dark || sb.hasDrawnChildren) ? outerSeamStr : outerSeamStr * 0.72;
            COLORREF borderCol = BlendColor(sb.fill, seamTarget, seam);
            paint.Fill(sb.rc, borderCol);
            RECT inner{ sb.rc.left + 1, sb.rc.top + 1, sb.rc.right - 1, sb.rc.bottom - 1 };
            paint.Fill(inner, sb.fill);
        } else {
            paint.Fill(sb.rc, sb.fill);
        }

        if (sb.hasDrawnChildren && w >= 8 && h >= 18) {
            ContainerGeometry geom = ComputeContainerGeometry(sb.rc, sb.depth, dpi);

            // 1) Distinguish the header from the child well with a tinted fill.
            if (geom.headerRect.right > geom.headerRect.left &&
                geom.headerRect.bottom > geom.headerRect.top) {
                paint.Fill(geom.headerRect, sb.headerBg);
            }

            // 2) Draw the inner seam along the child area boundary.
            int ww = RectW(geom.childWellRect);
            int wh = RectH(geom.childWellRect);
            if (ww >= 3 && wh >= 3) {
                COLORREF innerSeamCol = BlendColor(sb.fill, seamTarget, innerSeamStr);
                paint.Fill(geom.childWellRect, innerSeamCol);
                RECT wellInner{
                    geom.childWellRect.left + 1,
                    geom.childWellRect.top + 1,
                    geom.childWellRect.right - 1,
                    geom.childWellRect.bottom - 1
                };
                COLORREF wellBg = BlendColor(sb.fill, style.bg, style.dark ? 0.16 : 0.10);
                paint.Fill(wellInner, wellBg);
            }
        }
    }

    // ------------------------------------------------------------------------
    // Pass 2 draws adaptive labels and tag badges.
    //   - Containers use a left-aligned semibold name and a smaller right-aligned size.
    //   - Leaves center the name and an optional second line for size.
    // ------------------------------------------------------------------------

    const int hdrPadL     = ScalePx(4, dpi);   // Left padding inside the header
    const int hdrPadR     = ScalePx(4, dpi);
    const int hdrSizeGap  = ScalePx(6, dpi);
    const int hdrSizeMinSpare = ScalePx(60, dpi); // Minimum room for a right-aligned size
    const int dotDia      = MaxVal(5, ScalePx(7, dpi));
    const int dotMargin   = ScalePx(4, dpi);
    const COLORREF dotRim = style.dark ? RGB(0x10, 0x10, 0x16) : RGB(0xFF, 0xFF, 0xFF);

    for (size_t i = 0; i < items.size(); ++i) {
        const SnappedBox& sb = items[i];
        const ss::Node& n = tree.nodes[sb.node];
        int w = RectW(sb.rc);
        int h = RectH(sb.rc);
        int tag = static_cast<int>(n.tag);

        WStrSpan nameSpan = GetNodeNameSpan(tree, sb.node);

        if (sb.hasDrawnChildren) {
            // Container labels and the tag badge are confined to the header.
            // Skip the label when the animated container is too short to separate it from its children.
            if (w < 8 || h < 18) continue;
            ContainerGeometry geom = ComputeContainerGeometry(sb.rc, sb.depth, dpi);
            const RECT& hdr = geom.headerRect;
            int hdrW = RectW(hdr);
            int hdrH = RectH(hdr);
            if (hdrW <= 0 || hdrH < 9) continue;

            int rightEdge = hdr.right - hdrPadR;
            if (tag >= 1 && tag <= 4 && hdrW >= dotDia + hdrPadR * 2 + 8 && hdrH >= dotDia + 2) {
                int bx = hdr.right - hdrPadR - dotDia;
                int by = hdr.top + (hdrH - dotDia) / 2;
                paint.Tag(bx, by, dotDia, TagBadgeColor(tag), dotRim);
                rightEdge = bx - hdrPadR;
            }

            int leftEdge = hdr.left + hdrPadL;
            int availW = rightEdge - leftEdge;
            if (availW < cache.min3FloorW[kFontTierCount - 1] || nameSpan.len == 0) continue;

            // Try the largest header font that fits, including 10 pt on top-level boxes.
            int minTier = (sb.depth <= 1 && hdrH >= cache.fontH[0]) ? 0 : 1;
            int nameTier = SelectLabelFontTier(cache, true, nameSpan.data, nameSpan.len,
                                               availW, hdrH, minTier);
            if (nameTier < 0 && minTier > 0) {
                nameTier = SelectLabelFontTier(cache, true, nameSpan.data, nameSpan.len,
                                               availW, hdrH, 0);
            }
            if (nameTier < 0) continue;

            COLORREF primaryCol = TileText(style.dark);

            // Show the right-aligned size only when the header has enough room.
            int nameRight = rightEdge;
            if (availW >= hdrSizeMinSpare + ScalePx(28, dpi)) {
                int sizeTier = MinVal(kFontTierCount - 1, nameTier + 1);
                std::wstring szText = ss::FmtSize(n.disk);
                int szW = EstimateTextWidthPx(cache, sizeTier, false, szText.c_str(), szText.size());
                int szBoxW = szW + ScalePx(4, dpi); // Allow for ClearType overhang at the left edge.
                int fullNameW = EstimateTextWidthPx(cache, nameTier, true, nameSpan.data, nameSpan.len);

                bool enoughSpare =
                    (availW >= szBoxW + hdrSizeGap + hdrSizeMinSpare) ||
                    (availW >= fullNameW + hdrSizeGap + szBoxW && (availW - fullNameW) >= hdrSizeMinSpare);

                if (enoughSpare && szW > 0 && szBoxW < availW - hdrSizeGap) {
                    int szLeft = MaxVal(leftEdge, rightEdge - szBoxW);
                    RECT szRc{ szLeft, hdr.top, rightEdge, hdr.bottom };
                    COLORREF secCol = TileSizeText(style.dark);
                    paint.Font(cache.regFont[sizeTier]);
                    paint.TextColor(secCol);
                    paint.Text(szText.c_str(), static_cast<int>(szText.size()), szRc,
                              DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    nameRight = szRc.left - hdrSizeGap;
                }
            }

            // Re-fit the name after reserving room for the size.
            int nameAvailW = nameRight - leftEdge;
            if (nameAvailW < availW) {
                int refitTier = SelectLabelFontTier(cache, true, nameSpan.data, nameSpan.len,
                                                    nameAvailW, hdrH, minTier);
                if (refitTier >= 0) nameTier = refitTier;
            }

            if (nameAvailW >= cache.min3FloorW[kFontTierCount - 1]) {
                RECT nameRc{ leftEdge, hdr.top, nameRight, hdr.bottom };
                paint.Font(cache.semiFont[nameTier]);
                paint.TextColor(primaryCol);
                paint.Text(nameSpan.data, static_cast<int>(nameSpan.len), nameRc,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            continue;
        }

        // Leaves use a top-right badge and centered labels.
        bool drewLeafBadge = false;
        if (tag >= 1 && tag <= 4 && w >= dotDia + dotMargin * 2 && h >= dotDia + dotMargin * 2) {
            int bx = sb.rc.right - dotMargin - dotDia;
            int by = sb.rc.top + dotMargin;
            paint.Tag(bx, by, dotDia, TagBadgeColor(tag), dotRim);
            drewLeafBadge = true;
        }

        // Reject short or very narrow boxes before formatting labels or choosing colors.
        int padX = (w >= 44) ? ScalePx(4, dpi) : ((w >= 24) ? 2 : 1);
        int padY = (h >= 24) ? ScalePx(2, dpi) : 1;
        int innerL = sb.rc.left + padX;
        int innerR = sb.rc.right - padX;
        if (drewLeafBadge && h < (dotDia + dotMargin) * 2 + cache.fontH[kFontTierCount - 1]) {
            innerR -= (dotDia + dotMargin);
        }
        int innerT = sb.rc.top + padY;
        int innerB = sb.rc.bottom - padY;
        int availW = innerR - innerL;
        int availH = innerB - innerT;
        if (availH < 9 || availW < cache.min3FloorW[kFontTierCount - 1] || nameSpan.len == 0) {
            continue;
        }

        bool isFolderLeaf = IsKindFolder(n.kind) || IsKindDrive(n.kind);
        int nameTier = SelectLabelFontTier(cache, isFolderLeaf, nameSpan.data, nameSpan.len,
                                           availW, availH, 0);
        if (nameTier < 0) continue;

        COLORREF primaryCol = TileText(style.dark);
        HFONT nameFont = isFolderLeaf ? cache.semiFont[nameTier] : cache.regFont[nameTier];
        int nameH = cache.fontH[nameTier];

        // Check available height and width for a second line with the size.
        int sizeTier = MinVal(kFontTierCount - 1, nameTier + 1);
        int sizeH    = cache.fontH[sizeTier];
        int lineGap  = (availH >= nameH + sizeH + 4) ? ScalePx(1, dpi) : 0;
        bool drawTwoLines = false;
        std::wstring szText;

        if (availH >= nameH + lineGap + sizeH && availW >= ScalePx(28, dpi)) {
            szText = ss::FmtSize(n.disk);
            if (!szText.empty()) {
                int szW = EstimateTextWidthPx(cache, sizeTier, false, szText.c_str(), szText.size());
                // Try a smaller name font if the complete name does not fit.
                if (szW > availW && sizeTier < kFontTierCount - 1) {
                    sizeTier = kFontTierCount - 1;
                    sizeH = cache.fontH[sizeTier];
                    szW = EstimateTextWidthPx(cache, sizeTier, false, szText.c_str(), szText.size());
                }
                if (szW <= availW + 4 && availH >= nameH + lineGap + sizeH) {
                    drawTwoLines = true;
                }
            }
        }

        if (drawTwoLines) {
            int totalH = nameH + lineGap + sizeH;
            int startY = innerT + (availH - totalH) / 2;

            RECT r1{ innerL, startY, innerR, startY + nameH };
            paint.Font(nameFont);
            paint.TextColor(primaryCol);
            paint.Text(nameSpan.data, static_cast<int>(nameSpan.len), r1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            RECT r2{ innerL, startY + nameH + lineGap, innerR, startY + totalH };
            COLORREF secCol = TileSizeText(style.dark);
            paint.Font(cache.regFont[sizeTier]);
            paint.TextColor(secCol);
            paint.Text(szText.c_str(), static_cast<int>(szText.size()), r2,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        } else {
            // Center the single-line label.
            RECT r1{ innerL, innerT, innerR, innerB };
            paint.Font(nameFont);
            paint.TextColor(primaryCol);
            paint.Text(nameSpan.data, static_cast<int>(nameSpan.len), r1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }

    // ------------------------------------------------------------------------
    // Pass 3 draws the hover highlight and selection outlines.
    // ------------------------------------------------------------------------
    if (hoverItemIdx >= 0) {
        const SnappedBox& hb = items[static_cast<size_t>(hoverItemIdx)];
        RECT clipped{
            MaxVal(hb.rc.left, area.left),
            MaxVal(hb.rc.top, area.top),
            MinVal(hb.rc.right, area.right),
            MinVal(hb.rc.bottom, area.bottom)
        };
        COLORREF tintCol   = style.dark ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x00, 0x00, 0x00);
        BYTE     tintAlpha = style.dark ? 26 : 18;
        paint.FillAlpha(clipped, tintCol, tintAlpha);

        COLORREF hoverStroke = style.dark ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x14, 0x14, 0x18);
        paint.Stroke(hb.rc, hoverStroke, 1.5, dpi);
    }

    if (selectedItemIdx >= 0) {
        const SnappedBox& sb = items[static_cast<size_t>(selectedItemIdx)];
        paint.Stroke(sb.rc, style.accent, 2.5, dpi);
    }

}

void DrawTreemapTooltip(TreemapPaint& paint, const RECT& area, const ss::Tree& tree, uint32_t node,
                        int mouseX, int mouseY, const TreemapStyle& style,
                        bool showDateTime, bool showAge, int64_t viewTotalDisk)
{
    if (node == ss::Node::kNone || !tree.Valid(node)) return;
    if (area.right <= area.left || area.bottom <= area.top) return;

    const int dpi = (style.dpi > 0) ? style.dpi : 96;
    GdiCache& cache = GetGdiCache();

    const ss::Node& n = tree.nodes[node];
    const bool isFree = IsKindFree(n.kind);
    const bool isUnknown = IsKindUnknown(n.kind);
    const bool isVirtual = isFree || isUnknown;

    using ss::i18n::T;
    std::wstring line1 = ToWString(tree.Name(node));
    std::wstring line2 = isFree    ? std::wstring(T(L"tip.free_desc"))
                       : isUnknown ? std::wstring(T(L"tip.unknown_desc"))
                                   : GetNodeFullPath(tree, node);

    uint32_t childCount = 0;
    if (!isVirtual) {
        uint32_t c = n.firstChild;
        while (c != ss::Node::kNone && tree.Valid(c) && childCount < tree.nodes.size()) {
            ++childCount;
            c = tree.nodes[c].nextSibling;
        }
    }

    int64_t denom = isVirtual
        ? (tree.volumeTotal > 0 ? tree.volumeTotal : viewTotalDisk)
        : viewTotalDisk;
    std::wstring pctPart;
    if (denom > 0 && n.disk > 0) {
        pctPart = L" (" + ss::FmtPercent(n.disk, denom) + L")";
    }

    std::wstring line3;
    if (isVirtual) {
        line3 = std::wstring(T(L"tip.space_size")) + ToWString(ss::FmtSize(n.disk)) + pctPart;
    } else {
        line3 = std::wstring(T(L"tip.disk_size")) + ToWString(ss::FmtSize(n.disk)) + pctPart +
                T(L"tip.logical_size") + ToWString(ss::FmtSize(n.size));
        if (IsKindFolder(n.kind) || IsKindDrive(n.kind) || childCount > 0) {
            line3 += L" · " + std::to_wstring(childCount) + T(L"tip.children_suffix");
        }
    }

    std::wstring line4;
    if (!isVirtual && (showDateTime || showAge)) {
        uint64_t mtime = GetNodeModTime(n);
        if (mtime != 0) {
            std::wstring dtStr  = showDateTime ? FormatFileTimeDate(mtime) : std::wstring();
            std::wstring ageStr = showAge      ? FormatFileTimeAge(mtime)  : std::wstring();
            if (!dtStr.empty() && !ageStr.empty()) {
                line4 = std::wstring(T(L"tip.modified")) + dtStr + T(L"tip.age_open") + ageStr + T(L"tip.age_close");
            } else if (!dtStr.empty()) {
                line4 = std::wstring(T(L"tip.modified")) + dtStr;
            } else if (!ageStr.empty()) {
                line4 = std::wstring(T(L"tip.age_prefix")) + ageStr;
            }
        }
    }

    const int edgeMargin = ScalePx(8, dpi);
    const int padX       = ScalePx(12, dpi);
    const int padY       = ScalePx(10, dpi);
    const int gap12      = ScalePx(3, dpi);
    const int gap23      = ScalePx(6, dpi);
    const int gap34      = ScalePx(3, dpi);
    const int borderPx   = MaxVal(1, ScalePx(1, dpi));
    const int shadowPx   = MaxVal(1, ScalePx(2, dpi));
    const int accentBarW = MaxVal(2, ScalePx(2, dpi));
    const int offX       = ScalePx(14, dpi);
    const int offY       = ScalePx(18, dpi);

    int areaW = RectW(area);
    int areaH = RectH(area);
    if (areaW < ScalePx(60, dpi) || areaH < ScalePx(40, dpi)) return;
    int maxCardW = MinVal(ScalePx(460, dpi), MaxVal(ScalePx(120, dpi), areaW - edgeMargin * 2));

    int tag = static_cast<int>(n.tag);
    bool showTagDot = (tag >= 1 && tag <= 4);
    int dotDia = MaxVal(5, ScalePx(7, dpi));
    int titleExtraW = showTagDot ? (dotDia + ScalePx(8, dpi)) : 0;

    int w1 = MeasureTextWidth(paint.dc, cache.fontTipTitle, line1) + titleExtraW;
    int w2 = MeasureTextWidth(paint.dc, cache.fontTipBody,  line2);
    int w3 = MeasureTextWidth(paint.dc, cache.fontTipBody,  line3);
    int w4 = MeasureTextWidth(paint.dc, cache.fontTipBody,  line4);

    int contentW = MaxVal(MaxVal(w1, w2), MaxVal(w3, w4));
    int cardW = ClampVal(contentW + padX * 2 + accentBarW, MinVal(ScalePx(180, dpi), maxCardW), maxCardW);

    int cardH = padY * 2 + cache.hTipTitle;
    if (!line2.empty()) cardH += gap12 + cache.hTipBody;
    cardH += gap23 + cache.hTipBody;
    if (!line4.empty()) cardH += gap34 + cache.hTipBody;

    int x = mouseX + offX;
    int y = mouseY + offY;
    if (x + cardW > area.right - edgeMargin)  x = mouseX - offX - cardW;
    if (y + cardH > area.bottom - edgeMargin) y = mouseY - offY - cardH;

    int minX = area.left + edgeMargin;
    int maxX = area.right - edgeMargin - cardW;
    int minY = area.top + edgeMargin;
    int maxY = area.bottom - edgeMargin - cardH;
    x = (maxX >= minX) ? ClampVal(x, minX, maxX) : area.left;
    y = (maxY >= minY) ? ClampVal(y, minY, maxY) : area.top;

    RECT cardRect{ x, y, x + cardW, y + cardH };

    COLORREF panelBg = style.dark
        ? RGB(0x22, 0x22, 0x28)
        : RGB(0xFF, 0xFF, 0xFF);
    COLORREF panelBorder = style.dark
        ? RGB(0x4A, 0x4A, 0x57)
        : RGB(0xB4, 0xBB, 0xC6);
    COLORREF titleCol = style.text;
    if (ContrastRatio(titleCol, panelBg) < 4.5) {
        titleCol = style.dark ? RGB(0xF4, 0xF4, 0xF7) : RGB(0x16, 0x18, 0x1E);
    }
    COLORREF dimCol = style.textDim;
    if (ContrastRatio(dimCol, panelBg) < 4.0) {
        dimCol = style.dark ? RGB(0xB0, 0xB4, 0xBE) : RGB(0x4A, 0x50, 0x5C);
    }
    COLORREF accentCol = showTagDot ? TagBadgeColor(tag) : style.accent;

    paint.TooltipSurface(cardRect, borderPx, shadowPx,
                         panelBg, panelBorder, accentCol, accentBarW, style.dark);

    int textL = cardRect.left + padX + accentBarW;
    int textR = cardRect.right - padX;
    int curY  = cardRect.top + padY;

    RECT r1{ textL, curY, textR - titleExtraW, curY + cache.hTipTitle };
    paint.Font(cache.fontTipTitle);
    paint.TextColor(titleCol);
    paint.Text(line1.c_str(), static_cast<int>(line1.size()), r1,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (showTagDot) {
        int bx = textR - dotDia;
        int by = curY + (cache.hTipTitle - dotDia) / 2;
        paint.Tag(bx, by, dotDia, TagBadgeColor(tag), panelBg);
    }
    curY += cache.hTipTitle;

    paint.Font(cache.fontTipBody);
    if (!line2.empty()) {
        curY += gap12;
        RECT r2{ textL, curY, textR, curY + cache.hTipBody };
        paint.TextColor(dimCol);
        paint.Text(line2.c_str(), static_cast<int>(line2.size()), r2,
                  DT_LEFT | DT_TOP | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_END_ELLIPSIS | DT_NOPREFIX);
        curY += cache.hTipBody;
    }

    curY += gap23;
    RECT r3{ textL, curY, textR, curY + cache.hTipBody };
    paint.TextColor(titleCol);
    paint.Text(line3.c_str(), static_cast<int>(line3.size()), r3,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    curY += cache.hTipBody;

    if (!line4.empty()) {
        curY += gap34;
        RECT r4{ textL, curY, textR, curY + cache.hTipBody };
        paint.TextColor(dimCol);
        paint.Text(line4.c_str(), static_cast<int>(line4.size()), r4,
                  DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

}

} // namespace

// ============================================================================
// Public focus animation functions
// ============================================================================

bool TreemapAnimStart(HWND hwnd, const ss::Tree& tree,
                      uint32_t oldFocus, uint32_t newFocus,
                      const RECT& layoutArea,
                      const std::vector<TreemapBox>& oldBoxes,
                      const std::vector<TreemapBox>& newBoxes,
                      double nowMs, int durationMs)
{
    EraseAnimSession(hwnd);

    // Skip when disabled, the window or layouts are invalid, or the box limit is exceeded.
    if (!hwnd || durationMs <= 0) return false;
    if (oldBoxes.empty() || newBoxes.empty()) return false;
    if (oldBoxes.size() > kAnimMaxBoxes || newBoxes.size() > kAnimMaxBoxes) return false;

    RectD canvasD{
        static_cast<double>(layoutArea.left),
        static_cast<double>(layoutArea.top),
        static_cast<double>(MaxVal(1, RectW(layoutArea))),
        static_cast<double>(MaxVal(1, RectH(layoutArea)))
    };

    FlatNodeMap oldMap;
    oldMap.Reset(oldBoxes.size());
    for (size_t i = 0; i < oldBoxes.size(); ++i) {
        oldMap.Insert(oldBoxes[i].node, static_cast<uint32_t>(i));
    }

    FlatNodeMap newMap;
    newMap.Reset(newBoxes.size());
    for (size_t i = 0; i < newBoxes.size(); ++i) {
        newMap.Insert(newBoxes[i].node, static_cast<uint32_t>(i));
    }

    // Sort new boxes by depth so parent start rectangles are available first.
    std::vector<uint32_t> newOrder(newBoxes.size());
    for (size_t i = 0; i < newBoxes.size(); ++i) newOrder[i] = static_cast<uint32_t>(i);
    std::stable_sort(newOrder.begin(), newOrder.end(), [&](uint32_t a, uint32_t b) {
        return newBoxes[a].depth < newBoxes[b].depth;
    });

    AnimSession sess{};
    sess.hwnd       = hwnd;
    sess.startMs    = nowMs;
    sess.durationMs = ClampVal(durationMs, 30, 2000);
    sess.activeTracks.reserve(newBoxes.size());

    FlatNodeMap trackMap;
    trackMap.Reset(newBoxes.size());

    // Build tracks for new boxes, including matched and entering nodes.
    for (uint32_t idx : newOrder) {
        const TreemapBox& nb = newBoxes[idx];
        if (!tree.Valid(nb.node)) continue;

        AnimTrack tr{};
        tr.node  = nb.node;
        tr.depth = nb.depth;
        tr.end   = BoxToRectD(nb);

        uint32_t oldIdx = 0;
        if (oldMap.Find(nb.node, oldIdx)) {
            // Matching node interpolates from its old rectangle.
            tr.start = BoxToRectD(oldBoxes[oldIdx]);
        } else if (nb.node == oldFocus) {
            // The old focus shrinks from the full canvas when navigating back.
            tr.start = canvasD;
        } else {
            // Map a new node into the nearest ancestor visible in the old layout.
            bool resolved = false;
            uint32_t anc = tree.nodes[nb.node].parent;
            for (int guard = 0; guard < 64 && anc != ss::Node::kNone && tree.Valid(anc); ++guard) {
                uint32_t ancOldIdx = 0;
                if (oldMap.Find(anc, ancOldIdx)) {
                    RectD ancOld = BoxToRectD(oldBoxes[ancOldIdx]);
                    RectD ancNew = canvasD;
                    uint32_t ancNewIdx = 0;
                    if (newMap.Find(anc, ancNewIdx)) {
                        ancNew = BoxToRectD(newBoxes[ancNewIdx]);
                    } else if (anc != newFocus) {
                        ancNew = tr.end;
                    }
                    tr.start = MapProportional(tr.end, ancNew, ancOld);
                    resolved = true;
                    break;
                }
                if (anc == oldFocus) {
                    uint32_t ancNewIdx = 0;
                    if (newMap.Find(anc, ancNewIdx)) {
                        tr.start = MapProportional(tr.end, BoxToRectD(newBoxes[ancNewIdx]), canvasD);
                        resolved = true;
                    }
                    break;
                }
                anc = tree.nodes[anc].parent;
            }

            if (!resolved) {
                // Use the parent's start rectangle to synchronize the child's expansion.
                uint32_t parentNode = tree.nodes[nb.node].parent;
                uint32_t parentTrackIdx = 0;
                if (parentNode != ss::Node::kNone && trackMap.Find(parentNode, parentTrackIdx)) {
                    const AnimTrack& pTr = sess.activeTracks[parentTrackIdx];
                    tr.start = MapProportional(tr.end, pTr.end, pTr.start);
                } else {
                    tr.start = CollapseToCenter(tr.end);
                }
            }
        }

        uint32_t trackIdx = static_cast<uint32_t>(sess.activeTracks.size());
        sess.activeTracks.push_back(tr);
        trackMap.Insert(tr.node, trackIdx);
    }

    // Build fade-out tracks for boxes found only in the old layout.
    sess.exitTracks.reserve(oldBoxes.size() / 2);
    for (const TreemapBox& ob : oldBoxes) {
        if (!tree.Valid(ob.node)) continue;
        uint32_t dummy = 0;
        if (newMap.Find(ob.node, dummy)) continue;

        AnimTrack tr{};
        tr.node  = ob.node;
        tr.depth = ob.depth;
        tr.start = BoxToRectD(ob);

        bool foundTarget = false;
        uint32_t anc = tree.nodes[ob.node].parent;
        for (int guard = 0; guard < 64 && anc != ss::Node::kNone && tree.Valid(anc); ++guard) {
            uint32_t ancNewIdx = 0;
            if (newMap.Find(anc, ancNewIdx)) {
                tr.end = CollapseToCenter(BoxToRectD(newBoxes[ancNewIdx]));
                foundTarget = true;
                break;
            }
            anc = tree.nodes[anc].parent;
        }
        if (!foundTarget) {
            uint32_t parentNode = tree.nodes[ob.node].parent;
            uint32_t parentOldIdx = 0;
            if (parentNode != ss::Node::kNone && oldMap.Find(parentNode, parentOldIdx)) {
                tr.end = CollapseToCenter(BoxToRectD(oldBoxes[parentOldIdx]));
            } else {
                tr.end = CollapseToCenter(tr.start);
            }
        }
        sess.exitTracks.push_back(tr);
    }

    UpdateAnimCurrentBoxes(sess, 0.0);
    GetAnimSessions().push_back(std::move(sess));
    return true;
}

bool TreemapAnimTick(HWND hwnd, double nowMs)
{
    AnimSession* sess = FindAnimSession(hwnd);
    if (!sess) return false;

    double elapsed = nowMs - sess->startMs;
    if (elapsed >= sess->durationMs) {
        EraseAnimSession(hwnd);
        return false;
    }

    double t = elapsed / sess->durationMs;
    double inv = 1.0 - ClampVal(t, 0.0, 1.0);
    double easeOut = 1.0 - inv * inv * inv; // 1 - (1 - t)^3
    UpdateAnimCurrentBoxes(*sess, easeOut);
    return true;
}

void TreemapAnimCancel(HWND hwnd)
{
    EraseAnimSession(hwnd);
}

const std::vector<TreemapBox>* TreemapAnimCurrentBoxes(HWND hwnd)
{
    AnimSession* sess = FindAnimSession(hwnd);
    return sess ? &sess->currentBoxes : nullptr;
}

uint32_t HitTestTreemap(const std::vector<TreemapBox>& boxes, POINT point)
{
    uint32_t hit = ss::Node::kNone;
    int depth = 0;
    for (const auto& box : boxes) {
        const int paintedDepth = MaxVal(1, box.depth);
        if (paintedDepth < depth) continue;
        const RECT rc = TreemapPixelRect(box);
        if (PtInRect(&rc, point)) {
            hit = box.node;
            depth = paintedDepth;
        }
    }
    return hit;
}

namespace {

void DrawTreemapAnimExiting(TreemapPaint& paint, HWND hwnd, const RECT& area,
                            const ss::Tree& tree, const TreemapStyle& style)
{
    AnimSession* sess = FindAnimSession(hwnd);
    if (!sess || sess->exitTracks.empty()) return;

    double fade = 1.0 - sess->easeT;
    if (fade <= 0.02) return;

    BYTE alpha = ClampByte(RoundInt(fade * 190.0));
    if (alpha < 4) return;


    const double et = sess->easeT;
    for (const AnimTrack& tr : sess->exitTracks) {
        if (!tree.Valid(tr.node)) continue;
        double x = LerpD(tr.start.x, tr.end.x, et);
        double y = LerpD(tr.start.y, tr.end.y, et);
        double w = LerpD(tr.start.w, tr.end.w, et);
        double h = LerpD(tr.start.h, tr.end.h, et);
        if (w < 2.0 || h < 2.0) continue;

        RECT rc{
            RoundInt(x),
            RoundInt(y),
            RoundInt(x + w),
            RoundInt(y + h)
        };
        if (!RectIntersects(rc, area)) continue;

        COLORREF col = ComputeBoxColor(tree.nodes[tr.node], MaxVal(1, tr.depth), style);
        paint.FillAlpha(rc, col, alpha);
    }
}

void PaintFrame(TreemapPaint& paint, HWND view, const RECT& area, const ss::Tree& tree,
                const std::vector<TreemapBox>& boxes, const TreemapStyle& style,
                const TreemapOverlay& overlay)
{
    if (const auto* animated = TreemapAnimCurrentBoxes(view)) {
        DrawTreemap(paint, area, tree, *animated, style, Node::kNone, Node::kNone);
        DrawTreemapAnimExiting(paint, view, area, tree, style);
    } else {
        DrawTreemap(paint, area, tree, boxes, style, overlay.hover, overlay.selected);
        if (overlay.mouseX >= 0)
            DrawTreemapTooltip(paint, area, tree, overlay.hover, overlay.mouseX, overlay.mouseY,
                               style, overlay.showDateTime, overlay.showAge, overlay.viewTotalDisk);
    }
}

} // namespace

void DrawTreemapFrame(HDC dc, HWND view, const RECT& area, const ss::Tree& tree,
                      const std::vector<TreemapBox>& boxes, const TreemapStyle& style,
                      const TreemapOverlay& overlay)
{
    if (!dc || RectW(area) <= 0 || RectH(area) <= 0) return;
    int saved = SaveDC(dc);
    if (!saved) return;
    IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);
    SetBkMode(dc, TRANSPARENT);
    GetGdiCache().EnsureFonts(dc, style.dpi > 0 ? style.dpi : 96, style.fontSize);
    TreemapPaint paint{ dc };
    PaintFrame(paint, view, area, tree, boxes, style, overlay);
    RestoreDC(dc, saved);
}

TreemapRenderer::~TreemapRenderer()
{
    Reset();
}

void TreemapRenderer::Reset()
{
    if (brush_) brush_->Release();
    if (target_) target_->Release();
    brush_ = nullptr;
    target_ = nullptr;
}

TreemapPresent TreemapRenderer::Draw(HWND canvas, HDC metrics, HWND view, const RECT& area,
                                    const ss::Tree& tree, const std::vector<TreemapBox>& boxes,
                                    const TreemapStyle& style, const TreemapOverlay& overlay)
{
    if (!metrics || RectW(area) <= 0 || RectH(area) <= 0)
        return TreemapPresent::Fallback;

    auto size = D2D1::SizeU(RectW(area), RectH(area));
    if (!target_) {
        if (GetTickCount64() < retryAfter_) return TreemapPresent::Fallback;
        static auto factory = [] {
            ID2D1Factory* ptr = nullptr;
            D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &ptr);
            return ComPtr<ID2D1Factory>(ptr);
        }();
        if (!factory) return TreemapPresent::Fallback;
        // Layout and hit testing already use physical pixels.
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_HARDWARE,
            D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        auto hwndProps = D2D1::HwndRenderTargetProperties(canvas, size, D2D1_PRESENT_OPTIONS_NONE);
        if (FAILED(factory->CreateHwndRenderTarget(props, hwndProps, &target_)) ||
            FAILED(target_->CreateSolidColorBrush(D2D1::ColorF(0), &brush_))) {
            Reset();
            retryAfter_ = GetTickCount64() + 5000;
            return TreemapPresent::Fallback;
        }
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }

    auto oldSize = target_->GetPixelSize();
    if ((oldSize.width != size.width || oldSize.height != size.height) &&
        FAILED(target_->Resize(size))) {
        Reset();
        return TreemapPresent::Fallback;
    }
    if (target_->CheckWindowState() & D2D1_WINDOW_STATE_OCCLUDED)
        return TreemapPresent::Occluded;

    GdiCache& cache = GetGdiCache();
    cache.EnsureFonts(metrics, style.dpi > 0 ? style.dpi : 96, style.fontSize);
    if (!cache.EnsureWriteFormats()) {
        Reset();
        retryAfter_ = GetTickCount64() + 5000;
        return TreemapPresent::Fallback;
    }

    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Translation(-static_cast<float>(area.left),
                                                       -static_cast<float>(area.top)));
    target_->PushAxisAlignedClip(FloatRect(area), D2D1_ANTIALIAS_MODE_ALIASED);
    TreemapPaint paint{ metrics, target_, brush_ };
    PaintFrame(paint, view, area, tree, boxes, style, overlay);
    target_->PopAxisAlignedClip();
    if (FAILED(target_->EndDraw())) {
        Reset();
        return TreemapPresent::Fallback;
    }
    // Consume the previous present's occlusion result before the next pre-draw check.
    return (target_->CheckWindowState() & D2D1_WINDOW_STATE_OCCLUDED)
        ? TreemapPresent::Occluded : TreemapPresent::Presented;
}

} // namespace ss::ui
