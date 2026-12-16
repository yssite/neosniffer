# NeoSniffer Product & UX Design

This document defines NeoSniffer's product positioning, UI/interaction conventions, view state semantics, and space accounting rules as implemented in the current codebase.

## Product Positioning

NeoSniffer is a lightweight, portable, native Windows disk-space analyzer built for speed, clarity, high information density, and low resource overhead. It reimplements SpaceSniffer's core treemap analysis workflow and format interoperability as an independent modern C++20 Win32 application, plus a companion read-only MCP server for AI-assisted disk inspection.

Core UX priorities:
- **Zero-friction portability:** Single GUI executable under 1 MB with no installer or external runtime dependencies; standard-user mode works out of the box.
- **Immediate, predictable feedback:** Non-blocking scan cancellation, tab closing, and snapshot loading; consistent control states (normal, hover, pressed, active toggle, disabled) that activate on button release.
- **Spatial clarity over decoration:** Animations communicate zoom/focus transitions (`220 ms` cubic ease-out by default, auto-skipped above `3,000` boxes). High-frequency actions stay on the toolbar and configuration lives in Settings.
- **Honest accounting:** Never conflate logical bytes, allocated bytes, scanned totals, free space, unknown space, or volume capacity.

## Space Accounting Semantics

NeoSniffer enforces strict separation across five space concepts:

| Concept | Source | Behavior |
|---|---|---|
| **Logical size** (`Node::size`) | Length of the unnamed data stream | Uncompressed byte length of file content; aggregated bottom-up for folders. |
| **Allocated / Disk size** (`Node::disk`) | Fast uses reported allocation and sparse/compressed size when available, with a cluster-aligned estimate as fallback. MFT uses the per-stream allocation and data runs. NTFS resident data occupies no separate data clusters. | Weight for treemap area, sorting, percentage shares, and default size filters. Zero allocation occupies no area, even with nonzero logical size. |
| **Volume capacity / free / used** | `GetDiskFreeSpaceExW` via `QueryVolume()` (`Tree::volumeTotal`, `Tree::volumeFree`) | Reported independently of scanned file totals on the Start page, status bar, and MCP `scan` / `volume_info`. |
| **Free Space** (`Kind::FreeSpace`) | Virtual child on whole-volume roots (`disk = size = volumeFree`) | Shown in the treemap only when `showFreeSpace` (`Ctrl+Shift+F`) is enabled (default `false`). Excluded from `Tree::Aggregate()`, file/folder counts, filter projection, path copy, and Explorer context menus. |
| **Unknown Space** (`Kind::Unknown`) | Virtual child on whole-volume roots when `(volumeTotal - volumeFree) - root.disk > 1 MiB` | Represents unmeasured, inaccessible, or system-reserved space (e.g. `$MFT`, shadow copies, protected folders in non-admin mode). Shown by default (`showUnknownSpace = true`, `Ctrl+U`) and excluded from scanned aggregates and counts. |

Each hard-link path contributes its logical size. The shared allocated bytes are charged once to the first path in lexical order within the scan or filtered tree. When that path disappears, the next surviving path carries the charge. Directory enumeration requires usable file IDs for this accounting.

### Where Each Metric Appears

- **Start page:** Lists logical drives with their label, filesystem, usage bar and percentage, and left-aligned `Free / Total` on the right. On tables narrower than 560 px at 96 DPI, the capacity column follows the filesystem. The bar uses the accent color below 80%, amber from 80%, and red from 92%.
- **Breadcrumb bar:**
  - Left: clickable ancestor chain from scan root to current focus (collapsing middle segments to `…` in narrow windows while preserving the current focus segment).
  - Right: the current folder's `Folder allocated X · Logical Y`. When filtered, both sizes reflect matching files in that folder, with a filter pill and a one-click `×` clear when space permits.
- **Status bar:**
  - Left priority: active scan/error state → filtering or exporting → hovered tab full path → timed notice (e.g. copied path / saved snapshot, 3.5 s) → stale view hint, Start ready hint, or file and folder counts with the scan mode.
  - Right: total allocated space for the scan or snapshot, followed by matched allocated space when filtered. For a live whole-volume scan with known capacity, a separate group shows `Volume free X · Capacity Y` when space permits.
  - Log messages write to the Log window and never overwrite the view summary.
