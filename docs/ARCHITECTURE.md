# NeoSniffer Architecture

This document describes the current implementation of NeoSniffer based directly on the source tree. Historical exploration notes and early prototypes live in [docs/archive/](archive/) and are not current specifications.

## High-Level Structure

NeoSniffer builds native Windows executables from C++20 (`clang++`, `llvm-mingw`) with zero third-party runtime dependencies:

| Binary | Subsystem | Sources | System Libraries | Role |
|---|---|---|---|---|
| `out/NeoSniffer.exe` | `windows` | `main.cpp`, `app_cli.cpp`, shared core, `core_report.cpp`, `core_snapshot.cpp`, `snapshot_codec.cpp`, `ui_drives.cpp`, `ui_treemap_layout.cpp`, `ui_treemap.cpp`, `ui_types.cpp`, `ui_legend.cpp`, `ui_view.cpp`, `ui_live.cpp`, `ui_config.cpp`, `ui_help.cpp`, `ui_commands.cpp`, `ui_shell.cpp`, `i18n.cpp`, `app.rc` | Win32, ComCtl32, DWM, Shell32, OLE, UxTheme, Advapi32, Msimg32, ComDlg32, UUID, Direct2D (`d2d1`), DirectWrite (`dwrite`), WinHTTP (`winhttp`) | Portable disk-space analyzer with GUI and terminal modes |
| `out/NeoSniffer.Mcp.exe` | `console` | shared core, `mcp_main.cpp` | `advapi32` (plus standard Win32 kernel) | Standalone read-only stdio JSON-RPC 2.0 MCP server |

GUI and MCP share only the headless core (`core.h`, `core_scan.cpp`, `core_tree.cpp`, `core_filter.cpp`, `core_config.cpp`, `core_export.cpp`, `core_output.cpp`). Neither links against the other's presentation or transport code.

## Module Responsibilities

