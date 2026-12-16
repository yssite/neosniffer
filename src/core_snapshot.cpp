// Snapshot serialization and format interoperability.
#include "core.h"
#include "snapshot_codec.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <string>
#include <string_view>
#include <vector>

namespace ss {

static constexpr uint32_t kNone = Node::kNone;

// ============================================================ snapshots
namespace {
void PutU8(std::string& b, uint8_t v) { b.push_back((char)v); }
void PutU32(std::string& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back((char)((v >> (8 * i)) & 0xFF)); }
void PutU64(std::string& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back((char)((v >> (8 * i)) & 0xFF)); }
void PutStr(std::string& b, std::wstring_view s)
{
    PutU32(b, (uint32_t)s.size());
    // SSX strings use Windows native UTF-16LE on both supported targets.
    if (!s.empty()) b.append(reinterpret_cast<const char*>(s.data()), s.size() * sizeof(wchar_t));
}
uint32_t GetU32(const std::string& b, size_t& p)
{
    uint32_t v = 0;
    for (int i = 0; i < 4 && p < b.size(); ++i) v |= (uint32_t)(uint8_t)b[p++] << (8 * i);
    return v;
}
uint64_t GetU64(const std::string& b, size_t& p)
{
    uint64_t v = 0;
    for (int i = 0; i < 8 && p < b.size(); ++i) v |= (uint64_t)(uint8_t)b[p++] << (8 * i);
    return v;
}
bool GetStr(const std::string& b, size_t& p, std::wstring* value)
{
    if (b.size() - p < 4) return false;
    const uint32_t n = GetU32(b, p);
    if (n > (b.size() - p) / 2) return false;
    if (value)
    {
        if (n > UINT16_MAX) return false;
        value->resize(n);
        for (size_t i = 0; i < n; ++i)
            (*value)[i] = (wchar_t)(uint8_t)b[p + i * 2] | ((wchar_t)(uint8_t)b[p + i * 2 + 1] << 8);
    }
    p += (size_t)n * 2;
    return true;
}
uint64_t FtToU64(const FILETIME& ft) { ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime; return u.QuadPart; }
FILETIME U64ToFt(uint64_t v) { FILETIME ft; ULARGE_INTEGER u; u.QuadPart = v; ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart; return ft; }

// P0-3: iterative pre-order serialization with depth cap matching DeserializeNode (512).
static constexpr int kMaxSnapshotDepth = 512;

bool SerializeSsx(const Tree& t, uint32_t root, SsxWriter& writer)
{
    std::string b = "SSX1";
    b.reserve(kSsxBlockSize);
    struct Frame { uint32_t node; int depth; };
    std::vector<Frame> stack;
    if (t.Valid(root)) stack.push_back({ root, 0 });
    while (!stack.empty())
    {
        Frame f = stack.back();
        stack.pop_back();
        if (!t.Valid(f.node)) continue;
        const Node& nd = t.nodes[f.node];
        PutU8(b, nd.kind);
        PutStr(b, t.NameView(f.node));
        PutStr(b, t.Path(f.node));
        PutU64(b, (uint64_t)nd.size);
        PutU64(b, (uint64_t)nd.disk);
        PutU32(b, nd.attrs);
        PutU64(b, FtToU64(nd.created));
        PutU64(b, FtToU64(nd.modified));
        PutU64(b, FtToU64(nd.accessed));
        PutU8(b, nd.tag);
        int16_t group = nd.group;
        b.push_back((char)(group & 0xFF));
        b.push_back((char)((group >> 8) & 0xFF));
        const auto first = stack.size();
        if (f.depth < kMaxSnapshotDepth)
        {
            for (uint32_t k = nd.firstChild; t.Valid(k); k = t.nodes[k].nextSibling)
                stack.push_back({k, f.depth + 1});
            std::reverse(stack.begin() + first, stack.end());
        }
        PutU32(b, static_cast<uint32_t>(stack.size() - first));
        if (b.size() >= kSsxBlockSize && !writer.Flush(b, false)) return false;
    }
    return writer.Flush(b, true);
}

bool DeserializeNode(const std::string& b, size_t& p, Tree& t, uint32_t parent, int depth)
{
    constexpr size_t payloadBytes = 8 + 8 + 4 + 8 + 8 + 8 + 1 + 2 + 4;
    if (depth > kMaxSnapshotDepth || p >= b.size()) return false;
    uint8_t kind = (uint8_t)b[p++];
    if (kind < (uint8_t)Kind::Drive || kind > (uint8_t)Kind::Missing) return false;
    std::wstring name;
    if (!GetStr(b, p, &name) || !GetStr(b, p, nullptr) || b.size() - p < payloadBytes)
        return false;
    if (name.empty() || name.find(L'\0') != std::wstring::npos) return false;
    uint64_t size = GetU64(b, p);
    uint64_t disk = GetU64(b, p);
    if (size > INT64_MAX || disk > INT64_MAX) return false;
    uint32_t idx = t.AddNode(parent, name, (Kind)kind);
    Node& n = t.nodes.edit(idx);
    n.size = (int64_t)size;
    n.disk = (int64_t)disk;
    n.attrs = GetU32(b, p);
    n.created = U64ToFt(GetU64(b, p));
    n.modified = U64ToFt(GetU64(b, p));
    n.accessed = U64ToFt(GetU64(b, p));
    n.tag = (uint8_t)b[p++];
    n.group = (int16_t)((uint8_t)b[p] | ((uint8_t)b[p + 1] << 8));
    p += 2;
    uint32_t count = GetU32(b, p);
    if ((count && !n.IsFolder()) || count > (b.size() - p) / (1 + 4 + 4 + payloadBytes)) return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!DeserializeNode(b, p, t, idx, depth + 1)) return false;
    return true;
}

// --- .sns ---------------------------------------------------------------
// P0-3: iterative pre-order .sns writer with depth cap to avoid stack overflow on deep trees.
void PutSnsRecord(std::string& b, const Tree& t, uint32_t root, bool rootFlag)
{
    struct SnsFrame { uint32_t node; bool isRoot; int depth; };
    std::vector<SnsFrame> stack;
    if (t.Valid(root)) stack.push_back({ root, rootFlag, 0 });
    static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    while (!stack.empty())
    {
        SnsFrame f = stack.back();
        stack.pop_back();
        if (!t.Valid(f.node)) continue;
        const Node& nd = t.nodes[f.node];
        uint8_t type = nd.IsFile() ? 2 : 3;
        std::wstring name = f.isRoot ? t.Path(f.node) : t.Name(f.node);
        std::string utf8;
        if (!name.empty())
        {
            int need = WideCharToMultiByte(CP_UTF8, 0, name.c_str(), (int)name.size(), nullptr, 0, nullptr, nullptr);
            if (need > 0)
            {
                utf8.resize((size_t)need);
                WideCharToMultiByte(CP_UTF8, 0, name.c_str(), (int)name.size(), utf8.data(), need, nullptr, nullptr);
            }
        }

        std::string enc;
        for (size_t i = 0; i < utf8.size(); i += 3)
        {
            uint32_t v = (uint8_t)utf8[i] << 16;
            if (i + 1 < utf8.size()) v |= (uint8_t)utf8[i + 1] << 8;
            if (i + 2 < utf8.size()) v |= (uint8_t)utf8[i + 2];
            enc += b64[(v >> 18) & 63];
            enc += b64[(v >> 12) & 63];
            enc += (i + 1 < utf8.size()) ? b64[(v >> 6) & 63] : '=';
            enc += (i + 2 < utf8.size()) ? b64[v & 63] : '=';
        }
        std::string nameField = enc;
        if (f.isRoot)
        {
            // wrap at 72 chars with CRLF, like the original
            std::string wrapped;
            for (size_t i = 0; i < enc.size(); i += 72)
                wrapped += enc.substr(i, std::min<size_t>(72, enc.size() - i)) + "\r\n";
            nameField = wrapped;
        }

        PutU8(b, 2);
        PutU8(b, type);
        PutU32(b, (uint32_t)nameField.size());
        b += nameField;

        if (type == 2)
        {
            PutU64(b, (uint64_t)nd.size);
            PutU32(b, (uint32_t)std::max<int64_t>(0, nd.disk - nd.size));
            PutU32(b, nd.attrs);
            PutU64(b, FtToU64(nd.created));
            PutU64(b, FtToU64(nd.modified));
            PutU64(b, FtToU64(nd.accessed));
            b.push_back(0); b.push_back(0);
            b.push_back(1); b.push_back(0);
            b.push_back(1); b.push_back(0);
        }
        else
        {
            PutU64(b, (uint64_t)nd.size);
            PutU64(b, (uint64_t)nd.disk);
            for (int i = 0; i < 32; ++i) b.push_back(0);
        }
        if (f.depth < kMaxSnapshotDepth)
        {
            std::vector<uint32_t> kids;
            for (uint32_t k = nd.firstChild; k != kNone && t.Valid(k); k = t.nodes[k].nextSibling)
                kids.push_back(k);
            for (size_t i = kids.size(); i-- > 0;)
                stack.push_back({ kids[i], false, f.depth + 1 });
        }
    }
}

std::string B64Decode(const std::string& in)
{
    static const auto rev = [] {
        std::vector<int> table(256, -1);
        const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) table[(uint8_t)tbl[i]] = i;
        return table;
    }();
    std::string out;
    uint32_t val = 0;
    int bits = -8;
    for (unsigned char c : in)
    {
        if (c == '=' ) break;
        int d = rev[c];
        if (d < 0) continue;
        val = (val << 6) | d;
        bits += 6;
        if (bits >= 0) { out.push_back((char)((val >> bits) & 0xFF)); bits -= 8; }
    }
    return out;
}