- **Treemap tooltip:**
  - Regular file/folder: name (with tag dot if directly tagged), full path (path-ellipsized), `Disk <size> (<share % of current focus>) · Logical <size>` (+ direct child count for folders), and optional modified timestamp / relative age.
  - Virtual node (`Free Space` / `Unknown`): localized description instead of a fake filesystem path, `Space <size> (<share % of volumeTotal>)`, with no logical size, child count, or timestamps.

### Folder type hints

Type Colors and **Settings → Treemap → Type corners and legend** enable the feature. The upper-right corner uses the configured color of the largest recursive allocation in the displayed directory. A smaller fold marks a leader with at most half the bytes. Ties for first place and zero allocation have no fold. The fold remains on collapsed folders at least 20 × 14 logical pixels (35 × 14 with a tag). Text and tags yield space inside the box. Its hit target and layout stay unchanged.

A folder tooltip shows up to three ranked types as space permits. Counts include all matching file paths, even zero-byte aliases. Percentages use the hovered folder's allocated bytes. Virtual space never contributes. The status bar shows positive allocations in the focused folder in descending order. The two status text areas take priority. A compact menu lists the types when only a subset fits.

Hover temporarily highlights files and matching leading corners. Click to pin or unpin within that tab. Esc clears the highlight. Navigation or filtering clears a pin if that type no longer occupies space in the new focus. Ctrl+click adds a term to the existing filter draft for review. Enter applies it. Ambiguous or semicolon-containing names require renaming before insertion. Unclassified files use the ordinary file color.

### Filtering and Tagging Semantics

- **Filter projection (`ProjectFilter`)** keeps an index of matching files and ancestor folders. Virtual space is excluded. Zero matches retain an empty root for reports and show a dedicated no-match state. Reports use the visible projection. Snapshot saves retain the whole scan.
- **Color tags (`Ctrl+1..4`, `Ctrl+0`)** are stored once on the source node. Toggling a tag through a projected ID resolves the source first. Filters with a `:tag:` term run again after tag changes.
- **Tag inheritance rule:** Descendants inherit ancestor tags during `:tag:` filter evaluation, while treemap rendering draws tag dots only on directly tagged nodes to avoid visual noise.
- **Live removals:** Only confirmed missing paths are removed. Existing files stay visible after a partial or failed delete. Source and filtered usage update together, and an open folder that is removed returns to the nearest remaining ancestor. For whole-volume views, free space is queried from Windows to account for Recycle Bin and same-volume moves.
- A notification overflow or an inaccessible watch retains the last known entries and offers an F5 rescan. New files, new locations of renamed items, and in-place changes are included on rescan. Snapshot tabs stay static.

## View State Semantics

Every view tab transitions cleanly through explicit states rendered either on the treemap canvas or in a centered state panel inside the view area:

| State | Trigger | UI Representation |
|---|---|---|
| **Scanning / Loading** | `v->scanning == true` | Centered panel shows the current stage. MFT reading shows percentage of the record stream processed, followed by directory tree construction and result preparation. Directory scans show counts as entries are discovered. The **Stop Scan** button switches to stop-requested text after cancellation. Toolbar Refresh swaps to Stop. |
| **Cancelled** | Scan stopped before completion | Centered **Scan cancelled** panel with **Rescan** button; cancelled workers never publish partial treemap results. |
| **Failed** | Inaccessible scan target or invalid/truncated snapshot | Centered **Scan failed** / **Could not open snapshot** panel with diagnostic detail and **Rescan** button (scans only). |
| **Empty Filter Match** | Active filter yields no matching nodes | Centered **No files match the current filter** panel showing the filter expression and a **Clear Filter** button. |
| **Zero allocation** | The folder has children but no allocation and no visible tiles | Explains that items use no additional space. Counts and reports retain these items. |
| **Tiles Too Small** | Focus has children and `disk > 0`, but all boxes fall below `minElementSizePx` | Distinct **Items are too small to display in this view** message (not conflated with empty filter or empty folder). |
| **Empty Folder** | Focus has no children | Centered **This folder is empty or contains no displayable items** message. |
| **Treemap Active** | Layout produced `>= 1` visible box | Interactive `NeoSnifferTreemapCanvas` showing nested squarified containers. |

