// Export template parsing, preview and file generation.
#include "core.h"
#include "core_output.h"
#include <cwctype>

namespace ss {
static constexpr uint32_t kNone = Node::kNone;

namespace {

enum class TokKind { Literal, If, Pad };

struct Tok
{
    TokKind kind = TokKind::Literal;
    std::wstring text;
    // If
    std::vector<Tok> left, right, thenBranch, elseBranch;
    std::wstring op;
    // Pad
    std::vector<Tok> value;
    std::wstring padChar;
    int width = 0;
    bool padRight = false;
};

struct RenderCtx
{
    const TreeView* t = nullptr;
    uint32_t node = kNone;
    uint32_t root = kNone;
    int nesting = 0;
    const FileClasses* fc = nullptr;
};

std::wstring ExpandTag(const std::wstring& tag, const RenderCtx& c);

// P0-3: iterative counting to prevent stack overflow on deep \\?\ trees.
int64_t CountFiles(const TreeView& t, uint32_t root)
{
    if (!t.Valid(root)) return 0;
    int64_t count = 0;
    std::vector<uint32_t> stack;
    stack.push_back(root);
    while (!stack.empty())
    {
        uint32_t cur = stack.back();
        stack.pop_back();
        for (uint32_t k = t.nodes[cur].firstChild; k != kNone && t.Valid(k); k = t.nodes[k].nextSibling)
        {
            if (t.nodes[k].IsFile()) count++;
            else stack.push_back(k);
        }
    }
    return count;
}

int64_t CountFolders(const TreeView& t, uint32_t root)
{
    if (!t.Valid(root)) return 0;
    int64_t count = 0;
    std::vector<uint32_t> stack;
    stack.push_back(root);
    while (!stack.empty())
    {
        uint32_t cur = stack.back();
        stack.pop_back();
        for (uint32_t k = t.nodes[cur].firstChild; k != kNone && t.Valid(k); k = t.nodes[k].nextSibling)
        {
            if (t.nodes[k].IsFolder())
            {
                count++;
                stack.push_back(k);
            }
        }
    }
    return count;
}

std::wstring ExpandTag(const std::wstring& tagIn, const RenderCtx& c)
{
    if (!c.t || !c.t->Valid(c.node)) return L"";
    std::wstring tag = Lowercase(Trim(tagIn));
    const Node& n = c.t->nodes[c.node];
    if (tag == L"filename" || tag == L"file" || tag == L"name") return c.t->Name(c.node);
    if (tag == L"fileext")
    {
        const auto name = c.t->NameView(c.node);
        size_t dot = name.find_last_of(L'.');
        return (dot == std::wstring::npos || dot == 0) ? L"" : Lowercase(std::wstring(name.substr(dot + 1)));
    }
    if (tag == L"pathfile" || tag == L"path" || tag == L"fullpath") return c.t->Path(c.node);
    if (tag == L"filecreatedate") return FmtDate(n.created);
    if (tag == L"filecreatetime")
    {
        if (n.created.dwLowDateTime == 0 && n.created.dwHighDateTime == 0) return L"-";
        FILETIME l{}; SYSTEMTIME st{};
        if (!FileTimeToLocalFileTime(&n.created, &l) || !FileTimeToSystemTime(&l, &st)) return L"-";
        wchar_t b[16] = {}; _snwprintf_s(b, _countof(b), _TRUNCATE, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond); return b;
    }
    if (tag == L"filecreateage") return FmtAge(n.created);
    if (tag == L"filemodifydate") return FmtDate(n.modified);
    if (tag == L"filemodifytime")
    {
        if (n.modified.dwLowDateTime == 0 && n.modified.dwHighDateTime == 0) return L"-";
        FILETIME l{}; SYSTEMTIME st{};
        if (!FileTimeToLocalFileTime(&n.modified, &l) || !FileTimeToSystemTime(&l, &st)) return L"-";
        wchar_t b[16] = {}; _snwprintf_s(b, _countof(b), _TRUNCATE, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond); return b;
    }
    if (tag == L"filemodifyage") return FmtAge(n.modified);
    if (tag == L"fileaccessdate") return FmtDate(n.accessed);
    if (tag == L"fileaccessage") return FmtAge(n.accessed);
    if (tag == L"sizebytes") return std::to_wstring(n.size);
    if (tag == L"disksizebytes") return std::to_wstring(n.disk);
    if (tag == L"disksize" || tag == L"size") return FmtSize(n.disk);
    if (tag == L"isfile") return n.IsFile() ? L"true" : L"false";
    if (tag == L"isfolder") return n.IsFolder() ? L"true" : L"false";
    if (tag == L"iscontainer") return n.IsFolder() ? L"true" : L"false";
    if (tag == L"nestinglevel") return std::to_wstring(c.nesting);
    if (tag == L"count" || tag == L"localcount")
    {
        int64_t k = 0;
        for (uint32_t x = n.firstChild; x != kNone; x = c.t->nodes[x].nextSibling) k++;
        return std::to_wstring(k);
    }
    if (tag == L"filecount") return std::to_wstring(CountFiles(*c.t, c.node));
    if (tag == L"foldercount") return std::to_wstring(CountFolders(*c.t, c.node));
    if (tag == L"containsfiles") return CountFiles(*c.t, c.node) > 0 ? L"true" : L"false";
    if (tag == L"containsfolders") return CountFolders(*c.t, c.node) > 0 ? L"true" : L"false";
    if (tag == L"percent") return c.t->Valid(c.root) ? FmtPercent(n.disk, c.t->nodes[c.root].disk) : L"0%";
    if (tag == L"tag") return std::to_wstring(n.tag);
    return L"";
}

// P0-3: cap recursion depth for nested export template expressions.
static constexpr int kMaxTemplateDepth = 64;

void RenderToks(const std::vector<Tok>& toks, const RenderCtx& c, std::wstring& out, int depth = 0);

std::wstring RenderOne(const Tok& tk, const RenderCtx& c, int depth = 0)
{
    if (depth > kMaxTemplateDepth) return L"";
    std::wstring s;
    switch (tk.kind)
    {
        case TokKind::Literal:
        {
            const std::wstring& raw = tk.text;
            for (size_t i = 0; i < raw.size();)
            {
                if (raw.compare(i, 8, L"&curlyop") == 0) { s += L'{'; i += 8; continue; }
                if (raw.compare(i, 8, L"&curlycl") == 0) { s += L'}'; i += 8; continue; }
                if (raw.compare(i, 8, L"&angleop") == 0) { s += L'<'; i += 8; continue; }
                if (raw.compare(i, 8, L"&anglecl") == 0) { s += L'>'; i += 8; continue; }
                if (raw.compare(i, 3, L"&br") == 0) { s += L"\r\n"; i += 3; continue; }
                if (raw[i] == L'<' && i + 1 < raw.size() && raw[i + 1] == L'%')
                {
                    size_t e = raw.find(L"%>", i + 2);
                    if (e != std::wstring::npos)
                    {
                        s += ExpandTag(raw.substr(i + 2, e - i - 2), c);
                        i = e + 2;
                        continue;
                    }
                }
                s += raw[i++];
            }
            break;
        }
        case TokKind::If:
        {
            std::wstring l, r;
            RenderToks(tk.left, c, l, depth + 1);
            RenderToks(tk.right, c, r, depth + 1);
            bool eq = _wcsicmp(Trim(l).c_str(), Trim(r).c_str()) == 0;
            bool cond = (tk.op == L"!=") ? !eq : eq;
            RenderToks(cond ? tk.thenBranch : tk.elseBranch, c, s, depth + 1);
            break;
        }
        case TokKind::Pad:
        {
            std::wstring v;
            RenderToks(tk.value, c, v, depth + 1);
            int width = std::min(tk.width, 1024);
            if ((int)v.size() >= width) { s = v; break; }
            std::wstring pad((size_t)(width - (int)v.size()), tk.padChar.empty() ? L' ' : tk.padChar[0]);
            s = tk.padRight ? v + pad : pad + v;
            break;
        }
    }
    return s;
}

void RenderToks(const std::vector<Tok>& toks, const RenderCtx& c, std::wstring& out, int depth)
{
    if (depth > kMaxTemplateDepth) return;
    for (auto& t : toks) out += RenderOne(t, c, depth);
}

class Parser
{
public:
    explicit Parser(const std::wstring& s, int depth = 0) : s_(s), depth_(depth) {}

