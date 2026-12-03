# NeoSniffer Product & UX Design

This document defines NeoSniffer's product positioning, UI/interaction conventions, view state semantics, and space accounting rules as implemented in the current codebase.

## Product Positioning

NeoSniffer is a lightweight, portable, native Windows disk-space analyzer built for speed, clarity, high information density, and low resource overhead. It reimplements SpaceSniffer's core treemap analysis workflow and format interoperability as an independent modern C++20 Win32 application, plus a companion read-only MCP server for AI-assisted disk inspection.

Core UX priorities:
- **Zero-friction portability:** Single GUI executable under 2 MB with no installer or external runtime dependencies; standard-user mode works out of the box.
- **Immediate, predictable feedback:** Non-blocking scan cancellation, tab closing, and snapshot loading; consistent control states (normal, hover, pressed, active toggle, disabled) that activate on button release.
- **Spatial clarity over decoration:** Animations communicate zoom/focus transitions (`180 ms` cubic ease-out, auto-skipped above `3,000` boxes); high-frequency actions stay on the toolbar while low-frequency configuration lives in Settings.
- **Honest accounting:** Never conflate logical bytes, allocated bytes, scanned totals, free space, unknown space, or volume capacity.

## Space Accounting Semantics

NeoSniffer enforces strict separation across five space concepts:

| Concept | Source | Behavior |
|---|---|---|
| **Logical size** (`Node::size`) | `WIN32_FIND_DATAW` size (Fast) or `$DATA` real size (MFT) | Uncompressed byte length of file content; aggregated bottom-up for folders. |
| **Allocated / Disk size** (`Node::disk`) | Fast: `AlignToCluster()` for regular files, `GetCompressedFileSizeW()` for non-reparse sparse/compressed files (cluster-aligned fallback on failure). MFT: compressed size / non-sparse data runs / `WofCompressedData` / allocated size. | Primary weight for treemap area, sorting, percentage shares, and default size filters. |
| **Volume capacity / free / used** | `GetDiskFreeSpaceExW` via `QueryVolume()` (`Tree::volumeTotal`, `Tree::volumeFree`) | Reported independently of scanned file totals on the Start page, status bar, and MCP `scan` / `volume_info`. |
| **Free Space** (`Kind::FreeSpace`) | Virtual child on whole-volume roots (`disk = size = volumeFree`) | Shown in the treemap only when `showFreeSpace` (`Ctrl+F`) is enabled (default `false`). Excluded from `Tree::Aggregate()`, file/folder counts, filter projection, path copy, and Explorer context menus. |
| **Unknown Space** (`Kind::Unknown`) | Virtual child on whole-volume roots when `(volumeTotal - volumeFree) - root.disk > 1 MiB` | Represents unmeasured, inaccessible, or system-reserved space (e.g. `$MFT`, shadow copies, protected folders in non-admin mode). Shown by default (`showUnknownSpace = true`, `Ctrl+U`) and excluded from scanned aggregates and counts. |

### Where Each Metric Appears

- **Start page:** Lists ready and unready logical drives with label, filesystem, usage progress bar (`<80%` accent, `>=80%` amber, `>=92%` red, shown when table width `>= 560 px` at 96 DPI), and `Free / Total`.
- **Breadcrumb bar:**
  - Left: clickable ancestor chain from scan root to current focus (collapsing middle segments to `…` in narrow windows while preserving the current focus segment).
  - Right: focused node's **Disk** and **Logical** sizes side-by-side (`Disk X · Logical Y`), plus an active filter pill with one-click `×` clear when filtered.
- **Status bar:**
  - Left priority: active scan/error state → hovered toolbar tooltip → hovered tab full path → timed notice (e.g. copied path / saved snapshot, 3.5 s) → Start ready hint or view summary (`<files> files · <folders> folders · <disk> · <MFT Direct | Dir Enum | Snapshot>`).
  - Right: when filtered, `Filtered · <matched disk> / <unfiltered root disk>`; when unfiltered on a volume with known capacity, `Scanned <root disk> · Free <volumeFree> / Volume <volumeTotal>`; otherwise `Scanned <root disk>`.
  - Log messages write to the Log window and never overwrite the view summary.
