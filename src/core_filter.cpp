// Shared filter language and projection for GUI, CLI and MCP.
#include "core.h"
#include <algorithm>
#include <ctime>
#include <unordered_map>
#include <cwctype>

namespace ss {
static constexpr uint32_t kNone = Node::kNone;

bool WildcardMatch(std::wstring_view text, std::wstring_view pattern)
{
    // With a single leading star, the rest has a fixed width (including
    // question marks). Match that suffix once instead of retrying every offset.
    if (!text.starts_with(L'*') && pattern.starts_with(L'*') && pattern.find(L'*', 1) == pattern.npos)
    {
        pattern.remove_prefix(1);
        if (text.size() < pattern.size()) return false;
        text.remove_prefix(text.size() - pattern.size());
    }
    size_t ti = 0, pi = 0, starT = std::wstring::npos, starP = std::wstring::npos;
    while (ti < text.size())
    {
        if (pi < pattern.size() && (pattern[pi] == L'?' || towlower(pattern[pi]) == towlower(text[ti])))
        {
            ti++; pi++;
        }
        else if (pi < pattern.size() && pattern[pi] == L'*')
        {
            starP = pi++; starT = ti;
        }
        else if (starP != std::wstring::npos)
        {
            pi = starP + 1; ti = ++starT;
        }
        else return false;
    }
    while (pi < pattern.size() && pattern[pi] == L'*') pi++;
    return pi == pattern.size();
}

static bool ParseUnit(const std::wstring& u, double& factor)
{
    std::wstring s = Lowercase(u);
    if (s.empty() || s == L"b" || s == L"byte" || s == L"bytes") { factor = 1; return true; }
    if (s == L"k" || s == L"kb") { factor = 1024.0; return true; }
    if (s == L"m" || s == L"mb") { factor = 1024.0 * 1024; return true; }
    if (s == L"g" || s == L"gb") { factor = 1024.0 * 1024 * 1024; return true; }
    if (s == L"t" || s == L"tb") { factor = 1024.0 * 1024 * 1024 * 1024; return true; }
    return false;
}

static bool ParseAgeUnit(const std::wstring& u, double& seconds)
{
    std::wstring s = Lowercase(u);
    if (s == L"s" || s == L"sec" || s == L"secs" || s == L"second" || s == L"seconds") { seconds = 1; return true; }
    if (s == L"min" || s == L"mins" || s == L"minute" || s == L"minutes") { seconds = 60; return true; }
    if (s == L"h" || s == L"hr" || s == L"hrs" || s == L"hour" || s == L"hours") { seconds = 3600; return true; }
    if (s == L"d" || s == L"day" || s == L"days") { seconds = 86400; return true; }
    if (s == L"w" || s == L"week" || s == L"weeks") { seconds = 604800; return true; }
    if (s == L"mo" || s == L"month" || s == L"months") { seconds = 2592000; return true; }
    if (s == L"y" || s == L"year" || s == L"years") { seconds = 31536000; return true; }
    return false;
}

static DWORD AttrBit(const std::wstring& in)
{
    std::wstring s = Lowercase(in);
    if (s == L"a" || s == L"archive") return FILE_ATTRIBUTE_ARCHIVE;
    if (s == L"s" || s == L"system") return FILE_ATTRIBUTE_SYSTEM;
    if (s == L"r" || s == L"readonly") return FILE_ATTRIBUTE_READONLY;
    if (s == L"h" || s == L"hidden") return FILE_ATTRIBUTE_HIDDEN;
    if (s == L"c" || s == L"compressed") return FILE_ATTRIBUTE_COMPRESSED;
    if (s == L"e" || s == L"encrypted") return FILE_ATTRIBUTE_ENCRYPTED;
    if (s == L"o" || s == L"offline") return FILE_ATTRIBUTE_OFFLINE;
    if (s == L"t" || s == L"temporary") return FILE_ATTRIBUTE_TEMPORARY;
    if (s == L"ni" || s == L"notindexed") return FILE_ATTRIBUTE_NOT_CONTENT_INDEXED;
    if (s == L"sp" || s == L"sparse") return FILE_ATTRIBUTE_SPARSE_FILE;
    if (s == L"ads") return kHasNamedStream;
    return 0;
}

static void SplitList(const std::wstring& s, std::vector<std::wstring>& out, const wchar_t* seps)
{
    size_t pos = 0;
    while (pos <= s.size())
    {
        size_t nx = s.find_first_of(seps, pos);
        std::wstring one = Trim(s.substr(pos, nx == std::wstring::npos ? std::wstring::npos : nx - pos));
        if (!one.empty()) out.push_back(one);
        if (nx == std::wstring::npos) break;
        pos = nx + 1;
    }
}

FilterExpr FilterExpr::Parse(const std::wstring& text)
{
    FilterExpr fx;
    std::vector<std::wstring> raw;
    SplitList(text, raw, L";");
    for (auto& termText : raw)
    {
        std::wstring t = Trim(termText);
        if (t.empty()) continue;
        FilterTerm term;
        if (t[0] == L'|') { term.negate = true; t = Trim(t.substr(1)); if (t.empty()) continue; }

        const auto lower = Lowercase(t);
        if (lower.starts_with(L":attr:"))
        {
            term.target = FilterTerm::Attr;
            size_t pos = 6;
            while ((pos = t.find_first_not_of(L"+, \t", pos)) != std::wstring::npos)
            {
                bool neg = t[pos] == L'-';
                if (neg) ++pos;
                size_t end = t.find_first_of(L"+,- \t", pos);
                DWORD bit = AttrBit(t.substr(pos, end == std::wstring::npos ? end : end - pos));
                if (neg) term.attrNotMask |= bit; else term.attrMask |= bit;
                pos = end;
            }
        }
        else if (lower == L":unclassified")
        {
            term.target = FilterTerm::FileClass;
            term.unclassified = true;
        }
        else if (lower.starts_with(L":class:"))
        {
            term.target = FilterTerm::FileClass;
            term.className = Trim(t.substr(7));
            if (term.className.size() >= 2 && term.className.front() == L'"' && term.className.back() == L'"')
                term.className = term.className.substr(1, term.className.size() - 2);
        }
        else if (t[0] == L':')
        {
            term.target = FilterTerm::Tag;
            std::wstring v = Trim(lower.substr(lower.starts_with(L":tag:") ? 5 : 1));
            if (v == L"all") term.tagAny = true;
            else
            {
                std::vector<std::wstring> parts;
                SplitList(v, parts, L"+,- ");
                for (auto& pt : parts)
                {
                    if (pt == L"r" || pt == L"red") term.tagMask |= 1;
                    else if (pt == L"y" || pt == L"yellow") term.tagMask |= 2;
                    else if (pt == L"g" || pt == L"green") term.tagMask |= 4;
                    else if (pt == L"b" || pt == L"blue") term.tagMask |= 8;
                }
            }
        }
        else if (t[0] == L'\\')
        {
            term.target = FilterTerm::FolderName;
            term.mask = t.substr(1);
        }
        else
        {
            // size / age / name
            size_t i = 0;
            std::wstring src;
            while (i < t.size() && iswalpha(t[i])) { src += t[i]; ++i; }
            while (i < t.size() && iswspace(t[i])) ++i;
            if (i < t.size() && (t[i] == L'<' || t[i] == L'>'))
            {
                const wchar_t* start = t.c_str() + i + 1;
                wchar_t* end = nullptr;
                double value = std::wcstod(start, &end);
                std::wstring unit = Trim(end);
                double factor = 0;
                bool size = ParseUnit(unit, factor);
                bool age = !size && ParseAgeUnit(unit, factor);
                double threshold = value * factor;
                if (end != start && (size || age) && threshold >= 0 && threshold < 0x1p63) {
                    std::wstring source = Lowercase(src);
                    term.greater = t[i] == L'>';
                    term.threshold = static_cast<int64_t>(threshold);
                    const bool logical = source == L"s" || source == L"size" || source == L"filesize" ||
                                         source == L"logicalsize" || source == L"logical";
                    term.target = !size ? FilterTerm::Age : logical ? FilterTerm::LogicalSize : FilterTerm::Size;
                    term.ageSource = source.empty() || source[0] == L'm' ? 0 : (source[0] == L'c' ? 1 : 2);
                    fx.terms.push_back(std::move(term));
                    continue;
                }
            }
            term.target = FilterTerm::FileName;
            term.mask = t;
        }
        fx.terms.push_back(std::move(term));
    }
    return fx;
}

bool FilterExpr::Uses(FilterTerm::Target target) const
{
    return std::any_of(terms.begin(), terms.end(), [target](const FilterTerm& term) {
        return term.target == target;
    });
}

bool FilterExpr::Matches(const Tree& t, uint32_t node, const FileClasses& fc) const
{
    if (terms.empty()) return true;
    if (!t.Valid(node)) return false;
    const Node& n = t.nodes[node];
    const auto name = t.NameView(node);

    for (auto& term : terms)
    {
        bool hit = false;
        switch (term.target)
        {
            case FilterTerm::FileName:
                hit = n.IsFile() && WildcardMatch(name, term.mask);
                break;
            case FilterTerm::FolderName:
            {
                uint32_t p = n.parent;
                for (int guard = 0; guard < 512 && t.Valid(p); ++guard)
                {
                    if (WildcardMatch(t.NameView(p), term.mask)) { hit = true; break; }
                    p = t.nodes[p].parent;
                }
                break;
            }
            case FilterTerm::Size:
            case FilterTerm::LogicalSize:
            {
                int64_t v = term.target == FilterTerm::LogicalSize ? n.size : n.disk;
                hit = term.greater ? v > term.threshold : v < term.threshold;
                break;
            }
            case FilterTerm::Age:
            {
                const FILETIME& ft = term.ageSource == 1 ? n.created : term.ageSource == 2 ? n.accessed : n.modified;
                int64_t ts = FileTimeToSeconds(ft);
                if (ts == 0) { hit = false; break; }
                int64_t age = static_cast<int64_t>(std::time(nullptr)) - ts;
                hit = term.greater ? age > term.threshold : age < term.threshold;
                break;
            }
            case FilterTerm::Tag: {
                uint32_t current = node;
                for (int depth = 0; depth < 512 && t.Valid(current); ++depth) {
                    uint8_t tag = t.nodes[current].tag;
                    if (tag >= 1 && tag <= 4) {
                        hit = term.tagAny || (term.tagMask & (1 << (tag - 1))) != 0;
                        break;
                    }
                    current = t.nodes[current].parent;
                }
                break;
            }
            case FilterTerm::Attr:
            {
                DWORD a = n.attrs;
                if (term.attrMask && (a & term.attrMask) != term.attrMask) hit = false;
                else if (term.attrNotMask && (a & term.attrNotMask) != 0) hit = false;
                else hit = true;
                break;
            }
            case FilterTerm::FileClass:
            {
                if (!n.IsFile()) break;
                int ci = n.group;
                if (!useAssignedGroups)
                {
                    const auto dot = name.find_last_of(L'.');
                    ci = dot == name.npos || !dot || dot + 1 == name.size() ? -1 : fc.IndexOf(name.substr(dot + 1));
                }
                hit = term.unclassified ? ci < 0 :
                      size_t(ci) < fc.items.size() && _wcsicmp(fc.items[ci].name.c_str(), term.className.c_str()) == 0;
                break;
            }
        }
        if (term.negate) hit = !hit;
        if (!hit) return false;
    }
    return true;
}

// The original owner may be hidden by the predicate or removed later. Charge
// exactly one visible name per group, including when only an alias survives.
bool Projection::AssignLinks(const Tree& source, const std::atomic<bool>* cancelled)
{
    TreeView view(source, this);
    std::unordered_map<uint32_t, uint32_t> owners;
    for (auto i : links)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) return false;
        if (!view.Attached(i)) continue;
        const auto id = rows[i].source;
        const auto& link = source.HardLinks().at(id);
        auto [owner, inserted] = owners.try_emplace(link.group, i);
        if (!inserted && source.Path(id) < source.Path(rows[owner->second].source)) owner->second = i;
    }
    for (const auto& [group, i] : owners)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) return false;
        const auto& row = rows[i];
        if (details[row.detail].disk) continue; // Surviving owner after a live removal.
        const auto bytes = source.HardLinks().at(row.source).bytes;
        details.edit(row.detail).disk = bytes;
        for (auto p = row.parent; p != kNone; p = rows[p].parent)
        {
            auto& disk = details.edit(rows[p].detail).disk;
            disk = AddBytes(disk, bytes);
        }
    }
    return true;
}