    std::vector<Tok> ParseSeq(wchar_t end)
    {
        std::vector<Tok> seq;
        if (depth_ > kMaxTemplateDepth)
        {
            SkipBalancedToClose(end);
            return seq;
        }
        std::wstring lit;
        auto flush = [&]()
        {
            if (!lit.empty()) { Tok t; t.kind = TokKind::Literal; t.text = lit; seq.push_back(std::move(t)); lit.clear(); }
        };
        while (i_ < s_.size())
        {
            wchar_t c = s_[i_];
            if (end && c == end) { ++i_; break; }
            if (c == L'}') { ++i_; break; }
            if (c == L'{') { flush(); ++i_; seq.push_back(ParseGroup()); continue; }
            lit += c; ++i_;
        }
        flush();
        return seq;
    }

private:
    void SkipWs() { while (i_ < s_.size() && iswspace(s_[i_])) ++i_; }
    void SkipBalancedToClose(wchar_t end)
    {
        int nested = 0;
        while (i_ < s_.size())
        {
            wchar_t c = s_[i_++];
            if (c == L'{') ++nested;
            else if (c == L'}') { if (nested == 0) break; --nested; }
            else if (end && c == end && nested == 0) break;
        }
    }
    bool Starts(const wchar_t* tok)
    {
        size_t n = wcslen(tok);
        return i_ + n <= s_.size() && _wcsnicmp(s_.c_str() + i_, tok, n) == 0;
    }