- **Treemap tooltip:**
  - Regular file/folder: name (with tag dot if directly tagged), full path (path-ellipsized), `Disk <size> (<share % of current focus>) · Logical <size>` (+ direct child count for folders), and optional modified timestamp / relative age.
  - Virtual node (`Free Space` / `Unknown`): localized description instead of a fake filesystem path, `Space <size> (<share % of volumeTotal>)`, with no logical size, child count, or timestamps.

### Filtering and Tagging Semantics

- **Filter projection (`ProjectFilter`):** Builds a projected tree containing only matching files and their ancestor folders, always stripping virtual nodes (`FreeSpace`, `Unknown`, `Missing`). If zero files match, the projected tree retains an empty root and the UI shows a dedicated no-match state rather than silently falling back to the unfiltered tree. Exports run against `ActiveTree(v)`, respecting the active filter.
- **Color tags (`Ctrl+1..4`, `Ctrl+0`):** Toggling a tag on a filtered view propagates back to the underlying source node (`filterSources`) so tags survive filter changes, and re-projects immediately if the active filter contains a `:tag:` term.
- **Tag inheritance rule:** Descendants inherit ancestor tags during `:tag:` filter evaluation, while treemap rendering draws tag dots only on directly tagged nodes to avoid visual noise.

## View State Semantics

Every view tab transitions cleanly through explicit states rendered either on the treemap canvas or in a centered state panel inside the view area:

| State | Trigger | UI Representation |
|---|---|---|
| **Scanning / Loading** | `v->scanning == true` | Centered panel with 13 pt title, 10 pt live file/folder/byte counters (scans only), smooth 60 FPS cubic-eased sharp indeterminate progress bar, and sharp **Stop Scan** button (switches to stop-requested text once cancelled). Toolbar Refresh swaps to Stop. |
| **Cancelled** | Scan stopped before completion | Centered **Scan cancelled** panel with **Rescan** button; cancelled workers never publish partial treemap results. |
| **Failed** | Inaccessible scan target or invalid/truncated snapshot | Centered **Scan failed** / **Could not open snapshot** panel with diagnostic detail and **Rescan** button (scans only). |
| **Empty Filter Match** | Active filter yields no matching nodes | Centered **No files match the current filter** panel showing the filter expression and a **Clear Filter** button. |
| **Tiles Too Small** | Focus has children and `disk > 0`, but all boxes fall below `minElementSizePx` | Distinct **Items are too small to display in this view** message (not conflated with empty filter or empty folder). |
| **Empty Folder** | Focus has no children or zero bytes | Centered **This folder is empty or contains no displayable items** message. |
| **Treemap Active** | Layout produced `>= 1` visible box | Interactive `NeoSnifferTreemapCanvas` showing nested squarified containers. |

## Visual Hierarchy, DPI, and Theme Rules

- **Nested containers:** Folders reserve a darkened top header band and inner child-well padding; deeper nesting lifts lightness smoothly according to `levelContrast` (`0..50`) and strengthens seams according to `borderContrast` (`0..50`). Label text dynamically blends for WCAG contrast (`>= 4.75:1` primary, `>= 3.8:1` secondary).
- **Color modes (`Ctrl+T`):** `File Classes` (default) colors files by extension group (`Video/Movies`, `Executables/System files`, `Archives/Disk images`, `Pictures/Images`, `Audio/Music`, customizable in Settings); `Flat Colors` uses the uniform file color.
- **Proportions bias (`-60..+60`):** Applied inside `SquarifyLayout`'s virtual aspect space so tiles bias taller/wider without ever overflowing or clipping outside the viewport.
- **Unified sharp precision language:** All in-app chrome, toolbar controls, tabs, popup menus, filter chips, state buttons, Settings controls, Help dialog, treemap tooltips, and tag badges use crisp `0 px` square geometry with 1 px structural borders and a harmonized cool-neutral Dark/Light surface hierarchy, while top-level windows preserve Windows 11's native default outer corners.
- **Streamlined toolbar:** No redundant top menu bar; workspace controls sit on the left (`40 px` bar / `28 px` controls at 96 DPI, detail level live inside `[ − | N | + ]`) while app utilities (`Theme`, `Settings` | `Log`, `Help`) align to the right, compacting automatically to icon-only mode in narrow windows.
- **Unified Help & MCP Guide:** Clicking **Help** (or pressing `F1`) opens a 5-tab modal guide (**Quick Start**, **Filter & Tags**, **MCP for AI**, **CLI & Snapshots**, **About**) with copyable filter/CLI examples and a one-click copyable AI Agent prompt + escaped `mcpServers` JSON pre-filled with the local `NeoSniffer.Mcp.exe` path.
- **Per-Monitor V2 DPI:** Main window, Start page, views, Settings, Log, and Help windows scale dynamically via `WM_DPICHANGED` and `GetDpiForWindow`.
- **Theme synchronization:** Supports `System` (default, reads `HKCU\...\Personalize\AppsUseLightTheme` and responds to `WM_SETTINGCHANGE` `ImmersiveColorSet`), `Dark`, and `Light`. Applies DWM dark title bar/caption/border attributes (`20`/`19`, `34`, `35`, `36`) and custom-draws toolbar, popups, tabs, status bar, tooltips, and dialogs.

