// NeoSniffer.Mcp — stdio JSON-RPC 2.0 server exposing disk-usage analysis to AI agents.
// Read-only: no tool deletes or modifies files.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <ctime>
#include <cmath>
#include <list>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <algorithm>
#include "core.h"
#include "app_version.h"

using namespace ss;

// ------------------------------------------------------------------ tiny JSON
namespace json {

struct Value
{
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Value> arr;
    std::map<std::string, Value> obj;

    const Value& operator[](const char* k) const
    {
        static Value empty;
        auto it = obj.find(k);
        return it == obj.end() ? empty : it->second;
    }
    std::string AsString() const { return type == Str ? str : ""; }
    double AsNum(double d = 0) const { return type == Num ? num : d; }
    bool AsBool(bool d = false) const { return type == Bool ? b : d; }
};

static void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

static bool ParseHexQuad(const std::string& s, size_t& i, unsigned& value)
{
    if (s.size() - i < 4) return false;
    value = 0;
    for (int n = 0; n < 4; ++n)
    {
        unsigned char c = s[i++];
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'a' && c <= 'f') c = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') c = c - 'A' + 10;
        else return false;
        value = (value << 4) | c;
    }
    return true;
}

static bool ParseString(const std::string& s, size_t& i, std::string& out)
{
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size())
    {
        char c = s[i++];
        if (c == '"') return true;
        if ((unsigned char)c < 0x20) return false;
        if (c == '\\' && i < s.size())
        {
            char e = s[i++];
            switch (e)
            {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'u':
                {
                    unsigned cp;
                    if (!ParseHexQuad(s, i, cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF)
                    {
                        if (s.compare(i, 2, "\\u") != 0) return false;
                        i += 2;
                        unsigned low;
                        if (!ParseHexQuad(s, i, low) || low < 0xDC00 || low > 0xDFFF) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    }
                    else if (cp >= 0xDC00 && cp <= 0xDFFF) return false;
                    if (cp < 0x80) out += (char)cp;
                    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
                    else
                    {
                        if (cp >= 0x10000) out += (char)(0xF0 | (cp >> 18));
                        out += (char)((cp < 0x10000 ? 0xE0 : 0x80) | ((cp >> 12) & 0x3F));
                        out += (char)(0x80 | ((cp >> 6) & 0x3F));
                        out += (char)(0x80 | (cp & 0x3F));
                    }
                    break;
                }
                default: return false;
            }
        }
        else out += c;
    }
    return false;
}

// P0-3: guard against stack overflow on deeply nested JSON and DoS on huge containers.
static constexpr int kMaxDepth = 64;
static constexpr size_t kMaxElements = 65536;

static bool ParseValue(const std::string& s, size_t& i, Value& v, int depth, size_t& elemCount);

static bool ParseArray(const std::string& s, size_t& i, Value& v, int depth, size_t& elemCount)
{
    if (depth > kMaxDepth) return false;
    v.type = Value::Arr;
    ++i;
    SkipWs(s, i);
    if (i < s.size() && s[i] == ']') { ++i; return true; }
    while (i < s.size())
    {
        if (++elemCount > kMaxElements) return false;
        Value item;
        if (!ParseValue(s, i, item, depth, elemCount)) return false;
        v.arr.push_back(std::move(item));
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') { ++i; continue; }
        if (i < s.size() && s[i] == ']') { ++i; return true; }
        return false;
    }
    return false;
}

static bool ParseObject(const std::string& s, size_t& i, Value& v, int depth, size_t& elemCount)
{
    if (depth > kMaxDepth) return false;
    v.type = Value::Obj;
    ++i;
    SkipWs(s, i);
    if (i < s.size() && s[i] == '}') { ++i; return true; }
    while (i < s.size())
    {
        if (++elemCount > kMaxElements) return false;
        SkipWs(s, i);
        std::string key;
        if (!ParseString(s, i, key)) return false;
        SkipWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        Value val;
        if (!ParseValue(s, i, val, depth, elemCount)) return false;
        v.obj[std::move(key)] = std::move(val);
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') { ++i; continue; }
        if (i < s.size() && s[i] == '}') { ++i; return true; }
        return false;
    }
    return false;
}

