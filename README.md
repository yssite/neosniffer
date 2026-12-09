# NeoSniffer

**English** | [中文](README_CN.md)

A lightweight native Win32 disk-space analyzer with a V-Sync Direct2D treemap,
Per-Monitor V2 DPI, Windows system/dark/light themes, direct NTFS `$MFT` scanning,
and a standalone read-only MCP server.

[Download NeoSniffer for Windows](https://github.com/yssite/neosniffer/releases/latest)

![NeoSniffer treemap in light and dark themes](docs/screenshot.webp)

*Light and dark themes shown with demo data.*

## Features

| Feature | Details |
|---|---|
| Portable & lightweight | Single standalone GUI executable (**under 1 MB**), statically linked with no installer, no runtime, and no third-party DLLs — uses Windows system DLLs only |
| High DPI | Per-Monitor V2 DPI scaling across the main window, views, Settings, Log, and Help windows |
| System / Dark / Light theme | Follows Windows theme by default; native Windows 11 window corners with a unified sharp `0 px` interior across toolbar, tabs, popups, tooltips, Settings, and Help |
| Dual scan engine | Direct NTFS `$MFT` reading when elevated, with automatic fallback to parallel directory enumeration |
| Nested treemap | Hardware-accelerated Direct2D + DirectWrite with V-Sync by default on supported devices, plus automatic or manual GDI fallback |
| Filter DSL | Semicolon-separated AND filters with `\|` negation, e.g. `*.iso;>1gb;>2weeks;:red` |
| Export templates | Built-in templates (`Summary`, `Simple file list`, `File report`, `First level`, `CSV`) using `{script}`, `if`, and `leftpad`/`rightpad` |
| Snapshots | `.ssx` (native read/write), `.du` (text read/write), `.sns` (SpaceSniffer-compatible read) |
| Check for updates | Settings → About checks the latest stable GitHub release and opens it when a newer portable ZIP is available for the running build's architecture |
| Windows context menu | Right-click a directory segment in the live scan path bar to open the system menu for that folder |
| Diagnostic log | The Log button flags new warnings and errors, with details on scan fallback and incomplete directories |
| Bilingual UI | Simplified Chinese and English, following the Windows UI language by default |
| Explorer integration | Optional per-user (`HKCU`) “Analyze with NeoSniffer” context menu for folders, directory backgrounds, and drives |
| MCP server | Standalone `NeoSniffer.Mcp.exe` speaking JSON-RPC 2.0 over stdio with 11 read-only analysis tools |

## Requirements

- Windows 10 / 11 (x64 or ARM64)
- To build from source: [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) 20.x (`clang++` + `windres`/`llvm-rc`)

## Build

```powershell
# x64
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64

# Windows on ARM (cross-compile on x64)
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64

# Build, run unit tests, and create portable release zip
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test -Package
```

Output: `out\NeoSniffer.exe`, `out\NeoSniffer.Mcp.exe`. For full build and test details, see [docs/TESTING.md](docs/TESTING.md).

## Usage

- Double-click `NeoSniffer.exe` and pick a drive, click **Browse Folder...** (`Ctrl+O`), or drop a folder or `.ssx` / `.sns` / `.du` snapshot onto the window. Run without administrator access if you need to scan mapped network drives.
- Double-click a folder tile or press `Enter` on a selected folder to drill in. Use `Backspace`, `Alt+Left`, or the mouse Back button to go back. Press `Ctrl+L` to open the filter bar.
- Double-click a file tile in live scan results to open it with its Windows association. Executables, scripts, and shortcuts ask for confirmation.
- Confirmed deletions update live scan results and active filters. Press `F5` to include new files or refresh after a missed change.
- **Settings → About → Open file** opens the configuration with the Windows default app for XML. Restart NeoSniffer to load edits.
- To switch between Direct2D and GDI, open **Settings → Treemap → Advanced → Renderer (after restart)** (`Ctrl+,`). The change takes effect the next time NeoSniffer starts.

Command line:

```powershell
NeoSniffer.exe scan D:\
NeoSniffer.exe scan D:\ scan E:\
NeoSniffer.exe load snapshot.ssx filter "*.iso;>1gb"
NeoSniffer.exe scan D:\ export "Summary" "report.txt" autoclose
```

## MCP Server

`NeoSniffer.Mcp.exe` speaks JSON-RPC 2.0 over local stdio and never modifies or deletes files.
Available tools (11): `scan`, `list_children`, `largest_files`, `largest_folders`,
`search`, `tree`, `file_types`, `duplicates`, `cleanup_candidates`, `volume_info`, `export_report`.

- `export_report` returns bounded report text and a `truncated` flag over stdio (file exports are handled by the desktop app or CLI).
- `duplicates` and `cleanup_candidates` are heuristic candidates for manual review only.
- Scanned totals cover discovered files; volume total, used, and free bytes are reported separately.

```json
{
  "mcpServers": {
    "neosniffer": {
      "command": "<path-to-neosniffer>\\NeoSniffer.Mcp.exe",
      "args": []
    }
  }
}
```

- Tip: Click **Help → MCP for AI** inside NeoSniffer to copy a ready-to-paste AI Agent setup prompt or pre-filled JSON config with your local `NeoSniffer.Mcp.exe` path.

See [docs/MCP.md](docs/MCP.md) for full tool schemas, limits, and caching behavior.

## Known Limitations

- Declining UAC when launching elevated continues in standard-user mode using directory enumeration.
- Tests use synthetic MFT records and an isolated NTFS directory for hard links, resident data, sparse files, and named streams. Raw-volume tests need elevated access. Native 4Kn, unusual UNC paths, and mixed-DPI transitions still require real-hardware checks.
- Legacy `.sns` snapshots do not store explicit parent IDs; folder nesting is inferred by aggregate size and can be ambiguous when adjacent folders share the same size.

## Documentation

- [Architecture](docs/ARCHITECTURE.md) · [Product & UX Design](docs/DESIGN.md) · [Formats & CLI](docs/FORMATS.md) · [MCP Protocol](docs/MCP.md) · [Building & Testing](docs/TESTING.md)
- [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) · [Changelog](CHANGELOG.md)

## Disclaimer

NeoSniffer is an **unofficial, independent reimplementation**. It contains no code from the
original SpaceSniffer by Umberto Uderzo and is not affiliated with or endorsed by its author.
It reads SpaceSniffer snapshot and configuration formats for interoperability only.

## License

MIT — see [LICENSE](LICENSE).
