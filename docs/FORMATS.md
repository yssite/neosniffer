# NeoSniffer Formats, DSLs, and CLI Specification

This document specifies the data formats, domain-specific languages, configuration XML, and GUI command-line interface implemented in `src/core_features.cpp` and `src/main.cpp`.

## 1. Filter DSL (`FilterExpr`)

Filters are shared by the GUI filter bar (`Ctrl+F`), CLI `filter`, and MCP `search`.

- Terms are separated by semicolons `;` and combined with logical **AND**.
- Prefix a term with `|` to **negate** it (e.g. `|*.exe`).

| Category | Syntax | Semantics |
|---|---|---|
| **Filename** | `*.jpg`, `?abc*` | Case-insensitive wildcard (`*`, `?`) matching `Kind::File` node names. |
| **Folder name** | `\temp`, `\progr*` | Leading `\`; matches any ancestor folder name along the path (up to 512 levels). |
| **Size** | `[prefix]<\|>N[unit]` | Default compares **allocated disk size** (`disk`). Prefixes `s`, `size`, `filesize`, `logicalsize`, `logical` compare **logical size** (`size`). Units (base 1024): empty/`b`/`byte`/`bytes`, `k`/`kb`, `m`/`mb`, `g`/`gb`, `t`/`tb`. |
| **Age** | `[prefix]<\|>N[unit]` | Default or `m*` compares modified time; `c*` created time; `a*` accessed time. Units: `s`/`sec`/`second(s)`, `m`/`min`/`minute(s)`, `h`/`hr`/`hour(s)`, `d`/`day(s)`, `w`/`week(s)`, `mo`/`month(s)` (30 d), `y`/`year(s)` (365 d). |
| **Tag** | `:red`, `:tag:r+y`, `:tag:all` | Matches direct or inherited ancestor tag (`r`/`red`, `y`/`yellow`, `g`/`green`, `b`/`blue`, or `all`). Separators: `+`, `,`, space. |
| **Attributes** | `:attr:a+h-s`, `:attr:a,h,-s` | Positive flags must all be set; `-`-prefixed flags must all be absent. Flags: `a`/`archive`, `s`/`system`, `r`/`readonly`, `h`/`hidden`, `c`/`compressed`, `e`/`encrypted`, `o`/`offline`, `t`/`temporary`, `ni`/`notindexed`, `sp`/`sparse`, `ads` (`0x80000000u`). |
| **File class** | `:class:Audio/Music` | Case-insensitive match against configured `FileClasses` names (optional surrounding quotes). |

Examples:
- `*.iso;>1gb;>2weeks`
- `s>10mb;:attr:a+h-s`
- `|*.exe;|*.dll;\*temp*;|\*windows*`
- `:red;|:class:Video/Movies`

## 2. Export Template DSL (`ExportPreview` / `ExportRun`)

Export templates evaluate once per node in pre-order traversal (children sorted by `fineSorting`: `size` or `name`, depth capped at 512).

### Syntax
- `{script}`: Optional marker; everything before `{script}` is skipped.
- Conditionals (max nesting depth `64`, case-insensitive trimmed string equality):
  - `{ if <left> == <right> ? {<then>} : {<else>} }` (`!=` also supported; `: {<else>}` optional).
- Padding (width capped at `1024`):
  - `{leftpad{<value>}{<padChar>}{<width>}}`
  - `{rightpad{<value>}{<padChar>}{<width>}}`
- Escapes: `&br` (`\r\n`), `&curlyop` (`{`), `&curlycl` (`}`), `&angleop` (`<`), `&anglecl` (`>`).

### Placeholders (`<%tag%>`)
- Identity & path: `filename` / `file` / `name`, `fileext`, `pathfile` / `path` / `fullpath`, `tag`
- Timestamps: `filecreatedate`, `filecreatetime`, `filecreateage`, `filemodifydate`, `filemodifytime`, `filemodifyage`, `fileaccessdate`, `fileaccessage`
- Sizes: `sizebytes` (logical bytes), `disksizebytes` (allocated bytes), `disksize` / `size` (formatted allocated size), `percent` (share of export root disk size)
- Structure: `isfile`, `isfolder`, `iscontainer`, `nestinglevel`, `count` / `localcount` (direct children), `filecount`, `foldercount`, `containsfiles`, `containsfolders`

### Built-in Export Configurations

The GUI localizes the preset labels. Use the names below in CLI commands with any UI language. GUI reports use the scan's root and honor the active filter.

1. `Summary` (`.txt`)
2. `Simple file list` (`.txt`)
3. `File report` (`.txt`)
4. `First level` (`.txt`)
5. `CSV` (`.csv`)

## 3. Snapshot Formats (`SaveSnapshot` / `LoadSnapshot`)

| Format | GUI Support | Max File Size | Fidelity & Notes |
|---|---|---|---|
| **`.ssx`** (`SSX1` binary) | Read & Write | 512 MiB | Native format; preserves logical size, allocated size, attributes, timestamps, tags, file class group, and exact hierarchy. |
| **`.du`** (UTF-8 text) | Read & Write | 256 MiB | Portable text format; single size column (disk size), so logical and allocated size are equal on load. |
| **`.sns`** (legacy SpaceSniffer binary) | Read (core API also has writer) | 512 MiB | Interoperability format; preserves file slack (`disk = size + slack`), attributes, and timestamps. |

SSX and DU store the allocation charged to each path at save time. They have no field for the shared identity of hard links, so reopening a snapshot preserves the charge but cannot reassign it when filtering.

The GUI saves the full unfiltered scan or opened snapshot on a background worker. Navigating or closing its tab can continue while the worker owns the tree.

### `.ssx` (`SSX1`) Wire Layout
All integers are little-endian; max tree depth is `512`. Truncated records or trailing bytes are rejected.
- Header: 4-byte ASCII magic `"SSX1"`.
- Recursive pre-order node stream:
  - `kind: uint8` (`1`=Drive, `2`=Folder, `3`=File, `4`=FreeSpace, `5`=Unknown, `6`=Missing)
  - `name`: `uint32` char count + UTF-16LE code units (must be non-empty, no NUL)
  - `path`: `uint32` char count + UTF-16LE code units (validated and skipped on load)
  - `size: uint64` (logical bytes, `<= INT64_MAX`)
  - `disk: uint64` (allocated bytes, `<= INT64_MAX`)
  - `attrs: uint32`
  - `created: uint64`, `modified: uint64`, `accessed: uint64` (Win32 `FILETIME`)
  - `tag: uint8`, `group: int16`
  - `childCount: uint32` (must be `0` for non-folders), followed by `childCount` child nodes.

### `.sns` Legacy Layout & Caveat
- Stream of records `[0x02][type:u8][nameLen:u32][base64(UTF-8 name)][payload]`:
  - File (`type == 2`): 46-byte payload (`size:u64`, `slack:u32`, `attrs:u32`, `created:u64`, `modified:u64`, `accessed:u64`, 6 trailing bytes); `disk = size + slack`.
  - Folder (`type != 2`): 48-byte payload (`size:u64`, `disk:u64`, 32 reserved bytes).
- **Hierarchy caveat:** Legacy `.sns` does not encode explicit parent IDs or child counts; `LoadSnapshot` infers nesting from folder aggregate disk size containment. Adjacent folders with identical aggregate sizes may therefore be nested ambiguously.

### `.du` Text Layout
- UTF-8 text (optional UTF-8 BOM accepted on load).
- Folder line: `<dir> <disk_bytes> <full_path>`
- File line: `<disk_bytes> <full_path>`
- Loader accepts either space or tab after `<disk_bytes>`, reconstructs relative names from the active folder stack (handling prefix-sharing siblings such as `Foo` vs `Food`), and rejects malformed lines or broken hierarchies.

## 4. Configuration XML (`AppConfig`)

- **Location & fallback:** Both `NeoSniffer.exe` and `NeoSniffer.Mcp.exe` look for `NeoSnifferConfig.xml` beside the executable and fall back to reading `SpaceSnifferConfig.xml` if absent.
- **Atomic save:** `AppConfig::Save()` writes UTF-8 XML to a unique `.tmp.<pid>.<tid>.<tick>` sibling, calls `FlushFileBuffers`, and swaps into place via `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. If replacement fails (e.g., locked file), the previous file remains intact and Settings reports the failure.
- **External edits:** The GUI checks whether the configuration changed on disk before saving. An edit made while the GUI is open is loaded at the next launch. `zoomTimeMs` defaults to 220 for new configurations, and a saved value takes precedence.
- **Validation:** `AppConfig::Load()` checks for a top-level `<SpaceSnifferConfig>` with its closing tag before applying values. The Settings import picker accepts XML up to 16 MiB.
- **Settings → General:** Import and Restore Defaults replace the dialog's draft. Press OK to apply it to the active portable configuration. Export writes the current draft to the selected XML file.
- **Structure:** Root `<SpaceSnifferConfig>` with scalar settings, `<colors>` (`#AARRGGBB` hex colors plus `levelContrast`/`borderContrast`), and `<fileGroups><fileGroup><name/><extensions/><color/></fileGroup></fileGroups>`.
- **Default file groups:** Pre-1.2.0 stock groups upgrade to the current defaults. Previous stock Video and Archive swatches and the stock ordinary file color upgrade by value. Custom swatches and file-type lists are preserved, and the default Video list includes MXF. An explicitly empty group list stays empty.
- **Named NTFS streams:** Set `<scanADS>true</scanADS>` to include named file streams in allocated bytes in both scan modes. Logical file size remains the unnamed stream length. In directory mode this adds a metadata query per accessible non-reparse file, so the option is off by default.
- **Compatibility-only keys:** `refreshDelayMs`, `useRealZoom`, `mouseHover`, `logPopup`, `logIssue`, `logWarning` are preserved on load/save for SpaceSniffer XML compatibility even though they are not shown in Settings UI.