static bool ParseValue(const std::string& s, size_t& i, Value& v, int depth, size_t& elemCount)
{
    if (depth > kMaxDepth) return false;
    SkipWs(s, i);
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '"') { v.type = Value::Str; return ParseString(s, i, v.str); }
    if (c == '{') return ParseObject(s, i, v, depth + 1, elemCount);
    if (c == '[') return ParseArray(s, i, v, depth + 1, elemCount);
    if (c == 't') { if (s.compare(i, 4, "true") == 0) { v.type = Value::Bool; v.b = true; i += 4; return true; } }
    if (c == 'f') { if (s.compare(i, 5, "false") == 0) { v.type = Value::Bool; v.b = false; i += 5; return true; } }
    if (s.compare(i, 4, "null") == 0) { v.type = Value::Null; i += 4; return true; }
    size_t pos = i;
    auto digit = [&] { return pos < s.size() && s[pos] >= '0' && s[pos] <= '9'; };
    if (c == '-') ++pos;
    if (!digit()) return false;
    if (s[pos] == '0') ++pos;
    else while (digit()) ++pos;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        if (!digit()) return false;
        while (digit()) ++pos;
    }
    if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
        ++pos;
        if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
        if (!digit()) return false;
        while (digit()) ++pos;
    }
    char* end = nullptr;
    double number = strtod(s.c_str() + i, &end);
    if (end != s.c_str() + pos || !std::isfinite(number)) return false;
    v.type = Value::Num;
    v.num = number;
    v.str.assign(s, i, pos - i);
    i = pos;
    return true;
}

static bool ParseValue(const std::string& s, size_t& i, Value& v)
{
    size_t elemCount = 0;
    if (!ParseValue(s, i, v, 0, elemCount)) return false;
    SkipWs(s, i);
    return i == s.size();
}

