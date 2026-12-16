# Changelog

All notable changes to NeoSniffer will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/).

## [Unreleased]

## [1.5.0] - Local preview

### Added

- Show a small corner for the largest file type by recursive disk allocation and up to three type totals in folder tooltips. Toggle these hints in Treemap settings.
- Preview and pin type highlights from the status bar. Ctrl+click adds a condition to the filter editor. Use `:unclassified` for files outside configured groups.

### Changed

- Build sparse folder summaries in the background. Reuse assigned groups in GUI and MCP filters and keep immediate child counts available without walking sibling lists on hover.

## [1.4.2] - 2026-12-15

### Added

- Show incomplete directory counts in the status bar with a link to the log. MCP scans report the scan method and incomplete directory count.
- List all open tabs from the tab strip when space runs out.

### Changed

- Share scan metadata with filtered views and copy only edited pages while background readers are active.
- Pool NTFS names and release intermediate records as the tree is built. Reuse repeated extension lookups during classification.
- Keep folder and snapshot actions above the drive list. Refresh capacities with F5 on Start.
- Restore the nearest remaining folder on rescan and warn before discarding color tags.
- Reuse file classifications and counts when applying unrelated settings. Stream template exports and DU snapshots through a shared atomic writer.

### Fixed

- Use allocated bytes consistently for treemap areas, including sparse files and hard links.
- Reapply the submitted filter on refresh, update class filters after settings changes and re-evaluate disk filters when hard links transfer allocation.
- Export valid zero-match reports and report failures to GUI autoclose callers.
- Keep the active tab and keyboard-selected drive visible.
- Recognize named streams in attribute filters when stream scanning is enabled.
- Return the largest matching files across the whole MCP search scope and exclude known hard-link aliases from duplicate estimates.

## [1.4.1] - 2026-12-11

### Added

- Create Start menu and desktop shortcuts for the current portable copy from Settings. Existing items with the same name are kept.

### Changed

- Align Explorer and shortcut actions with the controls in General settings.
- Share portable configuration loading across the GUI, CLI, and MCP server.
- Verify published assets, update local WinGet and Scoop manifests, and check the website release cache with one distribution command.

### Fixed

- Preserve another portable copy's Explorer menu entries during ordinary registration or removal.

## [1.4.0] - 2026-12-11

### Added

- Run scans, snapshot loads, filters, and template exports with `NeoSniffer.exe nogui`. Redirect output to see logs or English command-line help.
- Save compressed `.ssx` snapshots by default where the Windows Compression API is available. Choose the legacy-compatible option for older NeoSniffer versions.

### Changed

- Replace the Export template menu with a dialog for CSV, TXT, and JSON reports. Set sorting, tree structure, modification time, and directory depth. Explorer opens the destination folder when the report is ready.
- Match dark title bars, the toolbar, and settings content at `#252528`. Align the About identity block and Settings controls.

### Fixed

- Accept folders and snapshots dragged from File Explorer when NeoSniffer is running as administrator.
- Repaint the report depth slider during dragging so earlier thumb positions do not remain visible.

## [1.3.1] - 2026-12-10

### Changed

- Place the left-aligned free and total capacity to the right of the usage bar and percentage on Start.

## [1.3.0] - 2026-12-10

### Added

- Add import, export, and restore defaults to General settings. Add a category-only reset in File Types.
- Identify elevated sessions in the window title and show detected USB and network drive labels on Start.
- Add separate Export & Snapshots and Command Line help pages with selectable command and setup examples.

### Changed

- Save snapshots in the background and localize the report presets. The CLI keeps the existing preset names.
- Use `Alt+←`, `Alt+→`, and `Alt+↑` for navigation. Open the filter with `Ctrl+F` and toggle Free Space with `Ctrl+Shift+F`.
- Label the filter's Clear action and align the filter row. Make the Settings tabs and detail step controls easier to read.
- Strengthen light-theme treemap depth and distinguish ordinary files, video, and archives in the stock palette.
- Release scanner scratch buffers earlier and reserve whole-volume NTFS tree storage using actual name and alias counts.
- Put the free and total capacity beside the filesystem on Start, with the usage bar and percentage to its right.

### Fixed

- Follow System uses Light when the Windows app theme preference cannot be read as a DWORD. An explicit Dark selection still works.
- Use the localized Settings label and a wider toolbar button when the Segoe settings glyph is missing.
- Explain network and older Windows HTTPS limitations when the online update check fails.
- Remove Explorer menu entries after confirming Force Unregister even when the configuration file cannot be saved. A stale setting no longer recreates the removed menu on startup.

### Documentation

- Document best-effort compatibility for older Windows and the Windows 7 SP1 x64 requirement for KB2999226 or a later UCRT update. The v1.2.4 VM check covered launch and main window display.

