# Differences between Windows Disk Space analyzers

**English** | [简体中文](COMPARISON_CN.md)

The right disk-space tool depends on how you like to browse files, what license you need, and which storage types you scan. Below is a practical comparison of **NeoSniffer**, **SpaceSniffer 2.x**, **WizTree**, and **WinDirStat 2.x** based on their official documentation.

No benchmark charts or ratings are included — real scan times depend heavily on drive hardware, filesystem state, and whether administrator access is used.

## At a Glance

| | NeoSniffer | SpaceSniffer 2.x | WizTree | WinDirStat 2.x |
|---|---|---|---|---|
| **License** | MIT (open source, free for personal & commercial use) | Freeware / donationware (closed source) | Free for personal use; paid license required for commercial use (closed source) | GPL-3.0+ (open source, free for personal & commercial use) |
| **Interface** | Single-canvas nested treemap | Single-canvas nested treemap | Folder tree, file list, and treemap | Directory list, extension list, treemap, sunburst, and flame graph |
| **Scanning** | Direct NTFS `$MFT` (admin) + parallel folder scan fallback | Standard Windows filesystem scanning | Direct NTFS `$MFT` + non-NTFS traversal | Accelerated NTFS scanning (admin) + multi-source scanning |
| **Windows experience** | Portable (< 1 MB), Modern Dark/Light themes, high DPI, native x64 & ARM64 | Portable, customizable light palette, high-DPI support in 2.x | Installer & portable, Dark Mode, runs on ARM64 via Prism | Installer, portable & Store, Dark Mode, high DPI, native x64/x86/ARM64 |
| **Notable extras** | SpaceSniffer filter/`.sns` interop, optional read-only MCP server | Live filesystem add/modify updates, ADS support, Windows 7+ | MTP mobile devices, official macOS & Linux ports | Content-hash duplicates, cloud storage (S3/Azure/WebDAV), WSL2/MTP, file recovery |

## Pick by What You Need

### NeoSniffer
Best if you want a tiny, portable, MIT-licensed tool built around SpaceSniffer's single-canvas treemap and filter syntax, with modern dark/light themes, Modern minimalist UI / UX aesthetics, smooth Direct2D zooming (and GDI fallback), native Windows ARM64, fast NTFS `$MFT` scanning, or an optional read-only MCP server for AI tools.

### SpaceSniffer
Best if you prefer Umberto Uderzo's original application, rely on continuous real-time updates for newly created and modified files while the window stays open, or need proven support on older Windows 7 machines. Official site: [uderzo.it](https://www.uderzo.it/main_products/space_sniffer/).

### WizTree
Best if you prefer a classic folder tree and largest-files list alongside a treemap, scan MTP mobile devices, or want official sibling versions for macOS and Linux — and personal-use freeware or paid commercial licensing fits your setup. Official site: [diskanalyzer.com](https://diskanalyzer.com/).

### WinDirStat 2.x
Best if you want a full-featured GPLv3 open-source suite with content-hash duplicate finding, sunburst or flame graph views, cloud storage scanning (S3, Azure Blob, WebDAV), WSL2/MTP support, deleted-file recovery, or Microsoft Store distribution. Official site: [windirstat.net](https://windirstat.net/).

## Current Limitations of NeoSniffer

- **Unsigned binaries:** Releases are not yet code-signed, so Windows SmartScreen may show an unknown-publisher warning. Check the SHA-256 digest on GitHub Releases or build from source.
- **Focused feature set:** Intentionally omits content-hash duplicate scanning, cloud/MTP/WSL2 sources, and extra chart types.
- **Live updates & legacy `.sns`:** Live views automatically track confirmed deletions (press `F5` for new or modified files). Legacy `.sns` files lack explicit parent IDs, so identical-size adjacent folders can nest ambiguously; use native `.ssx` snapshots for exact round-trips.