    Tok ParseGroup()
    {
        if (depth_ >= kMaxTemplateDepth)
        {
            SkipBalancedToClose(L'\0');
            return Tok{};
        }
        ++depth_;
        size_t save = i_;
        SkipWs();
        Tok res;
        if (Starts(L"if")) { i_ += 2; res = ParseIf(); --depth_; return res; }
        if (Starts(L"leftpad") || Starts(L"rightpad"))
        {
            bool right = Starts(L"rightpad");
            i_ += right ? 8 : 7;
            res = ParsePad(right);
            --depth_;
            return res;
        }
        i_ = save;
        res.kind = TokKind::Literal;
        auto seq = ParseSeq(L'\0');
        for (auto& x : seq) res.text += x.text;
        --depth_;
        return res;
    }

    Tok ParseIf()
    {
        Tok tk;
        tk.kind = TokKind::If;
        size_t condStart = i_;
        int depth = 0;
        size_t q = std::wstring::npos;
        for (size_t k = i_; k < s_.size(); ++k)
        {
            wchar_t c = s_[k];
            if (c == L'{') depth++;
            else if (c == L'}') { if (depth == 0) break; depth--; }
            else if (c == L'?' && depth == 0) { q = k; break; }
        }
        if (q == std::wstring::npos) return tk;
        std::wstring cond = s_.substr(condStart, q - condStart);
        size_t opPos = cond.find(L"==");
        tk.op = L"==";
        if (opPos == std::wstring::npos) { opPos = cond.find(L"!="); tk.op = L"!="; }
        if (opPos != std::wstring::npos)
        {
            const auto left = cond.substr(0, opPos);
            const auto right = cond.substr(opPos + 2);
            Parser pl(left, depth_ + 1), pr(right, depth_ + 1);
            tk.left = pl.ParseSeq(L'\0');
            tk.right = pr.ParseSeq(L'\0');
        }
        i_ = q + 1;
        SkipWs();
        if (i_ < s_.size() && s_[i_] == L'{') { ++i_; tk.thenBranch = ParseSeq(L'\0'); }
        SkipWs();
        if (i_ < s_.size() && s_[i_] == L':')
        {
            ++i_; SkipWs();
            if (i_ < s_.size() && s_[i_] == L'{') { ++i_; tk.elseBranch = ParseSeq(L'\0'); }
        }
        SkipWs();
        if (i_ < s_.size() && s_[i_] == L'}') ++i_;
        return tk;
    }

    Tok ParsePad(bool right)
    {
        Tok tk;
        tk.kind = TokKind::Pad;
        tk.padRight = right;
        SkipWs();
        if (i_ < s_.size() && s_[i_] == L'{') { ++i_; tk.value = ParseSeq(L'\0'); }
        SkipWs();
        if (i_ < s_.size() && s_[i_] == L'{')
        {
            ++i_;
            size_t start = i_;
            int depth = 0;
            while (i_ < s_.size())
            {
                wchar_t c = s_[i_];
                if (c == L'{') depth++;
                else if (c == L'}') { if (depth == 0) break; depth--; }
                ++i_;
            }
            tk.padChar = s_.substr(start, i_ - start);
            if (i_ < s_.size() && s_[i_] == L'}') ++i_;
        }
        SkipWs();
        if (i_ < s_.size() && s_[i_] == L'{')
        {
            ++i_;
            size_t start = i_;
            while (i_ < s_.size() && s_[i_] != L'}') ++i_;
            tk.width = static_cast<int>(wcstol(s_.c_str() + start, nullptr, 10));
            if (i_ < s_.size() && s_[i_] == L'}') ++i_;
        }
        SkipWs();
        if (i_ < s_.size() && s_[i_] == L'}') ++i_;
        return tk;
    }