static std::string Escape(const std::string& in)
{
    std::string o = "\"";
    for (unsigned char c : in)
    {
        switch (c)
        {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; sprintf_s(b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    o += "\"";
    return o;
}

static std::string W2U(const std::wstring& w)
{
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static std::wstring U2W(const std::string& s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

static std::string Esc(const std::wstring& w) { return Escape(W2U(w)); }

} // namespace json

// ------------------------------------------------------------------ cache
struct CacheEntry
{
    std::wstring path;
    std::shared_ptr<Tree> tree;
    size_t bytes;
};

static std::list<CacheEntry> g_cache;
static constexpr size_t kMaxCachedTrees = 2;
static constexpr size_t kCacheBudget = 128 * 1024 * 1024;
static AppConfig g_cfg;

static std::wstring NormalizePathForMatch(std::wstring p)
{
    for (auto& c : p) if (c == L'/') c = L'\\';
    if (p.rfind(L"\\\\?\\UNC\\", 0) == 0) p = L"\\\\" + p.substr(8);
    else if (p.rfind(L"\\\\?\\", 0) == 0) p = p.substr(4);
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    return p;
}

static bool GetTree(const std::wstring& pathIn, std::shared_ptr<Tree>& out, std::wstring& error, ScanProgress* progress = nullptr, bool* usedMft = nullptr)
{
    std::wstring path = Trim(pathIn);
    if (path.empty()) { error = L"path is required"; return false; }
    if (path.find(L'\0') != std::wstring::npos) { error = L"invalid path"; return false; }
    std::wstring normKey = NormalizePathForMatch(path);
    if (normKey.size() == 2 && normKey[1] == L':') {
        normKey += L'\\';
        path += L'\\';
    }
    auto cached = std::find_if(g_cache.begin(), g_cache.end(), [&](const CacheEntry& entry) {
        return _wcsicmp(entry.path.c_str(), normKey.c_str()) == 0;
    });
    if (cached != g_cache.end()) {
        if (!progress) {
            g_cache.splice(g_cache.begin(), g_cache, cached);
            out = g_cache.front().tree;
            return true;
        }
        g_cache.erase(cached);
    }
    auto tree = std::make_shared<Tree>();
    ScanOptions opt;
    opt.mode = normKey.size() == 3 && normKey[1] == L':' && normKey[2] == L'\\'
        ? ScanOptions::Auto : ScanOptions::Fast;
    opt.includePseudo = false;
    opt.scanAds = g_cfg.scanAds;
    if (!ScanPath(path, opt, *tree, progress, usedMft))
    {
        error = L"scan failed: " + path;
        return false;
    }
    tree->ApplyGroups(g_cfg.classes);
    const size_t bytes = sizeof(CacheEntry) + sizeof(Tree) +
        tree->nodes.capacity() * sizeof(Node) + tree->names.capacity() * sizeof(wchar_t) +
        (normKey.capacity() + tree->rootPath.capacity() + tree->volumeFs.capacity()) * sizeof(wchar_t) +
        tree->HardLinks().size() * (sizeof(Tree::LinkMap::value_type) + 5 * sizeof(void*));
    if (bytes <= kCacheBudget)
    {
        size_t retained = 0;
        for (const auto& entry : g_cache) retained += entry.bytes;
        while (!g_cache.empty() && (g_cache.size() >= kMaxCachedTrees || retained > kCacheBudget - bytes))
        {
            retained -= g_cache.back().bytes;
            g_cache.pop_back();
        }
        g_cache.push_front({std::move(normKey), tree, bytes});
    }
    out = std::move(tree);
    return true;
}

static uint32_t ResolveNode(Tree& t, const std::wstring& path, bool* isFile = nullptr)
{
    if (isFile) *isFile = false;
    std::wstring target = NormalizePathForMatch(Trim(path));
    if (target.empty()) return t.root;
    std::wstring rootPath = NormalizePathForMatch(t.Path(t.root));
    std::wstring rel = target;
    if (target.size() >= rootPath.size() && _wcsnicmp(target.c_str(), rootPath.c_str(), rootPath.size()) == 0)
        rel = target.substr(rootPath.size());
    uint32_t cur = t.root;
    size_t pos = 0;
    while (pos < rel.size())
    {
        size_t nx = rel.find_first_of(L"\\/", pos);
        std::wstring part = rel.substr(pos, nx == std::wstring::npos ? std::wstring::npos : nx - pos);
        if (!part.empty())
        {
            uint32_t child = t.FindChild(cur, part);
            if (child == Node::kNone) return Node::kNone;
            cur = child;
        }
        if (nx == std::wstring::npos) break;
        pos = nx + 1;
    }
    if (isFile) *isFile = t.nodes[cur].IsFile();
    return cur;
}

// ------------------------------------------------------------------ tool helpers
static int BoundedCount(const json::Value& value, int fallback, int maximum = 1000)
{
    return static_cast<int>(std::clamp(value.AsNum(fallback), 0.0, static_cast<double>(maximum)));
}

static std::string NodeJson(Tree& t, uint32_t n, bool withPath = true)
{
    const Node& nd = t.nodes[n];
    std::string o = "{";
    o += "\"name\":" + json::Esc(t.Name(n));
    const char* kind = nd.IsFile() ? "file" : (nd.kind == (uint8_t)Kind::Drive ? "drive" : "folder");
    o += ",\"type\":\"" + std::string(kind) + "\"";
    o += ",\"size\":" + std::to_string(nd.size);
    o += ",\"disk_size\":" + std::to_string(nd.disk);
    o += ",\"size_human\":" + json::Esc(FmtSize(nd.disk));
    o += ",\"attributes\":" + json::Esc(AttrFlags(nd.attrs));
    o += ",\"modified\":" + json::Esc(FmtDateTime(nd.modified));
    int kids = 0;
    for (uint32_t c = nd.firstChild; c != Node::kNone; c = t.nodes[c].nextSibling) kids++;
    o += ",\"children\":" + std::to_string(kids);
    if (withPath) o += ",\"path\":" + json::Esc(t.Path(n));
    if (nd.tag) o += ",\"tag\":" + std::to_string(nd.tag);
    o += "}";
    return o;
}

static std::string ToolResult(const std::string& text, bool isError = false)
{
    return std::string("{\"content\":[{\"type\":\"text\",\"text\":") + json::Escape(text) +
           "}]" + (isError ? ",\"isError\":true" : "") + "}";
}

static std::string JsonResult(const std::string& json) { return ToolResult(json); }

static std::vector<uint32_t> SortedChildren(Tree& t, uint32_t n, bool desc = true)
{
    std::vector<uint32_t> kids;
    for (uint32_t c = t.nodes[n].firstChild; c != Node::kNone; c = t.nodes[c].nextSibling) kids.push_back(c);
    std::sort(kids.begin(), kids.end(), [&](uint32_t a, uint32_t b)
    { return desc ? t.nodes[a].disk > t.nodes[b].disk : t.nodes[a].disk < t.nodes[b].disk; });
    return kids;
}

// P0-3: iterative traversal to avoid stack overflow on deep \\?\ directory trees.
static void CollectAll(Tree& t, uint32_t root, std::vector<uint32_t>& out)
{
    if (!t.Valid(root)) return;
    std::vector<uint32_t> stack;
    stack.push_back(root);
    while (!stack.empty())
    {
        uint32_t n = stack.back();
        stack.pop_back();
        out.push_back(n);
        for (uint32_t c = t.nodes[n].firstChild; c != Node::kNone && t.Valid(c); c = t.nodes[c].nextSibling)
            stack.push_back(c);
    }
}

// ------------------------------------------------------------------ tools
static std::string ToolScan(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    if (path.empty()) return ToolResult("path is required", true);
    std::shared_ptr<Tree> t;
    std::wstring err;
    ScanProgress progress;
    bool usedMft = false;
    if (!GetTree(path, t, err, &progress, &usedMft)) return ToolResult(json::W2U(err), true);

    VolumeInfo vi = QueryVolume(path);
    std::string o = "{";
    o += "\"root\":" + json::Esc(t->Path(t->root));
    o += ",\"scan_mode\":" + json::Escape(usedMft ? "mft" : "fast");
    o += ",\"incomplete_directories\":" + std::to_string(progress.incompleteDirectories);
    o += ",\"files\":" + std::to_string(t->files);
    o += ",\"folders\":" + std::to_string(t->folders);
    o += ",\"total_size\":" + std::to_string(t->nodes[t->root].size);
    o += ",\"total_disk_size\":" + std::to_string(t->nodes[t->root].disk);
    o += ",\"total_human\":" + json::Esc(FmtSize(t->nodes[t->root].disk));
    o += ",\"volume\":{\"fs\":" + json::Esc(vi.fs) + ",\"cluster\":" + std::to_string(vi.bytesPerCluster) +
         ",\"total\":" + std::to_string(vi.total) + ",\"free\":" + std::to_string(vi.free) +
         ",\"used\":" + std::to_string(vi.total - vi.free) + "}";
    o += ",\"top_children\":[";
    auto kids = SortedChildren(*t, t->root);
    for (size_t i = 0; i < kids.size() && i < 10; ++i)
    {
        if (i) o += ",";
        o += NodeJson(*t, kids[i]);
    }
    o += "]}";
    return JsonResult(o);
}

static std::string ToolListChildren(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    int limit = BoundedCount(args["limit"], 100);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);
    uint32_t n = ResolveNode(*t, path);
    if (n == Node::kNone) return ToolResult("path not found", true);

    std::string o = "{\"path\":" + json::Esc(t->Path(n)) + ",\"children\":[";
    auto kids = SortedChildren(*t, n);
    for (size_t i = 0; i < kids.size() && (int)i < limit; ++i)
    {
        if (i) o += ",";
        o += NodeJson(*t, kids[i]);
    }
    o += "]}";
    return JsonResult(o);
}

// MCP trees are immutable and contain no detached entries. Visit the arena
// once and keep only the best limit matches, with the smallest at the front.
static std::vector<uint32_t> LargestNodes(const Tree& tree, int limit, bool files, const FilterExpr* filter = nullptr)
{
    std::vector<uint32_t> hits;
    if (limit <= 0) return hits;
    hits.reserve(limit);
    auto larger = [&](uint32_t a, uint32_t b) {
        return tree.nodes[a].disk > tree.nodes[b].disk;
    };
    for (uint32_t i = 0; i < tree.nodes.size(); ++i)
    {
        const Node& node = tree.nodes[i];
        if (i == tree.root || !(files ? node.IsFile() : node.IsFolder())) continue;
        if ((int)hits.size() == limit && !larger(i, hits.front())) continue;
        if (filter && !filter->Matches(tree, i, g_cfg.classes)) continue;
        if ((int)hits.size() == limit)
        {
            std::pop_heap(hits.begin(), hits.end(), larger);
            hits.pop_back();
        }
        hits.push_back(i);
        std::push_heap(hits.begin(), hits.end(), larger);
    }
    std::sort_heap(hits.begin(), hits.end(), larger);
    return hits;
}

static std::string ToolLargest(const json::Value& args, bool files)
{
    std::wstring path = json::U2W(args["path"].AsString());
    int limit = BoundedCount(args["limit"], 50);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);

    const auto hits = LargestNodes(*t, limit, files);
    std::string o = "{\"items\":[";
    for (size_t i = 0; i < hits.size(); ++i)
    {
        if (i) o += ",";
        o += NodeJson(*t, hits[i]);
    }
    o += "]}";
    return JsonResult(o);
}

static std::string ToolSearch(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    std::wstring expr = json::U2W(args["filter"].AsString());
    int limit = BoundedCount(args["limit"], 100);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);
    FilterExpr fx = FilterExpr::Parse(expr);
    fx.useAssignedGroups = true;
    if (fx.empty()) return ToolResult("filter is required", true);

    const auto hits = LargestNodes(*t, limit, true, &fx);
    int64_t sum = 0;
    for (uint32_t n : hits) sum += t->nodes[n].disk;

    std::string o = "{\"filter\":" + json::Esc(expr) + ",\"count\":" + std::to_string(hits.size()) +
                    ",\"total_disk_size\":" + std::to_string(sum) + ",\"items\":[";
    for (size_t i = 0; i < hits.size(); ++i)
    {
        if (i) o += ",";
        o += NodeJson(*t, hits[i]);
    }
    o += "]}";
    return JsonResult(o);
}

static std::string ToolTree(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    int depth = BoundedCount(args["depth"], 2, 64);
    int maxNodes = BoundedCount(args["max_nodes"], 500, 10000);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);
    uint32_t start = ResolveNode(*t, path);
    if (start == Node::kNone) return ToolResult("path not found", true);

    std::string out;
    int count = 0;
    std::function<void(uint32_t, int)> walk = [&](uint32_t n, int level)
    {
        if (count >= maxNodes) return;
        ++count;
        out.append((size_t)level * 2, ' ');
        out += "- " + json::W2U(t->Name(n)) + "  (" + json::W2U(FmtSize(t->nodes[n].disk)) + ")\n";
        if (level >= depth) return;
        for (uint32_t c : SortedChildren(*t, n)) {
            if (count >= maxNodes) break;
            walk(c, level + 1);
        }
    };
    walk(start, 0);
    return ToolResult(out);
}

