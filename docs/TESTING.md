# Building and Testing NeoSniffer

This document covers the local build matrix, automated verification suites, GUI dogfooding workflow, CI coverage, and manual verification boundaries.

## Toolchain Requirements

- **OS:** Windows 10 or Windows 11 (x64 or ARM64).
- **Compiler:** [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) 20.x (`ucrt-x86_64` on x64 hosts) with `bin/` on `PATH`.
- **Resource compiler:** `x86_64-w64-mingw32-windres` / `aarch64-w64-mingw32-windres` (falls back to `llvm-windres`, `windres`, or `clang -E` + `llvm-rc`).

## Build Commands

All builds are driven by [build.ps1](../build.ps1) with `-std=c++20 -municode -static -ffunction-sections -fdata-sections -fmerge-all-constants -fno-rtti -fno-exceptions -flto=thin -Wl,--gc-sections -Wl,--icf=all -Wl,--strip-all` (`-O2` for hot scanner/core/treemap units, `-Os` for UI/config/i18n units; pass `-Symbols` to keep debug symbols and disable LTO stripping):

```powershell
# Build x64 GUI + MCP server -> out\NeoSniffer.exe, out\NeoSniffer.Mcp.exe
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64

# Build x64 + compile and run unit tests -> out\mfttest.exe
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test

# Build x64 + create portable release archive -> out\NeoSniffer-<ver>-win-x64.zip
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Package

# Cross-compile ARM64 binaries -> out\arm64\NeoSniffer.exe, out\arm64\NeoSniffer.Mcp.exe
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64
```

When `-Target arm64 -Test` is run on an x64 host, `out\arm64\mfttest.exe` is compiled and linked, while execution is skipped with a message because the host is x64.

## Automated Verification Suites

### 1. Core Unit & Regression Tests (`test/mfttest.cpp`)

Run via `powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test`. Compiles `src/core_scan.cpp`, `src/core_features.cpp`, and `test/mfttest.cpp` with `-DSS_TEST_HOOKS` and executes `out\mfttest.exe` without requiring administrator privileges.

Coverage:
- **Synthetic NTFS `$MFT` parsing:** regular file (`$STANDARD_INFORMATION`, `$FILE_NAME`, non-resident `$DATA`), directory, metadata (`$MFT`) and free record skipping, compressed file size handling, run-list decoding (including negative LCN deltas), cluster alignment, resident data, hard-link names versus DOS aliases, and separate named data streams.
- **Tree accounting & filters:** volume totals excluding virtual `Free Space`, bare size/age expressions (`>1gb`, `>2weeks`), inherited parent tags (`:red`), compact and comma-separated negative attributes (`:attr:a+h-s`, `:attr:a,h,-s`), filtered node source-index mapping, and unmatched filters producing an empty projected root.
- **Export templates:** conditional evaluation in built-in `Simple file list`, `File report`, and `First level` templates.
- **Snapshot round-trip & malformed-input rejection:** `.ssx` (`SSX1`) and `.du` round-trips, fixed wire fixtures for `.ssx`, `.sns` (slack/attributes/timestamps), and `.du` (UTF-8 BOM, Unicode names, tab separators, prefix-sharing siblings), plus rejection of truncated `.ssx`, `.sns`, and `.du` inputs.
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
- `scan` on a Unicode path, cache hit on `tree` after filesystem mutation, cache refresh on explicit `scan`, and read-only enforcement on `export_report` rejecting the `output` parameter without creating files.

## Continuous Integration

[.github/workflows/build.yml](../.github/workflows/build.yml) runs on `windows-latest` for every push and pull request to `master` (and manual `workflow_dispatch`):
1. Downloads `llvm-mingw` 20.1.2 (`20250402`, `ucrt-x86_64`) and checks its pinned SHA-256 before extraction. The workflow pins GitHub Actions to commit SHAs.
2. Verifies `clang++` and `x86_64-w64-mingw32-windres`.
3. Runs `powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test`.
4. Uploads `out/NeoSniffer.exe` and `out/NeoSniffer.Mcp.exe` as workflow artifacts.

Note: CI currently runs x64 build + `mfttest.exe`. ARM64 cross-compilation, `test/ui_smoke.ps1`, and `test/mcp_smoke.ps1` should be executed locally before releases or relevant UI/MCP changes.

## Executable Size & Performance Checks

- **Executable budget:** Keep `out\NeoSniffer.exe` portable and under **2 MB** (`build.ps1` prints exact byte counts for every built binary).
- **Resource stability:** Inspect `resources.csv` from `test/ui_smoke.ps1 -Lifecycle` across the 15/30/45/60 cycle checkpoints to catch GDI/USER handle leaks or unbounded memory growth in either Direct2D or GDI mode.
- **UI responsiveness:** Verify non-blocking scan stop, tab close, and large-snapshot loading keep message dispatch responsive (< 500 ms probe in `-Lifecycle`).
- **Safe test data:** Always test scans, exports, and snapshots on isolated temporary fixtures — never run destructive operations against real user directories.

## Manual Verification Matrix (Not Covered by Automated Tests)

Explicitly report when changes affect these areas and real-hardware checks could not be run:
- **Real NTFS volumes (elevated `$MFT`):** Large production volumes, fragmented `$MFT` with `$ATTRIBUTE_LIST`, WOF-compressed OS files, and native 4Kn sector drives (the automated raw-volume fixture requires volume read access).
- **Unusual paths:** Network UNC shares (`\\server\share\sub`), mounted volume folders, and paths exceeding `MAX_PATH`.
- **Multi-monitor mixed DPI:** Dragging the main window, Settings, Log, and Help windows between 100% / 150% / 200% displays.
- **OS integration & elevation:** UAC accept/decline on `Always run as administrator` and `Restart as Admin`, live Windows theme change (`WM_SETTINGCHANGE`), and Explorer right-click shell integration across folders, folder backgrounds, and drives.
- **Drive list:** Connect and remove a USB drive with Start open. Check the list updates and preserves the selection of any other drive. Compare mapped drive visibility between standard and elevated sessions.
