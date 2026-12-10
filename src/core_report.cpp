#include "core_report.h"
#include "core_output.h"

#include <algorithm>

namespace ss {
namespace {

// Stream UTF-8 beside the destination and replace it only after writing succeeds.
class ReportFile {
public:
    explicit ReportFile(const std::wstring& path) : file(path), valid(file.Good()) {}

    bool Good() const { return valid; }

    void Append(std::wstring_view text)
    {
        if (!valid || text.empty()) return;
        const int count = static_cast<int>(text.size());
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), count, nullptr, 0, nullptr, nullptr);
        if (bytes <= 0) { valid = false; return; }
        const auto start = buffer.size();
        buffer.resize(start + bytes);
        valid = WideCharToMultiByte(CP_UTF8, 0, text.data(), count, buffer.data() + start,
                                    bytes, nullptr, nullptr) == bytes;
        if (valid && buffer.size() >= 32768) Flush();
    }

    bool Commit()
    {
        if (valid) Flush();
        return valid && file.Commit();
    }

private:
    void Flush()
    {
        valid = file.Write(buffer);
        buffer.clear();
    }

    AtomicOutputFile file;
    std::string buffer;
    bool valid;
};

void Quote(std::wstring& row, std::wstring_view value, bool json)
{
    constexpr wchar_t hex[] = L"0123456789abcdef";
    row += L'"';
    for (wchar_t c : value) {
        if (c == L'"') row += json ? L'\\' : L'"';
        else if (json && c == L'\\') row += L'\\';
        else if (json && c < 0x20) {
            row += L"\\u00";
            row += hex[c >> 4];
            row += hex[c & 15];
            continue;
        }
        row += c;
    }
    row += L'"';
}

std::wstring ModifiedUtc(const FILETIME& ft)
{
    SYSTEMTIME time{};
    if (!(ft.dwLowDateTime || ft.dwHighDateTime) || !FileTimeToSystemTime(&ft, &time)) return {};
    wchar_t date[32]{};
    swprintf_s(date, L"%04d-%02d-%02dT%02d:%02d:%02dZ",
               time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
    return date;
}

struct Item { uint32_t node; int depth; };

} // namespace

const wchar_t* ReportExtension(ReportFormat format)
{
    switch (format) {
        case ReportFormat::Text: return L"txt";
        case ReportFormat::Json: return L"json";
        case ReportFormat::Csv: return L"csv";
    }
    return L"csv";
}