static std::string ToolFileTypes(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    int top = BoundedCount(args["top"], 20);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);

    struct St { int64_t count = 0, size = 0; };
    std::map<std::wstring, St> map;
    std::vector<uint32_t> all;
    CollectAll(*t, t->root, all);
    for (uint32_t n : all)
    {
        if (!t->nodes[n].IsFile()) continue;
        std::wstring name = t->Name(n);
        size_t dot = name.find_last_of(L'.');
        std::wstring ext = dot == std::wstring::npos ? L"(none)" : Lowercase(name.substr(dot + 1));
        auto& st = map[ext];
        st.count++;
        st.size += t->nodes[n].disk;
    }
    std::vector<std::pair<std::wstring, St>> list(map.begin(), map.end());
    std::sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.second.size > b.second.size; });
    if ((int)list.size() > top) list.resize((size_t)std::max(0, top));

    std::string o = "{\"types\":[";
    for (size_t i = 0; i < list.size(); ++i)
    {
        if (i) o += ",";
        o += "{\"extension\":" + json::Esc(list[i].first) + ",\"count\":" + std::to_string(list[i].second.count) +
             ",\"disk_size\":" + std::to_string(list[i].second.size) +
             ",\"size_human\":" + json::Esc(FmtSize(list[i].second.size)) + "}";
    }
    o += "]}";
    return JsonResult(o);
}