## Navigation & Interaction Summary

| Action | Input |
|---|---|
| Drill into folder | Double-click folder tile, or `Enter` on selected folder |
| Navigate Back / Forward | `Backspace` / `Shift+Backspace`, `Alt+Left` / `Alt+Right`, or Mouse `XBUTTON1` / `XBUTTON2` |
| Navigate Up / Root | `Ctrl+Up` or `Alt+Up` / `Ctrl+Home`, or click ancestor in breadcrumb bar |
| Open Start / Browse / Settings | `Ctrl+N` / `Ctrl+O` / `Ctrl+,` |
| Switch / Close tab | Click tab, `Ctrl+Tab` / `Ctrl+Shift+Tab` / `Ctrl+W`, tab `×`, or middle-click tab |
| Filter bar | `Ctrl+L` toggle; `Enter` apply; `Esc` return focus (hides bar when empty); tooltips hide while filter edit has focus |
| Detail level | `Ctrl++` / `Ctrl+-` (`1..15`) |
| Toggles | `Ctrl+T` File Classes, `Ctrl+F` Free Space, `Ctrl+U` Unknown Space |
| Tags & Clipboard | `Ctrl+1..4` toggle Red/Yellow/Green/Blue, `Ctrl+0` clear view tags, `Ctrl+C` copy selected/focused path |
| Refresh / Stop / Help | `F5` rescan, `Esc` stop active scan, `F1` Filter Help |
| Explorer menu & Drag-Drop | Right-click non-virtual tile for native Shell context menu; drop folders or `.ssx`/`.sns`/`.du` snapshots onto window |
| Start page keyboard | `Up` / `Down` select drive, `Enter` scan selected ready drive |

## Settings Scope vs. Legacy XML Compatibility

The Settings dialog exposes only controls wired to active runtime behavior:
- **Geometry:** Min element size (`3..20 px`), Initial detail level (`1..15`), Tile font size (`7..16 pt`), Tile proportion bias (`-60..+60`), Level brightness contrast (`0..50`), Border contrast (`0..50`).
- **Animation:** Enable zoom animation (`useDynaSmooth`), Zoom animation duration (`0..600 ms`, default `180 ms`).
- **Behavior:** Use fast NTFS `$MFT` scanner, Show free space, Show unknown space, Sort items by size, Hide administrator prompt, Always run as administrator, Integrate into Explorer context menu (with live Registered / error-code badge), Show modified date in tooltip, Show file age in tooltip.
- **Appearance:** Theme (`System` / `Dark` / `Light`), Language (`System` / `中文` / `English`), Initial view style (`Flat Colors` / `File Classes`), Renderer (`Direct2D` / `GDI`, after restart), and 5 element color swatches.
- **File Classes:** Editable name, semicolon-separated extensions, and color table.

Legacy SpaceSniffer XML fields that are not exposed in Settings (`refreshDelayMs`, `useRealZoom`, `scanADS`, `mouseHover`, `logPopup`, `logIssue`, `logWarning`) remain parsed and preserved in XML for configuration compatibility (see [FORMATS.md](FORMATS.md)).
