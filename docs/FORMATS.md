# NeoSniffer Formats, DSLs, and CLI Specification

This document specifies NeoSniffer's file formats, filter and export template syntax, portable configuration, and command-line interface.

## 1. Filter DSL (`FilterExpr`)

Filters are shared by the GUI filter bar (`Ctrl+F`), CLI `filter`, and MCP `search`.

- Terms are separated by semicolons `;` and combined with logical **AND**.
- Prefix a term with `|` to **negate** it (e.g. `|*.exe`).

| Category | Syntax | Semantics |
|---|---|---|
| **Filename** | `*.jpg`, `?abc*` | Case-insensitive wildcard (`*`, `?`) matching `Kind::File` node names. |
| **Folder name** | `\temp`, `\progr*` | Leading `\`; matches any ancestor folder name along the path (up to 512 levels). |
| **Size** | `[prefix]<\|>N[unit]` | Default compares **allocated disk size** (`disk`). Prefixes `s`, `size`, `filesize`, `logicalsize`, `logical` compare **logical size** (`size`). Units (base 1024): empty/`b`/`byte`/`bytes`, `k`/`kb`, `m`/`mb`, `g`/`gb`, `t`/`tb`. |
| **Age** | `[prefix]<\|>N[unit]` | Default or `m*` compares modified time; `c*` created time; `a*` accessed time. Units: `s`/`sec`/`second(s)`, `min`/`minute(s)`, `h`/`hr`/`hour(s)`, `d`/`day(s)`, `w`/`week(s)`, `mo`/`month(s)` (30 d), `y`/`year(s)` (365 d). |
| **Tag** | `:red`, `:tag:r+y`, `:tag:all` | Matches direct or inherited ancestor tag (`r`/`red`, `y`/`yellow`, `g`/`green`, `b`/`blue`, or `all`). Separators: `+`, `,`, space. |
| **Attributes** | `:attr:a+h-s`, `:attr:a,h,-s` | Positive flags must all be set; `-`-prefixed flags must all be absent. Flags: `a`/`archive`, `s`/`system`, `r`/`readonly`, `h`/`hidden`, `c`/`compressed`, `e`/`encrypted`, `o`/`offline`, `t`/`temporary`, `ni`/`notindexed`, `sp`/`sparse`, `ads` (`0x80000000u`). |
| **Unclassified** | `:unclassified` | Files whose extension matches no configured group, including files without an extension. |
| **File class** | `:class:Audio/Music` | Case-insensitive match against configured `FileClasses` names (optional surrounding quotes). |

Examples:
- `*.iso;>1gb;>2weeks`
- `s>10mb;:attr:a+h-s`
- `|*.exe;|*.dll;\*temp*;|\*windows*`
- `:red;|:class:Video/Movies`

## 2. Export Template DSL (`ExportPreview` / `ExportRun`)

Command-line exports use the named templates below. Templates evaluate once per node in pre-order traversal (children sorted by `fineSorting`: `size` or `name`, depth capped at 512).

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

Use these English names in CLI commands with any UI language. Template names are case-insensitive. Commands can also use templates in the portable configuration by name.

1. `Summary` (`.txt`)
2. `Simple file list` (`.txt`)
3. `File report` (`.txt`)
4. `First level` (`.txt`)
5. `CSV` (`.csv`)

### Reports from the Export Dialog

The dialog exports files and directories beneath the scan or snapshot root and applies the active filter. It skips free space, unknown space, and other virtual entries. Size sorting uses allocated bytes. Date sorting uses modification time with the newest first. With **Tree structure** selected, items are sorted within each folder. Clearing the option sorts the entire report together. Depth `1` includes the root's immediate children. The slider accepts `1`–`50` and `∞` uses the full supported tree depth (up to 512).

- **CSV** uses comma-separated UTF-8 with a BOM for spreadsheet applications. **TXT** uses tab-separated UTF-8. Both include path, kind, allocated bytes, logical bytes, and depth. Tree mode adds an indented name column.
- **JSON** uses UTF-8 and contains the scan root and an `items` array. In tree mode each folder contains a `children` array. Each item includes its name, path, kind, both sizes in bytes, and depth.
- **Include modified time** adds an ISO 8601 UTC timestamp. Missing timestamps are blank in CSV/TXT and `null` in JSON.

Reports are written in the background, and Explorer opens the destination folder after a successful write.

## 3. Snapshot Formats (`SaveSnapshot` / `LoadSnapshot`)

| Format | GUI Support | Max File Size | Fidelity & Notes |
|---|---|---|---|
| **`.ssx`** (`SSZ1` compressed, `SSX1` uncompressed) | Read & Write | 512 MiB before compression | Native format. Preserves logical size, allocated size, attributes, timestamps, tags, file class group, and hierarchy. |
| **`.du`** (UTF-8 text) | Read & Write | 256 MiB | Portable text format; single size column (disk size), so logical and allocated size are equal on load. |
| **`.sns`** (legacy SpaceSniffer binary) | Read (core API also has writer) | 512 MiB | Interoperability format; preserves file slack (`disk = size + slack`), attributes, and timestamps. |

SSX and DU store the allocation charged to each path at save time. They have no field for the shared identity of hard links, so reopening a snapshot preserves the charge but cannot reassign it when filtering.

On Windows 10 and 11, compressed `.ssx` is the default. Older NeoSniffer versions and Windows 7 can use the **Legacy Compatible** `.ssx` option. NeoSniffer detects either format from the file signature, so existing files retain the same extension and open as before. On Windows without the Compression API, the save dialog offers uncompressed `.ssx` and `.du`.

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

SSX stores each path’s recorded allocation without hard-link group identity. Re-filtering a snapshot cannot transfer allocation to a different alias.

### Compressed `.ssx` (`SSZ1`)

A four-byte `SSZ1` signature is followed by blocks. Each block has a little-endian `uint32` decoded length, a `uint32` stored length, and the stored bytes. Each decoded block is 1 MiB except for the last one, which can be shorter. Equal lengths indicate an uncompressed block. Smaller stored blocks use Windows XPRESS Huffman in buffer mode. Concatenating the decoded blocks yields a complete `SSX1` stream. The loader checks framing and the 512 MiB decoded limit before allocating the output buffer.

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

- **Location & fallback:** GUI, `nogui` and MCP share `AppConfig::LoadPortable()`. It reads `NeoSnifferConfig.xml` beside the executable and tries `SpaceSnifferConfig.xml` in the same directory if the primary file cannot be loaded. The GUI saves to `NeoSnifferConfig.xml`. CLI and MCP read the configuration without writing it.
- **Atomic save:** `AppConfig::Save()` writes UTF-8 XML to a unique `.tmp.<pid>.<tid>.<tick>` sibling, calls `FlushFileBuffers`, and swaps into place via `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. If replacement fails (e.g., locked file), the previous file remains intact and Settings reports the failure.
- **External edits:** The GUI checks whether the configuration changed on disk before saving. An edit made while the GUI is open is loaded at the next launch. `zoomTimeMs` defaults to 220 for new configurations, and a saved value takes precedence.
- **Validation:** `AppConfig::Load()` checks for a top-level `<SpaceSnifferConfig>` with its closing tag before applying values. The Settings import picker accepts XML up to 16 MiB.
- **Settings → General:** Import and Restore Defaults replace the dialog's draft. Restore Defaults preserves the Explorer context-menu selection. Press OK to apply the draft to the active portable configuration. Export writes the current draft to the selected XML file.
- **Structure:** Root `<SpaceSnifferConfig>` with scalar settings, `<colors>` (`#AARRGGBB` hex colors plus `levelContrast`/`borderContrast`), and `<fileGroups><fileGroup><name/><extensions/><color/></fileGroup></fileGroups>`.
- `showTypeHints` defaults to `true`. With `initialStyle` set to `File Classes`, it controls folder corners, type breakdowns and the interactive status legend together. The summaries are calculated for each displayed tree and are never serialized.
- **Default file groups:** Pre-1.2.0 stock groups upgrade to the current defaults. Previous stock Video and Archive swatches and the stock ordinary file color upgrade by value. Custom swatches and file-type lists are preserved, and the default Video list includes MXF. An explicitly empty group list stays empty.
- **Named NTFS streams:** Set `<scanADS>true</scanADS>` to include named file streams in allocated bytes in both scan modes. This also enables `:attr:ads` on files with detected named streams, including resident streams. With stream scanning off, absence of this flag does not establish that a file has no streams. Logical file size remains the unnamed stream length. In directory mode this adds a metadata query per accessible non-reparse file, so the option is off by default.
- **Compatibility-only keys:** `refreshDelayMs`, `useRealZoom`, `mouseHover`, `logPopup`, `logIssue`, `logWarning` are preserved on load/save for SpaceSniffer XML compatibility even though they are not shown in Settings UI.