static std::string ToolDuplicates(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    int64_t minSize = static_cast<int64_t>(std::clamp(args["min_size_mb"].AsNum(1), 0.0, 0x1p42) * (1024 * 1024));
    int limit = BoundedCount(args["limit"], 30);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);

    std::map<std::pair<std::wstring, int64_t>, std::vector<uint32_t>> groups;
    std::vector<uint32_t> all;
    CollectAll(*t, t->root, all);
    for (uint32_t n : all)
    {
        if (!t->nodes[n].IsFile() || t->nodes[n].size < minSize) continue;
        // Keep just the allocation owner for known aliases. For a resident
        // file with no allocated clusters the group ID is the first path.
        if (auto link = t->HardLinks().find(n); link != t->HardLinks().end() &&
            !t->nodes[n].disk && (link->second.bytes > 0 || n != link->second.group)) continue;
        groups[{ Lowercase(t->Name(n)), t->nodes[n].size }].push_back(n);
    }
    struct Group { int64_t size; std::vector<uint32_t> nodes; };
    std::vector<Group> out;
    for (auto& kv : groups)
        if (kv.second.size() > 1) out.push_back({ kv.first.second, kv.second });
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.size * (a.nodes.size() - 1) > b.size * (b.nodes.size() - 1); });
    if ((int)out.size() > limit) out.resize((size_t)std::max(0, limit));

    int64_t wasted = 0;
    for (auto& g : out) wasted += g.size * (int64_t)(g.nodes.size() - 1);

    std::string o = "{\"wasted_bytes\":" + std::to_string(wasted) +
                    ",\"wasted_human\":" + json::Esc(FmtSize(wasted)) + ",\"groups\":[";
    for (size_t i = 0; i < out.size(); ++i)
    {
        if (i) o += ",";
        o += "{\"size\":" + std::to_string(out[i].size) + ",\"paths\":[";
        for (size_t k = 0; k < out[i].nodes.size(); ++k)
        {
            if (k) o += ",";
            o += json::Esc(t->Path(out[i].nodes[k]));
        }
        o += "]}";
    }
    o += "]}";
    return JsonResult(o);
}

