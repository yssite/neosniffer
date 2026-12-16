// NeoSniffer — core model, scanner, features (independent native Win32 reimplementation,
// compatible with SpaceSniffer 1.3.0.2 filter/export/snapshot/config formats).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <strsafe.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <atomic>
#include <map>
#include "core_storage.h"

namespace ss {

inline constexpr int kDefaultZoomTimeMs = 220;
inline constexpr int kDefaultLevelContrast = 25;
inline constexpr COLORREF kDefaultFileColor = RGB(0x43, 0x7C, 0xB6);

// ---------------------------------------------------------------- node model
enum class Kind : uint8_t { Detached = 0, Drive = 1, Folder = 2, File = 3, FreeSpace = 4, Unknown = 5, Missing = 6 };

// Synthetic attribute for named data streams detected on files (also persisted in SSX).
inline constexpr DWORD kHasNamedStream = 0x80000000u;

struct Node
{
    uint32_t nameOff = 0;      // offset into Tree::names (wchar units)
    uint16_t nameLen = 0;
    uint8_t  kind = (uint8_t)Kind::File;
    uint8_t  tag = 0;
    int16_t  group = -1;
    bool     linked = false;   // member of Tree::HardLinks()
    uint32_t parent = kNone;
    uint32_t firstChild = kNone;
    uint32_t nextSibling = kNone;
    int64_t  size = 0;         // logical bytes
    int64_t  disk = 0;         // allocated bytes
    FILETIME created{}, modified{}, accessed{};
    DWORD    attrs = 0;
    uint32_t childCount = 0;   // Immediate entries. Uses the existing tail padding.

    static constexpr uint32_t kNone = 0xFFFFFFFFu;
    bool IsFile() const { return kind == (uint8_t)Kind::File; }
    bool IsFolder() const { return kind == (uint8_t)Kind::Folder || kind == (uint8_t)Kind::Drive; }
    bool IsUnknownSpace() const { return kind == (uint8_t)Kind::Unknown || kind == (uint8_t)Kind::Missing; }
    bool IsVirtual() const { return kind >= (uint8_t)Kind::FreeSpace; }
};

inline int64_t AddBytes(int64_t total, int64_t bytes)
{
    return total + std::clamp(bytes, int64_t{0}, INT64_MAX - total);
}

struct ScanProgress;
struct Tree
{
    struct HardLink { uint32_t group; int64_t bytes; };
    int64_t files = 0, folders = 0;
    TreePages<Node> nodes;
    NamePool names;
    // Published link groups are immutable. A detached name is ignored by
    // Attached(), just like a detached node in the arena.
    using LinkMap = std::map<uint32_t, HardLink>;
private:
    std::shared_ptr<LinkMap> links_ = std::make_shared<LinkMap>();
    bool AssignLinks(ScanProgress* progress, bool afterPrune);
public:
    const LinkMap& HardLinks() const { return *links_; }
    void RegisterLink(uint32_t node, HardLink link)
    {
        if (links_.use_count() != 1) links_ = std::make_shared<LinkMap>(*links_);
        links_->try_emplace(node, link);
        nodes.edit(node).linked = true;
    }

    uint32_t root = Node::kNone;
    int bytesPerCluster = 4096;
    std::wstring rootPath;
    std::wstring volumeFs;
    int64_t volumeTotal = 0;
    int64_t volumeFree = 0;

