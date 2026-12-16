#include "ui_types.h"
#include "i18n.h"

namespace ss::ui {

bool TypeIndex::Build(const TreeView& view, const std::atomic<bool>& cancelled)
{
    folders_.clear();
    totals_.clear();
    if (!view.Valid(view.root) || !view.nodes[view.root].IsFolder()) return false;
    const auto* projection = view.nodes.filter;
    const size_t dirs = projection ? projection->folders : view.nodes.source.folders;
    folders_.reserve(dirs);
    totals_.reserve(dirs);

    // Each depth owns a suffix of the working set. A slot points to the
    // deepest active subtotal for a group, restored on leaving the directory.
    // This keeps even large custom rule sets sparse and updates O(1) per file.
    struct Frame { uint32_t node, next; size_t first; };
    struct Bucket { TypeTotal total; size_t previous; };
    std::vector<Frame> stack{{view.root, view.nodes[view.root].firstChild, 0}};
    std::vector<Bucket> active;
    std::vector<size_t> slots;
    auto add = [&](const TypeTotal& value) {
        const size_t key = value.group + 1;
        if (key >= slots.size()) slots.resize(key + 1, SIZE_MAX);
        auto& pos = slots[key];
        if (pos == SIZE_MAX || pos < stack.back().first)
        {
            active.push_back({value, pos});
            pos = active.size() - 1;
        }
        else
        {
            auto& total = active[pos].total;
            total.disk = AddBytes(total.disk, value.disk);
            total.files += value.files;
        }
    };

    size_t visits = 0;
    while (!stack.empty())
    {
        if (!(visits++ % 1024) && cancelled.load(std::memory_order_relaxed)) return false;
        auto& frame = stack.back();
        if (view.Valid(frame.next))
        {
            const auto id = frame.next;
            const auto n = view.nodes[id];
            frame.next = n.nextSibling;
            if (n.IsFolder()) stack.push_back({id, n.firstChild, active.size()});
            else if (n.IsFile()) add({std::max<int64_t>(0, n.disk), 1, std::max<int>(-1, n.group)});
            continue;
        }

        const auto start = totals_.size();
        for (size_t i = frame.first; i < active.size(); ++i)
        {
            const auto& bucket = active[i];
            slots[bucket.total.group + 1] = bucket.previous;
            totals_.push_back(bucket.total);
        }
        active.resize(frame.first);
        const auto count = totals_.size() - start;
        if (totals_.size() > UINT32_MAX) return false;
        if (count) folders_.push_back({frame.node, uint32_t(start), uint32_t(count)});
        stack.pop_back();
        if (count > 1)
            std::sort(totals_.begin() + start, totals_.end(), [](const TypeTotal& a, const TypeTotal& b) {
                return a.disk != b.disk ? a.disk > b.disk : a.group < b.group;
            });
        // Every group contributes to the parent, including non-leading groups.
        if (!stack.empty())
            for (size_t i = start; i < totals_.size(); ++i) add(totals_[i]);
    }
    std::sort(folders_.begin(), folders_.end(), [](const Folder& a, const Folder& b) {
        return a.node < b.node;
    });
    return !cancelled.load(std::memory_order_relaxed);
}

FolderTypes TypeIndex::Find(uint32_t node) const
{
    const auto it = std::lower_bound(folders_.begin(), folders_.end(), node,
                                    [](const Folder& f, uint32_t id) { return f.node < id; });
    if (it == folders_.end() || it->node != node) return {};
    return {std::span(totals_).subspan(it->start, it->count)};
}

const wchar_t* TypeLabel(int group, const std::vector<FileClass>& classes)
{
    if (static_cast<size_t>(group) >= classes.size()) return i18n::T(L"type.other");
    const auto& name = classes[group].name;
    static constexpr struct { const wchar_t* name; const wchar_t* key; } labels[] = {
        {L"Video/Movies", L"type.video"}, {L"Executables/System files", L"type.apps"},
        {L"Archives/Disk images", L"type.archive"}, {L"Pictures/Images", L"type.image"},
        {L"Audio/Music", L"type.audio"}, {L"Documents/Office", L"type.docs"}
    };
    for (const auto& label : labels)
        if (name == label.name) return i18n::T(label.key);
    return name.c_str();
}

} // namespace ss::ui