## [1.2.4] - 2026-12-10

### Changed

- Give the title bar and toolbar a shared background in both themes, with a slightly deeper shade in Dark.
- Label current-folder sizes separately from scan, snapshot, and volume totals. Filtered views also show matched allocation.
- Set the default treemap level brightness contrast to 25. Existing settings keep their saved value.
- Shorten the Snapshot label and add an ellipsis to Export.
- Refresh the English and Simplified Chinese README screenshots.

### Added

- Force Unregister in General settings removes old per-user NeoSniffer Explorer menu entries after you click OK, even if they point to another copy.

### Fixed

- Keep Help copy confirmation on the page where the copy occurred.

## [1.2.3] - 2026-12-09

### Added

- Right-click a directory segment in the path bar to open its Windows context menu.
- The session log reports why MFT scanning fell back, records Windows error codes, and summarizes directories that could not be fully enumerated. New warnings and errors mark the Log button.

### Fixed

- Read non-resident NTFS attribute lists with aligned raw volume requests so that a partial final sector does not force directory enumeration.
- Expand DOS short-name components when matching requested directories in a direct MFT scan.

## [1.2.2] - 2026-12-09

### Added

- Check for updates from Settings → About. When the latest stable GitHub release has a newer portable package for the running build's architecture, NeoSniffer opens that release page.

## [1.2.1] - 2026-12-09

### Fixed

- Preserve NTFS hard-link paths in direct MFT scans and count their shared allocation once in either scanner when file identities are available. Filters and live removals recalculate which path carries the allocation.
- Account for resident NTFS data without charging a separate cluster. Enable allocated-byte accounting for named file streams in both scanners with the existing `scanADS` setting.
- Validate the MFT record stream and required extension records before accepting results. Build display nodes only for the requested subtree.

### Changed

- Park idle directory workers and run filter projection and report export on background threads.
- Guide users toward project-scoped MCP setup in the copyable prompt and client documentation.
- Reduce peak memory for legacy SNS and DU snapshot imports, and limit the MCP scan cache to two trees within an estimated 128 MiB budget.
- Verify the pinned compiler archive before extracting it in CI. Add regression tests that exercise allocation on a real NTFS temporary directory.

## [1.2.0] - 2026-12-06

### Changed

- Clarified toolbar labels, moved Log and Help next to the workspace commands, and kept an icon-only Settings button at the right edge. Narrow windows use a More menu, and command tips open beside the button.
- Organized settings into General, Scanning, Treemap, File Types, and About. About opens the repository or the configuration in the Windows default app, and can copy the MCP executable path.
- Expanded the default file types for video, audio, images, installers, archives, virtual disks, and documents. Upgrades preserve customized file classes.
- Matched treemap label colors to the theme across Direct2D and GDI. Nested folders get lighter in dark mode and darker in light mode, with more visible steps near the outside.
- Explained the trade-off between faster local NTFS scans and access to mapped network drives in the administrator prompt and scanning settings.
- Double-clicking a file in live scan results opens it through Windows. Executables, scripts, and shortcuts require confirmation.
- Set the default treemap zoom duration to 220 ms. Values in existing configuration files still apply.

### Added

- Live scan tabs remove files and folders after Windows reports a removal and NeoSniffer verifies that the path is gone. Filtered results and space totals update together. Press F5 to pick up newly added items or recover from missed notifications.

### Fixed

- Direct NTFS scans report MFT reading progress and subsequent processing stages. Directory scans show live counts as files are found.
- The Start drive list updates when Windows reports a volume arriving or leaving, keeping the selected drive when it is still available.
- Preserve external configuration edits when a running instance would otherwise overwrite them.
- Apply toolbar detail and space visibility changes when switching back to an already-open tab.
- File Types cells now support mouse caret placement, text selection, and standard Windows editing commands.

## [1.1.2] - 2026-12-05

### Added

- **Unified Tabbed Help & MCP Guide (`NeoSnifferHelpDialog`):** Replaced the four plain-text help windows and separate About dialog with a modern 5-tab guide (**Quick Start**, **Filter & Tags**, **MCP for AI**, **CLI & Snapshots**, **About**) featuring copyable filter/CLI examples and live local `NeoSniffer.Mcp.exe` detection.
- **One-Click MCP Agent Setup Prompt & JSON Config:** The **MCP for AI** tab generates a ready-to-paste bilingual setup prompt (guiding the agent to configure the server, explain usage without auto-scanning, and clarify standard-user enumeration vs. elevated UAC NTFS `$MFT` direct reading) plus an escaped `mcpServers` JSON snippet pre-filled with the local `NeoSniffer.Mcp.exe` path, each with instant clipboard copy feedback.
- **Portable Release Packaging:** Added `-Package` and `-Symbols` switches to `build.ps1` to produce compact release `.zip` archives (`NeoSniffer-<ver>-win-<target>.zip`).

