# Windows 磁盘空间分析工具的差异

[English](COMPARISON.md) | **简体中文**

选择磁盘空间分析工具，通常取决于你的使用习惯、许可证要求以及要扫描的存储类型。下面基于各项目的公开官方资料，对 **NeoSniffer**、**SpaceSniffer 2.x**、**WizTree** 和 **WinDirStat 2.x** 做一份面向实际需求的精简对比。

文中不包含未经统一环境复现的跑分图或主观打分——实际扫描速度取决于硬件、文件系统状态以及是否使用管理员权限。

## 核心差异一览

| | NeoSniffer | SpaceSniffer 2.x | WizTree | WinDirStat 2.x |
|---|---|---|---|---|
| **许可证** | MIT（开源，个人与商用均免费） | 免费 / 捐赠（闭源） | 个人免费；商业/办公环境需付费授权（闭源） | GPL-3.0+（开源，个人与商用均免费） |
| **界面形态** | 单画布嵌套矩形树图 | 单画布嵌套矩形树图 | 目录树 + 文件列表 + 矩形树图 | 目录/扩展名列表 + 树图 / 旭日图 / 火焰图 |
| **扫描方式** | 管理员 NTFS `$MFT` 直读 + 普通权限并行目录扫描 | 标准 Windows 文件系统扫描 | NTFS `$MFT` 直读 + 非 NTFS 遍历 | 管理员加速 NTFS 扫描 + 多源扫描 |
| **Windows 体验** | 便携（< 1 MB）、现代深浅主题、高 DPI、原生 x64 / ARM64 | 便携、可定制浅色界面、2.x 适配高 DPI | 安装包与便携版、深色模式、ARM64 通过 Prism 运行 | 安装包/便携/商店分发、深色模式、高 DPI、原生 x64 / x86 / ARM64 |
| **扩展能力** | 兼容 SpaceSniffer 过滤与 `.sns`、可选只读 MCP 服务 | 实时监听文件新增与修改、ADS、支持 Windows 7+ | 支持 MTP 设备、提供 macOS 与 Linux 官方版 | 内容哈希查重、云存储（S3/Azure/WebDAV）、WSL2/MTP、误删恢复 |

## 按实际需求选择

### 选择 NeoSniffer
适合想要一款极轻、便携、MIT 开源工具的用户：延续 SpaceSniffer 直观的单画布树图与过滤语法，同时补齐深浅色主题、现代极简 UI / UX 审美、高 DPI、平滑的 Direct2D 缩放（支持 GDI 回退）、原生 Windows ARM64、NTFS `$MFT` 提速，以及可选的只读 MCP 服务。

### 选择 SpaceSniffer
适合习惯 Umberto Uderzo 原作行为、需要窗口打开期间持续实时监听文件新增与修改，或在老旧 Windows 7 机器上使用的用户。官网：[uderzo.it](https://www.uderzo.it/main_products/space_sniffer/)。

### 选择 WizTree
适合习惯“目录树 + 大文件列表 + 树图”组合视图、需要扫描 MTP 移动设备，或希望在 macOS / Linux 上使用同款工具的用户（个人使用免费，商业环境需购买授权）。官网：[diskanalyzer.com](https://diskanalyzer.com/)。

### 选择 WinDirStat 2.x
适合需要功能全面的 GPLv3 开源工具的用户，包括基于内容哈希的查重、旭日图/火焰图、云存储（S3 / Azure Blob / WebDAV）与 WSL2/MTP 扫描、已删除文件恢复，以及通过 Microsoft Store 安装。官网：[windirstat.net](https://windirstat.net/)。

## NeoSniffer 当前的局限

- **尚未代码签名**：发布包暂未配备签名证书，Windows SmartScreen 可能弹出未知发布者提示，可在 GitHub Releases 核对 SHA-256 或自行源码编译。
- **功能边界较克制**：暂不包含内容哈希查重、云存储/MTP/WSL2 扫描和其他图表形态。
- **实时更新与旧版 `.sns`**：实时视图会自动同步已确认的删除（新增或变更按 `F5` 刷新）；旧版 `.sns` 快照不含显式父节点 ID，相邻目录大小完全相同时层级可能出现歧义，建议优先使用原生 `.ssx` 快照。
