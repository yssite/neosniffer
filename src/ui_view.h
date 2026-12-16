#pragma once
#include "ui_live.h"
#include "ui_legend.h"
#include "ui_treemap.h"

namespace ss::ui {

// Worker inputs and results outlive their tab when a scan is cancelled.
struct ScanJob
{
    Tree tree;
    ScanProgress progress;
    std::wstring error;
    std::wstring path;
    ScanOptions opt{};
    bool snapshot = false;
    FileClasses classes;
    bool usedMft = false;
    unsigned classesRevision = 0;
    std::atomic<bool> done{ false };
    bool succeeded = false;
    HANDLE thread = nullptr;

    ~ScanJob() { if (thread) { progress.RequestCancel(); Join(); } }

    bool Ready() const { return done.load(std::memory_order_acquire); }

    void Join()
    {
        if (thread)
        {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
            thread = nullptr;
        }
    }

    static DWORD WINAPI WorkerProc(LPVOID param);
};

inline constexpr UINT kTreeJobReady = WM_APP + 1;

struct TreeJob
{
    HWND notify = nullptr;
    HANDLE thread = nullptr;
    std::atomic<bool> cancelled{false};
    std::atomic<bool> ready{false};
    std::function<void(TreeJob&)> work;
    std::function<void(TreeJob&)> finish;

    ~TreeJob()
    {
        if (thread)
        {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
        }
    }

    static DWORD WINAPI Run(void* param)
    {
        auto& job = *static_cast<TreeJob*>(param);
        job.work(job);
        job.ready.store(true, std::memory_order_release);
        PostMessageW(job.notify, kTreeJobReady, 0, 0);
        return 0;
    }
};

struct CrumbHit
{
    uint32_t node = Node::kNone;
    RECT rect{};
    std::wstring text;
    bool clickable = false;
};

struct ViewState
{
    HWND hwnd = nullptr;
    HWND canvas = nullptr;
    bool canvasTimer = false;
    TreemapRenderer renderer;
    HWND editFilter = nullptr;
    std::wstring path;
    std::wstring title;
    std::wstring status;
    struct { int64_t files = 0, folders = 0; } counts;
    uint64_t incompleteDirectories = 0;
    bool mayHaveTags = false;
    std::vector<std::wstring> refreshFocus;
    std::shared_ptr<Tree> tree = std::make_shared<Tree>();
    std::shared_ptr<Projection> filtered;
    TreeJob* filterJob = nullptr;
    TreeJob* typeJob = nullptr;
    std::shared_ptr<const TypeIndex> types;
    TypeLegend legend;
    void DropTypes();
    FolderTypes FocusTypes() const { return types ? types->Find(focus) : FolderTypes{}; }
    bool usingFiltered = false;
    bool isSnapshot = false;
    bool scanCancelled = false;
    bool scanFailed = false;
    std::wstring scanError;
    uint32_t focus = 0;
    uint32_t selected = Node::kNone;
    uint32_t hover = Node::kNone;
    std::vector<uint32_t> back, forward;
    std::vector<TreemapBox> boxes;
    int mouseX = -1, mouseY = -1;
    bool trackingMouse = false;
    bool scanning = false;
    bool usedMft = false;
    std::unique_ptr<ScanJob> scanJob;
    std::shared_ptr<DirectoryWatch> watch;
    bool liveStale = false;
    unsigned layoutRevision = 0;
    std::wstring scanStats;
    int mftPercent = -1;
    double scanStartMs = 0.0;
    double lastStatsUpdateMs = 0.0;
    RECT rcProgressBar{};
    RECT rcScanStats{};
    int lastW = -1, lastH = -1;
    bool filterVisible = false;
    bool filterFocused = false;
    std::wstring filterText;     // Last submitted expression, independent of the EDIT draft.
    std::wstring displayedFilter; // Expression belonging to the currently displayed projection.
    RECT rcFilterLabel{};
    RECT rcFilterEditBox{};
    RECT rcFilterApply{};
    RECT rcFilterClear{};
    RECT rcFilterPillClear{};
    int filterHoverBtn = 0;      // 1=apply, 2=clear, 3=pillClear
    int filterPressBtn = 0;
    std::vector<CrumbHit> crumbHits;
    int crumbHoverIdx = -1;
    RECT rcStateAction{};
    bool stateActionHover = false;
    bool stateActionPressed = false;

    TreeView ActiveTree() const { return {*tree, filtered.get()}; }
    bool HasLiveTags() const;
    void RememberFocus();
    void RestoreFocus();
    void SetProjection(std::shared_ptr<Projection> result);

    struct LiveUpdate { bool changed = false, layout = false, refilter = false; };
    LiveUpdate ApplyRemovals(const DirectoryChanges& changes);
};

Tree& EditTree(std::shared_ptr<Tree>& tree);
void CancelFilter(ViewState* view);
void StopLiveWatch(ViewState* view);
std::wstring FormatViewCounts(int64_t files, int64_t folders);
void FormatViewStatus(ViewState* view);
void UpdateViewStatus(ViewState* view);

} // namespace ss::ui
