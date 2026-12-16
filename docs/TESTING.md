# Building and Testing NeoSniffer

This document covers the local build matrix, automated verification suites, GUI dogfooding workflow, CI coverage, and manual verification boundaries.

## Toolchain Requirements

- **OS:** Windows 10 or Windows 11 (x64 or ARM64).
- **Compiler:** [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) 20.x (`ucrt-x86_64` on x64 hosts) with `bin/` on `PATH`.
- **Resource compiler:** `x86_64-w64-mingw32-windres` / `aarch64-w64-mingw32-windres` (falls back to `llvm-windres`, `windres`, or `clang -E` + `llvm-rc`).

## Build Commands

All builds are driven by [build.ps1](../build.ps1) with `-std=c++20 -municode -static -ffunction-sections -fdata-sections -fmerge-all-constants -fno-rtti -fno-exceptions -flto=thin -Wl,--gc-sections -Wl,--icf=all -Wl,--strip-all` (`-O2` for hot scanner/core/treemap units, `-Oz` for Settings and Help, `-Os` for the remaining units, pass `-Symbols` to keep debug symbols and disable LTO stripping):

```powershell
# Build x64 GUI and MCP server
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64

# Build x64 + compile and run unit tests -> out\mfttest.exe
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test

# Build x64 + create portable release archive -> out\NeoSniffer-<ver>-win-x64.zip
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Package

# Cross-compile ARM64 binaries -> out\arm64\
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64
```

When `-Target arm64 -Test` is run on an x64 host, `out\arm64\mfttest.exe` is compiled and linked, while execution is skipped with a message because the host is x64.

## Automated Verification Suites

### 1. Core Unit & Regression Tests (`test/mfttest.cpp`)

Run via `powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test`. Compiles the shared core, snapshot modules, treemap layout and `test/mfttest.cpp` with `-DSS_TEST_HOOKS` and executes `out\mfttest.exe` without requiring administrator privileges.

Coverage:
- **Folder types** cover parent winners absent from child winners, ties, sparse files, virtual space, hard links across types, filtered removals, new rules, cancellation, DPI thresholds and the portable option.
- **Treemap accounting:** A sparse file with a large logical size and no allocation gets no area. Hit testing selects the allocated neighbor. An all-zero tree produces no tiles.
- **Synthetic NTFS `$MFT` parsing:** regular file (`$STANDARD_INFORMATION`, `$FILE_NAME`, non-resident `$DATA`), directory, metadata (`$MFT`) and free record skipping, compressed file size handling, run-list decoding (including negative LCN deltas), cluster alignment, resident data, hard-link names versus DOS aliases, and separate named data streams.
- **Tree accounting & filters:** volume totals excluding virtual `Free Space`, bare size/age expressions (`>1gb`, `>2weeks`), inherited parent tags (`:red`), compact and comma-separated negative attributes (`:attr:a+h-s`, `:attr:a,h,-s`), filtered node source-index mapping, and unmatched filters producing an empty projected root.
- **Shared storage and live views:** page boundaries, append isolation, retained reader generations, direct and inherited tag changes, wildcard suffixes, cancellation and independent allocation transfer across three hard-link names. Refiltering must exclude descendants of pruned directories.
- **Export templates:** conditional evaluation in built-in `Simple file list`, `File report`, and `First level` templates.
- **Snapshot round-trip and malformed input:** Uncompressed `SSX1`, multi-block compressed `SSZ1`, and `.du` round-trips. Fixed legacy `.sns`, `SSX1`, and `.du` wire fixtures, and rejection of truncated records and blocks.
- **Atomic configuration save:** atomic replacement, locked-file failure reporting without corrupting the previous file, and rejection of incomplete XML.
- **Live NTFS accounting:** Creates a file with two hard-link paths in different directories, a resident file, and resident and non-resident named streams. Verifies allocation totals, filter projection, removal accounting, and scanning the alias directory by itself. Runs the same fixture through raw MFT mode when permissions allow.
- **Filesystem allocation & cancellation:** creates an isolated temporary sparse file (skipped if the host temp filesystem does not support sparse files), verifies `ScanFast` records actual allocated bytes via `GetCompressedFileSizeW`, and verifies a pre-cancelled `ScanProgress` produces an empty tree.

### 2. GUI Smoke, Visual Regression & Lifecycle Dogfooding (`test/ui_smoke.ps1`)

Copies `out\NeoSniffer.exe` into an isolated `%TEMP%\neosniffer-ui-smoke` sandbox with a synthetic sample folder so it never touches user files or the repository's local `NeoSnifferConfig.xml`.

