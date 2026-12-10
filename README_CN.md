# NeoSniffer

[English](README.md) · **简体中文**
<!-- 正式网址确认后在此加入官网链接。 -->

一款受 SpaceSniffer 启发的 Windows 原生磁盘空间分析工具。用可缩放的矩形树图看清磁盘空间都用在哪儿。主程序不到 1 MB，解压即可运行，采用 [MIT 许可证](LICENSE)开源。

**[下载最新 Windows 版（x64 / ARM64）](https://github.com/yssite/neosniffer/releases/latest)**

![NeoSniffer 在深浅色主题下的矩形树图](docs/screenshot-zh.webp)

*深浅色主题，使用演示快照。*

## 功能

- 在 Direct2D 矩形树图中逐层查看目录，也可回退到 GDI。界面按显示器 DPI 缩放，支持多标签页。右键点击树图或路径栏即可打开 Windows 系统菜单。
- 管理员权限下可直读 NTFS `$MFT`。普通权限和其他文件系统使用并行目录枚举。
- 按名称、大小、时间或标签筛选。可导出 CSV、TXT 或 JSON，并设置排序、树状结构、修改时间和目录深度。
- 可保存压缩 `.ssx`、兼容旧版的 `.ssx` 或纯文本 `.du`，也能打开旧版 SpaceSniffer 的 `.sns` 快照。

## 快速上手

1. 解压后运行 `NeoSniffer.exe`。大多数 Intel 或 AMD 电脑选 **x64**，搭载 Arm 处理器的 Windows 电脑选 **ARM64**。
2. 选择驱动器，按 `Ctrl+O` 浏览文件夹，也可以把文件夹或快照拖进窗口。
3. 双击文件夹放大查看，按 `Alt+←` 或 `Backspace` 返回、`Ctrl+F` 筛选、`F5` 重新扫描以纳入新增文件。已确认的删除会即时反映在树图中。

试试 `*.iso;>1gb`，找出磁盘占用超过 1 GiB 的 ISO 文件。也可在解压目录中打开 PowerShell，使用 `nogui` 在终端运行，通过 `Out-Host` 显示日志并等待任务完成。

```powershell
.\NeoSniffer.exe nogui scan D:\ filter ">100mb" export Summary report.txt | Out-Host
.\NeoSniffer.exe help | Out-Host
```

按 `F1` 查看快捷键、导出和快照格式以及命令行示例。可在 **设置 → 常规** 导入、导出便携配置文件，或恢复默认配置。

支持 Windows 10 和 11。Windows 7 SP1 x64 需要 UCRT（[KB2999226](https://support.microsoft.com/en-us/servicing/os/windows/2020/04/update-for-universal-c-runtime-in-windows) 或包含 UCRT 的后续更新），目前只验证了基本启动。详见 [Windows 兼容性测试](docs/TESTING.md#legacy-windows-vm-checklist)。

普通扫描无需管理员权限，直读 NTFS 时需要提权。发布的 EXE 未签名，可能触发 SmartScreen 提示。ZIP 校验值见 [GitHub Releases](https://github.com/yssite/neosniffer/releases/latest)。

## MCP

每个 ZIP 附带可选的本地 MCP 服务 `NeoSniffer.Mcp.exe`。它通过本地标准输入和输出提供磁盘占用查询、大文件查找和报告生成等只读工具，无法写入或删除文件。

在主程序中打开 **帮助 → MCP 接入 AI**，可复制已经填好本机路径的配置。使用 JSON 配置的客户端也可参考下例。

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

[MCP 接入、工具与限制](docs/MCP.md)

## 从源码构建

安装 [llvm-mingw 20.x](https://github.com/mstorsjo/llvm-mingw/releases)，将其 `bin` 目录加入 `PATH`，然后在仓库根目录运行。

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Target x64
powershell -ExecutionPolicy Bypass -File build.ps1 -Target arm64
```

主程序和 MCP 服务的 x64 文件位于 `out\`，ARM64 文件位于 `out\arm64\`。测试与打包命令见[构建与测试](docs/TESTING.md)。

## 文档

[格式与命令行](docs/FORMATS.md) · [架构](docs/ARCHITECTURE.md) · [产品与交互设计](docs/DESIGN.md) · [变更日志](CHANGELOG.md) · [贡献指南](CONTRIBUTING.md) · [安全策略](SECURITY.md)

主程序没有遥测，只在用户通过「设置 → 关于」手动检查更新时访问 GitHub。

NeoSniffer 受 Umberto Uderzo 的 SpaceSniffer 启发，独立实现，并兼容读取其快照与配置文件。

开发中使用了 AI 编程工具，改动由维护者审查和测试。
