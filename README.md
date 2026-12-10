# NeoSniffer

**English** · [简体中文](README_CN.md)
<!-- Add the website link here once the public URL is confirmed. -->

A native Windows disk space analyzer inspired by SpaceSniffer. See what’s taking up space in a zoomable treemap. The portable app is a single executable under 1 MB. It’s open source under the [MIT License](LICENSE).

**[Download the latest release for Windows (x64 / ARM64)](https://github.com/yssite/neosniffer/releases/latest)**

![NeoSniffer treemap in light and dark themes](docs/screenshot.webp)

*Light and dark themes, shown with a demo snapshot.*

## Features

- Zoom into folders in a Direct2D treemap, with GDI fallback. The interface scales per monitor. Open several scans in tabs and use the Windows context menu from the treemap or path bar.
- Read NTFS `$MFT` directly when elevated. Parallel directory scanning works with standard permissions and on other file systems.
- Filter by name, size, age, or tag. Export CSV, TXT, or JSON reports with sorting, hierarchy, modification time, and depth options.
- Save compressed `.ssx`, legacy-compatible `.ssx`, or plain-text `.du` snapshots. Open either `.ssx` format, `.du`, or legacy `.sns` files.

## Getting started

1. Extract the ZIP for your PC and run `NeoSniffer.exe`. Choose **x64** for most Intel and AMD PCs or **ARM64** for Windows on Arm.
2. Select a drive, press `Ctrl+O` to browse for a folder, or drop a folder or snapshot onto the window.
3. Double-click a folder to zoom in. Press `Alt+←` or `Backspace` to go back, `Ctrl+F` to filter, or `F5` to rescan and pick up new files. Confirmed deletions update the live treemap.

Try `*.iso;>1gb` to find ISO files using more than 1 GiB of disk space. In PowerShell, use `nogui` and pipe to `Out-Host` to display logs and wait for completion.

```powershell
.\NeoSniffer.exe nogui scan D:\ filter ">100mb" export Summary report.txt | Out-Host
.\NeoSniffer.exe help | Out-Host
```

Press `F1` for keyboard shortcuts, export and snapshot formats, and command-line examples. Use **Settings → General** to import or export the portable configuration or restore its defaults.

Supports Windows 10 and 11. Windows 7 SP1 x64 requires the UCRT ([KB2999226](https://support.microsoft.com/en-us/servicing/os/windows/2020/04/update-for-universal-c-runtime-in-windows) or a later update that includes it). On Windows 7, testing has covered basic startup only. See [Windows compatibility testing](docs/TESTING.md#legacy-windows-vm-checklist).

Ordinary scans run without admin rights. Elevate for direct NTFS scanning. Builds are unsigned, so SmartScreen may prompt. The ZIP checksums are on [GitHub Releases](https://github.com/yssite/neosniffer/releases/latest).

## MCP

Each ZIP includes `NeoSniffer.Mcp.exe`, an optional local MCP server. Its tools can inspect disk usage, find large files, and return reports through standard input and output. The tools have no write or delete operations.

Open **Help → MCP for AI** to copy a configuration with the local executable path already filled in, or adapt this example for a JSON-based client.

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

[MCP setup, tools and limits](docs/MCP.md)

## Build from source

Install [llvm-mingw 20.x](https://github.com/mstorsjo/llvm-mingw/releases), add its `bin` directory to `PATH`, and run the build from the repository root.

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64
```

The GUI and MCP executables go to `out\` for x64 and `out\arm64\` for ARM64. See [Building and testing](docs/TESTING.md) for test and packaging commands.

## Documentation

[Formats and CLI](docs/FORMATS.md) · [Architecture](docs/ARCHITECTURE.md) · [Design](docs/DESIGN.md) · [Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)

The GUI has no telemetry and checks for updates only when requested from Settings → About.

NeoSniffer is an independent implementation of the treemap workflow popularized by Umberto Uderzo’s SpaceSniffer, with support for reading its snapshots and configuration.

AI coding tools assist development. The maintainer reviews and tests the changes.
