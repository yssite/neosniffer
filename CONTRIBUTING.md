# Contributing to NeoSniffer

Thank you for considering contributing to NeoSniffer!

## Repository Layout

```
NeoSniffer/
├── src/                        # Application, core scanner/features, UI, i18n, and MCP server
│   ├── main.cpp                # Win32 window shell, tabs, toolbar, menus, CLI, shell integration, About/Log/Help
│   ├── core.h                  # Shared node tree, scanner, filter, export, snapshot, config types
│   ├── core_scan.cpp           # Parallel FindFirstFileExW + direct NTFS $MFT reader
│   ├── core_tree.cpp           # Allocation accounting and pruning
│   ├── core_filter.cpp         # Filter DSL and projection
│   ├── core_config.cpp         # Portable XML and defaults
│   ├── core_export.cpp         # Export templates
│   ├── core_output.cpp         # Atomic UTF-8 output
│   ├── core_snapshot.cpp       # Snapshot formats (.ssx/.sns/.du)
│   ├── ui_view.cpp             # Per-tab state and projection changes
│   ├── ui_drives.cpp           # Drive discovery
│   ├── ui_treemap_layout.cpp   # Layout and hit testing
│   ├── ui_treemap.h/.cpp       # Treemap layout, Direct2D/DirectWrite + GDI fallback, zoom animation, tooltips
│   ├── ui_live.h/.cpp          # Live directory notification and verification worker for GUI scans
│   ├── ui_config.h/.cpp        # Custom Settings dialog (pure GDI + msimg32, zero GDI+) and shell integration interface
│   ├── ui_help.h/.cpp          # Tabbed Help & MCP setup guide dialog (pure GDI)
│   ├── i18n.h/.cpp             # Simplified Chinese / English localization table
│   └── mcp_main.cpp            # NeoSniffer.Mcp.exe standalone read-only stdio JSON-RPC 2.0 server
├── test/                       # Automated verification
│   ├── mfttest.cpp             # Core unit & regression tests (NTFS MFT, accounting, filters, exports, snapshots, config)
│   ├── ui_smoke.ps1            # Isolated GUI visual smoke & -Lifecycle dogfooding script
│   └── mcp_smoke.ps1           # Isolated MCP protocol & read-only boundary smoke script
├── docs/                       # Current engineering & protocol docs (see docs/archive/ for historical records)
│   ├── ARCHITECTURE.md         # Current architecture & module responsibilities
│   ├── COMPARISON.md           # Honest comparison with SpaceSniffer, WizTree, and WinDirStat (EN / CN)
│   ├── DESIGN.md               # UX principles, view states & space accounting semantics
│   ├── FORMATS.md              # Filter/Export DSLs, snapshots, Config XML & CLI specification
│   ├── MCP.md                  # MCP server protocol & tool reference
│   ├── TESTING.md              # Build matrix, automated suites & manual verification boundaries
│   └── archive/                # Historical reverse-engineering notes, early route decisions & 1.0 review
├── AGENTS.md                   # Engineering constraints, UX principles & verification guidelines
├── app.rc                      # Win32 version info & icon resource
├── build.ps1                   # Build & test script (-Target x64|arm64, -Test)
└── .github/workflows/build.yml # Windows x64 CI workflow
```

## Building and Testing

See [docs/TESTING.md](docs/TESTING.md) for toolchain setup, x64/ARM64 builds, unit tests (`build.ps1 -Test`), GUI smoke/lifecycle dogfooding (`test/ui_smoke.ps1`), and MCP protocol verification (`test/mcp_smoke.ps1`).

Quick verification for most changes:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test
```

## Code Style & Engineering Constraints

See [AGENTS.md](AGENTS.md) for full product and engineering principles. Key code-level requirements:

- **Language & Compiler:** C++20 with `clang++` (`-std=c++20 -O2 -municode -static -Wall -Wextra`).
- **Zero External Runtime Dependencies:** Use Windows system DLLs only (including Direct2D and DirectWrite for hardware treemap rendering, while preserving the GDI fallback).
- **Executable Budget:** Keep `NeoSniffer.exe` portable and under 1 MB.
- **Unicode & Encoding:** Keep source files UTF-8 and use `wchar_t` / `L"..."` Win32 Unicode APIs (`*W`).
- **Resource Safety:** Pair all Win32/GDI/COM handles (`HDC`, `HBITMAP`, `HFONT`, `HPEN`, `HBRUSH`, `HANDLE`, `HKEY`, Direct2D/DirectWrite interfaces) with RAII wrappers or guaranteed cleanup paths.
- **Safety & Simplicity:** Avoid `goto` and `std::regex`; bound all recursion depths and untrusted buffer sizes.
- **Localization:** Register every user-facing string in `src/i18n.cpp` with both Simplified Chinese (`zh`) and English (`en`) entries.
- **DPI & Themes:** Scale all pixel metrics via DPI helpers and verify both Dark and Light themes (and both Direct2D and GDI backends for affected UI).

## Pull Request Checklist

- [ ] Builds cleanly with `powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test` with zero new warnings.
- [ ] All relevant unit tests and smoke scripts (`test/ui_smoke.ps1`, `test/mcp_smoke.ps1`) pass.
- [ ] Tested in both Dark and Light themes, both English and Simplified Chinese, and both Direct2D and GDI when UI changes apply.
- [ ] No private paths, credentials, or temporary local artifacts introduced.
- [ ] Relevant documentation (`README.md`, `README_CN.md`, `CHANGELOG.md`, `docs/`) updated when behavior changes.