    const std::wstring& s_;
    size_t i_ = 0;
    int depth_ = 0;
};

std::vector<Tok> ParseTemplate(const std::wstring& srcIn)
{
    std::wstring src = srcIn;
    size_t marker = Lowercase(src).find(L"{script}");
    if (marker != std::wstring::npos) src = src.substr(marker + 8);
    Parser p(src);
    return p.ParseSeq(L'\0');
}

} // namespace

std::wstring ExportPreview(const TreeView& t, uint32_t root, const ExportConfig& cfg, const FileClasses& fc,
                           size_t maxNodes, size_t maxChars, bool& truncated)
{
    truncated = false;
    if (!t.Valid(root)) return L"";
    auto toks = ParseTemplate(cfg.script);
    std::wstring out;
    size_t count = 0;

    const auto walk = [&](const auto& self, uint32_t n, int level) -> void
    {
        if (truncated || !t.Valid(n)) return;
        if (count >= maxNodes || level > 512) { truncated = true; return; }
        RenderCtx c{ &t, n, root, level, &fc };
        for (auto& tk : toks) {
            std::wstring text = RenderOne(tk, c);
            if (text.size() > maxChars - out.size()) { truncated = true; return; }
            out += text;
        }
        count++;
        std::vector<uint32_t> kids;
        for (uint32_t k = t.nodes[n].firstChild; k != kNone; k = t.nodes[k].nextSibling) kids.push_back(k);
        std::sort(kids.begin(), kids.end(), [&](uint32_t a, uint32_t b)
        { return t.Disk(a) > t.Disk(b); });
        for (uint32_t k : kids) {
            if (truncated) break;
            self(self, k, level + 1);
        }
    };
    walk(walk, root, 0);
    return out;
}

ExportResult ExportRun(const TreeView& t, uint32_t root, const ExportConfig& cfg, const FileClasses& fc,
                       const std::wstring& outPath, std::function<void(int64_t, int64_t)> progress)
{
    ExportResult r;
    if (!t.Valid(root))
    {
        r.message = L"无效的视图根节点";
        return r;
    }
    auto toks = ParseTemplate(cfg.script);
    Utf8OutputFile file(outPath);
    int64_t total = (int64_t)t.nodes.size(), done = 0;

    const auto walk = [&](const auto& self, uint32_t n, int level) -> void
    {
        if (level > 512 || !t.Valid(n) || !file.Good()) return;
        RenderCtx c{ &t, n, root, level, &fc };
        for (const auto& tk : toks) file.Append(RenderOne(tk, c));
        done++;
        if (progress && (done & 0x3FF) == 0) progress(done, total);
        std::vector<uint32_t> kids;
        for (uint32_t k = t.nodes[n].firstChild; k != kNone; k = t.nodes[k].nextSibling) kids.push_back(k);
        if (cfg.fineSorting == L"size")
            std::sort(kids.begin(), kids.end(), [&](uint32_t a, uint32_t b)
            { return cfg.fineDescending ? t.Disk(a) > t.Disk(b) : t.Disk(a) < t.Disk(b); });
        else if (cfg.fineSorting == L"name")
            std::sort(kids.begin(), kids.end(), [&](uint32_t a, uint32_t b)
            {
                const auto left = t.NameView(a), right = t.NameView(b);
                return CompareStringOrdinal(left.data(), (int)left.size(), right.data(),
                                            (int)right.size(), TRUE) == CSTR_LESS_THAN;
            });
        for (uint32_t k : kids) self(self, k, level + 1);
    };
    walk(walk, root, 0);
    if (progress) progress(done, done);

    if (!file.Commit())
    {
        r.message = L"无法写入文件: " + outPath;
        return r;
    }
    r.ok = true;
    r.bytes = file.BytesWritten();
    r.message = L"导出完成";
    return r;
}

} // namespace ss
