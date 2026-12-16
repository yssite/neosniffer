#include "i18n.h"
#include "core.h"
#include "app_version.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwchar>

namespace ss::i18n {
namespace {

struct Entry
{
    const wchar_t* key;
    const wchar_t* zh;
    const wchar_t* en;
};

Lang g_lang = Lang::Zh;

constexpr Entry kTable[] = {
    // ---- window & dialog titles ----
    { L"app.title",          L"NeoSniffer " NEOSNIFFER_VERSION_TEXT, L"NeoSniffer " NEOSNIFFER_VERSION_TEXT },
    { L"app.administrator",  L"以管理员身份运行",                  L"Running as administrator" },
    { L"log.title",          L"NeoSniffer 日志",                   L"NeoSniffer Log" },
    { L"cfg.window_title",   L"设置 - NeoSniffer",                 L"Settings - NeoSniffer" },
    { L"help.filter.title",  L"过滤器帮助",                        L"Filter Help" },
    { L"help.tag.title",     L"标签帮助",                          L"Tag Help" },
    { L"help.cli.title",     L"命令行帮助",                        L"Command Line Help" },
    { L"help.mcp.title",     L"MCP 使用帮助",                      L"MCP Usage Help" },
    { L"about.title",        L"关于 NeoSniffer",                   L"About NeoSniffer" },
    { L"export.title",       L"导出 - NeoSniffer",                 L"Export - NeoSniffer" },

    // ---- toolbar buttons & tooltips ----
    { L"tb.new",             L"新建扫描",                          L"New Scan" },
    { L"tb.new.tip",         L"选择驱动器或文件夹开始分析 (Ctrl+N)", L"Choose a drive or folder to analyze (Ctrl+N)" },
    { L"tb.back",            L"后退",                              L"Back" },
    { L"tb.back.tip",        L"后退 (Alt+← / Backspace)",           L"Back (Alt+← / Backspace)" },
    { L"tb.fwd",             L"前进",                              L"Forward" },
    { L"tb.fwd.tip",         L"前进 (Alt+→)",                      L"Forward (Alt+→)" },
    { L"tb.up",              L"上层",                              L"Up" },
    { L"tb.up.tip",          L"上升一层 (Alt+↑)",                  L"Up One Level (Alt+↑)" },
    { L"tb.home",            L"根",                                L"Root" },
    { L"tb.home.tip",        L"回到根 (Ctrl+Home)",                L"Go to Root (Ctrl+Home)" },
    { L"tb.refresh",         L"刷新",                              L"Refresh" },
    { L"tb.refresh.tip",     L"刷新当前视图 (F5)",                 L"Refresh Current View (F5)" },
    { L"tb.stop",            L"停止",                              L"Stop" },
    { L"tb.stop.tip",        L"停止当前扫描 (Esc)",                L"Stop Active Scan (Esc)" },
    { L"tb.filter",          L"过滤",                              L"Filter" },
    { L"tb.filter.tip",      L"显示或隐藏过滤栏\n按 Ctrl+F 可打开并聚焦", L"Show or hide the filter bar\nCtrl+F opens and focuses it" },
    { L"tb.detail",          L"细节",                              L"Detail" },
    { L"tb.detail_minus",    L"−",                                 L"−" },
    { L"tb.detail_minus.tip",L"更少细节 (Ctrl+-)",                 L"Less Detail (Ctrl+-)" },
    { L"tb.detail_plus",     L"+",                                 L"+" },
    { L"tb.detail_plus.tip", L"更多细节 (Ctrl++)",                 L"More Detail (Ctrl++)" },
    { L"tb.detail_less",     L"减少细节",                          L"Show Less Detail" },
    { L"tb.detail_more",     L"增加细节",                          L"Show More Detail" },
    { L"tb.style",           L"类型着色",                          L"Type Colors" },
    { L"tb.style.tip",       L"按文件类型着色 (Ctrl+T)",           L"Color files by type (Ctrl+T)" },
    { L"tb.free",            L"可用空间",                          L"Free Space" },
    { L"tb.free.tip",        L"显示可用空间 (Ctrl+Shift+F)",       L"Show Free Space (Ctrl+Shift+F)" },
    { L"tb.unknown",         L"未知空间",                          L"Unknown" },
    { L"tb.unknown.tip",     L"显示未知空间 (Ctrl+U)\n卷上已使用但未计入扫描结果的空间", L"Show unknown space (Ctrl+U)\nUsed space that the scan couldn't account for" },
    { L"tb.export",          L"导出…",                             L"Export…" },
    { L"tb.export.tip",      L"导出当前视图",                      L"Export Current View" },
    { L"tb.snapshot",        L"快照",                              L"Snapshot" },
    { L"tb.more",            L"更多命令 (Alt+↓)",                  L"More commands (Alt+↓)" },
    { L"tb.config",          L"设置",                              L"Settings" },
    { L"tb.config.tip",      L"打开设置 (Ctrl+,)",                 L"Open Settings (Ctrl+,)" },
    { L"tb.log",             L"日志",                              L"Log" },
    { L"tb.log.tip",         L"查看运行日志",                      L"Open Log Window" },
    { L"tb.help",            L"帮助",                              L"Help" },
    { L"tb.help.tip",        L"打开帮助 (F1)",                     L"Open Help (F1)" },

    // ---- tabs ----
    { L"tab.start",          L"开始",                              L"Start" },
    { L"tab.new_view",       L"新视图",                            L"New View" },

    // ---- start page & admin hint banner ----
    { L"start.title",        L"选择要分析的空间",                  L"Select a Drive or Folder to Analyze" },
    { L"start.hint",         L"双击驱动器或按 Enter 开始分析，也可直接拖入文件夹或快照文件", L"Double-click a drive or press Enter to analyze, or drop a folder or snapshot here" },
    { L"start.col.drive",    L"驱动器",                            L"Drive" },
    { L"start.col.label",    L"卷标",                              L"Label" },
    { L"start.col.fs",       L"文件系统",                          L"File System" },
    { L"start.drive_network", L"[网络]",                           L"[Network]" },
    { L"start.col.usage",    L"已用空间",                          L"Used" },
    { L"start.col.space",    L"可用 / 总量",                       L"Free / Total" },
    { L"start.drive_unready",L"未就绪",                            L"Not ready" },
    { L"start.browse",       L"浏览文件夹…",                       L"Browse Folder..." },
    { L"start.open_snap",    L"打开快照…",                         L"Open Snapshot..." },
    { L"start.browse_title", L"选择要分析的文件夹",                L"Select Folder to Analyze" },
    { L"start.admin_title",  L"加速 NTFS 扫描",                    L"Faster NTFS scans" },
    { L"start.admin_desc",   L"管理员模式可通过直读文件表加快本机 NTFS 扫描。扫描映射的网络驱动器请使用普通模式。", L"Run as administrator to scan local NTFS drives faster by reading the file table directly. Use standard mode for mapped network drives." },
    { L"start.admin_restart",L"以管理员身份重启",                  L"Restart as administrator" },
    { L"start.admin_always", L"始终以管理员身份运行",              L"Always run as administrator" },
    { L"start.admin_dismiss",L"不再提示",                          L"Don't Show Again" },

    // ---- view, filter & status bar ----
    { L"view.filter_label",  L"过滤",                              L"Filter" },
    { L"view.filter_btn",    L"应用",                              L"Apply" },
    { L"view.filter_clear",  L"清除",                              L"Clear" },
    { L"view.filter_clear.tip", L"清除过滤器",                     L"Clear Filter" },
    { L"view.filter_active_prefix", L"过滤: ",                     L"Filter: " },
    { L"view.size_disk",     L"当前目录占用 ",                     L"Folder allocated " },
    { L"view.size_logical",  L" · 逻辑大小 ",                      L" · Logical " },
    { L"view.no_match_title",L"没有符合当前过滤条件的文件",        L"No files match the current filter" },
    { L"view.no_match_btn",  L"清除过滤器",                        L"Clear Filter" },
    { L"view.zero_allocated", L"此目录包含项目，但没有额外的磁盘占用", L"Items in this folder use no additional disk space" },
    { L"view.refresh_tags", L"重新扫描会清除此视图的颜色标签。要继续吗？", L"Rescanning clears the color tags in this view. Continue?" },
    { L"status.incomplete", L"未完整读取的目录数 ", L"Incomplete directories: " },
    { L"status.see_log", L" · 查看日志", L" · See log" },
    { L"view.empty_folder",  L"此目录为空或不含可显示项",          L"This folder is empty or contains no displayable items" },
    { L"view.tiles_too_small", L"当前视图中的项目太小，无法绘制",  L"Items are too small to display in this view" },
    { L"view.scan_cancelled_title", L"扫描已取消",                 L"Scan cancelled" },
    { L"view.scan_failed_title",    L"扫描失败",                   L"Scan failed" },
    { L"view.load_failed_title",    L"无法打开快照",               L"Could not open snapshot" },
    { L"view.loading_prefix",       L"正在打开快照 ",              L"Opening snapshot " },
    { L"view.status.loading",       L"正在打开快照…",              L"Opening snapshot..." },
    { L"view.retry_btn",     L"重新扫描",                          L"Rescan" },
    { L"view.stop_btn",      L"停止扫描",                          L"Stop Scan" },
    { L"view.scanning_prefix",   L"正在扫描 ",                     L"Scanning " },
    { L"view.scanning_ellipsis", L" …",                            L"..." },
    { L"view.status.scanning",       L"扫描中…",                   L"Scanning..." },
    { L"view.status.filtering",      L"正在筛选…",                 L"Filtering..." },
    { L"view.status.exporting",      L"正在导出…",                 L"Exporting..." },
    { L"view.status.saving_snapshot", L"正在保存快照…",            L"Saving snapshot…" },
    { L"view.scan.preparing",        L"正在准备扫描…",             L"Preparing scan…" },
    { L"view.scan.mft",              L"正在读取 NTFS 文件记录",    L"Reading NTFS file records" },
    { L"view.scan.building",         L"正在构建目录树…",           L"Building the folder tree…" },
    { L"view.scan.enumerating",      L"正在枚举目录…",             L"Reading folders…" },
    { L"view.scan.results",          L"正在整理扫描结果…",         L"Preparing results…" },
    { L"view.title.scanning",L"扫描中: ",                          L"Scanning: " },
    { L"view.title.scan",    L"扫描: ",                            L"Scan: " },
    { L"view.title.snapshot",L"快照: ",                            L"Snapshot: " },
    { L"view.status.files",  L" 文件",                             L" files" },
    { L"view.status.file",   L" 文件",                             L" file" },
    { L"view.status.dirs",   L" 目录",                             L" folders" },
    { L"view.status.dir",    L" 目录",                             L" folder" },
    { L"view.mode.mft",      L"MFT 直读",                          L"MFT Direct" },
    { L"view.open_file_title", L"确认打开文件",                     L"Confirm File Open" },
    { L"view.open_file_confirm", L"此文件可能运行程序或脚本。确定要打开吗？", L"This file may run a program or script. Do you want to open it?" },
    { L"view.open_file_confirm_elevated", L"此文件可能以管理员权限运行程序或脚本。确定要打开吗？", L"This file may run a program or script with administrator access. Do you want to open it?" },
    { L"view.open_file_unavailable", L"此文件已不存在或无法访问。可刷新扫描结果。", L"This file is missing or inaccessible. You can refresh the scan results." },
    { L"view.open_file_failed", L"Windows 无法打开此文件。",         L"Windows could not open this file." },
    { L"view.mode.enum",     L"目录枚举",                          L"Dir Enum" },
    { L"view.mode.snap",     L"快照",                              L"Snapshot" },
    { L"view.status.scan_failed",    L"扫描失败",                  L"Scan failed" },
    { L"view.status.scan_cancelled", L"扫描已取消",                L"Scan cancelled" },
    { L"view.status.load_failed", L"载入失败: ",                   L"Load failed: " },
    { L"status.ready",       L"就绪 — 选择驱动器、浏览文件夹或拖入目录", L"Ready — Select a drive, browse for a folder, or drop one here" },
    { L"status.live_stale",  L"部分变更无法确认。按 F5 重新扫描。",       L"Some changes could not be verified. Press F5 to rescan." },
    { L"status.scan_allocated",     L"扫描总占用 ",                L"Scan total " },
    { L"status.snapshot_allocated", L"快照总占用 ",                L"Snapshot total " },
    { L"status.matched_allocated",  L"匹配占用 ",                  L"Matched " },
    { L"status.volume_free", L"卷可用 ",                           L"Volume free " },
    { L"status.volume_total",L" · 总容量 ",                        L" · Capacity " },
    { L"status.filtered_prefix", L"已过滤 · ",                     L"Filtered · " },
    { L"status.path_copied", L"已复制路径: ",                      L"Copied path: " },

    // ---- log messages ----
    { L"log.started",            L"NeoSniffer 已启动",             L"NeoSniffer started" },
    { L"log.level.info",         L"信息",                         L"Info" },
    { L"log.level.warning",      L"警告",                         L"Warning" },
    { L"log.level.error",        L"错误",                         L"Error" },
    { L"log.notice",             L"有新的警告或错误，请查看日志",    L"Open Log to see new warnings or errors" },
    { L"log.mft_fallback",       L"MFT 直读不可用，改用目录枚举 · ", L"MFT direct scan unavailable. Falling back to directory enumeration · " },
    { L"log.mft_record",         L"MFT 记录 ",                    L"MFT record " },
    { L"log.dir_partial",        L"未能完整枚举的目录数 ",          L"Directories not fully enumerated: " },
    { L"log.dir_first",          L"首个目录 ",                    L"First directory: " },
    { L"log.scan_worker_failed", L"无法启动扫描线程",               L"Could not start the scan worker" },
    { L"log.snap_start",         L"开始载入快照: ",                 L"Loading snapshot: " },
    { L"scan.issue.empty",       L"扫描路径为空",                   L"The scan path is empty" },
    { L"scan.issue.non_ntfs",    L"该卷使用的文件系统不是 NTFS",      L"The volume uses a filesystem other than NTFS" },
    { L"scan.issue.local_volume", L"MFT 直读需要本地 NTFS 卷",       L"MFT direct scanning requires a local NTFS volume" },
    { L"scan.issue.open_volume", L"无法打开原始卷",                 L"Could not open the raw volume" },
    { L"scan.issue.volume_data", L"无法读取 NTFS 卷信息",            L"Could not read NTFS volume information" },
    { L"scan.issue.record_layout", L"NTFS 文件记录或簇大小无效",      L"Invalid NTFS file-record or cluster size" },
    { L"scan.issue.mft_runs",    L"无法读取 MFT 文件记录或数据运行表", L"Could not read the MFT file record or its data runs" },
    { L"scan.issue.mft_coverage", L"MFT 文件记录流不完整",            L"The MFT file-record stream is incomplete" },
    { L"scan.issue.mft_read",    L"无法读取 MFT 文件记录流",         L"Could not read the MFT file-record stream" },
    { L"scan.issue.mft_record",  L"MFT 文件记录校验失败",            L"MFT file-record validation failed" },
    { L"scan.issue.mft_attrlist", L"无法读取 NTFS 属性列表",          L"Could not read the NTFS attribute list" },
    { L"scan.issue.mft_extension", L"MFT 扩展记录缺失或不匹配",       L"An MFT extension record is missing or does not match" },
    { L"scan.issue.mft_root",    L"缺少有效的 NTFS 根目录记录",       L"The NTFS volume root record is missing or invalid" },
    { L"scan.issue.mft_scope",   L"无法在 MFT 中定位目标目录",       L"Could not locate the requested directory in the MFT" },
    { L"scan.issue.mft_totals",  L"MFT 统计的分配空间超过卷容量",     L"The allocation reported by the MFT exceeds the volume capacity" },
    { L"scan.issue.dir_open",    L"无法打开扫描目录",               L"Could not open the scan directory" },
    { L"scan.issue.dir_read",    L"目录枚举未完成",                  L"Directory enumeration did not complete" },
    { L"log.opened",             L"日志窗口已打开",                L"Log window opened" },
    { L"log.cfg_saved",          L"配置已保存到 ",                 L"Settings saved to " },
    { L"log.cfg_save_failed",    L"无法保存配置 ",                 L"Could not save settings to " },
    { L"log.cfg_changed_externally", L"配置文件已在外部修改，请重启以载入。已保留 ", L"The configuration file was edited externally. Restart to load it. Preserved " },
    { L"log.scan_start",         L"开始扫描: ",                    L"Scan started: " },
    { L"log.scan_done",          L"扫描完成: ",                    L"Scan completed: " },
    { L"log.scan_failed",        L"扫描失败: ",                    L"Scan failed: " },
    { L"log.scan_stop_req",      L"已请求停止扫描",                L"Stop scan requested" },
    { L"log.snap_loaded",        L"已载入快照: ",                  L"Snapshot loaded: " },
    { L"log.snap_load_failed",   L"载入快照失败: ",                L"Failed to load snapshot: " },
    { L"log.snap_none",          L"没有可保存的视图",              L"No active view to save" },
    { L"log.snap_saved",         L"快照已保存: ",                  L"Snapshot saved: " },
    { L"log.snap_save_failed",   L"保存快照失败",                  L"Failed to save snapshot" },
    { L"log.filter_applied",     L"应用过滤器: ",                  L"Filter applied: " },
    { L"log.filter_start_failed", L"无法启动后台过滤任务。",       L"Couldn't start filtering in the background." },
    { L"log.output_start_failed", L"无法启动后台保存任务。",       L"Couldn't start saving in the background." },
    { L"log.detail_level",       L"细节层级: ",                    L"Detail level: " },
    { L"log.style",              L"样式: ",                        L"Style: " },
    { L"log.export_done",        L"导出完成: ",                    L"Export completed: " },
    { L"log.export_failed",      L"导出失败: ",                    L"Export failed: " },
    { L"log.drop_filter_failed", L"无法启用管理员窗口的资源管理器拖放（Win32 错误 ", L"Could not enable Explorer drops into the elevated window (Win32 " },
    { L"log.auto_export_done",   L"自动导出完成: ",                L"Auto export completed: " },
    { L"log.auto_export_failed", L"自动导出失败: ",                L"Auto export failed: " },
    { L"log.shell_reg_ok",       L"资源管理器右键菜单已注册",      L"Explorer context menu registered" },
    { L"log.shell_unreg_ok",     L"资源管理器右键菜单已移除",      L"Explorer context menu removed" },
    { L"log.shell_unreg_noop",   L"没有需要移除的资源管理器菜单项", L"No matching Explorer context menu entries to remove" },
    { L"log.shell_conflict",     L"已有其他副本或无法识别的 NeoSniffer 菜单项。若要移除，请使用「强制取消注册」并点击「确定」。", L"An Explorer menu entry belongs to another copy or could not be identified. To remove it, choose Force Unregister and click OK." },
    { L"log.shell_reg_failed",   L"资源管理器右键菜单操作失败 (错误码 ", L"Explorer context menu operation failed (error " },
    { L"log.shell_menu_failed",  L"无法打开系统右键菜单 · ",       L"Could not open the Windows context menu · " },
    { L"log.shell_command_failed", L"系统右键菜单命令失败 · ",      L"Windows context menu command failed · " },
    { L"log.runas_cancelled",    L"已取消以管理员身份重启，继续以当前权限运行", L"Administrator restart cancelled; continuing with current privileges" },
    { L"log.runas_failed",       L"以管理员身份重启失败 (错误码 ",  L"Failed to restart as administrator (error " },
    { L"shell.menu_label",       L"使用 NeoSniffer 分析占用",      L"Analyze with NeoSniffer" },

    // ---- file dialogs & export messages ----
    { L"dlg.snap_open_title",    L"打开快照",                      L"Open Snapshot" },
    { L"dlg.snap_open_filter",   L"支持的快照 (*.ssx;*.sns;*.du)", L"Supported Snapshots (*.ssx;*.sns;*.du)" },
    { L"dlg.snap_filter_ssx",    L"NeoSniffer 快照 (*.ssx)",       L"NeoSniffer Snapshot (*.ssx)" },
    { L"dlg.snap_filter_compressed", L"NeoSniffer 快照（压缩，*.ssx）", L"NeoSniffer Snapshot (Compressed, *.ssx)" },
    { L"dlg.snap_filter_uncompressed", L"NeoSniffer 快照（兼容旧版，*.ssx）", L"NeoSniffer Snapshot (Legacy Compatible, *.ssx)" },
    { L"dlg.snap_filter_sns",    L"SpaceSniffer 快照 (*.sns)",     L"SpaceSniffer Snapshot (*.sns)" },
    { L"dlg.snap_filter_du",     L"DU 文本 (*.du)",                L"DU Text (*.du)" },
    { L"dlg.export_filter_txt",  L"文本 (*.txt)",                  L"Text (*.txt)" },
    { L"dlg.export_filter_csv",  L"CSV (*.csv)",                   L"CSV (*.csv)" },
    { L"dlg.export_filter_all",  L"所有文件 (*.*)",                L"All Files (*.*)" },
    { L"export.no_view",         L"当前没有可导出的视图。",        L"There is no active view to export." },
    { L"export.fail_msg",        L"导出失败:\n",                   L"Export failed:\n" },
    { L"export.cfg_not_found",   L"找不到导出配置: ",              L"Export configuration not found: " },
    { L"export.format",          L"格式",                          L"Format" },
    { L"export.sort",            L"排序",                          L"Sort by" },
    { L"export.sort.size",       L"↓ 大小",                        L"↓ Size" },
    { L"export.sort.modified",   L"↓ 日期",                        L"↓ Date" },
    { L"export.hierarchy",       L"树状结构",                      L"Tree structure" },
    { L"export.modified",        L"包含修改时间",                  L"Include modified time" },
    { L"export.depth",           L"目录深度",                      L"Directory depth" },
    { L"export.save",            L"导出",                          L"Export" },
    { L"export.open_folder_failed", L"无法打开导出目录: ",          L"Could not open export folder: " },

    { L"cfg.type_hints", L"目录类型折角与图例", L"Type corners and legend" },
    { L"type.other", L"未分类", L"Unclassified" },
    { L"type.video", L"视频", L"Video" },
    { L"type.audio", L"音频", L"Audio" },
    { L"type.image", L"图片", L"Pictures" },
    { L"type.docs", L"文档", L"Documents" },
    { L"type.archive", L"压缩包与镜像", L"Archives & images" },
    { L"type.apps", L"程序与系统", L"Apps & system" },
    { L"type.more", L"更多类型", L"More types" },
    { L"type.hint", L"单击锁定或取消高亮 · Esc 清除\nCtrl + 单击添加到过滤栏，按 Enter 应用", L"Click to pin or unpin · Esc to clear\nCtrl+click to add to the filter, Enter to apply" },
    { L"type.ambiguous", L"请先为此分类设置唯一且不含分号的名称", L"Give this type a unique name without semicolons first" },

    // ---- treemap tooltip ----
    { L"tip.disk_size",          L"磁盘占用 ",                     L"Disk " },
    { L"tip.logical_size",       L" · 逻辑大小 ",                  L" · Logical " },
    { L"tip.children_suffix",    L" 个子项",                       L" items" },
    { L"tip.free_desc",          L"卷上的剩余可用空间",            L"Available free space on volume" },
    { L"tip.unknown_desc",       L"未统计或系统保留的空间（可能需要管理员权限）", L"Unmeasured or system-reserved space (may require admin privileges)" },
    { L"tip.space_size",         L"空间大小 ",                     L"Space " },
    { L"tip.modified",           L"修改时间 ",                     L"Modified " },
    { L"tip.age_open",           L"（年龄 ",                       L" (Age " },
    { L"tip.age_close",          L"）",                            L")" },
    { L"tip.age_prefix",         L"年龄 ",                         L"Age " },
    { L"tip.age.just_now",       L"刚刚",                          L"just now" },
    { L"tip.age.min",            L" 分钟",                         L" min" },
    { L"tip.age.hour",           L" 小时",                         L" hr" },
    { L"tip.age.day",            L" 天",                           L" d" },
    { L"tip.age.month",          L" 个月",                         L" mo" },
    { L"tip.age.year",           L" 年",                           L" yr" },
    { L"tip.age.year_space",     L" 年 ",                          L" yr " },

    // ---- settings dialog: tabs & page titles ----
    { L"cfg.tab.general",        L"常规",                        L"General" },
    { L"cfg.tab.scanning",       L"扫描",                        L"Scanning" },
    { L"cfg.tab.treemap",        L"树图",                        L"Treemap" },
    { L"cfg.tab.classes",        L"文件分类",                    L"File Types" },
    { L"cfg.tab.about",          L"关于",                        L"About" },

    // ---- settings dialog: group headers ----
    { L"cfg.grp.theme",          L"主题与语言",                  L"Theme & Language" },
    { L"cfg.grp.integration",    L"系统集成",                    L"Windows Integration" },
    { L"cfg.grp.scanning",       L"扫描方式",                    L"Scan Method" },
    { L"cfg.grp.system",         L"权限",                        L"Permissions" },
    { L"cfg.grp.display",        L"显示内容",                    L"Display" },
    { L"cfg.grp.layout",         L"布局与动画",                  L"Layout & Animation" },
    { L"cfg.grp.colors",         L"色块配色",                    L"Tile Colors" },
    { L"cfg.grp.advanced",       L"高级",                        L"Advanced" },

    // ---- settings dialog: row labels ----
    { L"cfg.min_elem_size",      L"最小元素尺寸",                  L"Min element size" },
    { L"cfg.init_detail",        L"初始细节层级",                  L"Initial detail level" },
    { L"cfg.font_size",          L"区块字体大小",                  L"Tile font size" },
    { L"cfg.proportions",        L"区块比例偏移",                  L"Tile proportion bias" },
    { L"cfg.level_contrast",     L"层级亮度对比",                  L"Level brightness contrast" },
    { L"cfg.border_contrast",    L"边框对比度",                    L"Border contrast" },
    { L"cfg.refresh_delay",      L"刷新延迟",                      L"Refresh delay" },
    { L"cfg.zoom_time",          L"缩放动画时长",                  L"Zoom animation duration" },
    { L"cfg.real_zoom",          L"启用真实缩放动画",              L"Enable real zoom" },
    { L"cfg.dyna_smooth",        L"启用缩放动画",                  L"Enable zoom animation" },
    { L"cfg.scan_ads",           L"扫描备用数据流 (ADS)",          L"Scan Alternate Data Streams" },
    { L"cfg.use_mft",            L"优先使用 NTFS MFT 直读",       L"Prefer direct NTFS scans" },
    { L"cfg.use_mft.note",       L"需要管理员权限，仅用于本机 NTFS。", L"Requires administrator access and local NTFS." },
    { L"cfg.admin.note",         L"下次启动时生效。扫描映射的网络驱动器请使用普通模式。", L"Applies on next launch. Use standard mode for mapped network drives." },
    { L"cfg.colors.note",        L"树图会根据主题调整色块明度，以保持文字清晰。", L"Tile lightness adapts to the theme to keep text readable." },
    { L"cfg.hide_admin_hint",    L"隐藏管理员运行提示",            L"Hide administrator prompt" },
    { L"cfg.always_admin",       L"始终以管理员身份运行",          L"Always run as administrator" },
    { L"cfg.shell_integration",  L"资源管理器右键菜单",          L"Explorer context menu" },
    { L"cfg.shell_registered",   L"已注册",                        L"Registered" },
    { L"cfg.shell_other",        L"其他注册",                      L"Other registration" },
    { L"cfg.shell_cleanup",      L"强制取消注册",                  L"Force Unregister" },
    { L"cfg.shell_cleanup_pending", L"确定后移除",                  L"Remove on OK" },
    { L"cfg.shortcuts",          L"快捷方式",                      L"Shortcuts" },
    { L"cfg.shortcut_start",     L"创建开始快捷方式",              L"Create Start Shortcut" },
    { L"cfg.shortcut_desktop",   L"创建桌面快捷方式",               L"Create Desktop Shortcut" },
    { L"cfg.shortcut_working",   L"正在处理…",                      L"Working…" },
    { L"cfg.shortcut_created",   L"已创建快捷方式。",               L"Shortcut created." },
    { L"cfg.shortcut_exists",    L"同名项目已存在，原文件已保留。如需创建新快捷方式，请先移走或重命名现有项目。", L"An item with this name already exists and was kept. To create a new shortcut, move or rename the existing item first." },
    { L"cfg.shortcut_failed",    L"无法创建快捷方式。",             L"Could not create the shortcut." },
    { L"cfg.shell_reg_failed_prefix", L"注册失败(错误码 ",         L"Registration failed (error " },
    { L"cfg.shell_reg_failed_suffix", L")",                        L")" },
    { L"cfg.show_free",          L"显示可用空间",                  L"Show free space" },
    { L"cfg.show_unknown",       L"显示未知空间",                  L"Show unknown space" },
    { L"cfg.use_sorting",        L"按体积大小排序",                L"Sort items by size" },
    { L"cfg.log_popup",          L"自动弹出日志窗口",              L"Auto-popup log window" },
    { L"cfg.log_issue",          L"记录访问异常",                  L"Log access issues" },
    { L"cfg.log_warning",        L"记录警告信息",                  L"Log warnings" },
    { L"cfg.tip_date",           L"提示中显示修改日期",            L"Show modified date in tooltip" },
    { L"cfg.tip_age",            L"提示中显示文件年龄",            L"Show file age in tooltip" },
    { L"cfg.dark_mode",          L"深色主题",                      L"Dark theme" },
    { L"cfg.theme",              L"主题",                          L"Theme" },
    { L"cfg.theme.auto",         L"跟随系统",                      L"System" },
    { L"cfg.theme.dark",         L"深色",                          L"Dark" },
    { L"cfg.theme.light",        L"浅色",                          L"Light" },
    { L"cfg.language",           L"语言",                          L"Language" },
    { L"cfg.init_style",         L"文件着色",                    L"File coloring" },
    { L"cfg.treemap_renderer",   L"矩形图渲染（重启生效）",         L"Renderer (after restart)" },
    { L"cfg.color.drive",        L"驱动器颜色",                    L"Drive color" },
    { L"cfg.color.folder",       L"文件夹颜色",                    L"Folder color" },
    { L"cfg.color.file",         L"文件颜色",                      L"File color" },
    { L"cfg.color.free",         L"可用空间颜色",                  L"Free space color" },
    { L"cfg.color.unknown",      L"未知空间颜色",                  L"Unknown space color" },

    // ---- settings dialog: segmented labels, table & buttons ----
    { L"cfg.lang.auto",          L"跟随系统",                      L"System" },
    { L"cfg.lang.zh",            L"中文",                          L"中文" },
    { L"cfg.lang.en",            L"English",                       L"English" },
    { L"cfg.style.flat",         L"统一颜色",                    L"Single color" },
    { L"cfg.style.classes",      L"按类型",                      L"By type" },
    { L"cfg.enabled",            L"已启用",                        L"Enabled" },
    { L"cfg.disabled",           L"已禁用",                        L"Disabled" },
    { L"cfg.btn.add",            L"新增",                          L"Add" },
    { L"cfg.btn.delete",         L"删除",                          L"Delete" },
    { L"cfg.btn.restore_defaults", L"恢复默认",                    L"Restore Defaults" },
    { L"cfg.file.import",        L"导入…",                         L"Import…" },
    { L"cfg.file.export",        L"导出…",                         L"Export…" },
    { L"cfg.file.importing",     L"正在导入…",                     L"Importing…" },
    { L"cfg.file.exporting",     L"正在导出…",                     L"Exporting…" },
    { L"cfg.file.import_title",  L"导入配置文件",                  L"Import configuration" },
    { L"cfg.file.export_title",  L"导出配置文件",                  L"Export configuration" },
    { L"cfg.file.filter",        L"配置文件 (*.xml)",              L"Configuration files (*.xml)" },
    { L"cfg.file.picker_failed", L"无法打开文件选择窗口。",        L"Could not open the file picker." },
    { L"cfg.file.start_failed",  L"无法启动配置文件操作。",        L"Could not start the configuration file operation." },
    { L"cfg.file.import_confirm", L"用导入的配置替换当前设置草稿？点击设置窗口中的“确定”后保存。", L"Replace your pending settings with the imported configuration? Click OK in Settings to save it." },
    { L"cfg.file.import_failed", L"无法读取可用的配置。请选择小于或等于 16 MB 的 NeoSniffer 配置 XML。", L"Could not read a valid configuration. Choose a NeoSniffer configuration XML file of 16 MB or less." },
    { L"cfg.file.export_active", L"请选择其他文件。当前配置文件需通过设置窗口中的“确定”保存。", L"Choose another file. Click OK in Settings to save the active configuration file." },
    { L"cfg.file.export_failed", L"无法写入配置文件。请检查目标目录的权限和可用空间。", L"Could not write the configuration. Check permissions and free space in the destination folder." },
    { L"cfg.file.restore_confirm", L"将设置草稿恢复为默认值？资源管理器右键菜单选项会保留。点击设置窗口中的“确定”后保存。", L"Restore the settings draft to defaults? The Explorer context menu selection will be kept. Click OK in Settings to save." },
    { L"cfg.classes.desc",       L"按扩展名对文件分组，用于在树图中着色和筛选。", L"Group files by extension for treemap coloring and filtering." },
    { L"cfg.classes.hint",       L"双击单元格编辑 · 点击色块改色",  L"Double-click to edit · Click a swatch" },
    { L"cfg.classes.col.name",   L"名称",                          L"Name" },
    { L"cfg.classes.col.ext",    L"扩展名",                        L"Extensions" },
    { L"cfg.classes.col.color",  L"颜色",                          L"Color" },
    { L"cfg.classes.empty",      L"暂无文件分类，点击“新增”创建。", L"No file types. Click Add to create one." },
    { L"cfg.classes.new_name",   L"新分类",                        L"New Class" },
    { L"cfg.classes.restore_confirm", L"恢复内置文件分类？当前分类规则将被替换。", L"Restore the built-in file types? This replaces the current rules." },
    { L"cfg.btn.ok",             L"确定",                          L"OK" },
    { L"cfg.btn.cancel",         L"取消",                          L"Cancel" },

    // ---- about text ----
    { L"about.heading",      L"NeoSniffer",                                L"NeoSniffer" },
    { L"about.license",      L"MIT License · v" NEOSNIFFER_VERSION_TEXT, L"MIT License · v" NEOSNIFFER_VERSION_TEXT },
    { L"about.check_update", L"检查更新",                         L"Check for updates" },
    { L"about.checking",     L"正在检查…",                         L"Checking…" },
    { L"about.up_to_date",   L"当前版本已是最新版本。",             L"NeoSniffer is up to date." },
    { L"about.no_update_asset", L"最新发布没有适用于当前架构的便携包。", L"The latest release has no package for this architecture." },
    { L"about.update_start_failed", L"无法启动更新检查，请重试。", L"Could not start the update check. Try again." },
    { L"about.update_failed",
      L"无法检查更新。请检查网络连接。旧版 Windows 可能无法通过 HTTPS 访问 GitHub。\n\n也可以在浏览器中打开 GitHub Releases 手动查看。",
      L"Could not check for updates. Check your network connection. Older versions of Windows may have trouble connecting to GitHub over HTTPS.\n\nYou can also check GitHub Releases in a browser." },
    { L"about.update_open_failed", L"Windows 无法打开发布页面。",   L"Windows could not open the release page." },
    { L"about.repo_label",   L"项目仓库",                        L"Project repository" },
    { L"about.repo_url",     L"https://github.com/yssite/neosniffer", L"https://github.com/yssite/neosniffer" },
    { L"about.config_path",  L"配置文件",                        L"Configuration file" },
    { L"about.mcp_path",     L"MCP 程序",                        L"MCP executable" },
    { L"about.mcp_missing",  L"当前目录没有找到 MCP 程序。",      L"MCP executable not found beside NeoSniffer." },
    { L"about.open",         L"打开仓库",                        L"Open repository" },
    { L"about.edit",         L"打开文件",                        L"Open file" },
    { L"about.edit_failed",  L"Windows 无法打开配置文件。",        L"Windows could not open the configuration file." },
    { L"about.copy",         L"复制路径",                        L"Copy path" },
    { L"about.copied",       L"已复制",                          L"Copied" },
    { L"about.body",         L"轻量 Windows 磁盘空间分析工具，兼容 SpaceSniffer 快照，并提供独立的只读 MCP 服务。如果觉得好用，请点亮 Star 支持！", L"Lightweight Windows disk space analyzer with SpaceSniffer snapshot support and a separate read-only MCP server. If you find it useful, please Star it to support!" },

};

} // namespace

void Init(const std::wstring& setting)
{
    if (_wcsicmp(setting.c_str(), L"zh") == 0)
    {
        g_lang = Lang::Zh;
        return;
    }
    if (_wcsicmp(setting.c_str(), L"en") == 0)
    {
        g_lang = Lang::En;
        return;
    }
    // "auto" or any unrecognized value: follow system UI language
    LANGID lid = GetUserDefaultUILanguage();
    g_lang = (PRIMARYLANGID(lid) == LANG_CHINESE) ? Lang::Zh : Lang::En;
}

Lang Current()
{
    return g_lang;
}

const wchar_t* T(const wchar_t* key)
{
    if (!key) return L"";
    for (const auto& e : kTable)
    {
        if (wcscmp(e.key, key) == 0)
        {
            if (g_lang == Lang::En)
            {
                // P1: never leak Chinese or return empty string in English mode.
                return (e.en && e.en[0] != L'\0') ? e.en : key;
            }
            if (e.zh && e.zh[0] != L'\0') return e.zh;
            if (e.en && e.en[0] != L'\0') return e.en;
            return key;
        }
    }
    // Unknown key: return key itself so English mode never gets Chinese or an empty label.
    return key;
}

std::wstring DescribeScanIssue(const ScanDiagnostic& diagnostic)
{
    const wchar_t* key = nullptr;
    switch (diagnostic.issue)
    {
        case ScanIssue::None: return {};
        case ScanIssue::EmptyTarget: key = L"scan.issue.empty"; break;
        case ScanIssue::NonNtfs: key = L"scan.issue.non_ntfs"; break;
        case ScanIssue::LocalVolumeRequired: key = L"scan.issue.local_volume"; break;
        case ScanIssue::OpenVolume: key = L"scan.issue.open_volume"; break;
        case ScanIssue::VolumeData: key = L"scan.issue.volume_data"; break;
        case ScanIssue::RecordLayout: key = L"scan.issue.record_layout"; break;
        case ScanIssue::MftRuns: key = L"scan.issue.mft_runs"; break;
        case ScanIssue::MftCoverage: key = L"scan.issue.mft_coverage"; break;
        case ScanIssue::MftRead: key = L"scan.issue.mft_read"; break;
        case ScanIssue::MftRecord: key = L"scan.issue.mft_record"; break;
        case ScanIssue::MftAttributeList: key = L"scan.issue.mft_attrlist"; break;
        case ScanIssue::MftExtension: key = L"scan.issue.mft_extension"; break;
        case ScanIssue::MftRoot: key = L"scan.issue.mft_root"; break;
        case ScanIssue::MftScope: key = L"scan.issue.mft_scope"; break;
        case ScanIssue::MftTotals: key = L"scan.issue.mft_totals"; break;
        case ScanIssue::DirectoryOpen: key = L"scan.issue.dir_open"; break;
        case ScanIssue::DirectoryRead: key = L"scan.issue.dir_read"; break;
    }
    std::wstring reason = T(key);
    if (diagnostic.record >= 0)
        reason += L" · " + std::wstring(T(L"log.mft_record")) + std::to_wstring(diagnostic.record);
    if (diagnostic.error != ERROR_SUCCESS)
    {
        reason += L" (Win32 " + std::to_wstring(diagnostic.error) + L")";
        wchar_t systemMessage[512]{};
        if (FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS |
                           FORMAT_MESSAGE_MAX_WIDTH_MASK, nullptr, diagnostic.error, 0,
                           systemMessage, _countof(systemMessage), nullptr))
            reason += L" " + Trim(systemMessage);
    }
    return reason;
}

} // namespace ss::i18n
