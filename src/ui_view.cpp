// Per-tab state transitions. Window painting and command dispatch live in main.cpp.
#include "ui_view.h"
#include "i18n.h"
#include <algorithm>

namespace ss::ui {

DWORD WINAPI ScanJob::WorkerProc(LPVOID param)
{
    auto* job = static_cast<ScanJob*>(param);
    bool ok = !job->progress.CancellationRequested() && (job->snapshot
        ? LoadSnapshot(job->path, job->tree, job->error)
        : ScanPath(job->path, job->opt, job->tree, &job->progress, &job->usedMft));
    if (ok && !job->progress.CancellationRequested())
    {
        job->progress.SetStage(ScanProgress::Stage::PreparingResults);
        job->tree.ApplyGroups(job->classes, &job->progress);
    }
    job->succeeded = ok;
    job->done.store(true, std::memory_order_release);
    return 0;
}

Tree& EditTree(std::shared_ptr<Tree>& tree)
{
    if (tree.use_count() > 1) tree = std::make_shared<Tree>(*tree);
    return *tree;
}

void ViewState::DropTypes()
{
    if (typeJob) typeJob->cancelled.store(true, std::memory_order_relaxed);
    typeJob = nullptr;
    types.reset();
    legend.Reset();
}

void CancelFilter(ViewState* view)
{
    if (!view->filterJob) return;
    view->filterJob->cancelled.store(true, std::memory_order_relaxed);
    view->filterJob = nullptr;
}

std::wstring FormatViewCounts(int64_t files, int64_t folders)
{
    using ss::i18n::T;
    return FmtCount(files) + T(files == 1 ? L"view.status.file" : L"view.status.files") + L" · " +
           FmtCount(folders) + T(folders == 1 ? L"view.status.dir" : L"view.status.dirs");
}

void FormatViewStatus(ViewState* v)
{
    using ss::i18n::T;
    const auto t = v->ActiveTree();
    if (!t.Valid(t.root) || (v->usingFiltered && v->counts.files == 0))
    {
        if (v->usingFiltered && !v->filterText.empty())
            v->status = std::wstring(T(L"status.filtered_prefix")) + FormatViewCounts(0, 0);
        else
            v->status = L"";
        return;
    }
    std::wstring mode = v->isSnapshot ? T(L"view.mode.snap")
                      : (v->usedMft ? T(L"view.mode.mft") : T(L"view.mode.enum"));
    std::wstring prefix = (v->usingFiltered && !v->filterText.empty()) ? T(L"status.filtered_prefix") : L"";
    v->status = prefix + FormatViewCounts(v->counts.files, v->counts.folders) + L" · " + mode;
}

void UpdateViewStatus(ViewState* v)
{
    v->counts.files = v->filtered ? v->filtered->files : v->tree->files;
    v->counts.folders = v->filtered ? v->filtered->folders : v->tree->folders;
    FormatViewStatus(v);
}

void StopLiveWatch(ViewState* v)
{
    if (!v->watch) return;
    v->watch->Stop();
    v->watch.reset();
}

static bool RefreshVolumeSpace(Tree& tree, const ss::ui::DirectoryChanges& changes)
{
    if (!changes.volumeTotal || !tree.Valid(tree.root)) return false;
    bool changed = tree.volumeTotal != changes.volumeTotal || tree.volumeFree != changes.volumeFree;
    tree.volumeTotal = changes.volumeTotal;
    tree.volumeFree = changes.volumeFree;
    const int64_t unknown = changes.volumeTotal - changes.volumeFree - tree.nodes[tree.root].disk;
    uint32_t freeNode = Node::kNone;
    uint32_t unknownNode = Node::kNone;
    for (uint32_t i = tree.nodes[tree.root].firstChild; tree.Valid(i); i = tree.nodes[i].nextSibling)
    {
        if (tree.nodes[i].kind == (uint8_t)Kind::FreeSpace) freeNode = i;
        else if (tree.nodes[i].kind == (uint8_t)Kind::Unknown) unknownNode = i;
    }
    if (!tree.Valid(freeNode))
    {
        freeNode = tree.AddNode(tree.root, L"Free Space", Kind::FreeSpace);
        changed = true;
    }
    tree.nodes.edit(freeNode).size = tree.nodes.edit(freeNode).disk = changes.volumeFree;
    if (unknown > 1024 * 1024 && !tree.Valid(unknownNode))
        unknownNode = tree.AddNode(tree.root, L"Unknown (not yet scanned) Space", Kind::Unknown);
    if (tree.Valid(unknownNode))
    {
        const int64_t bytes = unknown > 1024 * 1024 ? unknown : 0;
        changed |= tree.nodes[unknownNode].disk != bytes;
        tree.nodes.edit(unknownNode).size = tree.nodes.edit(unknownNode).disk = bytes;
    }
    return changed;
}

ViewState::LiveUpdate ViewState::ApplyRemovals(const DirectoryChanges& changes)
{
    Tree& raw = EditTree(tree);
    Tree::Removed visibleRemoved;
    if (filtered)
    {
        if (filtered.use_count() > 1) filtered = std::make_shared<Projection>(*filtered);
        visibleRemoved = filtered->Prune(raw, changes.removed);
    }
    const auto removed = raw.Prune(changes.removed);
    if (!filtered) visibleRemoved = removed;
    const bool volumeChanged = RefreshVolumeSpace(raw, changes);
    if (!removed.files && !removed.folders && !volumeChanged) return {};
    LiveUpdate update;
    update.changed = true;

    // A surviving hard link can cross an allocation threshold in either direction.
    update.refilter = filterJob || (removed.chargedLinkRemoved && usingFiltered &&
                                   FilterExpr::Parse(filterText).Uses(FilterTerm::Size));

    if (!visibleRemoved.files && !visibleRemoved.folders && (!volumeChanged || usingFiltered)) return update;
    if (visibleRemoved.files || visibleRemoved.folders) DropTypes();
    update.layout = true;
    const auto active = ActiveTree();
    while (active.Valid(focus) && !active.Attached(focus))
        focus = active.nodes[focus].parent;
    if (!active.Valid(focus)) focus = active.root;
    if (!active.Attached(selected)) selected = Node::kNone;
    std::erase_if(back, [&](uint32_t i) { return !active.Attached(i); });
    std::erase_if(forward, [&](uint32_t i) { return !active.Attached(i); });
    hover = Node::kNone;
    mouseX = -1;
    crumbHits.clear();
    crumbHoverIdx = -1;
    UpdateViewStatus(this);
    return update;
}

// Node indices are local to a tree. Only remember names across a rescan.
static std::vector<std::wstring> FolderTrail(const TreeView& tree, uint32_t focus)
{
    std::vector<std::wstring> trail;
    while (tree.Valid(focus) && focus != tree.root)
    {
        trail.push_back(tree.Name(focus));
        focus = tree.nodes[focus].parent;
    }
    return trail;
}

static uint32_t RestoreFolder(const TreeView& tree, const std::vector<std::wstring>& trail)
{
    uint32_t folder = tree.root;
    for (auto it = trail.rbegin(); it != trail.rend(); ++it)
    {
        auto child = tree.FindChild(folder, *it);
        if (!tree.Valid(child) || !tree.nodes[child].IsFolder()) break;
        folder = child;
    }
    return folder;
}

void ViewState::RememberFocus()
{
    if (tree->Valid(tree->root)) refreshFocus = FolderTrail(ActiveTree(), focus);
}

void ViewState::RestoreFocus()
{
    focus = RestoreFolder(*tree, refreshFocus);
    refreshFocus.clear();
}

bool ViewState::HasLiveTags() const
{
    if (!mayHaveTags) return false;
    for (uint32_t i = 0; i < tree->nodes.size(); ++i)
        if (tree->nodes[i].tag && tree->Attached(i)) return true;
    return false;
}

void ViewState::SetProjection(std::shared_ptr<Projection> result)
{
    DropTypes();
    const auto trail = FolderTrail(ActiveTree(), focus);
    back.clear();
    forward.clear();
    selected = hover = Node::kNone;
    mouseX = -1;
    displayedFilter = filterText;
    usingFiltered = (bool)result;
    filtered = std::move(result);
    focus = RestoreFolder(ActiveTree(), trail);
    UpdateViewStatus(this);
}

} // namespace ss::ui
