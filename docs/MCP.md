# NeoSniffer MCP Server Protocol (`NeoSniffer.Mcp.exe`)

`NeoSniffer.Mcp.exe` is a standalone, strictly read-only Model Context Protocol (MCP) server speaking JSON-RPC 2.0 over local `stdin`/`stdout`. It shares the core scanning and feature engine with the GUI (`src/core_scan.cpp`, `src/core_tree.cpp`, `src/core_filter.cpp`, `src/core_export.cpp`) without linking GUI libraries or opening network sockets.

## Transport, Framing, and Limits

- **Transport:** Newline-delimited UTF-8 JSON-RPC 2.0 messages over `stdin` (binary mode) and `stdout` (`\n`-terminated, flushed per message).
- **Protocol metadata:** `initialize` returns `protocolVersion: "2024-11-05"`, `capabilities: { "tools": {} }`, and `serverInfo` with the name `NeoSniffer` and the build's release version.
- **Notifications:** Requests without an `id` field (such as `notifications/initialized`) produce no response.
- **Unicode & IDs:** Preserves string, numeric, and `null` request IDs verbatim, including UTF-8 and `\uD800..\uDFFF` surrogate-pair escapes in IDs and paths.
- **Safety bounds:**
  - Maximum request line length: **4 MiB** (`4,194,304` bytes). Oversized lines are drained to `\n` and answered with `-32600` (`"Request too large"`) so subsequent lines remain framed.
  - JSON parser limits: maximum nesting depth **64**, maximum total array/object elements **65,536**.
- **JSON-RPC error codes:**
  - `-32700`: Parse error (malformed JSON or parser limit exceeded).
  - `-32600`: Invalid Request (non-object payload, missing `method`, unsupported `id` type, or line > 4 MiB).
  - `-32601`: Method not found.

## Configuration, Scan Mode, and Caching

- **Config loading:** At startup, loads `NeoSnifferConfig.xml` beside `NeoSniffer.Mcp.exe` (falling back to `SpaceSnifferConfig.xml`) for file classes, export templates, and the optional `scanADS` setting.
- **LRU cache:** Retains up to **2** recently used scan trees within an estimated **128 MiB** budget, keyed by case-insensitive normalized path (`/` → `\`, strips `\\?\` / `\\?\UNC\`, trims trailing `\` except drive roots).
  - `scan` always forces a fresh scan. A tree above the cache budget serves its current request and is released afterward. The budget covers retained trees between requests.
  - All other tree-backed tools reuse a cached tree for the same path when present, or scan on cache miss.
- **Scan backend rule:**
  - Whole drive roots (`X:\`) use `ScanOptions::Auto` (NTFS `$MFT` if volume is readable, otherwise parallel directory enumeration).
  - Subdirectory paths use `ScanOptions::Fast` (parallel directory enumeration).
  - `includePseudo = false`: virtual `Free Space` and `Unknown` nodes are not inserted into MCP trees; volume capacity, free space, and used space are reported separately in `scan` and `volume_info`.

## Read-Only Guarantees

- No tool deletes, renames, moves, or writes user files.
- The MCP client can request any path readable by the server process, and there is no per-directory authorization list. Use a trusted client and OS permissions or process isolation to limit readable data.
- `export_report` returns bounded report text over stdio and explicitly rejects the legacy `output` parameter with `isError: true`.
- `duplicates` and `cleanup_candidates` return heuristic candidates for manual review only.

## Tool Reference (11 Tools)

All numeric `limit` / `top` counts are clamped to `[0, 1000]` unless noted otherwise. Tool results are returned in MCP `content: [{ "type": "text", "text": "..." }]` format (with `"isError": true` on errors).

| Tool | Required Args | Optional Args (Default / Bounds) | Returns & Behavior |
|---|---|---|---|
| `scan` | `path` | — | Forces a fresh scan and caches it. Returns JSON with `root`, `scan_mode` (`mft` or `fast`), `incomplete_directories` (directory enumeration failures), `files`, `folders`, `total_size`, `total_disk_size`, `total_human`, `volume` (`fs`, `cluster`, `total`, `free`, `used`), and `top_children` (up to 10). |
| `list_children` | `path` | `limit` (`100`, `0..1000`) | Direct children of `path` sorted by `disk_size` descending. |
| `largest_files` | `path` | `limit` (`50`, `0..1000`) | Largest files under `path` sorted by `disk_size` descending. |
| `largest_folders` | `path` | `limit` (`50`, `0..1000`) | Largest non-root folders under `path` sorted by `disk_size` descending. |
| `search` | `path`, `filter` | `limit` (`100`, `0..1000`) | Evaluates [Filter DSL](FORMATS.md#1-filter-dsl-filterexpr) on files under `path` and returns the largest `limit` matches across the entire tree by `disk_size`. `count` and `total_disk_size` cover returned items only. |
| `tree` | `path` | `depth` (`2`, `0..64`), `max_nodes` (`500`, `0..10000`) | Plain-text indented tree sorted by `disk_size` descending. |
| `file_types` | `path` | `top` (`20`, `0..1000`) | Aggregates file count and `disk_size` by lowercase extension (`(none)` for extensionless files). |
| `duplicates` | `path` | `min_size_mb` (`1`), `limit` (`30`, `0..1000`) | Groups files with identical lowercase filename and logical `size >= min_size_mb * 1 MiB`, sorted by potential `wasted_bytes`. Known hard-link aliases count once. The estimate uses logical bytes. **Does not compare file contents** — verify manually. |
| `cleanup_candidates` | `path` | `limit` (`100`, `0..1000`) | Heuristic match (capped internally at 20,000 hits before sorting) for temp/backup extensions (`*.tmp`, `*.temp`, `~$*`, `*.bak`, `*.dmp`, `*.crdownload`, `*.part`), files inside `\windows\temp\` or `\appdata\local\temp\`, or >100 MiB `.iso`/`.msi`/`.exe`/`.zip` unmodified for >365 days. Every item carries `"risk": "unverified"`. |
| `volume_info` | — | `path` (`C:\`) | Queries filesystem, label, NTFS status, `cluster_bytes`, `total`, `free`, `mft_readable`, and predicted `scan_mode` (`"mft"` or `"fast"`). |
| `export_report` | `path` | `config` (`"Summary"`), `max_nodes` (`500`, `0..1000`) | Renders a built-in export template (`Summary`, `Simple file list`, `File report`, `First level`, `CSV`) capped at `max_nodes` and `256 KiB` characters; returns `{"report": "...", "truncated": bool}`. Rejects `output` argument. |

### Common Node Fields (`NodeJson`)

Returned by `top_children`, `list_children`, `largest_files`, `largest_folders`, and `search`:
`name`, `type` (`"file"` | `"folder"` | `"drive"`), `size` (logical bytes), `disk_size` (allocated bytes), `size_human`, `attributes`, `modified`, `children` (direct child count), `path`, and optional `tag` (if `1..4`).

## Client Configuration Example

Prefer project or workspace scope when your client supports it. A client can start a separate stdio process for each chat that loads the server. The process waits for requests and exits when the client closes its standard input.

### Codex

Add this entry to `.codex/config.toml` in the trusted project. If NeoSniffer is already registered in your user-level Codex configuration, disable or remove that entry when switching to project scope so unrelated chats stop starting it. Restart or reload Codex after changing the configuration.

```toml
[mcp_servers.neosniffer]
command = 'C:\Tools\NeoSniffer\NeoSniffer.Mcp.exe'
args = []
```

### Clients using MCP JSON

Replace `<path-to-neosniffer>` with the directory where you extracted or built `NeoSniffer.Mcp.exe`:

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