bool WriteReport(const Tree& tree, const ReportOptions& options, const std::wstring& path)
{
    if (!tree.Valid(tree.root) || path.empty()) return false;
    ReportFile file(path);
    if (!file.Good()) return false;

    const bool json = options.format == ReportFormat::Json;
    const bool csv = options.format == ReportFormat::Csv;
    constexpr int maxTreeDepth = 512; // Same bound as snapshot paths and template exports.
    const int maxDepth = options.depth > 0 ? std::min(options.depth, maxTreeDepth) : maxTreeDepth;
    if (json) {
        std::wstring header = L"{\"root\":";
        Quote(header, tree.Path(tree.root), true);
        file.Append(header + L",\"items\":[\n");
    } else {
        if (csv) file.Append(L"\uFEFF");
        const wchar_t separator = csv ? L',' : L'\t';
        std::wstring header;
        if (options.hierarchy) {
            header = L"Name";
            header += separator;
        }
        header += L"Path";
        for (auto column : {L"Kind", L"AllocatedBytes", L"LogicalBytes", L"Depth"}) {
            header += separator;
            header += column;
        }
        if (options.modifiedTime) {
            header += separator;
            header += L"ModifiedUtc";
        }
        file.Append(header + L"\r\n");
    }

    const auto less = [&](uint32_t a, uint32_t b) {
        const auto& lhs = tree.nodes[a];
        const auto& rhs = tree.nodes[b];
        if (options.sort == ReportSort::Size && lhs.disk != rhs.disk) return lhs.disk > rhs.disk;
        if (options.sort == ReportSort::Modified) {
            const LONG order = CompareFileTime(&lhs.modified, &rhs.modified);
            if (order != 0) return order > 0;
        }
        const auto left = tree.NameView(a);
        const auto right = tree.NameView(b);
        const int order = CompareStringOrdinal(left.empty() ? L"" : left.data(), static_cast<int>(left.size()),
                                               right.empty() ? L"" : right.data(), static_cast<int>(right.size()), TRUE);
        return order == CSTR_LESS_THAN || (order == CSTR_EQUAL && a < b);
    };

    std::wstring row;
    const auto writeItem = [&](uint32_t index, int depth) {
        const auto& n = tree.nodes[index];
        const auto name = tree.NameView(index);
        const auto fullPath = tree.Path(index);
        const wchar_t* kind = n.IsFile() ? L"file" : L"folder";
        row.clear();
        if (json) {
            row = L"{\"name\":";
            Quote(row, name, true);
            row += L",\"path\":";
            Quote(row, fullPath, true);
            row += L",\"kind\":";
            Quote(row, kind, true);
            row += L",\"allocatedBytes\":" + std::to_wstring(n.disk) +
                   L",\"logicalBytes\":" + std::to_wstring(n.size) +
                   L",\"depth\":" + std::to_wstring(depth);
            if (options.modifiedTime) {
                row += L",\"modifiedUtc\":";
                const auto date = ModifiedUtc(n.modified);
                if (date.empty()) row += L"null";
                else Quote(row, date, true);
            }
        } else {
            const wchar_t separator = csv ? L',' : L'\t';
            if (options.hierarchy) {
                std::wstring indented(static_cast<size_t>(std::max(0, depth - 1)) * 2, L' ');
                indented += name;
                if (csv) Quote(row, indented, false);
                else row += indented;
                row += separator;
            }
            if (csv) Quote(row, fullPath, false);
            else row += fullPath;
            row += separator;
            row += kind;
            row += separator;
            row += std::to_wstring(n.disk);
            row += separator;
            row += std::to_wstring(n.size);
            row += separator;
            row += std::to_wstring(depth);
            if (options.modifiedTime) {
                row += separator;
                row += ModifiedUtc(n.modified);
            }
            row += L"\r\n";
        }
        file.Append(row);
    };

    const auto children = [&](uint32_t parent, const auto& useChild) {
        for (uint32_t k = tree.nodes[parent].firstChild; tree.Valid(k); k = tree.nodes[k].nextSibling)
            if (tree.nodes[k].IsFile() || tree.nodes[k].IsFolder()) useChild(k);
    };
    if (tree.nodes[tree.root].IsFile()) {
        writeItem(tree.root, 0);
        if (json) file.Append(L"}");
    } else if (options.hierarchy) {
        const auto writeLevel = [&](const auto& walk, uint32_t parent, int depth) -> void {
            std::vector<uint32_t> siblings;
            if (depth <= maxDepth) children(parent, [&](uint32_t child) { siblings.push_back(child); });
            std::sort(siblings.begin(), siblings.end(), less);
            for (size_t i = 0; i < siblings.size() && file.Good(); ++i) {
                const auto index = siblings[i];
                if (json && i != 0) file.Append(L",\n");
                writeItem(index, depth);
                if (tree.nodes[index].IsFolder()) {
                    if (json) file.Append(L",\"children\":[\n");
                    if (depth < maxDepth) walk(walk, index, depth + 1);
                    if (json) file.Append(L"\n]");
                }
                if (json) file.Append(L"}");
            }
        };
        writeLevel(writeLevel, tree.root, 1);
    } else {
        std::vector<Item> items;
        const auto collect = [&](const auto& walk, uint32_t parent, int depth) -> void {
            children(parent, [&](uint32_t child) {
                items.push_back({child, depth});
                if (depth < maxDepth && tree.nodes[child].IsFolder()) walk(walk, child, depth + 1);
            });
        };
        collect(collect, tree.root, 1);
        std::sort(items.begin(), items.end(), [&](const Item& a, const Item& b) { return less(a.node, b.node); });
        for (size_t i = 0; i < items.size() && file.Good(); ++i) {
            if (json && i != 0) file.Append(L",\n");
            writeItem(items[i].node, items[i].depth);
            if (json) file.Append(L"}");
        }
    }
    if (json) file.Append(L"\n]}\n");
    return file.Commit();
}

} // namespace ss
