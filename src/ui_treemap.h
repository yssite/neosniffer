#pragma once
#include <windows.h>
#include <vector>
#include <string>
#include "ui_types.h"

struct ID2D1HwndRenderTarget;
struct ID2D1SolidColorBrush;

namespace ss::ui {

struct TreemapBox                 // Layout computed by the caller and consumed by the renderer.
{
    uint32_t node;                // Tree node index
    double   x, y, w, h;          // View coordinates in pixels
    int      depth;               // 1 = top-level child
};

struct TreemapStyle
{
    bool     dark          = true;
    COLORREF bg            = RGB(0x16,0x16,0x1A);
    COLORREF driveColor    = RGB(0x2D,0x6C,0xA2);
    COLORREF folderColor   = RGB(0x4A,0x7E,0xBB);
    COLORREF fileColor     = ss::kDefaultFileColor;
    COLORREF freeColor     = RGB(0x2F,0x5D,0x3A);
    COLORREF unknownColor  = RGB(0x5A,0x4A,0x2F);
    COLORREF accent        = RGB(0x4C,0x9A,0xFF);
    COLORREF text          = RGB(0xEC,0xEC,0xEF);
    COLORREF textDim       = RGB(0xA0,0xA0,0xA8);
    int      levelContrast = kDefaultLevelContrast; // 0..50
    int      borderContrast= 10;      // 0..50
    int      fontSize      = 9;       // pt
    int      dpi           = 96;
    bool     showFileClassColors = true;
    const TypeIndex* types = nullptr;
    int highlight = NoType;
    const std::vector<ss::FileClass>* classes = nullptr;   // Indexed by node.group
};

// Options for the nested container layout.
struct TreemapLayoutOptions
{
    double minElementSizePx = 10.0;   // Minimum side length of a renderable box in pixels
    int    detailLevel      = 3;      // Depth budget for forced subdivision
    bool   autoDrill        = true;   // Subdivide large boxes beyond the depth budget
    int    maxDepth         = 9;      // Maximum recursion depth
    int    maxBoxes         = 9000;   // Maximum number of boxes per frame
    bool   sortBySize       = true;   // Sort children by allocated size in descending order
    bool   showFree         = true;   // Include the FreeSpace virtual node
    bool   showUnknown      = true;   // Include the Unknown virtual node
    int    proportions      = 0;      // Aspect ratio bias in layout space (-60..60)
    int    dpi              = 96;     // Current view DPI
};

// Lay out nested squarified containers with a top header and padded child area.
void LayoutTreemap(const ss::TreeView& tree, uint32_t focusNode,
                   double x, double y, double w, double h,
                   const TreemapLayoutOptions& opt,
                   std::vector<TreemapBox>& outBoxes);

uint32_t HitTestTreemap(const std::vector<TreemapBox>& boxes, POINT point);

struct TreemapOverlay
{
    uint32_t hover = ss::Node::kNone;
    uint32_t selected = ss::Node::kNone;
    int mouseX = -1;
    int mouseY = -1;
    bool showDateTime = false;
    bool showAge = false;
    int64_t viewTotalDisk = 0;
};

void DrawTreemapFrame(HDC dc, HWND view, const RECT& area, const ss::TreeView& tree,
                      const std::vector<TreemapBox>& boxes, const TreemapStyle& style,
                      const TreemapOverlay& overlay);

enum class TreemapPresent { Fallback, Occluded, Presented };

class TreemapRenderer
{
public:
    TreemapRenderer() = default;
    ~TreemapRenderer();
    TreemapRenderer(const TreemapRenderer&) = delete;
    TreemapRenderer& operator=(const TreemapRenderer&) = delete;

    TreemapPresent Draw(HWND canvas, HDC metrics, HWND view, const RECT& area,
                         const ss::TreeView& tree, const std::vector<TreemapBox>& boxes,
                         const TreemapStyle& style, const TreemapOverlay& overlay);
    void Reset();

private:
    ID2D1HwndRenderTarget* target_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    uint64_t retryAfter_ = 0;
};

// ----------------------------------------------------------------------------
// Per-window focus zoom animation with cubic ease-out and a 3,000-box limit.
// ----------------------------------------------------------------------------

// Start a focus transition, returning false when animation is skipped.
bool TreemapAnimStart(HWND hwnd, const ss::TreeView& tree,
                      uint32_t oldFocus, uint32_t newFocus,
                      const RECT& layoutArea,
                      const std::vector<TreemapBox>& oldBoxes,
                      const std::vector<TreemapBox>& newBoxes,
                      double nowMs, int durationMs = ss::kDefaultZoomTimeMs);

// Sample the animation at the current time before painting. Returns true if another frame is needed.
bool TreemapAnimTick(HWND hwnd, double nowMs);

// Cancel the window's animation and free its intermediate state on zoom, filter, refresh, or destruction.
void TreemapAnimCancel(HWND hwnd);

// Return the interpolated boxes for the current frame, or nullptr when the window is not animating.
const std::vector<TreemapBox>* TreemapAnimCurrentBoxes(HWND hwnd);

} // namespace ss::ui