## Visual Hierarchy, DPI, and Theme Rules

- **Nested containers:** Folders reserve a tinted header band and inner child-well padding. From outside to inside, folder fills lighten in dark mode and darken in light mode. The first few steps are controlled by `levelContrast` (`0..50`, default `25`) and taper at deeper levels. `borderContrast` (`0..50`) controls the seams. Dark uses light labels and Light uses dark labels. Tile fills adapt to preserve at least 4.5:1 contrast against size labels.
- **Color modes (`Ctrl+T`):** Type Colors (default) colors files by extension group, which users can edit or reset in **Settings → File Types**. The default palette uses blue for ordinary files, muted rose for video, and warm copper for archives. Turning Type Colors off uses the uniform file color.
- **Proportions bias (`-60..+60`):** Applied inside `SquarifyLayout`'s virtual aspect space so tiles bias taller/wider without ever overflowing or clipping outside the viewport.
- **Zoom:** The default duration is 220 ms for new configurations. Existing configurations retain their saved duration.
- **Unified sharp precision language:** All in-app chrome, toolbar controls, tabs, popup menus, filter chips, state buttons, Settings controls, Help dialog, treemap tooltips, and tag badges use crisp `0 px` square geometry with 1 px structural borders and a harmonized cool-neutral Dark/Light surface hierarchy, while top-level windows preserve Windows 11's native default outer corners.
- **Toolbar:** **New Scan** opens Start for drive or folder selection. **Export…** opens a dialog for format, sort order, hierarchy, modification time, and depth. A successful export opens the destination folder in Explorer. **Snapshot** opens the save dialog for the active scan or snapshot. Log and Help follow the workspace controls, and the Settings gear stays at the right edge. A **More** menu (`Alt+Down`) holds secondary commands when space runs short. Toolbar tips appear below their buttons after a short delay.
- **Help & MCP Guide:** Help opens **Quick Start**, with tabs for **Filter & Tags**, **Export & Snapshots**, **Command Line**, and **MCP for AI**. `F1` opens Quick Start, or Filter & Tags while the filter editor has focus. The MCP tab provides selectable setup instructions and JSON for the local MCP program.
- **Per-Monitor V2 DPI:** Main window, Start page, views, Settings, Log, and Help windows scale dynamically via `WM_DPICHANGED` and `GetDpiForWindow`.
- **Theme synchronization:** Supports `System` (default, reads `HKCU\...\Personalize\AppsUseLightTheme` and responds to `WM_SETTINGCHANGE` `ImmersiveColorSet`), `Dark`, and `Light`. Applies DWM dark title bar/caption/border attributes (`20`/`19`, `34`, `35`, `36`) and custom-draws toolbar, popups, tabs, status bar, tooltips, and dialogs. Where DWM supports custom caption colors, the main title bar and toolbar share a background in both themes.

## Navigation & Interaction Summary