```powershell
# Visual & interactive smoke (writes numbered PNG screenshots to %TEMP%\neosniffer-ui-smoke\shots)
powershell -ExecutionPolicy Bypass -File test\ui_smoke.ps1

# Include lifecycle, cancellation, background tab close, and 60-cycle Direct2D/GDI resource sampling
powershell -ExecutionPolicy Bypass -File test\ui_smoke.ps1 -Lifecycle

# Isolated Windows Shell deletion cases
powershell -ExecutionPolicy Bypass -File test\ui_smoke.ps1 -LiveDeleteOnly
```

Coverage:
- **Baseline mode:** Captures the Start page in both themes, toolbar tooltip, Settings pages including About, all Help tabs, the loading panel, narrow toolbar and More menu, and treemap screens for Direct2D and GDI. Exercises mouse selection and Escape in the file-type editor, drill-down, filter input, the empty filter state, theme changes from General settings, and layout with `proportions = +30`.
- **`-FileOpen` mode:** Double-clicks a synthetic script in a live scan. Choosing No leaves the file unrun, and choosing Yes creates a marker in the test folder.
- **`-LiveDeleteOnly` mode:** Cancels a Windows Shell operation after one of two files is deleted, tries to delete a file with a sharing lock, and invokes the Delete verb from an isolated Explorer folder. It also compares the result of deleting a case-renamed file with a full rescan. The screenshots record the live filtered and scanned totals. The model tests assert surviving IDs, tags, counts, and exact allocated bytes after pruning. Add `-LiveDirect2D` to request the Direct2D backend.
- **`-Lifecycle` mode:** Opens 3 views simultaneously (Unicode deep directory, sample folder, and a generated 180,000-file `.du` snapshot), verifies UI responsiveness (`SendMessageTimeout` <= 500 ms), middle-clicks a background tab without switching the active view, tests rapid `Refresh` → `Stop` × 2 cancellation (ensuring cancelled scan does not publish results) → `Retry` → close while scanning, and runs 60 drill-in/back navigation cycles under both Direct2D and forced GDI while sampling Private MiB, OS handles, GDI handles, and USER handles to `resources.csv`.

### 3. MCP Protocol Smoke (`test/mcp_smoke.ps1`)

Runs an isolated copy of `out\NeoSniffer.Mcp.exe` against a temporary Unicode folder (`U+1F4C1` directory name) and cleans up afterward:

```powershell
powershell -ExecutionPolicy Bypass -File test\mcp_smoke.ps1
```

Coverage:
- `initialize` handshake preserving surrogate-pair Unicode request IDs and `notifications/initialized`.
- `tools/list` returning 11 tools on a single JSON-RPC line.
- Error recovery: malformed JSON (`-32700`), oversized >4 MiB line (`Request too large`), and unknown method (`-32601`) without breaking subsequent requests.
- `scan` on a Unicode path, cache hit on `tree` after filesystem mutation, global top match selection across 32 files, scan diagnostics, cache refresh on explicit `scan`, and read-only enforcement on `export_report` rejecting the `output` parameter without creating files.

## Continuous Integration

[.github/workflows/build.yml](../.github/workflows/build.yml) runs on `windows-latest` for every push and pull request to `master` (and manual `workflow_dispatch`):
1. Downloads `llvm-mingw` 20.1.2 (`20250402`, `ucrt-x86_64`) and checks its pinned SHA-256 before extraction. The workflow pins GitHub Actions to commit SHAs.
2. Verifies `clang++` and `x86_64-w64-mingw32-windres`.
3. Runs `powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test`.
4. Uploads the GUI and MCP server as workflow artifacts.

Note: CI currently runs x64 build + `mfttest.exe`. ARM64 cross-compilation, `test/ui_smoke.ps1`, and `test/mcp_smoke.ps1` should be executed locally before releases or relevant UI/MCP changes.

## Executable Size & Performance Checks

- **Executable budget:** Keep `out\NeoSniffer.exe` portable and under **1 MB** (`build.ps1` prints exact byte counts for every built binary).
- **Resource stability:** Inspect `resources.csv` from `test/ui_smoke.ps1 -Lifecycle` across the 15/30/45/60 cycle checkpoints to catch GDI/USER handle leaks or unbounded memory growth in either Direct2D or GDI mode.
- **UI responsiveness:** Verify non-blocking scan stop, tab close, and large-snapshot loading keep message dispatch responsive (< 500 ms probe in `-Lifecycle`). When testing snapshot saves, switch tabs during a large write, then reopen the completed file and confirm it contains the unfiltered tree.
- **Safe test data:** Always test scans, exports, and snapshots on isolated temporary fixtures — never run destructive operations against real user directories.

Run `.\test\cli_smoke.ps1 -IncludeGui` after building x64 to check redirected English help, UTF-8 logs, filtered export with Unicode filenames, queued snapshot export, zero-match replacement, and failure exit codes. The optional `-IncludeGui` switch exercises the hidden GUI autoclose path with both a prior report and a locked destination. Run `.\NeoSniffer.exe help | Out-Host` in PowerShell or `NeoSniffer.exe help | more` in Command Prompt, and confirm the next prompt appears below the completed help text.

