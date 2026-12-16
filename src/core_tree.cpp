// In-memory tree, allocation ownership and incremental removals.
#include "core.h"
#include <algorithm>
#include <unordered_map>

namespace ss {
static constexpr uint32_t kNone = Node::kNone;

std::wstring Tree::Path(uint32_t i) const
{
    uint32_t parts[512];
    size_t count = 0, units = 0;
    while (count < std::size(parts) && Valid(i))
    {
        parts[count++] = i;
        const auto& n = nodes[i];
        units += n.nameLen;
        if (n.parent == i) break;
        i = n.parent;
    }
    std::wstring out;
    out.reserve(units + count);
    while (count)
    {
        if (!out.empty() && out.back() != L'\\') out += L'\\';
        out += NameView(parts[--count]);
    }
    return out;
}

int Tree::Depth(uint32_t i) const
{
    int d = 0;
    uint32_t cur = i;
    while (Valid(cur) && nodes[cur].parent != kNone) { d++; cur = nodes[cur].parent; if (d > 512) break; }
    return d;
}

uint32_t Tree::FindChild(uint32_t parent, const std::wstring& name) const
{
    return TreeView(*this).FindChild(parent, name);
}

uint32_t TreeView::FindChild(uint32_t parent, const std::wstring& name) const
{
    if (!Valid(parent)) return kNone;
    for (uint32_t c = nodes[parent].firstChild; Valid(c); c = nodes[c].nextSibling)
    {
        const auto child = NameView(c);
        if (CompareStringOrdinal(child.data(), (int)child.size(), name.data(), (int)name.size(), TRUE) == CSTR_EQUAL)
            return c;
    }
    return kNone;
}

bool Tree::AssignLinks(ScanProgress* progress, bool afterPrune)
{
    std::unordered_map<uint32_t, uint32_t> owners;
    size_t visited = 0;
    for (const auto& [i, link] : HardLinks())
    {
        if (progress && !(visited++ % 4096) && progress->CancellationRequested()) return false;
        if (!Attached(i)) continue;
        auto [owner, inserted] = owners.try_emplace(link.group, i);
        if (!inserted && Path(i) < Path(owner->second)) owner->second = i;
    }
    for (const auto& [i, link] : HardLinks())
    {
        if (progress && !(visited++ % 4096) && progress->CancellationRequested()) return false;
        const auto it = owners.find(link.group);
        const bool charged = it != owners.end() && it->second == i;
        if (afterPrune && !charged) continue;
        const auto bytes = charged ? link.bytes : 0;
        if (nodes[i].disk == bytes) continue;
        nodes.edit(i).disk = bytes;
        // Prune already subtracted the deleted paths. An unchanged surviving
        // path can only gain a charge. Propagate it up just that ancestor chain.
        if (afterPrune)
        {
            for (auto p = nodes[i].parent; Valid(p); p = nodes[p].parent)
            {
                auto& disk = nodes.edit(p).disk;
                disk = AddBytes(disk, bytes);
            }
        }
    }
    return true;
}

bool Tree::Aggregate(ScanProgress* progress)
{
    if (!Valid(root)) return false;
    size_t visited = 0;
    const auto cancelled = [&] { return progress && !(visited++ % 4096) && progress->CancellationRequested(); };
    if (!AssignLinks(progress, false)) return false;

    // A folder can follow its children in the MFT. Accumulate while unwinding
    // the directory stack instead of revisiting each linked list.
    struct Frame { uint32_t idx, child; int64_t size, disk; };
    std::vector<Frame> stack;
    if (nodes[root].IsFolder()) stack.push_back({root, nodes[root].firstChild, 0, 0});
    while (!stack.empty())
    {
        if (cancelled()) return false;
        auto& f = stack.back();
        if (Valid(f.child))
        {
            const auto i = f.child;
            const auto& n = nodes[i];
            f.child = n.nextSibling;
            if (n.IsVirtual()) continue;
            if (n.IsFolder() && stack.size() < 1024)
                stack.push_back({i, n.firstChild, 0, 0});
            else
            {
                f.size = AddBytes(f.size, n.size);
                f.disk = AddBytes(f.disk, n.disk);
            }
            continue;
        }
        const auto result = f;
        stack.pop_back();
        if (nodes[result.idx].size != result.size || nodes[result.idx].disk != result.disk)
        {
            auto& n = nodes.edit(result.idx);
            n.size = result.size;
            n.disk = result.disk;
        }
        if (!stack.empty())
        {
            stack.back().size = AddBytes(stack.back().size, result.size);
            stack.back().disk = AddBytes(stack.back().disk, result.disk);
        }
    }
    return true;
}

void Tree::ApplyGroups(const FileClasses& fc, ScanProgress* progress)
{
    // The same suffixes recur across whole projects. Exact hits can reuse
    // IndexOf's answer, including misses, without changing its case rules.
    struct Cached { std::wstring_view suffix; int16_t group; };
    Cached cache[256]{};
    for (uint32_t i = 0; i < nodes.size(); ++i)
    {
        if (progress && !(i % 4096) && progress->CancellationRequested()) return;
        if (!nodes[i].IsFile()) continue;
        const auto name = NameView(i);
        const auto dot = name.find_last_of(L'.');
        int16_t group = -1;
        if (dot != name.npos && dot && dot + 1 < name.size())
        {
            const auto ext = name.substr(dot + 1);
            auto& entry = cache[std::hash<std::wstring_view>{}(ext) % std::size(cache)];
            if (entry.suffix != ext) entry = {ext, static_cast<int16_t>(fc.IndexOf(ext))};
            group = entry.group;
        }
        if (nodes[i].group != group) nodes.edit(i).group = group;
    }
}

bool Tree::Attached(uint32_t node) const
{
    while (Valid(node) && nodes[node].kind != (uint8_t)Kind::Detached)
    {
        if (node == root) return true;
        node = nodes[node].parent;
    }
    return false;
}

Node TreeView::Nodes::operator[](uint32_t i) const
{
    if (!filter) return source.nodes[i];
    const auto& row = filter->rows[i];
    Node n;
    if (row.source == kNone) n.kind = (uint8_t)Kind::Detached;
    else n = source.nodes[row.source];
    n.parent = row.parent;
    n.nextSibling = row.nextSibling;
    if (row.detail != kNone)
    {
        const auto& detail = filter->details[row.detail];
        n.size = detail.size;
        n.disk = detail.disk;
        n.firstChild = detail.firstChild;
        n.childCount = detail.childCount;
    }
    return n;
}

int64_t TreeView::Disk(uint32_t i) const
{
    if (!nodes.filter) return nodes.source.nodes[i].disk;
    const auto& row = nodes.filter->rows[i];
    if (row.source == kNone) return 0;
    return row.detail == kNone ? nodes.source.nodes[row.source].disk : nodes.filter->details[row.detail].disk;
}

std::wstring_view TreeView::NameView(uint32_t i) const
{
    if (!Valid(i)) return {};
    if (i == root && nodes.filter && !nodes.filter->rootName.empty()) return nodes.filter->rootName;
    return nodes.source.NameView(nodes.Source(i));
}

bool TreeView::Attached(uint32_t i) const
{
    if (!nodes.filter) return nodes.source.Attached(i);
    while (Valid(i) && nodes.filter->rows[i].source != kNone)
    {
        if (i == root) return true;
        i = nodes.filter->rows[i].parent;
    }
    return false;
}

// The projected and original trees share path matching and removal semantics.
// Prune the index first, while the original names, kinds and links are intact.
static Tree::Removed PrunePaths(TreeView view, const std::vector<std::wstring>& relativePaths,
                               Tree* raw, Projection* filter, bool dropEmptyFolders)
{
    const auto& nodes = view.nodes;
    struct Changes
    {
        bool removed = false;
        std::map<std::wstring_view, Changes> children;
    } changes;
    for (std::wstring_view path : relativePaths)
    {
        if (path.empty()) continue;
        auto* branch = &changes;
        for (;;)
        {
            const size_t sep = path.find(L'\\');
            branch = &branch->children[path.substr(0, sep)];
            if (branch->removed || sep == path.npos) break;
            path.remove_prefix(sep + 1);
        }
        branch->removed = true;
        branch->children.clear();
    }

    Tree::Removed removed;
    const auto count = [&](uint32_t index)
    {
        for (uint32_t n = index;;)
        {
            const Node& child = nodes[n];
            removed.files += child.IsFile();
            removed.folders += child.IsFolder();
            if (child.linked && child.disk > 0) removed.chargedLinkRemoved = true;
            if (view.Valid(child.firstChild)) { n = child.firstChild; continue; }
            while (n != index && !view.Valid(nodes[n].nextSibling))
                n = nodes[n].parent;
            if (n == index) break;
            n = nodes[n].nextSibling;
        }
    };
    const auto visit = [&](auto&& self, uint32_t index, const Changes& branches) -> void
    {
        int64_t size = 0, disk = 0;
        uint32_t previous = kNone;
        for (uint32_t child = nodes[index].firstChild; view.Valid(child);)
        {
            auto entry = nodes[child];
            const auto next = entry.nextSibling;
            if (!entry.IsVirtual())
            {
                const auto target = branches.children.find(view.NameView(child));
                if (target != branches.children.end())
                {
                    if (!target->second.removed && entry.IsFolder())
                    {
                        self(self, child, target->second);
                        entry = nodes[child];
                    }
                    if (target->second.removed ||
                        (dropEmptyFolders && entry.IsFolder() && !view.Valid(entry.firstChild)))
                    {
                        count(child);
                        if (filter)
                        {
                            auto& parent = filter->details.edit(filter->rows[index].detail);
                            --parent.childCount;
                            if (previous == kNone) parent.firstChild = next;
                            else filter->rows.edit(previous).nextSibling = next;
                            auto& row = filter->rows.edit(child);
                            row.source = row.nextSibling = kNone;
                        }
                        else
                        {
                            auto& parent = raw->nodes.edit(index);
                            --parent.childCount;
                            if (previous == kNone) parent.firstChild = next;
                            else raw->nodes.edit(previous).nextSibling = next;
                            auto& detached = raw->nodes.edit(child);
                            detached.kind = (uint8_t)Kind::Detached;
                            detached.nextSibling = kNone;
                        }
                        child = next;
                        continue;
                    }
                }
                size = AddBytes(size, entry.size);
                disk = AddBytes(disk, entry.disk);
            }
            previous = child;
            child = next;
        }
        const auto old = nodes[index];
        if (old.size == size && old.disk == disk) return;
        if (filter)
        {
            auto& d = filter->details.edit(filter->rows[index].detail);
            d.size = size;
            d.disk = disk;
        }
        else
        {
            auto& n = raw->nodes.edit(index);
            n.size = size;
            n.disk = disk;
        }
    };
    if (view.Valid(view.root) && !changes.children.empty()) visit(visit, view.root, changes);
    return removed;
}

Tree::Removed Tree::Prune(const std::vector<std::wstring>& paths, bool dropEmptyFolders)
{
    const auto removed = PrunePaths(*this, paths, this, nullptr, dropEmptyFolders);
    files -= removed.files;
    folders -= removed.folders;
    if (removed.chargedLinkRemoved) AssignLinks(nullptr, true);
    return removed;
}

Tree::Removed Projection::Prune(const Tree& source, const std::vector<std::wstring>& paths)
{
    const auto removed = PrunePaths({source, this}, paths, nullptr, this, true);
    files -= removed.files;
    folders -= removed.folders;
    if (removed.chargedLinkRemoved) AssignLinks(source);
    return removed;
}

} // namespace ss
