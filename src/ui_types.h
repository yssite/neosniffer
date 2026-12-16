#pragma once
#include "core.h"
#include <span>

namespace ss::ui {

// File groups use Node::group, including -1 for files with no matching rule.
inline constexpr int NoType = -2;
struct TypeTotal
{
    int64_t disk;
    uint32_t files;
    int group;
};

struct FolderTypes
{
    std::span<const TypeTotal> totals;

    int Leader() const
    {
        if (totals.empty() || !totals[0].disk ||
            (totals.size() > 1 && totals[0].disk == totals[1].disk)) return NoType;
        return totals[0].group;
    }
};

// Immutable once published. Neither the source tree nor its projection is retained.
class TypeIndex
{
    struct Folder { uint32_t node, start, count; };
    std::vector<Folder> folders_;
    std::vector<TypeTotal> totals_;

public:
    bool Build(const TreeView& view, const std::atomic<bool>& cancelled);
    FolderTypes Find(uint32_t node) const;
};

const wchar_t* TypeLabel(int group, const std::vector<FileClass>& classes);
inline COLORREF TypeColor(int group, const std::vector<FileClass>& classes, COLORREF fallback)
{
    return static_cast<size_t>(group) < classes.size() ? classes[group].color : fallback;
}

} // namespace ss::ui