    std::wstring_view NameView(uint32_t i) const
    {
        if (i >= nodes.size()) return {};
        const Node& n = nodes[i];
        return names.View(n.nameOff, n.nameLen);
    }
    std::wstring Name(uint32_t i) const { return std::wstring(NameView(i)); }
    void SetName(Node& n, std::wstring_view s)
    {
        n.nameLen = static_cast<uint16_t>(std::min<size_t>(s.size(), 65535));
        n.nameOff = names.Append(s.substr(0, n.nameLen));
    }
    bool Valid(uint32_t i) const { return i != Node::kNone && i < nodes.size(); }
    uint32_t AddNode(uint32_t parent, std::wstring_view name, Kind kind)
    {
        Node n;
        n.kind = (uint8_t)kind;
        n.parent = parent;
        files += n.IsFile();
        folders += n.IsFolder();
        SetName(n, name);
        nodes.push_back(n);
        uint32_t idx = (uint32_t)nodes.size() - 1;
        if (Valid(parent))
        {
            // O(1) prepend; sibling order is not significant (views sort by size)
            Node& p = nodes.edit(parent);
            nodes.edit(idx).nextSibling = p.firstChild;
            p.firstChild = idx;
            ++p.childCount;
        }
        return idx;
    }
    std::wstring Path(uint32_t i) const;
    int Depth(uint32_t i) const;
    bool Aggregate(ScanProgress* progress = nullptr); // false if cancelled
    struct Removed { int64_t files = 0, folders = 0; bool chargedLinkRemoved = false; };
    Removed Prune(const std::vector<std::wstring>& relativePaths, bool dropEmptyFolders = false);
    bool Attached(uint32_t node) const;
    uint32_t FindChild(uint32_t parent, const std::wstring& name) const;
    void ApplyGroups(const struct FileClasses& fc, ScanProgress* progress = nullptr);
    void Clear() { *this = Tree{}; }
};

// ---------------------------------------------------------------- volume info
struct VolumeInfo
{
    std::wstring root;
    std::wstring fs;
    std::wstring label;
    bool isNtfs = false;
    int  bytesPerCluster = 4096;
    int  bytesPerSector = 512;
    int64_t total = 0;
    int64_t free = 0;
};

VolumeInfo QueryVolume(const std::wstring& path);
int64_t AlignToCluster(int64_t v, int cluster_size);

// ---------------------------------------------------------------- scanner
struct ScanOptions
{
    enum Mode { Auto, Fast, Mft } mode = Auto;
    bool scanAds = false;
    int  threads = 0;             // 0 = auto
    bool includePseudo = true;
};

enum class ScanIssue {
    None, EmptyTarget, NonNtfs, LocalVolumeRequired, OpenVolume, VolumeData, RecordLayout,
    MftRuns, MftCoverage, MftRead, MftRecord, MftAttributeList, MftExtension, MftRoot, MftScope,
    MftTotals, DirectoryOpen, DirectoryRead
};

struct ScanDiagnostic {
    ScanIssue issue = ScanIssue::None;
    DWORD error = ERROR_SUCCESS;
    int64_t record = -1;
};

struct ScanProgress
{
    enum class Stage : LONG { Preparing, ReadingMft, BuildingTree, Enumerating, PreparingResults };

    volatile LONG64 files = 0;
    volatile LONG64 dirs = 0;
    volatile LONG64 bytes = 0;
    volatile LONG64 mftBytesDone = 0;
    volatile LONG64 mftBytesTotal = 0;
    volatile LONG stage = static_cast<LONG>(Stage::Preparing);
    volatile LONG cancelRequested = 0;
    // Read these fields after the scan worker has completed.
    ScanDiagnostic mftIssue, directoryIssue;
    uint64_t incompleteDirectories = 0;
    std::wstring firstIncompleteDirectory;
    DWORD firstDirectoryError = ERROR_SUCCESS;