static std::string ToolCleanup(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    int limit = BoundedCount(args["limit"], 100);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);

    struct Item { std::wstring cat, reason, path; int64_t size; };
    std::vector<Item> items;
    std::vector<uint32_t> all;
    CollectAll(*t, t->root, all);
    int64_t now = static_cast<int64_t>(std::time(nullptr));

    for (uint32_t n : all)
    {
        if (!t->nodes[n].IsFile()) continue;
        std::wstring name = t->Name(n);
        std::wstring lower = Lowercase(t->Path(n));
        bool hit = false;
        Item it;
        it.path = t->Path(n);
        it.size = t->nodes[n].disk;

        if (WildcardMatch(name, L"*.tmp") || WildcardMatch(name, L"*.temp") || WildcardMatch(name, L"~$*") ||
            WildcardMatch(name, L"*.bak") || WildcardMatch(name, L"*.dmp") || WildcardMatch(name, L"*.crdownload") ||
            WildcardMatch(name, L"*.part"))
        {
            hit = true;
            it.cat = L"临时/备份文件";
            it.reason = L"扩展名符合临时文件模式";
        }
        else if (lower.find(L"\\windows\\temp\\") != std::wstring::npos ||
                 lower.find(L"\\appdata\\local\\temp\\") != std::wstring::npos)
        {
            hit = true;
            it.cat = L"临时目录";
            it.reason = L"位于 Temp 目录内";
        }
        else if (t->nodes[n].size > 100LL * 1024 * 1024)
        {
            int64_t age = now - FileTimeToSeconds(t->nodes[n].modified);
            bool pkg = lower.size() > 4 && (lower.substr(lower.size() - 4) == L".iso" ||
                                            lower.substr(lower.size() - 4) == L".msi" ||
                                            lower.substr(lower.size() - 4) == L".exe" ||
                                            lower.substr(lower.size() - 4) == L".zip");
            if (pkg && age > 365LL * 86400)
            {
                hit = true;
                it.cat = L"陈旧安装包/镜像";
                it.reason = L"超过 1 年未修改的大体积安装包";
            }
        }
        if (hit) items.push_back(it);
        if (items.size() > 20000) break;
    }

    std::sort(items.begin(), items.end(), [](auto& a, auto& b) { return a.size > b.size; });
    int64_t total = 0;
    for (auto& i : items) total += i.size;
    if ((int)items.size() > limit) items.resize((size_t)std::max(0, limit));

    std::string o = "{\"total_candidate_bytes\":" + std::to_string(total) +
                    ",\"total_human\":" + json::Esc(FmtSize(total)) + ",\"note\":\"" +
                    json::W2U(L"仅建议，不会删除任何文件") + "\",\"items\":[";
    for (size_t i = 0; i < items.size(); ++i)
    {
        if (i) o += ",";
        o += "{\"category\":" + json::Esc(items[i].cat) + ",\"reason\":" + json::Esc(items[i].reason) +
             ",\"risk\":\"unverified\",\"size\":" + std::to_string(items[i].size) +
             ",\"path\":" + json::Esc(items[i].path) + "}";
    }
    o += "]}";
    return JsonResult(o);
}