### Changed

- **Unified Sharp Precision Design Language:** Removed all un-antialiased GDI `RoundRect` calls across toolbar buttons, popup menus, tabs, filter chips, start page banners, and state panels; unified cool-neutral Dark/Light palettes, crisp `0 px` interior geometry, and native Windows 11 default top-level window corners.
- **Streamlined Menu-Bar-Free Toolbar:** Removed the redundant top menu bar to give more vertical space to the treemap, added comfortable spacing, and placed a right-aligned utility group (**Theme**, **Settings** | **Log**, **Help**) with automatic compact icon-only mode in narrow windows.
- **Smooth 60 FPS Scanning Progress & Readability:** Upgraded the scanning/loading progress bar from a 60 ms full-window repaint to a 16 ms (~60 FPS) `steady_clock` cubic-eased sweep with dirty-rect clipping (`ps.rcPaint`), throttled stats refreshes, and larger `13 pt` titles + `10 pt` live counters across all centered state panels.
- **GDI+ Removal & ~60% Binary Size Reduction:** Replaced GDI+ in Settings with integer-snapped GDI sliders and a lightweight `AlphaBlend` SSAA checkmark; unified sharp `0 px` treemap tooltips and square tag badges across Direct2D and GDI; replaced `std::async`/`std::thread`/`std::mutex` with native Win32 `CreateThread` + `SRWLOCK`; enabled ThinLTO, `--gc-sections`, `--icf=all`, `-fno-rtti`, `-fno-exceptions`, and symbol stripping (`NeoSniffer.exe` reduced from ~1.79 MiB to ~750 KiB).

### Fixed

- Keep the window responsive while stopping a scan, closing a busy tab, or opening a snapshot. Closing a background tab keeps the current tab active, and command-line exports stay attached to the requested scan or snapshot.
- Use the visible treemap geometry for clicks during zoom, hide treemap tooltips while typing a filter, preserve the current breadcrumb in narrow views, and distinguish matches that are too small to draw from a filter with no matches.
- Keep color tags when changing or clearing filters and update tag-based filters after tagging.
- Use actual allocated bytes for sparse and compressed files when directory enumeration can query them.
- Reject incomplete snapshot records, preserve timestamp and attribute fields from legacy SNS file records, and improve DU imports with Unicode paths, a UTF-8 BOM, or tab separators.
- Preserve the previous configuration if saving fails and report the failure in Settings.
- Restore file rows and folder headings in built-in exports that use conditional templates.
- Preserve supplementary Unicode characters in MCP requests and response IDs, and keep malformed requests on their own lines.

## [1.1.1] - 2026-12-02

### Added

- Drag-and-drop support (`WM_DROPFILES`) for folders and `.ssx` / `.sns` / `.du` snapshots directly onto the main window.
- **Open Snapshot...** and **Browse Folder...** actions in the File menu and Start page, plus **Close Active Tab** (`Ctrl+W`) and **Copy Selected Path** (`Ctrl+C`) in menus and shortcuts.
- Mouse Back/Forward side button navigation (`XBUTTON1`/`XBUTTON2`), `Alt+Left`/`Alt+Right`/`Alt+Up` Explorer-style navigation, `Ctrl+O`, `Ctrl+,` (Settings), `Ctrl+Tab`/`Ctrl+Shift+Tab` tab cycling, `Enter` to drill into a selected folder, `Esc` to stop an active scan, and middle-click to close tabs.
- Clickable ancestor breadcrumb bar with labeled disk/logical sizes and an active filter badge pill with one-click clear.
- Inline volume usage bars, selection highlight, and keyboard navigation (`Up`/`Down`/`Enter`) on the Start page, with unready drives clearly marked.
- Centered scanning progress panel (live counts, indeterminate progress bar, Stop button) and actionable empty-filter, empty-folder, cancelled, and failed view states.
- Windows system theme synchronization (`System` / `Dark` / `Light` in Settings → Appearance) reading `AppsUseLightTheme` and responding to `WM_SETTINGCHANGE`.
- Exposed real **Level brightness contrast** and **Border contrast** controls in Settings → Geometry.
- Regression tests for unmatched filter projection and `.du` / `.ssx` snapshot round-trips in `test/mfttest.cpp`.

### Changed