| Action | Input |
|---|---|
| Drill into folder | Double-click folder tile, or `Enter` on selected folder |
| Open file from a live scan | Double-click file tile to use its Windows association. Executables, scripts, and shortcuts prompt for confirmation. |
| Navigate Back / Forward | `Alt+←` (or `Backspace`) / `Alt+→`, or Mouse `XBUTTON1` / `XBUTTON2` |
| Navigate Up / Root | `Alt+↑` / `Ctrl+Home`, or click an ancestor in the breadcrumb bar |
| Open a folder's Windows context menu | Right-click its segment in the live scan breadcrumb bar |
| Open Start / Browse / Settings | `Ctrl+N` / `Ctrl+O` / `Ctrl+,` |
| Switch / Close tab | Click tab, `Ctrl+Tab` / `Ctrl+Shift+Tab` / `Ctrl+W`, tab `×`, or middle-click tab |
| Filter bar | `Ctrl+F` open and focus, `Enter` apply, **Clear** remove the filter, and `Esc` return focus. Escape hides the bar when empty. `Ctrl+L` remains available as a toggle. |
| Detail level | `Ctrl++` / `Ctrl+-` (`1..15`) |
| Toggles | `Ctrl+T` Type Colors, `Ctrl+Shift+F` Free Space, `Ctrl+U` Unknown Space |
| Tags & Clipboard | `Ctrl+1..4` toggle Red/Yellow/Green/Blue, `Ctrl+0` clear view tags, `Ctrl+C` copy selected/focused path |
| Toolbar / Refresh / Stop / Help | `F6` focus Settings, `Alt+Down` open More when present, `F5` rescan, `Esc` stop active scan, `F1` open context-sensitive Help |
| Explorer menu & Drag-Drop | Right-click non-virtual tile for native Shell context menu; drop folders or `.ssx`/`.sns`/`.du` snapshots onto window |
| Start page keyboard | `Up` / `Down` select drive, `Enter` scan selected ready drive |

The Start page places folder and snapshot actions above the drive list. Arrow keys scroll the selected row into view. Drive data refreshes in the background on volume arrival or removal, on F5 and when returning to Start at least three seconds after a full update.

The tab strip keeps the active tab visible and offers a list of all paths when tabs overflow. In a live scan, F5 uses the last submitted filter, leaves unsubmitted edits alone, and restores the nearest surviving folder. Rescanning discards tags after confirmation. A directory enumeration warning on the status bar opens the log.

The Start page displays drive capacity and free space. It labels detected USB and mapped network volumes beside the file system. The caption identifies elevated sessions. Windows can hide mapped network drives in an elevated session. Run without administrator access to use those mappings.

## Settings Scope vs. Legacy XML Compatibility

- **General** contains theme, language, Explorer context menu integration, shortcut creation, and portable configuration import, export, and reset. Explorer controls and shortcut buttons start at the same right-column edge. The shortcut buttons stack when horizontal space is limited.
- The Explorer setting takes effect on **OK**. Ordinary registration and removal respect the current executable's ownership of the three per-user Explorer verbs. **Force Unregister** queues removal of those NeoSniffer verbs regardless of ownership until **OK**. **Cancel** discards the queued action.
- Shortcut buttons immediately create `NeoSniffer (Portable).lnk` in the current user's Programs or Desktop known folder. An existing item at that path is kept, including if another process creates it at the same time. Settings reports the path so the user can manage the item separately. These actions are independent of the Settings draft.
- **Force Unregister** removes the current user's NeoSniffer Explorer entries when you press OK, even if the portable XML cannot be saved. Startup refreshes existing entries when integration is enabled. Enable integration in Settings to register it again.
- **Scanning** contains the preference for local NTFS MFT reads and the administrator startup and prompt options.
- **About** includes **Check for updates**. It checks the latest stable GitHub release for a newer portable ZIP matching the running build's architecture and opens the release page if available.
- **Treemap** contains virtual space visibility, sorting, file colors, tooltip contents, layout, animation, and the renderer selection under Advanced. Renderer changes apply after restart.
- **File Types** contains names, semicolon-separated extensions, and colors. Double-click a text cell to position the caret, click or drag to select text, use Tab to switch columns, and use Enter or Esc to finish editing or cancel.
- **About** contains the version, license, repository link, a button to open the configuration in the Windows default XML app, and a copyable MCP executable path. Restart to apply external XML edits.

Legacy SpaceSniffer XML fields that are not exposed in Settings (`refreshDelayMs`, `useRealZoom`, `mouseHover`, `logPopup`, `logIssue`, `logWarning`) remain parsed and preserved in XML for configuration compatibility (see [FORMATS.md](FORMATS.md)).

## Diagnostic Log

The Log window keeps a bounded session history with information, warning, and error levels. Scan entries include the requested path and the reason for MFT fallback when available. The toolbar marks unread warnings and errors until the Log window opens. Directory enumeration due to standard-user permissions or a non-NTFS volume is informational.