static std::string ToolVolumeInfo(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    if (path.empty()) path = L"C:\\";
    VolumeInfo vi = QueryVolume(path);
    bool canRead = CanReadVolume(path);
    std::string o = "{";
    o += "\"root\":" + json::Esc(vi.root);
    o += ",\"fs\":" + json::Esc(vi.fs);
    o += ",\"label\":" + json::Esc(vi.label);
    o += ",\"ntfs\":" + std::string(vi.isNtfs ? "true" : "false");
    o += ",\"cluster_bytes\":" + std::to_string(vi.bytesPerCluster);
    o += ",\"total\":" + std::to_string(vi.total);
    o += ",\"free\":" + std::to_string(vi.free);
    o += ",\"total_human\":" + json::Esc(FmtSize(vi.total));
    o += ",\"free_human\":" + json::Esc(FmtSize(vi.free));
    o += ",\"mft_readable\":" + std::string(canRead ? "true" : "false");
    o += ",\"scan_mode\":\"" + std::string(canRead && vi.isNtfs ? "mft" : "fast") + "\"";
    o += "}";
    return JsonResult(o);
}

static std::string ToolExport(const json::Value& args)
{
    std::wstring path = json::U2W(args["path"].AsString());
    std::wstring name = json::U2W(args["config"].AsString());
    if (args.obj.contains("output"))
        return ToolResult("export_report returns report text via MCP. Remove the output parameter.", true);
    if (name.empty()) name = L"Summary";
    const ExportConfig* cfg = nullptr;
    for (auto& e : g_cfg.exports) if (_wcsicmp(e.name.c_str(), name.c_str()) == 0) cfg = &e;
    if (!cfg) return ToolResult("unknown export config: " + json::W2U(name), true);
    std::shared_ptr<Tree> t;
    std::wstring err;
    if (!GetTree(path, t, err)) return ToolResult(json::W2U(err), true);
    bool truncated = false;
    int maxNodes = BoundedCount(args["max_nodes"], 500);
    auto report = ExportPreview(*t, t->root, *cfg, g_cfg.classes, maxNodes, 256 * 1024, truncated);
    std::string o = "{\"report\":" + json::Esc(report) +
                    ",\"truncated\":" + (truncated ? "true" : "false") + "}";
    return JsonResult(o);
}

// ------------------------------------------------------------------ protocol
static std::string Dispatch(const std::string& method, const json::Value& params)
{
    if (method == "initialize")
    {
        return "{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{\"tools\":{}},"
               "\"serverInfo\":{\"name\":\"NeoSniffer\",\"version\":\"" NEOSNIFFER_VERSION_TEXT "\"}}";
    }
    if (method == "tools/list")
    {
        std::string tools = R"({"tools":[
{"name":"scan","description":"扫描一个驱动器或目录，返回总体统计与前 10 大子项。结果会缓存供后续工具使用。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string","description":"要扫描的路径，例如 C:\\ 或 D:\\Projects"}},"required":["path"]}},
{"name":"list_children","description":"列出某个目录的直接子项（按占用降序）。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"limit":{"type":"number","default":100}},"required":["path"]}},
{"name":"largest_files","description":"列出最大的文件。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"limit":{"type":"number","default":50}},"required":["path"]}},
{"name":"largest_folders","description":"列出占用最大的目录。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"limit":{"type":"number","default":50}},"required":["path"]}},
{"name":"search","description":"用 NeoSniffer 过滤器语法（兼容 SpaceSniffer 1.3.0.2）搜索文件，例如 *.iso;>1gb;>1month。按占用降序返回，合计只包含返回项。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"filter":{"type":"string"},"limit":{"type":"number","default":100}},"required":["path","filter"]}},
{"name":"tree","description":"以缩进文本打印目录树（限制深度与节点数）。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"depth":{"type":"number","default":2},"max_nodes":{"type":"number","default":500}},"required":["path"]}},
{"name":"file_types","description":"按扩展名聚合占用。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"top":{"type":"number","default":20}},"required":["path"]}},
{"name":"duplicates","description":"列出同名同大小的候选文件。未比较文件内容，结果仅供人工核对。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"min_size_mb":{"type":"number","default":1},"limit":{"type":"number","default":30}},"required":["path"]}},
{"name":"cleanup_candidates","description":"按路径、扩展名、年龄等条件列出候选文件。删除风险未经验证，需人工核对。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"limit":{"type":"number","default":100}},"required":["path"]}},
{"name":"volume_info","description":"卷信息：文件系统、簇大小、容量、可用空间、是否可用 $MFT 直读。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"}}}},
{"name":"export_report","description":"用内置模板生成报告文本，通过 MCP 返回，并标明是否截断。",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"config":{"type":"string","default":"Summary"},"max_nodes":{"type":"integer","minimum":0,"maximum":1000,"default":500}},"required":["path"]}}
]})";
        std::erase(tools, '\n');
        std::erase(tools, '\r');
        return tools;
    }
    if (method == "tools/call")
    {
        std::string name = params["name"].AsString();
        const json::Value& args = params["arguments"];
        if (name == "scan") return ToolScan(args);
        if (name == "list_children") return ToolListChildren(args);
        if (name == "largest_files") return ToolLargest(args, true);
        if (name == "largest_folders") return ToolLargest(args, false);
        if (name == "search") return ToolSearch(args);
        if (name == "tree") return ToolTree(args);
        if (name == "file_types") return ToolFileTypes(args);
        if (name == "duplicates") return ToolDuplicates(args);
        if (name == "cleanup_candidates") return ToolCleanup(args);
        if (name == "volume_info") return ToolVolumeInfo(args);
        if (name == "export_report") return ToolExport(args);
        return ToolResult("unknown tool: " + name, true);
    }
    return "";
}