- Toolbar buttons now render distinct normal, hover, pressed, active-toggle, and disabled states, fire on release, display live detail level inside `[ − | N | + ]`, swap Refresh to Stop while scanning, and compact to icon-only mode in narrow windows to avoid clipping.
- Tabs display concise leaf folder/drive names with hover and close-button feedback while showing the full path in the status bar on hover.
- Decoupled log writes from the view summary so status bar and breadcrumb information no longer duplicate or get overwritten by log messages; status bar now distinguishes scanned usage, volume free space, volume capacity, and filtered totals.
- Treemap tooltips now display share of the current view (`%`), describe `Free Space` and `Unknown` virtual nodes clearly without misleading logical sizes or fake paths, and render softer layered drop shadows in Direct2D.
- Removed non-functional placeholder options from the Settings UI (`refreshDelayMs`, `useRealZoom`, `scanAds`, and `logPopup`/`logIssue`/`logWarning`) while preserving XML configuration compatibility, aligned font size slider bounds to `7..16 pt`, and set the default zoom duration directly to `180 ms`.

### Fixed

- Fixed `proportions` warping the treemap outside the viewport and clipping tiles by applying aspect-ratio bias inside `SquarifyLayout`.
- Fixed filter input ignoring `Enter` / `Esc`, status text bleeding behind the filter edit box, stale tooltips remaining visible when toggling the filter bar or opening menus, and exports ignoring the active filter.
- Fixed unmatched filters silently falling back to the unfiltered tree, and cleared `forward` navigation history on Up / Root navigation.
- Fixed `.du` snapshot saving writing binary `SSX1` data and `.du` loading duplicating parent paths in node names.
- Fixed Explorer shell integration startup checks reporting a spurious `Registration failed (error 5)` badge when the option was disabled and no registry keys existed.
- Resolved all remaining compiler warnings across x64, ARM64, MCP, and unit test targets.

## [1.1.0] - 2026-11-26

### Added

- Hardware-accelerated Direct2D treemap with V-Sync and automatic GDI fallback. Select the renderer in Settings → Appearance and restart to apply it.

### Fixed

- Keep free and unknown space in the treemap while excluding them from file counts and aggregated scan sizes.
- Support bare size and age expressions, negative attributes, and inherited tags in filters.
- Restore shortcuts while the treemap has focus. Update settings, log, and help layouts for per-monitor DPI changes.
- Bound MFT run arithmetic and read buffers. Reject scan totals above volume capacity and fall back to enumeration in automatic mode.
- Enable CI on the default `master` branch.
- Return MCP tool discovery as a single JSON-RPC line and preserve numeric request IDs.

### Changed

- MCP `export_report` returns bounded report text through stdio. Clients should remove the former `output` argument.
- MCP caches the two most recently used scans and caps result limits. Directory requests use enumeration. Duplicate and cleanup results are candidates for manual review.

## [1.0.0] - 2026-11-25

### Added
- **Native Win32 C++20 Rewrite (`NeoSniffer.exe`):** Standalone statically linked executable with no third-party DLL or runtime dependencies.
- **Modern UI & High DPI:** Per-Monitor V2 DPI scaling, custom-drawn Dark and Light themes with DWM title-bar integration, tabbed multi-view workspace, start page with drive overview, and custom Settings/Log/Help/About dialogs.
- **Dual Scanning Engine:**
  - Direct NTFS `$MFT` sequential reader (with `$ATTRIBUTE_LIST`, extension record merging, fixup validation, compressed/sparse/WOF handling, and automatic safety-net fallback).
  - Parallel `FindFirstFileExW` (`FindExInfoBasic` + `FIND_FIRST_EX_LARGE_FETCH`) directory scanner for non-elevated and non-NTFS targets, with `\\?\` long-path and UNC support.
- **Nested Squarified Treemap:** Depth-shaded nested containers, configurable detail levels, smooth zoom transitions, File Classes vs. Flat Colors styles, color tags (`Ctrl+1..4`), and rounded custom tooltips.
- **SpaceSniffer 1.3.0.2 Format Compatibility:** Filter DSL, Export Template DSL (`Summary`, `File report`, `Simple file list`, `First level`, `CSV`), `.ssx` / `.sns` / `.du` snapshot loading, and `NeoSnifferConfig.xml` with automatic fallback read from `SpaceSnifferConfig.xml`.
- **Bilingual Localization:** Full English and Simplified Chinese UI with system language auto-detection.
- **Explorer Context Menu Integration:** Optional per-user (`HKCU`) right-click integration for folders, directory backgrounds, and drives.
- **Built-in MCP Server (`NeoSniffer.Mcp.exe`):** Read-only stdio JSON-RPC 2.0 server providing 11 disk-analysis tools for AI agents.
- **Unit Tests & CI:** Synthetic NTFS `$MFT` parser unit tests (`test/mfttest.cpp`) integrated with `build.ps1 -Test` and GitHub Actions (`windows-latest`).