## Manual Verification Matrix (Not Covered by Automated Tests)

Explicitly report when changes affect these areas and real-hardware checks could not be run:
- **Real NTFS volumes (elevated `$MFT`):** Large production volumes, fragmented `$MFT` with `$ATTRIBUTE_LIST`, WOF-compressed OS files, and native 4Kn sector drives (the automated raw-volume fixture requires volume read access).
- **Unusual paths:** Network UNC shares (`\\server\share\sub`), mounted volume folders, and paths exceeding `MAX_PATH`.
- **Multi-monitor mixed DPI:** Dragging the main window, Settings, Log, and Help windows between 100% / 150% / 200% displays.
- **OS integration & elevation:** UAC accept/decline on `Always run as administrator` and `Restart as Admin`, live Windows theme change (`WM_SETTINGCHANGE`), and Explorer right-click shell integration across folders, folder backgrounds, and drives.
- **Explorer drag-and-drop:** From an ordinary File Explorer window, drag a test folder and a snapshot into the Start page while NeoSniffer runs as administrator. Verify that each opens the expected tab. Repeat with standard permissions.
- **Type legend** — Compare Type Colors with hints on and off, including small collapsed folders, explicit tags and long names. Check hover preview, click to pin, moving across types, Esc, overflow, per-tab scope, Ctrl+click with a draft, Enter and filter clearing. Compare GDI and Direct2D in both themes. Confirm the setting survives restart and no scan or layout is needed to change the highlight.
- **Drive list:** Connect and remove a USB drive with Start open. Check the type label and that selection on another drive survives the refresh. Verify the Network label on a mapped drive and compare visibility between standard and elevated sessions.
- **Portable configuration and shortcuts:** Import a copy in General, then check both Cancel and OK. Export a draft, reopen it, and confirm File Types and theme survive. Check `Alt+←`, `Alt+→`, `Alt+↑`, tab switching, and the filter's `Ctrl+F` and Clear with the treemap and text field focused.
- **Report dialog:** Export a filtered fixture as CSV, TXT and JSON. Check both hierarchy settings, depth `1` and `∞`, and modification times. Confirm successful exports open the chosen folder in Explorer and cancelling the dialog leaves it unopened. Check buttons and the depth slider with keyboard input in both themes.
- **Compressed snapshots:** Save the same fixture as compressed and legacy-compatible `.ssx`, compare file sizes, and reopen both. Verify that the legacy-compatible file opens in an older NeoSniffer build.
- **Local demo:** Keep generated sample files, launchers, and capture assets under the ignored `.demo/` directory. Scan a disposable live directory for native Explorer actions and use a fixed snapshot when you need a repeatable static layout.

### Windows on Arm and CrossOver

- **Windows on Arm VM:** The maintainer reported that the v1.4.0 ARM64 build ran successfully in a Windows on Arm VM on a Mac. The report did not identify the Windows build or break down the test cases. v1.5.0 requires its own native runtime check on Windows on Arm.
- **CrossOver/Wine on macOS (experimental):** The app launched and the high-DPI interface rendered. Icon glyphs were missing with the installed fonts, scans were slower, and some directories could not be scanned. The renderer was not confirmed.

### Legacy Windows VM Checklist

Windows 10 and 11 are the supported targets. Compatibility on older Windows is best effort. A Windows 7 SP1 x64 VM with KB2999226 confirmed that v1.2.4 launches and displays its main window. Scanning, renderer coverage, Explorer integration, MCP and online updates remain unverified on Windows 7. Windows 8.x is unverified.

1. Install [KB2999226](https://support.microsoft.com/en-us/servicing/os/windows/2020/04/update-for-universal-c-runtime-in-windows) or a later update that supplies UCRT on Windows 7 SP1 x64. Copy the standard x64 build to a writable directory and start with a fresh portable configuration.
2. With `AppsUseLightTheme` absent, verify System uses Light in both the main window and Settings. Select Dark explicitly and confirm it persists after restart. Switch back to System and check the preview and main window both return to Light.
3. In English and Simplified Chinese at 100% and 150% DPI, verify Settings is legible and does not overlap More on a narrow window. Open it by clicking the label and by pressing `F6` then `Enter`. Check the remaining toolbar buttons when the Segoe icon fonts are absent.
4. Scan a temporary NTFS folder as a standard user, exercise treemap navigation in Direct2D and forced GDI, and try one elevated MFT scan. Record the actual renderer and scan method. Record Explorer integration and MCP separately if exercised.
5. Run About → Check for updates while offline, then with network access. If HTTPS is unavailable, verify the failure message suggests checking GitHub Releases in a browser. Record any successful check and the VM’s update level.

If HTTPS fails on a legacy system, check [GitHub Releases](https://github.com/yssite/neosniffer/releases/latest) manually in a browser.