static void WriteLine(const std::string& s)
{
    fwrite(s.data(), 1, s.size(), stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

// P0-4: accumulate full JSON-RPC lines up to a safe cap instead of truncating at 64KB.
static constexpr size_t kMaxRequestBytes = 4 * 1024 * 1024;

static bool ReadLineBounded(FILE* in, std::string& out, bool& tooLarge)
{
    out.clear();
    tooLarge = false;
    for (int c; (c = _fgetc_nolock(in)) != EOF;)
    {
        if (c == '\n') return true;
        if (tooLarge) continue;
        if (out.size() == kMaxRequestBytes)
        {
            tooLarge = true;
            out.clear();
        }
        else out.push_back((char)c);
    }
    return tooLarge || !out.empty();
}

int wmain(int argc, wchar_t** argv)
{
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    _setmode(_fileno(stdin), _O_BINARY);
    g_cfg = AppConfig::LoadPortable();

    std::string line;
    bool tooLarge = false;
    while (ReadLineBounded(stdin, line, tooLarge))
    {
        if (tooLarge)
        {
            // P0-4: explicitly report oversized line instead of silently dropping / hanging client.
            WriteLine("{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32600,\"message\":\"Request too large\"}}");
            continue;
        }
        if (line.empty() || line == "\r") continue;

        json::Value req;
        size_t i = 0;
        if (!json::ParseValue(line, i, req))
        {
            // P0-3: return JSON-RPC Parse error (-32700) on malformed JSON or depth/element overflow.
            WriteLine("{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"Parse error\"}}");
            continue;
        }
        if (req.type != json::Value::Obj)
        {
            WriteLine("{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32600,\"message\":\"Invalid Request\"}}");
            continue;
        }

        std::string id;
        const json::Value& idv = req["id"];
        if (idv.type == json::Value::Str) id = json::Escape(idv.str);
        else if (idv.type == json::Value::Num) id = idv.str;
        else if (idv.type == json::Value::Null && req.obj.contains("id")) id = "null";

        std::string method = req["method"].AsString();
        if (method.empty() || (id.empty() && req.obj.contains("id")))
        {
            WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + (id.empty() ? "null" : id) +
                      ",\"error\":{\"code\":-32600,\"message\":\"Invalid Request\"}}");
            continue;
        }

        // notifications (no id) need no response
        if (id.empty()) continue;

        std::string result = Dispatch(method, req["params"]);
        if (result.empty())
        {
            WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id +
                      ",\"error\":{\"code\":-32601,\"message\":\"method not found\"}}");
            continue;
        }
        WriteLine("{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"result\":" + result + "}");
    }
    return 0;
}