| File | Responsibility |
|---|---|
| `src/core.h` | Core data model (`Kind`, `Node`, `Tree`, `VolumeInfo`, `ScanOptions`, `ScanProgress`, `FileClasses`, `AppConfig`, `ExportConfig`, `FilterExpr`, snapshot & export APIs) |
| `src/core_storage.h` | Shared node pages and append-only UTF-16 name storage |
| `src/core_scan.cpp` | Volume queries (`QueryVolume`), `\\?\` extended-length/UNC path normalization (`ToLongPath`), parallel directory scanner (`ScanFast`), direct NTFS `$MFT` reader (`ScanMftEx`), and `SS_TEST_HOOKS` unit-test exports |
| `src/core_tree.cpp` | Tree paths, allocation ownership, classification, aggregation and pruning |
| `src/core_filter.cpp` | Filter DSL, matching and projection |
| `src/core_config.cpp` | Portable XML configuration and built-in defaults |
| `src/core_export.cpp` | Template parsing, preview and streamed export |
| `src/core_output.h`, `src/core_output.cpp` | Atomic file replacement and buffered UTF-8 output |
| `src/core_snapshot.cpp` | Snapshot serialization and deserialization for SSX, SNS and DU |
| `src/ui_view.h`, `src/ui_view.cpp` | Per-tab scan jobs, filtered projections, folder restoration, counts and incremental updates |
| `src/ui_drives.cpp` | Background drive enumeration and volume metadata |
| `src/ui_types.cpp`, `src/ui_legend.cpp` | Sparse per-folder type totals, localized display names, legend layout and interaction, and filter terms |
| `src/ui_treemap_layout.cpp`, `src/ui_treemap_geometry.h` | Squarification, hit testing and shared pixel geometry |
| `src/core_report.cpp` | CSV, TXT, and JSON serialization for the Export dialog. Streams the report and replaces the destination after writing succeeds |
| `src/snapshot_codec.cpp` | Streams SSX to disk, optionally compressing 1 MiB blocks with the Windows Compression API. Reads both SSX signatures and bounds decoded size |
| `src/app_cli.cpp` | Shared command-line parsing and terminal execution over the core scan, filter, snapshot, and template APIs. Writes UTF-8 to redirected streams |
| `src/ui_treemap.h`, `src/ui_treemap.cpp` | Direct2D + DirectWrite hardware renderer with V-Sync (`TreemapRenderer`), GDI double-buffered fallback (`DrawTreemapFrame`), per-view zoom animation (`TreemapAnim*`), and custom treemap tooltips |
| `src/ui_config.h`, `src/ui_config.cpp` | Settings and Export dialogs with shared GDI styling and DPI metrics, File Classes inline table editor, portable configuration transfer, and live theme and language preview |
| `src/ui_theme.h` | Shared window chrome colors and DWM caption styling |
| `src/ui_help.h`, `src/ui_help.cpp` | Five-tab Help dialog with keyboard shortcuts, filter and export references, and selectable CLI and MCP examples |
| `src/ui_commands.h`, `src/ui_commands.cpp` | Shared workspace command IDs and keyboard mapping for the main window, scan views, and filter edit |
| `src/ui_shell.h`, `src/ui_shell.cpp` | Per-user Explorer verbs, explicit portable shortcut creation, and drag-and-drop registration. Shortcut file I/O and Shell Link COM calls run on a Settings worker. Elevated main windows allow only the two Explorer file-drop messages through the window's UIPI filter |
| `src/ui_live.h`, `src/ui_live.cpp` | Live directory notification and verification worker for GUI scans |
| `src/i18n.h`, `src/i18n.cpp` | Static bilingual localization table (`zh` / `en`) with system UI language detection (`auto`) and non-empty English fallback |
| `src/main.cpp` | Win32 shell with toolbar, tabs, status, popup menus, Start page, scan and snapshot views, background job orchestration, native context menus, Log, and CLI |
| `src/mcp_main.cpp` | Self-contained JSON parser/serializer, bounded stdio line reader, 2-entry LRU scan cache, and 11 read-only MCP tool handlers |
| `app.rc`, `src/app.ico` | Embedded application icon and `VS_VERSION_INFO` metadata |
| `build.ps1` | Builds x64 and ARM64 targets (`NeoSniffer.exe`, `NeoSniffer.Mcp.exe`) and optional unit test binary (`mfttest.exe`) |

## Core Data Model

`ss::Tree` owns indexed pages of nodes and an append-only UTF-16 arena. Names fit within a single page and retain their offsets as the pool grows. Insertion and removal maintain file and directory counts for status and MCP results.

- Hierarchy uses intrusive index links (`parent`, `firstChild`, `nextSibling`) with `Node::kNone = 0xFFFFFFFFu`.
- `Kind` distinguishes real nodes (`Drive`, `Folder`, `File`) from virtual space nodes (`FreeSpace`, `Unknown`, `Missing`).
- Each node tracks logical bytes (`size`), allocated bytes (`disk`), `FILETIME` timestamps (`created`, `modified`, `accessed`), Win32 `attrs`, user color `tag` (`0..4`), and cached file class index `group`.
- `Tree::Aggregate()` computes folder totals bottom-up using an explicit stack (depth cap 1024) with saturating addition, intentionally skipping `IsVirtual()` children so virtual space never inflates scanned totals.
- Live trees store a hard-link group only for records with multiple in-scope paths. Aggregation charges the first remaining path in lexical order. Views share the link table and independently charge the first visible path. Removing an owner transfers allocation along the surviving owner’s ancestor chain.
- `Tree::Prune()` unlinks confirmed removals and recomputes affected ancestors, including shared allocations when needed. Node IDs remain stable for navigation and filter projections. Detached nodes stay in the arena until the next scan and are excluded from tree traversal and exports.

`ProjectFilter` evaluates files in storage order, marks matches and ancestors in a temporary bitmap, and follows attached child links to construct the view. The final `Projection` stores source IDs, visible topology and counters. Only directories and hard-link aliases need additional accounting fields. The root survives zero matches. `TreeView` borrows the scan and optional projection for layout, navigation, painting and reporting. A projected ID is local to that index. Tag edits resolve it to a source ID before writing. For a recursive breakdown, follow the active view’s child links and sum its file allocations exactly once. Read the class from each file’s source-backed `group` and the allocation from `TreeView::Disk()`. Looking up the original allocation can charge a hidden hard link, and adding directory totals again double-counts descendants.

## Dual Scanning Engine (`src/core_scan.cpp`)

`ScanPath()` selects between two backends based on `ScanOptions::mode` (`Auto`, `Fast`, `Mft`) and raw volume access (`CanReadVolume()`):

1. **Direct NTFS `$MFT` Reader (`ScanMftEx`):**
   - Requires read access to `\\.\X:` (typically administrator privileges); enables `SeBackupPrivilege` / `SeRestorePrivilege` when available.
   - Queries `FSCTL_GET_NTFS_VOLUME_DATA`, reads Record 0 (`$MFT`), follows `$ATTRIBUTE_LIST` extension records if `$MFT` itself is fragmented, and sequentially reads `$MFT` runs in chunks (up to 8 MiB, carrying partial records across chunk/run boundaries).
   - Applies NTFS update-sequence fixups, skips free and metadata records, and merges file names and data extents from extension records. Directory ancestry determines the requested scope before display nodes are allocated. The raw MFT pass still reads volume-wide metadata.
   - Whole-volume scans reuse the name pool in the final tree. Scoped scans retain only in-scope names. Intermediate records are freed in blocks as nodes are emitted. A direct lookup table is used when at least half the record slots have retained base records. Sparser volumes use binary search on sorted references. Both paths validate sequence numbers.
   - Validates mapped coverage against the MFT valid-data length, checks reads and fixups, validates the root directory and required extension records, and rejects whole-volume totals beyond capacity. Incomplete direct scans fall back to directory enumeration in `Auto` mode.
2. **Parallel Directory Enumeration (`ScanFast`):**
   - Uses a native Win32 worker pool sized to `clamp(processor_count, 2, 12)` unless overridden. Workers sleep on a condition variable while the queue is empty.
   - Batches NTFS file IDs and allocation metadata with `FileIdBothDirectoryInfo`. Uses `FindFirstFileExW` when that query is unavailable or the filesystem is not NTFS.
   - Skips reparse-point recursion to avoid cycles.
   - Uses reported NTFS allocation when available, queries `GetCompressedFileSizeW` for non-reparse sparse or compressed files, and estimates allocation by cluster alignment when metadata is unavailable. The optional named-stream pass queries `FileStreamInfo` for accessible NTFS files.
   - Records incomplete directories in scan diagnostics. The high attribute bit on files represents detected named streams when enabled.

## Treemap Layout, Hit Testing, and Dual Rendering (`src/ui_treemap.cpp`)

```mermaid
flowchart LR
    Tree["Active Tree (source or projected)"] --> Layout["LayoutTreemap (SquarifyLayout + Container Inset)"]
    Layout --> Boxes["std::vector<TreemapBox>"]
    Boxes --> Anim["TreemapAnim* (per-HWND ease-out, <=3000 boxes)"]
    Anim --> Hit["HitTestTreemap (TreemapPixelRect)"]
    Anim --> Paint["PaintFrame (shared pass order)"]
    Paint --> D2D["TreemapRenderer (Direct2D + DirectWrite, V-Sync)"]
    Paint --> GDI["DrawTreemapFrame (double-buffered GDI fallback)"]