    Stage GetStage() { return static_cast<Stage>(InterlockedCompareExchange(&stage, 0, 0)); }
    void SetStage(Stage value) { InterlockedExchange(&stage, static_cast<LONG>(value)); }
    bool CancellationRequested() { return InterlockedCompareExchange(&cancelRequested, 0, 0) != 0; }
    void RequestCancel() { InterlockedExchange(&cancelRequested, 1); }
};

// Runs a scan of `path` into `out`. `progress` may be null.
bool ScanPath(const std::wstring& path, const ScanOptions& opt, Tree& out,
              ScanProgress* progress, bool* usedMft);

bool CanReadVolume(const std::wstring& path);
void EnableBackupPrivilege();

// ---------------------------------------------------------------- formatting
std::wstring FmtSize(int64_t bytes);
std::wstring FmtCount(int64_t n);
std::wstring FmtDate(const FILETIME& ft);
std::wstring FmtDateTime(const FILETIME& ft);
std::wstring FmtAge(const FILETIME& ft);
std::wstring FmtPercent(int64_t part, int64_t total);
int64_t FileTimeToSeconds(const FILETIME& ft);
std::wstring AttrFlags(DWORD attrs);
std::wstring Lowercase(std::wstring s);
std::wstring Trim(const std::wstring& s);
// Normalizes slashes and adds \\?\ (or \\?\UNC\) prefix for extended-length Win32 paths.
std::wstring ToLongPath(const std::wstring& path);
bool IsWholeVolumePath(const std::wstring& path);
bool WildcardMatch(std::wstring_view text, std::wstring_view pattern);

// ---------------------------------------------------------------- file classes
struct FileClass
{
    std::wstring name;
    std::vector<std::wstring> extensions;
    COLORREF color = RGB(0x80, 0x80, 0x80);
    bool operator==(const FileClass&) const = default;
};
struct FileClasses
{
    std::vector<FileClass> items;
    static FileClasses Default();
    int IndexOf(std::wstring_view ext) const;
    int IndexOfName(const std::wstring& name) const;
};

// ---------------------------------------------------------------- config
struct ExportConfig
{
    std::wstring name;
    std::wstring preferredFileName = L"NeoSniffer-export";
    std::wstring preferredExtension = L".txt";
    std::wstring blockSorting = L"folders";
    std::wstring fineSorting = L"size";
    bool fineDescending = true;
    bool builtIn = false;
    std::wstring script;
};

struct AppConfig
{
    int refreshDelayMs = 50;
    int zoomTimeMs = kDefaultZoomTimeMs;
    bool useRealZoom = false;
    bool useDynaSmooth = true;
    bool treemapDirect2D = true;
    int minElementSizePx = 10;
    int initialDetailLevel = 3;
    int fontSize = 8;
    int proportions = 0;
    int levelContrast = kDefaultLevelContrast;
    int borderContrast = 10;
    bool showFreeSpace = false;
    bool showUnknownSpace = true;
    bool useSorting = true;
    bool scanAds = false;
    bool darkMode = true;
    bool followSystemTheme = true;
    bool useMftScanner = true;
    bool hideAdminHint = false;
    bool alwaysRunAsAdmin = false;
    bool shellIntegration = false;
    std::wstring language = L"auto";   // "auto" | "zh" | "en"
    bool showTypeHints = true;
    bool showTooltipDate = true;
    bool showTooltipAge = true;
    bool mouseHover = true;
    bool logPopup = true;
    bool logIssue = true;
    bool logWarning = true;
    std::wstring initialStyle = L"File Classes";
    COLORREF driveColor = RGB(0x2D, 0x6C, 0xA2);
    COLORREF folderColor = RGB(0x4A, 0x7E, 0xBB);
    COLORREF fileColor = kDefaultFileColor;
    COLORREF freeColor = RGB(0x2F, 0x5D, 0x3A);
    COLORREF unknownColor = RGB(0x5A, 0x4A, 0x2F);
    std::vector<ExportConfig> exports;
    FileClasses classes;
    std::wstring path;