bool ProjectFilter(const Tree& src, uint32_t node, const FilterExpr& fx, const FileClasses& fc,
                   Projection& out, const std::atomic<bool>* cancelled)
{
    out = {};
    if (!src.Valid(node)) return false;
    const auto stopped = [&] { return cancelled && cancelled->load(std::memory_order_relaxed); };

    // Evaluate predicates in storage order for locality. Mark ancestors up
    // to the first previously marked branch, so sparse filters can skip whole
    // subtrees. The second pass follows only live edges (including after prune).
    std::vector<uint64_t> visible((src.nodes.size() + 63) / 64);
    const auto marked = [&](uint32_t i) { return visible[i / 64] & (uint64_t{1} << (i % 64)); };
    for (uint32_t i = 0; i < src.nodes.size(); ++i)
    {
        if (!(i % 1024) && stopped()) return false;
        if (!src.nodes[i].IsFile() || !fx.Matches(src, i, fc)) continue;
        for (auto p = i; src.Valid(p) && !marked(p); p = src.nodes[p].parent)
            visible[p / 64] |= uint64_t{1} << (p % 64);
    }
    if (src.nodes[node].IsFile() && !marked(node)) return false;

    // Visit siblings in source order and prepend as before. Only folders and
    // hard links need their own sizes. Ordinary files read everything in place.
    auto visit = [&](auto&& self, uint32_t i, uint32_t parent, int depth) -> void
    {
        const auto& n = src.nodes[i];
        if (n.IsVirtual() || depth > 512) return;
        const auto index = static_cast<uint32_t>(out.rows.size());
        const auto detail = n.IsFolder() || n.linked ? static_cast<uint32_t>(out.details.size()) : kNone;
        out.rows.push_back({i, parent, kNone, detail});
        int64_t size = n.size, disk = n.disk;
        if (n.IsFolder())
        {
            out.details.push_back({0, 0, kNone});
            for (auto c = marked(i) ? n.firstChild : kNone; src.Valid(c); c = src.nodes[c].nextSibling)
            {
                if (stopped()) return;
                if (marked(c)) self(self, c, index, depth + 1);
            }
            const auto& folder = out.details[detail];
            if (folder.firstChild == kNone && parent != kNone)
            {
                out.details.pop_back();
                out.rows.pop_back();
                return;
            }
            size = folder.size;
            disk = folder.disk;
            ++out.folders;
        }
        else
        {
            if (n.linked)
            {
                disk = 0;
                out.details.push_back({size, 0, kNone});
                out.links.push_back(index);
            }
            ++out.files;
        }
        if (parent != kNone)
        {
            auto& folder = out.details.edit(out.rows[parent].detail);
            out.rows.edit(index).nextSibling = folder.firstChild;
            folder.firstChild = index;
            ++folder.childCount;
            folder.size = AddBytes(folder.size, size);
            folder.disk = AddBytes(folder.disk, disk);
        }
    };
    visit(visit, node, kNone, 0);
    if (out.rows.empty() || stopped()) return false;
    if (node != src.root) out.rootName = src.Path(node);
    return out.AssignLinks(src, cancelled);
}

} // namespace ss