std::wstring Utf8ToW(std::string_view s)
{
    if (s.empty()) return L"";
    int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (need <= 0) return L"";
    std::wstring w((size_t)need, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), need);
    return w;
}

} // namespace

bool SaveSnapshot(const Tree& t, const std::wstring& path, SnapshotFormat format)
{
    if (!t.Valid(t.root)) return false;
    std::wstring lower = Lowercase(path);
    if (lower.size() > 3 && lower.substr(lower.size() - 3) == L".du")
    {
        Utf8OutputFile output(path);
        struct Frame { uint32_t node; int depth; };
        std::vector<Frame> stack;
        stack.push_back({ t.root, 0 });
        while (!stack.empty())
        {
            Frame f = stack.back();
            stack.pop_back();
            if (!t.Valid(f.node)) continue;
            const Node& nd = t.nodes[f.node];
            if (nd.IsVirtual()) continue;
            if (!output.Good()) return false;
            if (nd.IsFolder()) output.Append(L"<dir> ");
            output.Append(std::to_wstring(nd.disk));
            output.Append(L" ");
            output.Append(t.Path(f.node));
            output.Append(L"\r\n");
            if (nd.IsFolder() && f.depth < kMaxSnapshotDepth)
            {
                const auto first = stack.size();
                for (uint32_t c = nd.firstChild; t.Valid(c); c = t.nodes[c].nextSibling)
                    stack.push_back({c, f.depth + 1});
                std::reverse(stack.begin() + first, stack.end());
            }
        }
        return output.Commit();
    }
    if (format != SnapshotFormat::Sns || lower.ends_with(L".ssx"))
    {
        SsxWriter writer(path, format == SnapshotFormat::CompressedSsx);
        return writer.Good() && SerializeSsx(t, t.root, writer);
    }
    std::string b;
    PutSnsRecord(b, t, t.root, true);
    b.push_back(1); b.push_back(0); b.push_back(1); b.push_back(0); b.push_back(1); b.push_back(0);
    AtomicOutputFile file(path);
    return file.Write(b) && file.Commit();
}

