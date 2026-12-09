# NeoSniffer

[English](README.md) | **中文**

轻量原生 Win32 磁盘空间分析工具，支持 Direct2D 垂直同步矩形图、Per-Monitor V2 高 DPI、
跟随系统 / 深色 / 浅色主题、NTFS `$MFT` 直读，以及独立的只读 MCP 服务。

[下载 Windows 版 NeoSniffer](https://github.com/yssite/neosniffer/releases/latest)

![NeoSniffer 的浅色和深色矩形图](docs/screenshot.webp)

*浅色和深色主题，使用演示数据。*

## 特性

| 特性 | 说明 |
|---|---|
| 便携轻量 | 桌面端为**小于 1 MB 的单个独立 exe**，静态链接、免安装、无运行库、无第三方 DLL，仅调用 Windows 系统 DLL |
| 高 DPI | Per-Monitor V2 高 DPI 缩放，覆盖主窗口、视图及设置 / 日志 / 帮助窗口 |
| 系统 / 深色 / 浅色主题 | 默认跟随 Windows 系统主题；保留 Win11 原生窗口圆角，应用内工具栏、标签页、弹出菜单、提示卡片、设置与帮助窗口统一为硬朗直角风格 |
| 双扫描引擎 | 管理员权限下支持 NTFS `$MFT` 直读，无权限或非 NTFS 时自动回退到并行目录枚举 |
| 嵌套矩形图 | 支持硬件加速的设备默认使用 Direct2D + DirectWrite 与垂直同步，支持自动或手动回退到 GDI |
| 过滤器 DSL | 分号分隔的“与”条件与 `\|` 取反，例如 `*.iso;>1gb;>2weeks;:red` |
| 导出模板 | 内置模板（`Summary`、`Simple file list`、`File report`、`First level`、`CSV`），支持 `{script}`、`if` 与 `leftpad`/`rightpad` |
| 快照 | `.ssx`（自有读写）、`.du`（文本读写）、`.sns`（兼容 SpaceSniffer，只读） |
| 检查更新 | 在「设置 → 关于」手动检查 GitHub 最新稳定版，有适合当前程序架构的新版便携包时打开发布页 |
| 系统右键菜单 | 在实时扫描视图的路径栏右键点击任意目录段，打开该目录的 Windows 系统菜单 |
| 诊断日志 | 有新的警告或错误时标记「日志」按钮，并记录扫描回退原因和未能完整枚举的目录 |
| 中英双语 | 简体中文 / 英文，默认跟随 Windows 系统界面语言 |
| 资源管理器集成 | 可选的用户级（`HKCU`）右键菜单「使用 NeoSniffer 分析占用」，覆盖文件夹、目录空白处与驱动器 |
| MCP 服务 | 独立进程 `NeoSniffer.Mcp.exe`，通过 stdio JSON-RPC 2.0 提供 11 个只读分析工具 |

## 环境要求

- Windows 10 / 11（x64 或 ARM64）
- 从源码编译需要 [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) 20.x（`clang++` + `windres`/`llvm-rc`）

## 编译

```powershell
# x64
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64

# Windows on ARM（在 x64 主机上交叉编译）
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64

# 编译、运行单元测试并打包便携发布 zip
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64 -Test -Package
```

输出产物：`out\NeoSniffer.exe`、`out\NeoSniffer.Mcp.exe`。完整构建与测试说明见 [docs/TESTING.md](docs/TESTING.md)。

## 使用

- 双击 `NeoSniffer.exe` 后选择驱动器、点击**浏览文件夹…**（`Ctrl+O`），或将文件夹、`.ssx` / `.sns` / `.du` 快照拖入窗口。要扫描映射的网络驱动器，请以普通权限运行。
- 双击目录方块或选中目录后按 `Enter` 下钻。按 `Backspace`、`Alt+Left` 或鼠标后退键返回上一层。按 `Ctrl+L` 打开过滤栏。
- 双击实时扫描结果中的文件方块，使用 Windows 关联的应用打开。打开可执行文件、脚本或快捷方式前需要确认。
- 实时扫描会同步已确认的删除和过滤结果。要纳入新文件或刷新漏掉的变更，按 `F5`。
- **设置 → 关于 → 打开文件**会用 Windows 为 XML 设置的默认应用打开配置。编辑保存后，重启 NeoSniffer 即可载入。
- 打开 **设置 → 树图 → 高级 → 矩形图渲染（重启生效）**（`Ctrl+,`），可在 Direct2D 和 GDI 之间切换，下次启动生效。

命令行：

```powershell
NeoSniffer.exe scan D:\
NeoSniffer.exe scan D:\ scan E:\
NeoSniffer.exe load snapshot.ssx filter "*.iso;>1gb"
NeoSniffer.exe scan D:\ export "Summary" "report.txt" autoclose
```

## MCP 服务

`NeoSniffer.Mcp.exe` 通过本地 stdio 提供 JSON-RPC 2.0 服务，所有工具均为只读，不会修改或删除文件。
提供 11 个工具：`scan`、`list_children`、`largest_files`、`largest_folders`、
`search`、`tree`、`file_types`、`duplicates`、`cleanup_candidates`、`volume_info`、`export_report`。

- `export_report` 通过 stdio 返回带长度上限的报告文本及 `truncated` 截断标记（文件导出请使用桌面应用或命令行）。
- `duplicates` 和 `cleanup_candidates` 为启发式候选结果，仅供人工核对。
- 扫描统计仅计入已发现的文件；卷的总容量、已用空间与可用空间另行报告。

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

- 提示：在 NeoSniffer 中点击工具栏右侧 **帮助 → MCP 接入 AI**，即可一键复制自动填入本机 `NeoSniffer.Mcp.exe` 路径的 AI Agent 提示词或标准 JSON 配置。

完整工具参数、限制与缓存行为见 [docs/MCP.md](docs/MCP.md)。

## 已知限制

- 启动时取消 UAC 提权，程序会以普通权限继续运行并使用目录枚举。
- 测试使用合成 MFT 记录和隔离的 NTFS 临时目录，覆盖硬链接、驻留数据、稀疏文件和命名流。原始卷测试需要管理员权限。原生 4Kn、特殊 UNC 路径与混合 DPI 切换仍依赖实机验证。
- 旧版 `.sns` 快照不包含显式父节点 ID，目录层级按聚合大小推断，相邻目录聚合大小相同时可能存在歧义。

## 文档

- [架构说明](docs/ARCHITECTURE.md) · [产品与交互设计](docs/DESIGN.md) · [格式与命令行规范](docs/FORMATS.md) · [MCP 协议说明](docs/MCP.md) · [构建与测试](docs/TESTING.md)
- [贡献指南](CONTRIBUTING.md) · [安全策略](SECURITY.md) · [变更日志](CHANGELOG.md)

## 免责声明

NeoSniffer 是**非官方、独立重新实现**，不含 Umberto Uderzo 原作 SpaceSniffer 的任何代码，
与原作者无隶属或背书关系；仅为实现互操作性而读取其快照与配置格式。

## 许可证

MIT，见 [LICENSE](LICENSE)。