## 5. GUI Command-Line Interface (`NeoSniffer.exe`)

Tokens are case-insensitive and parsed sequentially; multiple `scan`/`load` requests open multiple tabs in a single launch (there is no single-instance IPC forwarding).

```powershell
NeoSniffer.exe scan "<path>"
NeoSniffer.exe load "<snapshot>"
NeoSniffer.exe scan D:\ filter "*.iso;>1gb" export "Summary" "report.txt" autoclose
NeoSniffer.exe help
```

| Token | Behavior |
|---|---|
| `scan <target>` / `path <target>` | Opens a scan tab for `<target>`. |
| `load <file>` | Opens a snapshot tab (`.ssx`, `.sns`, `.du`). |
| `filter <expr>` | Attaches a filter expression to the preceding `scan`/`load` request. |
| `export <name> <outPath>` | Attaches an automatic export (case-insensitive built-in template name) to the preceding `scan`/`load` request; waits for that view's scan/load to finish before writing `<outPath>`. |
| `autoclose` | Posts `WM_CLOSE` after all queued requests (and any awaited exports) finish. |
| `help` / `/?` / `-h` | Opens the Command Line Help window. |
| `<bare path>` | Any non-option argument: opens as snapshot if it is an existing non-directory file, otherwise opens as a scan. |

**Explorer `"%V"` quote sanitization:** When Windows Explorer passes a drive root via `"%V"` (e.g. `"C:\"`), `CommandLineToArgvW` interprets `\"` as a literal trailing quote. NeoSniffer detects a trailing `"` on path arguments and normalizes it back to `\`.