bool LoadSnapshot(const std::wstring& path, Tree& out, std::wstring& error)
{
    std::string d;
    error.clear();
    if (!ReadSnapshotBytes(path, d, error)) return false;
    if (d.empty()) { error = L"空快照"; return false; }

    if (d.starts_with("SSX1"))
    {
        out.Clear();
        size_t p = 4;
        if (!DeserializeNode(d, p, out, kNone, 0) || p != d.size())
        {
            out.Clear();
            error = L"Invalid or incomplete SSX snapshot";
            return false;
        }
        out.root = 0;
        out.nodes.edit(0).parent = kNone;
        out.Aggregate();
        out.rootPath = out.Path(out.root);
        return true;
    }

    if ((uint8_t)d[0] == 2)
    {
        // Legacy .sns: reconstruct the hierarchy using size containment.
        Tree parsed;
        std::vector<uint32_t> stack;
        size_t p = 0;
        while (p + 6 <= d.size())
        {
            if ((uint8_t)d[p] != 2) { ++p; continue; }
            uint8_t type = (uint8_t)d[p + 1];
            if (type < 1 || type > 6) { ++p; continue; }
            size_t hdr = p + 2; uint32_t nlen = GetU32(d, hdr);
            if (nlen == 0 || nlen > 4096 || p + 6 + nlen > d.size()) { ++p; continue; }
            std::string nameField = d.substr(p + 6, nlen);
            std::string raw = B64Decode(nameField);
            std::wstring name = Utf8ToW(raw);
            size_t qStart = p + 6 + nlen;
            size_t q = qStart;
            Node f;
            if (type == 2)
            {
                if (qStart + 46 > d.size()) { error = L"Incomplete SNS file record"; return false; }
                uint64_t size = GetU64(d, q);
                uint32_t slack = GetU32(d, q);
                if (size > uint64_t{INT64_MAX} - slack) { error = L"Invalid SNS file size"; return false; }
                f.size = (int64_t)size;
                f.disk = f.size + slack;
                f.attrs = GetU32(d, q);
                f.created = U64ToFt(GetU64(d, q));
                f.modified = U64ToFt(GetU64(d, q));
                f.accessed = U64ToFt(GetU64(d, q));
                p = qStart + 46;
            }
            else
            {
                if (qStart + 48 > d.size()) { error = L"Incomplete SNS folder record"; return false; }
                uint64_t size = GetU64(d, q);
                uint64_t disk = GetU64(d, q);
                if (size > INT64_MAX || disk > INT64_MAX) { error = L"Invalid SNS folder size"; return false; }
                f.size = (int64_t)size;
                f.disk = (int64_t)disk;
                p = qStart + 48;
            }
            const bool isRoot = !parsed.Valid(parsed.root);
            while (stack.size() > 1 && parsed.nodes[stack.back()].disk < f.disk) stack.pop_back();
            if (stack.size() > kMaxSnapshotDepth)
            {
                error = L"Invalid SNS snapshot hierarchy";
                return false;
            }
            Kind kind = isRoot ? (name.size() <= 3 ? Kind::Drive : Kind::Folder)
                               : (type == 2 ? Kind::File : Kind::Folder);
            uint32_t idx = parsed.AddNode(isRoot ? kNone : stack.back(), name, kind);
            Node& dst = parsed.nodes.edit(idx);
            dst.size = f.size;
            dst.disk = f.disk;
            dst.attrs = f.attrs;
            dst.created = f.created;
            dst.modified = f.modified;
            dst.accessed = f.accessed;
            if (isRoot) parsed.root = idx;
            if (kind != Kind::File) stack.push_back(idx);
        }
        if (!parsed.Valid(parsed.root)) { error = L"Bad file format"; return false; }
        out = std::move(parsed);
        out.Aggregate();
        out.rootPath = out.Path(out.root);
        return true;
    }

    // .du text
    if (d.size() > 256u * 1024 * 1024) { error = L"DU snapshot is too large"; return false; }
    out.Clear();
    std::vector<std::pair<uint32_t, std::wstring>> stack;
    size_t pos = d.starts_with("\xEF\xBB\xBF") ? 3 : 0;
    while (pos < d.size())
    {
        size_t nl = d.find('\n', pos);
        size_t endOfLine = nl == d.npos ? d.size() : nl;
        auto encodedLine = std::string_view(d).substr(pos, endOfLine - pos);
        pos = nl == d.npos ? d.size() : nl + 1;
        std::wstring line = Trim(Utf8ToW(encodedLine));
        if (line.empty()) continue;
        bool isDir = line.starts_with(L"<dir>");
        if (isDir) line = Trim(line.substr(5));
        wchar_t* end = nullptr;
        errno = 0;
        uint64_t size = _wcstoui64(line.c_str(), &end, 10);
        std::wstring pathPart = Trim(end);
        if (line.empty() || line[0] < L'0' || line[0] > L'9' || errno == ERANGE || size > INT64_MAX ||
            (*end != L' ' && *end != L'\t') || pathPart.empty() || pathPart.find(L'\0') != std::wstring::npos)
        {
            out.Clear();
            error = L"Invalid DU snapshot record";
            return false;
        }
        uint32_t parent = kNone;
        std::wstring nodeName = pathPart;
        if (out.Valid(out.root))
        {
            while (!stack.empty())
            {
                const auto& [node, base] = stack.back();
                if (pathPart.size() > base.size() && _wcsnicmp(pathPart.c_str(), base.c_str(), base.size()) == 0 &&
                    (base.back() == L'\\' || pathPart[base.size()] == L'\\'))
                {
                    size_t off = pathPart.find_first_not_of(L'\\', base.size());
                    if (off == std::wstring::npos) break;
                    parent = node;
                    nodeName = pathPart.substr(off);
                    if (isDir)
                        nodeName.erase(nodeName.find_last_not_of(L'\\') + 1);
                    break;
                }
                stack.pop_back();
            }
            if (parent == kNone || stack.size() > kMaxSnapshotDepth)
            {
                out.Clear();
                error = L"Invalid DU snapshot hierarchy";
                return false;
            }
        }
        Kind kind = isDir ? (out.Valid(out.root) ? Kind::Folder : Kind::Drive) : Kind::File;
        uint32_t idx = out.AddNode(parent, nodeName, kind);
        out.nodes.edit(idx).size = (int64_t)size;
        out.nodes.edit(idx).disk = (int64_t)size;
        if (!out.Valid(out.root)) out.root = idx;
        if (isDir) stack.emplace_back(idx, std::move(pathPart));
    }
    if (!out.Valid(out.root)) { error = L"空快照"; return false; }
    out.Aggregate();
    out.rootPath = out.Path(out.root);
    return true;
}

} // namespace ss