## 5. Command-Line Interface

Command tokens are case-insensitive. Multiple `scan`/`load` requests open separate tabs in one GUI launch or run sequentially with `nogui`.

```powershell
.\NeoSniffer.exe scan D:\
.\NeoSniffer.exe nogui load "scan.ssx" filter "*.iso;>1gb" export "Summary" "report.txt" | Out-Host
.\NeoSniffer.exe help | Out-Host
```

| Token | Behavior |
|---|---|
| `nogui` | Runs without opening a window or writing the portable configuration. Logs go to the invoking terminal. Exits after the last task. |
| `scan <target>` / `path <target>` | Scans a drive or folder. |
| `load <file>` | Loads a snapshot (`.ssx`, `.sns`, `.du`). |
| `filter <expr>` | Attaches a filter expression to the preceding `scan`/`load` request. |
| `export <name> <outPath>` | Exports the preceding `scan`/`load` result using a named template. |
| `autoclose` | Closes the GUI after queued work finishes. Returns 1 on task failure. Filters matching no files produce a valid empty report. Optional with `nogui`. |
| `help` / `/?` / `-h` / `--help` | Prints English help in the terminal and exits. |
| `<bare path>` | Existing files are loaded as snapshots. Other paths are scanned. |

`NeoSniffer.exe` uses the Windows GUI subsystem. Redirect terminal-mode output to a pipeline or file so it stays separate from the shell prompt. In PowerShell, pipe to `Out-Host` to see the output and wait for completion. In Command Prompt, use `NeoSniffer.exe help | more`.

Scripts can capture stdout and stderr as UTF-8. In terminal mode, scan permissions are those of the launching terminal, including when portable settings request elevation for the GUI.

Exit status is `0` for success or help, `1` if a requested task fails, and `2` for invalid terminal-mode arguments. MFT fallback and incomplete directory enumeration are logged as warnings. A successful fallback or partial result retains a successful exit status.

**Explorer `"%V"` quote sanitization:** When Windows Explorer passes a drive root via `"%V"` (e.g. `"C:\"`), `CommandLineToArgvW` interprets `\"` as a literal trailing quote. NeoSniffer detects a trailing `"` on path arguments and normalizes it back to `\`.
