# NeoSniffer - Neo Disk-Space Analyzer

[English](README.md)  ·  **简体中文**  ·  [官方网站](https://neosniffer.pages.dev)

一款受 SpaceSniffer 启发的轻量开源 Windows 磁盘空间分析工具。

基于 C++20 与原生 Win32 API 开发，体积不到 1MB，现代流畅，符合直觉。

**[下载最新版本（x64 / ARM64）](https://github.com/yssite/neosniffer/releases/latest)**

![NeoSniffer 在深浅色主题下的矩形树图](docs/screenshot-zh.webp)

---

## 功能特性

| 特性 | 详细说明 
| :--- | :--- |
| **极致精简** | 程序本体 < 1 MB，扫描百万文件内存占用 < 200 MB。纯 Win32 原生开发，无任何第三方依赖。 |
| **树图渲染** | 丝滑、高效的非线性动画：Direct2D 绘制区块，DirectWrite 负责文字排版。硬件渲染不可用时自动回退到双缓冲 GDI。 |
| **扫描引擎** | 以管理员身份运行时，可直读 NTFS 主文件表（`$MFT`），在数秒内完成扫描。无权限，或文件系统不支持时（如 exFAT / 网络共享），自动降级至多线程目录枚举。 |
| **目录类型** | 目录右上角的折角表示该目录及其子目录中占用磁盘空间最多的文件类型。悬停目录可查看主要类型的占用明细。悬停底部图例可高亮对应类型，单击锁定，按 `Esc` 清除。`Ctrl+单击` 可将条件加入过滤栏，按 `Enter` 应用。 |
| **空间统计** | 区块面积按磁盘占用计算，逻辑大小单独显示。能取得文件 ID 时，多个硬链接的占用只计一次；也可选择计入 NTFS 命名数据流。整卷视图另列可用空间和未知空间。 |
| **现代界面设计** | WP 风格扁平化、高信息密度设计，多个扫描结果和快照可以分标签页浏览。支持 Per-Monitor V2 DPI 缩放，深浅色主题可跟随系统切换。 |
| **筛选与报告** | 筛选表达式可组合文件名通配符、大小、时间、属性或颜色标签。兼容 SpaceSniffer 语法。 |
| **导出和快照** | 可导出 CSV、TXT 或 JSON，并设置排序、树状结构、修改时间和目录深度。完整扫描结果默认保存为压缩 `.ssx` 快照，也可保存为兼容旧版的 `.ssx` 或纯文本 `.du`。仍可打开 SpaceSniffer 的旧版 `.sns` 快照。[格式与导入限制](docs/FORMATS.md#3-snapshot-formats-savesnapshot--loadsnapshot) |
| **右键菜单集成** | 在树图区块或路径栏上右键，可打开原生上下文菜单。也可注册到文件管理器，右键硬盘或目录发起扫描。文件或文件夹删除后，树图和占用统计随之即时更新。 |
| **CLI / MCP 支持** | 扩展更丰富、高效的进阶用法。 |
| **干净、隐私** | 无广告和捐赠贴片，无联网遥测和后台服务，只在用户通过「设置 → 关于」手动检查更新时访问 GitHub。 |

## 快速上手

大多数设备选 **x64**，搭载 Arm 处理器（如骁龙 X Elite）的设备选 **ARM64**。

1. 解压后运行 `NeoSniffer.exe`。
2. 选择驱动器，或浏览文件夹（快捷键 `Ctrl+O`），也可以把文件夹或快照直接拖进窗口。
3. 点击 `过滤` 或按 `Ctrl+F` 筛选，试试 `*.iso;>1gb`，找出占用超过 1 GiB 的 ISO 文件。
4. 从程序所在目录打开 PowerShell，使用 `nogui` 在终端运行，通过 `Out-Host` 显示日志并等待任务完成。

```powershell
.\NeoSniffer.exe nogui scan D:\ filter ">100mb" export Summary report.txt | Out-Host
.\NeoSniffer.exe help | Out-Host
```

在开始页按 `F5` 可刷新驱动器容量。在扫描页按 `F5` 会沿用已应用的过滤条件重新扫描，并返回原目录或仍存在的上级目录。磁盘占用为零的文件保留在计数和报告里，不占树图面积。标签过多时可用标签栏的 `…` 切换。

详细操作说明，见软件内帮助（`F1`）。

在 **设置 → 常规 → 快捷方式** 中，可以为当前副本创建开始菜单或桌面快捷方式，创建后立即生效。如有同名项目，请先自行移走或重命名，再创建新快捷方式。

## AI Agent MCP 集成

发布包附带可选的 MCP 服务 `NeoSniffer.Mcp.exe`，独立于图形界面运行。客户端通过本地 stdio（JSON-RPC 2.0）调用 11 个只读工具，可查询目录树、查找大文件或获取报告。

在主程序中打开 **帮助 → MCP 接入 AI**，可复制为 AI Agent 准备的一键配置 Prompt。使用 JSON 配置的客户端也可参考下例。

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
文档：[MCP 接入、工具与限制](docs/MCP.md)

---

## 兼容性

完整支持 Windows 10 / 11。Windows 7 SP1 x64 需要 UCRT（[KB2999226](https://support.microsoft.com/en-us/servicing/os/windows/2020/04/update-for-universal-c-runtime-in-windows) 或后续 UCRT 更新），仅用 v1.2.4 验证过基本启动。[兼容性测试](docs/TESTING.md#legacy-windows-vm-checklist)

发布的 EXE 未签名，可能触发 SmartScreen 提示。[发布包 ZIP 校验值](https://github.com/yssite/neosniffer/releases/latest)

---

## 从源码构建

安装 [llvm-mingw 20.x](https://github.com/mstorsjo/llvm-mingw/releases)，将其 `bin` 目录加入 `PATH`，然后在仓库根目录运行。

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64
```

主程序和 MCP 服务的 x64 文件位于 `out\`，ARM64 文件位于 `out\arm64\`。测试与打包命令见[构建与测试](docs/TESTING.md)。

---

## 文档

[格式与命令行](docs/FORMATS.md) · [架构](docs/ARCHITECTURE.md) · [产品与交互设计](docs/DESIGN.md) · [同类工具的对比和选择](docs/COMPARISON_CN.md) · [变更日志](CHANGELOG.md) · [贡献指南](CONTRIBUTING.md) · [安全策略](SECURITY.md)

---

NeoSniffer 是独立实现的开源项目，可读取 Umberto Uderzo 的 SpaceSniffer 快照与配置文件。项目采用 [MIT 许可证](LICENSE)。

开发中使用了 Codex & Antigravity AI 工具辅助，生成的内容经过了人工的审查，和长期使用的反馈、优化。