```

- **Shared geometry:** `ui_treemap_geometry.h` defines container header height and inner child-well padding for both layout and painting. `TreemapPixelRect()` snaps boxes identically for both painting and `HitTestTreemap()`. While animating, hit testing reads `TreemapAnimCurrentBoxes()` so clicks match visible geometry.
- **Direct2D + DirectWrite backend (`TreemapRenderer`):** Uses a shared `ID2D1Factory` and `IDWriteFactory` with a per-view `ID2D1HwndRenderTarget` (`HARDWARE`, 96 DPI because geometry is already in physical pixels, V-Sync via `D2D1_PRESENT_OPTIONS_NONE`). On target/brush/format creation failure it falls back to GDI immediately and sets a 5-second `retryAfter_` cooldown; on `Resize`/`EndDraw` failure it resets and falls back immediately; on `D2D1_WINDOW_STATE_OCCLUDED` it returns `Occluded`.
- **GDI fallback (`DrawTreemapFrame`):** Double-buffered offscreen DIB/DC with `GdiCache` (4 DPI-scaled font tiers, precomputed ASCII/CJK width tables for fast label fitting, `AlphaBlend` tinting, and shared sharp `0 px` tooltip cards & square tag badges matching Direct2D).
- **Backend selection:** `g_treemapDirect2D` is initialized once at startup from `AppConfig::treemapDirect2D`; changing the renderer in Settings takes effect after restart.

## Win32 UI Shell & Concurrency (`src/main.cpp`, `src/ui_config.cpp`)

### Window Hierarchy

- `NeoSnifferMainWindow` (`g_main`): Top-level frame painting the streamlined toolbar, tab strip, and status bar; hosts child windows `NeoSnifferStartWindow` and one `NeoSnifferViewWindow` per open tab.
- `NeoSnifferViewWindow` (`ViewState::hwnd`): Hosts the filter `EDIT` control (subclassed via `FilterEditSubclassProc`) and child `NeoSnifferTreemapCanvas` (which returns `HTTRANSPARENT` to forward mouse input to `ViewProc`).
- Auxiliary windows include transient `NeoSnifferPopupMenu` (toolbar overflow), modeless `NeoSnifferLogWindow`, and the modal Settings, Help, and Export dialogs.

### Threading and Non-Blocking Lifecycle

- Scans and snapshot loads run on native Win32 worker threads (`CreateThread`) inside `ViewState::scanJob`. Workers never touch `HWND`, `ViewState::tree`, or `g_cfg`; they write only to `ScanJob` and atomic `ScanProgress` / `done` counters.
- The scan worker stores typed diagnostics in `ScanProgress`. The UI reads them after the worker finishes and writes localized messages to the session log. Incomplete directory enumeration contributes one summary per scan.
- `ViewProc` polls `scanJob->Ready()` on a 16 ms timer (~60 FPS) to animate the scanning progress bar via dirty-rect invalidation (`rcProgressBar` + `ps.rcPaint`-clipped painting in both `DrawView` and `PaintMain`), throttling counter/status updates to ~80 ms intervals, and publishes results on the UI thread in `FinishScan()`.
- Closing a busy tab or exiting the application calls `RetireScanJob()`, which sets `cancelRequested` and moves the `ScanJob` into `g_closedJobs` so destroying a view never blocks the UI thread. `MainProc` timer ID `9` (400 ms) reaps completed retired jobs; process shutdown drains any remaining jobs after windows close.
- A live scan tab watches the scanned directory recursively via overlapped `ReadDirectoryChangesW`. A worker batches removal notices and verifies missing paths and volume space off the UI thread. The main timer prunes the projection before the source, while the original names and parent chains are intact. If a charged hard link disappears, allocated-size filters run again in the background because another path can become a match. Closing a tab or rescanning signals the old worker without waiting for filesystem I/O. Snapshot tabs and MCP do not attach watches.
- When type hints are enabled, a cancellable per-tab tree job reads the current `TreeView` and retains its owners until the work finishes. The first layout does not wait for the job. Hidden tabs defer new work until selected. A projection swap, visible removal, rescan, type configuration change or tab closure invalidates the job. Only a matching job may publish its result. Zoom and theme changes reuse it.
- `TypeIndex` walks live edges in postorder. Every file contributes one path and its current allocated bytes to its group, including the unclassified bucket. All groups propagate up the stack. A sorted directory index addresses contiguous runs of populated groups, ranked by bytes. No names or file rows are copied. Immediate child counts occupy existing padding in `Node` and `Projection::Detail`. Tooltip painting reads these counts directly, even with hints turned off.
- Canvas zoom animations pace via Direct2D V-Sync (`InvalidateRect` after `EndDraw`) or a 16 ms canvas timer under GDI/occlusion.
- Filter and snapshot workers retain the original scan. A filtered report retains both the scan and the matching index. The UI owns mutations. If a reader still holds a generation, the UI copies the page tables and detaches only written pages. Names and link groups stay shared. Changing a classification across many pages can still copy those pages. Filter replacement, refresh, and tab close cancel obsolete projections. The UI publishes completed results. Report export and snapshot save share a single output slot to prevent concurrent writes from separate output dialogs. Command-line export waits for the requested projection and report before auto-close.
- Settings imports and exports read or write XML on a worker. Imported settings are published as a draft before OK applies them to the active configuration.
- The About page's manual update check uses WinHTTP on a worker. It reads the latest release redirect and checks the architecture-specific ZIP with HTTP HEAD. The dialog can close while the request finishes.

### Explorer Integration and Localization

- Explorer right-click registration and removal live in `src/ui_shell.cpp` under per-user `HKCU\Software\Classes\{Directory,Directory\Background,Drive}\shell\NeoSniffer`. Writes are idempotent (skipping `SHChangeNotify` when already exact or when no keys were deleted) and roll back partially created keys on failure.
- `ss::i18n` (`src/i18n.cpp`) resolves every user-facing UI string from a static UTF-16 table supporting `auto`, `zh`, and `en`.

## Standalone MCP Server (`src/mcp_main.cpp`)

`NeoSniffer.Mcp.exe` runs as an independent console process speaking newline-delimited JSON-RPC 2.0 over `stdin`/`stdout`. It reads `NeoSnifferConfig.xml` (falling back to `SpaceSnifferConfig.xml`) next to the executable for file classes and export templates, maintains a two-entry LRU scan cache within an estimated 128 MiB budget, and exposes 11 strictly read-only analysis tools. Full protocol details live in [MCP.md](MCP.md).
