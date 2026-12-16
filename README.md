# NeoSniffer - Neo Disk-Space Analyzer

**English**  ·  [简体中文](README_CN.md)  ·  [Website](https://neosniffer.pages.dev)

A lightweight, open-source disk space analyzer for Windows, inspired by SpaceSniffer.

Written in C++20 using the native Win32 API. Under 1 MB, with a modern, responsive and intuitive interface.

**[Download the latest release (x64 / ARM64)](https://github.com/yssite/neosniffer/releases/latest)**

![NeoSniffer treemap in light and dark themes](docs/screenshot.webp)

---

## Features

| Feature | Description |
| :--- | :--- |
| **Small footprint** | A single executable under 1 MB, using less than 200 MB of memory when scanning one million files. Native Win32 throughout, with no third-party dependencies. |
| **Treemap rendering** | Smooth, efficient animations with non-linear easing. Direct2D for rendering and DirectWrite for text layout, with automatic fallback to double-buffered GDI when hardware rendering is unavailable. |
| **Scan engine** | Reads the NTFS Master File Table (`$MFT`) directly when running with administrator privileges, completing scans in seconds. Falls back to multithreaded directory enumeration when elevation is unavailable or the target does not support MFT scanning (e.g. exFAT or network shares). |
| **Folder types** | A corner shows which file type uses the most allocated space in a folder, including its subfolders. Hover over the folder for the top types. Hover over the status bar legend to highlight a type, click to pin, or press `Esc` to clear. `Ctrl+click` adds a filter condition for review. Press `Enter` to apply it. |
| **Disk usage accounting** | Treemap areas reflect allocated disk space, with logical file sizes shown separately. Hard-linked files are counted only once when file IDs are available. NTFS alternate data streams can optionally be included. Full-volume views also show free space and unknown space separately. |
| **Modern interface** | A flat, high-density interface inspired by Windows Phone. Browse multiple scans and snapshots in tabs. Supports Per-Monitor V2 DPI scaling, with light and dark themes that can follow the system setting. |
| **Filtering and reports** | Combine filename wildcards, file sizes, timestamps, attributes and color tags in filter expressions. Compatible with SpaceSniffer's filter syntax. |
| **Exports and snapshots** | Export to CSV, TXT or JSON, with options for sorting, tree structure, modification timestamps and directory depth. Full scan results are saved as compressed `.ssx` snapshots by default, with options for backward-compatible `.ssx` files or plain-text `.du` files. Legacy SpaceSniffer `.sns` snapshots can also be opened. [Formats and import limitations](docs/FORMATS.md#3-snapshot-formats-savesnapshot--loadsnapshot) |
| **Windows shell integration** | Access native Windows context menus from treemap blocks or the path bar. Optionally register NeoSniffer in File Explorer to scan drives and folders directly from their context menus. The treemap and disk usage statistics update immediately after files or folders are deleted. |
| **CLI / MCP support** | Command-line and MCP interfaces for automation, scripting and AI-assisted workflows. |
| **Privacy** | No ads, donation banners, telemetry or background services. Connects to GitHub only when you manually check for updates under Settings → About. |

## Getting started

Choose **x64** for most PCs, or **ARM64** for Windows on Arm devices such as those powered by Snapdragon X Elite.

1. Extract the ZIP and run `NeoSniffer.exe`.
2. Select a drive, browse for a folder (`Ctrl+O`), or drag and drop a folder or snapshot onto the window.
3. Click **Filter** or press `Ctrl+F`. Try `*.iso;>1gb` to find ISO files taking up more than 1 GiB of disk space.
4. In PowerShell, use `nogui` for terminal-only scans and pipe to `Out-Host` to display logs and wait for completion.

```powershell
.\NeoSniffer.exe nogui scan D:\ filter ">100mb" export Summary report.txt | Out-Host
.\NeoSniffer.exe help | Out-Host
```

On Start, press `F5` to refresh drive capacity. In a live scan, `F5` rescans with the last applied filter and returns to the closest surviving folder. Files with zero allocated bytes remain in counts and reports but occupy no treemap area. Use the tab strip’s `…` button to reach hidden tabs.

Press `F1` to open the built-in help for detailed usage instructions.

Use **Settings → General → Shortcuts** to create a Start menu or desktop shortcut for this copy. The shortcut takes effect immediately. If an item with the same name exists, move or rename it before creating a new shortcut.

## MCP integration for AI agents

The release package includes `NeoSniffer.Mcp.exe`, an optional MCP server that runs independently of the GUI. Clients communicate with it over local stdio using JSON-RPC 2.0, with 11 read-only tools for inspecting directory trees, finding large files and retrieving reports.

Open **Help → MCP for AI** in the main application to copy a ready-to-use setup prompt for your AI agent. For clients that use JSON configuration, see the example below.

```json
{
  "mcpServers": {
    "neosniffer": {
      "command": "C:\\Tools\\NeoSniffer\\NeoSniffer.Mcp.exe",
      "args": []
    }
  }
}
```

Documentation: [MCP setup, tools and limitations](docs/MCP.md)

---

## Compatibility

Windows 10 and 11 are fully supported. Windows 7 SP1 x64 requires the Universal C Runtime ([KB2999226](https://support.microsoft.com/en-us/servicing/os/windows/2020/04/update-for-universal-c-runtime-in-windows) or a later update that includes it). Windows 7 testing has been limited to basic startup with v1.2.4. See [Windows compatibility testing](docs/TESTING.md#legacy-windows-vm-checklist).

Release executables are unsigned and may trigger a SmartScreen warning. ZIP checksums are available on the [release page](https://github.com/yssite/neosniffer/releases/latest).

---

## Building from source

Install [llvm-mingw 20.x](https://github.com/mstorsjo/llvm-mingw/releases), add its `bin` directory to `PATH`, and run the following commands from the repository root.

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64
```

The GUI and MCP executables are built to `out\` for x64 and `out\arm64\` for ARM64. See [Building and testing](docs/TESTING.md) for testing and packaging commands.

---

## Documentation

[Formats and CLI](docs/FORMATS.md) · [Architecture](docs/ARCHITECTURE.md) · [Product and interaction design](docs/DESIGN.md) · [Comparison with other disk space analyzers (Chinese)](docs/COMPARISON_CN.md) · [Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security policy](SECURITY.md)

---

NeoSniffer is an independent, open-source implementation with support for reading snapshots and configuration files from Umberto Uderzo's SpaceSniffer. Released under the [MIT License](LICENSE).

Development is assisted by Codex and Antigravity. Changes are reviewed by the maintainer and refined through ongoing use and feedback.