    static AppConfig Default();
    static AppConfig LoadPortable();
    bool Load(const std::wstring& path, size_t maxBytes = 256u * 1024 * 1024);
    bool Save() const;
};

// ---------------------------------------------------------------- filter
struct FilterTerm
{
    enum Target { FileName, FolderName, Size, LogicalSize, Age, Tag, Attr, FileClass } target = FileName;
    bool negate = false;
    std::wstring mask;
    bool greater = true;
    int64_t threshold = 0;
    int ageSource = 0;             // 0 modified, 1 created, 2 accessed
    int tagMask = 0;
    bool tagAny = false;
    DWORD attrMask = 0, attrNotMask = 0;
    std::wstring className;
    bool unclassified = false;
};

struct FilterExpr
{
    std::vector<FilterTerm> terms;
    // Only for a tree classified with the same rules. Raw snapshots and
    // callers that have not run ApplyGroups resolve extensions on demand.
    bool useAssignedGroups = false;
    bool empty() const { return terms.empty(); }
    bool Uses(FilterTerm::Target target) const;
    static FilterExpr Parse(const std::wstring& text);
    bool Matches(const Tree& t, uint32_t node, const FileClasses& fc) const;
};

// A filtered index owns only its visible topology and the values that can
// differ from the scan. Rows are in preorder, with the same sibling order as
// the original prepend-based projection. Indices survive live deletions.
struct Projection
{
    struct Row { uint32_t source, parent, nextSibling, detail; };
    struct Detail { int64_t size, disk; uint32_t firstChild, childCount; };
    TreePages<Row> rows;
    TreePages<Detail> details;
    std::vector<uint32_t> links;
    std::wstring rootName;
    int64_t files = 0, folders = 0;

    Tree::Removed Prune(const Tree& source, const std::vector<std::wstring>& paths);
    bool AssignLinks(const Tree& source, const std::atomic<bool>* cancelled = nullptr);
};

// Borrowed for one synchronous operation. Background tasks retain both owners.
struct TreeView
{
    struct Nodes
    {
        const Tree& source;
        const Projection* filter;
        size_t size() const { return filter ? filter->rows.size() : source.nodes.size(); }
        uint32_t Source(uint32_t i) const { return filter ? filter->rows[i].source : i; }
        Node operator[](uint32_t i) const;
    } nodes;
    uint32_t root;
    int64_t volumeTotal;

    TreeView(const Tree& tree, const Projection* filter = nullptr)
        : nodes{tree, filter}, root(filter ? (filter->rows.empty() ? Node::kNone : 0) : tree.root),
          volumeTotal(filter ? 0 : tree.volumeTotal) {}
    bool Valid(uint32_t i) const { return i < nodes.size(); }
    bool Attached(uint32_t i) const;
    uint32_t FindChild(uint32_t parent, const std::wstring& name) const;
    std::wstring_view NameView(uint32_t i) const;
    std::wstring Name(uint32_t i) const { return std::wstring(NameView(i)); }
    std::wstring Path(uint32_t i) const { return Valid(i) ? nodes.source.Path(nodes.Source(i)) : L""; }
    int64_t Disk(uint32_t i) const;
};

bool ProjectFilter(const Tree& src, uint32_t node, const FilterExpr& fx, const FileClasses& fc,
                   Projection& out, const std::atomic<bool>* cancelled = nullptr);

// ---------------------------------------------------------------- export
struct ExportResult { bool ok = false; std::wstring message; int64_t bytes = 0; };
ExportResult ExportRun(const TreeView& t, uint32_t root, const ExportConfig& cfg, const FileClasses& fc,
                       const std::wstring& outPath, std::function<void(int64_t,int64_t)> progress);
std::wstring ExportPreview(const TreeView& t, uint32_t root, const ExportConfig& cfg, const FileClasses& fc,
                           size_t maxNodes, size_t maxChars, bool& truncated);

// ---------------------------------------------------------------- snapshot
enum class SnapshotFormat { Ssx, CompressedSsx, Sns };
bool SnapshotCompressionAvailable();
bool SaveSnapshot(const Tree& t, const std::wstring& path, SnapshotFormat format = SnapshotFormat::Ssx);
bool LoadSnapshot(const std::wstring& path, Tree& out, std::wstring& error);

// ---------------------------------------------------------------- equality/dup helpers
struct DuplicateGroup { int64_t size = 0; std::vector<std::wstring> paths; };

} // namespace ss

