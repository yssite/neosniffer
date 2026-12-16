// Nested squarified layout and hit testing. No renderer or window needed.
#include "ui_treemap_geometry.h"
#include <cmath>

namespace ss::ui {
using namespace geometry;
namespace {

inline double NodeWeight(const ss::TreeView& t, uint32_t n)
{
    // Zero is a real allocation, e.g. resident data or a shared hard link.
    return static_cast<double>(t.Disk(n));
}

void SquarifyLayout(const ss::TreeView& t, const std::vector<uint32_t>& items, double total,
                    double ax, double ay, double aw, double ah, int proportions,
                    std::vector<RectD>& out)
{
    const size_t n = items.size();
    out.clear();
    if (n == 0 || aw <= 0.0 || ah <= 0.0 || total <= 0.0) return;

    // Warp aspect ratio inside virtual layout coordinates and map back linearly so
    // every box stays strictly within [ax, ax+aw] x [ay, ay+ah] with zero overflow/clipping.
    int propClamped = std::clamp(proportions, -60, 60);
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
        double side = std::min(w, h);
        if (side <= 0.001) break;

        size_t rowEnd = idx;
        double rowSum = 0.0;
        double worstNow = 1e300;
        double curMx = 0.0;
        double curMn = 1e300;

        while (rowEnd < n) {
            double s = rowSum + a[rowEnd];
            double mx = std::max(curMx, a[rowEnd]);
            double mn = std::min(curMn, a[rowEnd]);
            double worst = (mn <= 0.0 || s <= 0.0)
                ? 1e300
                : std::max(side * side * mx / (s * s), (s * s) / (side * side * mn));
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

void CollectNestedBoxes(const ss::TreeView& t, uint32_t node, int depth,
                        double x, double y, double w, double h,
                        const TreemapLayoutOptions& opt,
                        std::vector<TreemapBox>& outBoxes)
{
    if (!t.Valid(node) || depth >= opt.maxDepth) return;
    if (static_cast<int>(outBoxes.size()) >= opt.maxBoxes) return;

    const int dpi = (opt.dpi > 0) ? opt.dpi : 96;
    const double minSz = std::max(1.0, opt.minElementSizePx);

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

        double minChildW = std::max(minSz * 2.0, static_cast<double>(ScalePx(22, dpi)));
        double minChildH = std::max(minSz * 2.0, static_cast<double>(ScalePx(16, dpi)));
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
        const auto& child = t.nodes[c];
        if (child.kind == (uint8_t)Kind::FreeSpace && !opt.showFree) continue;
        if (child.IsUnknownSpace() && !opt.showUnknown) continue;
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

} // namespace

void LayoutTreemap(const ss::TreeView& tree, uint32_t focusNode,
                   double x, double y, double w, double h,
                   const TreemapLayoutOptions& opt,
                   std::vector<TreemapBox>& outBoxes)
{
    outBoxes.clear();
    if (!tree.Valid(focusNode) || w <= 0.0 || h <= 0.0) return;
    CollectNestedBoxes(tree, focusNode, 0, x, y, w, h, opt, outBoxes);
}

uint32_t HitTestTreemap(const std::vector<TreemapBox>& boxes, POINT point)
{
    uint32_t hit = ss::Node::kNone;
    int depth = 0;
    for (const auto& box : boxes) {
        const int paintedDepth = std::max(1, box.depth);
        if (paintedDepth < depth) continue;
        const RECT rc = TreemapPixelRect(box);
        if (PtInRect(&rc, point)) {
            hit = box.node;
            depth = paintedDepth;
        }
    }
    return hit;
}

} // namespace ss::ui
