// Portable configuration and built-in defaults.
#include "core.h"
#include "core_output.h"
#include <cwchar>

namespace ss {

// ============================================================ tiny XML helpers
static std::wstring ReadWholeFile(const std::wstring& path, size_t maxBytes)
{
    // P0-5: support >MAX_PATH files via \\?\ prefix.
    std::wstring lp = ToLongPath(path);
    HANDLE h = CreateFileW(lp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || static_cast<uint64_t>(size.QuadPart) > maxBytes)
    {
        CloseHandle(h);
        return L"";
    }
    std::string buf((size_t)size.QuadPart, '\0');
    size_t total = 0;
    while (total < buf.size())
    {
        DWORD want = (DWORD)std::min<size_t>(buf.size() - total, 16u * 1024 * 1024);
        DWORD got = 0;
        if (!ReadFile(h, buf.data() + total, want, &got, nullptr) || got == 0) break;
        total += got;
    }
    CloseHandle(h);
    if (total != buf.size()) return L"";
    int need = MultiByteToWideChar(CP_UTF8, 0, buf.data(), (int)buf.size(), nullptr, 0);
    if (need <= 0) return L"";
    std::wstring w((size_t)need, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, buf.data(), (int)buf.size(), w.data(), need);
    return w;
}

// Extracts <name>value</name> from an XML blob (first match).
static std::wstring XmlValue(const std::wstring& xml, const wchar_t* name)
{
    std::wstring open = L"<";
    open += name;
    size_t p = xml.find(open);
    if (p == std::wstring::npos) return L"";
    size_t gt = xml.find(L'>', p);
    if (gt == std::wstring::npos) return L"";
    // self closing?
    if (gt > 0 && xml[gt - 1] == L'/') return L"";
    std::wstring close = L"</";
    close += name;
    close += L'>';
    size_t e = xml.find(close, gt + 1);
    if (e == std::wstring::npos) return L"";
    std::wstring v = xml.substr(gt + 1, e - gt - 1);
    // unescape
    std::wstring out;
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (v[i] == L'&')
        {
            if (v.compare(i, 5, L"&amp;") == 0) { out += L'&'; i += 4; continue; }
            if (v.compare(i, 4, L"&lt;") == 0) { out += L'<'; i += 3; continue; }
            if (v.compare(i, 4, L"&gt;") == 0) { out += L'>'; i += 3; continue; }
            if (v.compare(i, 6, L"&quot;") == 0) { out += L'"'; i += 5; continue; }
            if (v.compare(i, 6, L"&apos;") == 0) { out += L'\''; i += 5; continue; }
        }
        out += v[i];
    }
    return out;
}

static std::wstring XmlEscape(const std::wstring& s)
{
    std::wstring o;
    for (wchar_t c : s)
    {
        switch (c)
        {
            case L'&': o += L"&amp;"; break;
            case L'<': o += L"&lt;"; break;
            case L'>': o += L"&gt;"; break;
            case L'"': o += L"&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

static int ToInt(const std::wstring& s, int def)
{
    if (s.empty()) return def;
    return (int)wcstol(s.c_str(), nullptr, 10);
}

static bool ToBool(const std::wstring& s, bool def)
{
    if (s.empty()) return def;
    std::wstring v = Lowercase(Trim(s));
    return v == L"true" || v == L"1" || v == L"yes";
}

static COLORREF ParseColor(const std::wstring& s, COLORREF def)
{
    std::wstring t = Trim(s);
    if (t.empty()) return def;
    if (t[0] == L'#') t = t.substr(1);
    wchar_t* end = nullptr;
    unsigned long v = wcstoul(t.c_str(), &end, 16);
    if (end == t.c_str()) return def;
    // #AARRGGBB -> RGB
    return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

static std::wstring ColorText(COLORREF c)
{
    wchar_t buf[16];
    _snwprintf_s(buf, _countof(buf), _TRUNCATE, L"#FF%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
    return buf;
}

// ============================================================ file classes
static FileClasses BuiltInFileClasses(bool expanded)
{
    FileClasses fc;
    auto add = [&](const wchar_t* name, COLORREF color, std::vector<std::wstring> exts)
    {
        FileClass c; c.name = name; c.color = color; c.extensions = std::move(exts);
        fc.items.push_back(std::move(c));
    };
    add(L"Video/Movies", RGB(0x3F, 0x7F, 0xBF),
        { L"qt", L"mov", L"mpeg", L"mpg", L"mpe", L"m1s", L"mp4", L"avi", L"mts", L"vob", L"wmv", L"rm", L"3gp", L"mkv" });
    add(L"Executables/System files", RGB(0xBF, 0x5F, 0x3F),
        { L"exe", L"dll", L"sys", L"ini", L"msi", L"log" });
    add(L"Archives/Disk images", RGB(0xBF, 0x9F, 0x3F),
        { L"zip", L"7zip", L"7z", L"rar", L"iso", L"gz", L"bz2", L"xz", L"tar" });
    add(L"Pictures/Images", RGB(0x3F, 0xAF, 0x6F),
        { L"jpg", L"jpeg", L"gif", L"png", L"tif", L"tiff", L"nef", L"raw", L"rw2", L"cr2", L"bmp", L"psd", L"webp", L"svg" });
    add(L"Audio/Music", RGB(0x9F, 0x5F, 0xBF),
        { L"mp2", L"mp3", L"wav", L"ogg", L"aif", L"alp", L"au", L"3gp", L"ac3", L"amr", L"aac", L"m4a",
          L"wma", L"aiff", L"flac", L"voc", L"opus" });
    if (expanded)
    {
        const auto extend = [&](size_t index, std::initializer_list<const wchar_t*> extensions) {
            auto& group = fc.items[index].extensions;
            group.insert(group.end(), extensions.begin(), extensions.end());
        };
        extend(0, { L"m4v", L"m2v", L"m2ts", L"webm", L"flv", L"asf", L"rmvb", L"ogv", L"3g2" });
        extend(1, { L"com", L"scr", L"ocx", L"cpl", L"msp", L"msix", L"msixbundle", L"appx", L"appxbundle" });
        extend(2, { L"tgz", L"tbz", L"tbz2", L"txz", L"zst", L"lz", L"lz4", L"lzma", L"br",
                    L"cab", L"img", L"cue", L"dmg", L"wim", L"esd", L"swm", L"vhd", L"vhdx", L"avhdx", L"vmrs", L"vmdk",
                    L"vdi", L"qcow", L"qcow2", L"ova", L"ovf" });
        extend(3, { L"avif", L"heic", L"heif", L"jxl", L"jp2", L"j2k", L"ico", L"dng", L"arw",
                    L"cr3", L"raf", L"orf", L"psb", L"xcf" });
        extend(4, { L"m4b", L"m4p", L"mka", L"oga", L"weba", L"alac", L"ape", L"dsf", L"dff",
                    L"wv", L"mid", L"midi", L"caf" });
        auto& audio = fc.items[4].extensions;
        std::erase(audio, L"3gp"); // The 3GP container already belongs to Video.
        add(L"Documents/Office", RGB(0x39, 0x9C, 0x9C),
            { L"pdf", L"txt", L"rtf", L"md", L"doc", L"docx", L"docm", L"odt",
              L"xls", L"xlsx", L"xlsm", L"ods", L"csv", L"tsv", L"ppt", L"pptx", L"pptm",
              L"odp", L"epub", L"mobi", L"azw", L"azw3", L"chm" });
    }
    return fc;
}

static FileClasses UpgradeFileClassColors(FileClasses classes)
{
    // Recognize the old built-in swatches independently of extension changes.
    static const auto previous = BuiltInFileClasses(true);
    for (auto& item : classes.items)
    {
        if (item.name == previous.items[0].name && item.color == previous.items[0].color)
        {
            item.color = RGB(0xAF, 0x59, 0x76);
            if (item.extensions == previous.items[0].extensions) item.extensions.push_back(L"mxf");
        }
        else if (item.name == previous.items[2].name && item.color == previous.items[2].color)
            item.color = RGB(0xBF, 0x91, 0x58);
    }
    return classes;
}

FileClasses FileClasses::Default() { return UpgradeFileClassColors(BuiltInFileClasses(true)); }

int FileClasses::IndexOf(std::wstring_view ext) const
{
    for (size_t i = 0; i < items.size(); ++i)
        for (const auto& e : items[i].extensions)
            if (e.size() == ext.size() && (ext.empty() || _wcsnicmp(e.c_str(), ext.data(), ext.size()) == 0))
                return (int)i;
    return -1;
}

int FileClasses::IndexOfName(const std::wstring& name) const
{
    for (size_t i = 0; i < items.size(); ++i)
        if (_wcsicmp(items[i].name.c_str(), name.c_str()) == 0) return (int)i;
    return -1;
}

// ============================================================ default config
static std::vector<ExportConfig> DefaultExports()
{
    std::vector<ExportConfig> v;
    auto mk = [&](const wchar_t* name, const wchar_t* file, const wchar_t* ext,
                  const wchar_t* block, const wchar_t* fine, const wchar_t* script)
    {
        ExportConfig c;
        c.name = name; c.preferredFileName = file; c.preferredExtension = ext;
        c.blockSorting = block; c.fineSorting = fine; c.builtIn = true; c.script = script;
        v.push_back(std::move(c));
    };
    mk(L"Summary", L"NeoSniffer-summary", L".txt", L"folders", L"size",
       L"{script}Total size: <%disksize%>\r\nFolders   : <%foldercount%>\r\nFiles     : <%filecount%>\r\n"
       L"Path      : <%pathfile%>\r\n");
    mk(L"Simple file list", L"NeoSniffer-files", L".txt", L"files", L"size",
       L"{script}{ if {<%isfile%>} == {true} ? {<%disksize%>\t<%pathfile%>{&br}}}");
    mk(L"File report", L"NeoSniffer-report", L".txt", L"files", L"size",
       L"{script}{   if {<%isfile%>} == {true}\r\n"
       L"  ? {  [{leftpad{<%disksize%>}{ }{8}}] <%file%>{&br}}\r\n"
       L"  : {{  if {<%containsfiles%>} == {true}\r\n"
       L"      ? {{&br}<%pathfile%> [<%disksize%>]{&br}}\r\n"
       L"    }}\r\n}");
    mk(L"First level", L"NeoSniffer-level1", L".txt", L"name", L"size",
       L"{script}{ if {<%nestinglevel%>} == {1} ? {<%disksize%>\t<%name%>{&br}}}");
    mk(L"CSV", L"NeoSniffer-export", L".csv", L"files", L"size",
       L"{script}\"<%pathfile%>\",\"<%disksizebytes%>\",\"<%sizebytes%>\",\"<%nestinglevel%>\"{&br}");
    return v;
}

AppConfig AppConfig::Default()
{
    AppConfig c;
    c.classes = FileClasses::Default();
    c.exports = DefaultExports();
    return c;
}

AppConfig AppConfig::LoadPortable()
{
    auto config = Default();
    std::wstring directory(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, directory.data(), static_cast<DWORD>(directory.size()));
    directory.resize(length < directory.size() ? length : 0);
    const auto slash = directory.find_last_of(L"\\/");
    directory.resize(slash == std::wstring::npos ? 0 : slash + 1);

    const auto primary = directory + L"NeoSnifferConfig.xml";
    if (!config.Load(primary))
    {
        config.Load(directory + L"SpaceSnifferConfig.xml");
        config.path = primary;
    }
    return config;
}

bool AppConfig::Load(const std::wstring& file, size_t maxBytes)
{
    path = file;
    std::wstring xml = ReadWholeFile(file, maxBytes);
    constexpr std::wstring_view rootTag = L"<SpaceSnifferConfig";
    size_t root = 0;
    while ((root = xml.find_first_not_of(L"\uFEFF \t\r\n", root)) != std::wstring::npos)
    {
        std::wstring_view endMarker;
        if (xml.compare(root, 2, L"<?") == 0) endMarker = L"?>";
        else if (xml.compare(root, 4, L"<!--") == 0) endMarker = L"-->";
        else break;
        root = xml.find(endMarker, root + 2);
        if (root == std::wstring::npos) return false;
        root += endMarker.size();
    }
    if (root == std::wstring::npos || xml.compare(root, rootTag.size(), rootTag) != 0 ||
        root + rootTag.size() >= xml.size() ||
        std::wstring_view(L"> \t\r\n").find(xml[root + rootTag.size()]) == std::wstring_view::npos ||
        (root = xml.find(L'>', root + rootTag.size())) == std::wstring::npos)
        return false;
    const size_t rootEnd = xml.rfind(L"</SpaceSnifferConfig>");
    if (rootEnd == std::wstring::npos || rootEnd <= root) return false;
    xml.erase(rootEnd);
    xml.erase(0, root + 1);

    refreshDelayMs = ToInt(XmlValue(xml, L"refreshDelayMs"), refreshDelayMs);
    zoomTimeMs = ToInt(XmlValue(xml, L"zoomTimeMs"), zoomTimeMs);
    useRealZoom = ToBool(XmlValue(xml, L"useRealZoom"), useRealZoom);
    useDynaSmooth = ToBool(XmlValue(xml, L"useDynaSmooth"), useDynaSmooth);
    treemapDirect2D = ToBool(XmlValue(xml, L"treemapDirect2D"), treemapDirect2D);
    minElementSizePx = ToInt(XmlValue(xml, L"minElementSizePx"), minElementSizePx);
    initialDetailLevel = ToInt(XmlValue(xml, L"initialDetailLevel"), initialDetailLevel);
    fontSize = ToInt(XmlValue(xml, L"fontSize"), fontSize);
    proportions = ToInt(XmlValue(xml, L"proportions"), proportions);
    levelContrast = ToInt(XmlValue(xml, L"levelContrast"), levelContrast);
    borderContrast = ToInt(XmlValue(xml, L"borderContrast"), borderContrast);
    showFreeSpace = ToBool(XmlValue(xml, L"showFreeSpace"), showFreeSpace);
    showUnknownSpace = ToBool(XmlValue(xml, L"showUnknownSpace"), showUnknownSpace);
    useSorting = ToBool(XmlValue(xml, L"useSorting"), useSorting);
    scanAds = ToBool(XmlValue(xml, L"scanADS"), scanAds);
    darkMode = ToBool(XmlValue(xml, L"darkMode"), darkMode);
    followSystemTheme = ToBool(XmlValue(xml, L"followSystemTheme"), followSystemTheme);
    useMftScanner = ToBool(XmlValue(xml, L"useMftScanner"), useMftScanner);
    hideAdminHint = ToBool(XmlValue(xml, L"hideAdminHint"), hideAdminHint);
    alwaysRunAsAdmin = ToBool(XmlValue(xml, L"alwaysRunAsAdmin"), alwaysRunAsAdmin);
    shellIntegration = ToBool(XmlValue(xml, L"shellIntegration"), shellIntegration);
    {
        std::wstring lang = Lowercase(Trim(XmlValue(xml, L"language")));
        if (lang == L"auto" || lang == L"zh" || lang == L"en") language = lang;
    }
    showTypeHints = ToBool(XmlValue(xml, L"showTypeHints"), showTypeHints);
    showTooltipDate = ToBool(XmlValue(xml, L"showFileTooltipDateTime"), showTooltipDate);
    showTooltipAge = ToBool(XmlValue(xml, L"showFileTooltipAge"), showTooltipAge);
    mouseHover = ToBool(XmlValue(xml, L"mouseHover"), mouseHover);
    logPopup = ToBool(XmlValue(xml, L"logPopup"), logPopup);
    logIssue = ToBool(XmlValue(xml, L"logIssue"), logIssue);
    logWarning = ToBool(XmlValue(xml, L"logWarning"), logWarning);

    std::wstring style = XmlValue(xml, L"initialStyle");
    if (!style.empty()) initialStyle = style;

    driveColor = ParseColor(XmlValue(xml, L"driveColor"), driveColor);
    folderColor = ParseColor(XmlValue(xml, L"folderColor"), folderColor);
    fileColor = ParseColor(XmlValue(xml, L"fileColor"), fileColor);
    if (fileColor == RGB(0x6D, 0x8F, 0xB0)) fileColor = kDefaultFileColor;
    freeColor = ParseColor(XmlValue(xml, L"freeColor"), freeColor);
    unknownColor = ParseColor(XmlValue(xml, L"unknownColor"), unknownColor);

    // file classes
    constexpr std::wstring_view groupsTag = L"<fileGroups>";
    const size_t gp = xml.find(groupsTag);
    const size_t groupsEnd = gp == std::wstring::npos ? gp : xml.find(L"</fileGroups>", gp + groupsTag.size());
    if (groupsEnd != std::wstring::npos)
    {
        FileClasses fc;
        size_t p = gp;
        for (;;)
        {
            size_t s = xml.find(L"<fileGroup>", p);
            if (s >= groupsEnd) break;
            size_t e = xml.find(L"</fileGroup>", s);
            if (e >= groupsEnd) break;
            std::wstring block = xml.substr(s, e - s);
            FileClass c;
            c.name = XmlValue(block, L"name");
            c.color = ParseColor(XmlValue(block, L"color"), RGB(0x80, 0x80, 0x80));
            std::wstring exts = XmlValue(block, L"extensions");
            size_t pos = 0;
            while (pos <= exts.size())
            {
                size_t nx = exts.find(L';', pos);
                std::wstring one = Trim(exts.substr(pos, nx == std::wstring::npos ? std::wstring::npos : nx - pos));
                if (!one.empty()) c.extensions.push_back(one);
                if (nx == std::wstring::npos) break;
                pos = nx + 1;
            }
            if (!c.name.empty()) fc.items.push_back(std::move(c));
            p = e + 12;
        }
        const auto groups = std::wstring_view(xml).substr(gp + groupsTag.size(), groupsEnd - gp - groupsTag.size());
        if (!fc.items.empty() || groups.find_first_not_of(L" \t\r\n") == std::wstring_view::npos)
            classes = fc.items == BuiltInFileClasses(false).items ? FileClasses::Default() : UpgradeFileClassColors(std::move(fc));
    }
    return true;
}

bool AppConfig::Save() const
{
    if (path.empty()) return false;
    std::wstring x;
    x += L"<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<SpaceSnifferConfig>\r\n";
    auto element = [&](const wchar_t* name, std::wstring_view value)
    {
        x += L"  <";
        x += name;
        x += L">";
        x += value;
        x += L"</";
        x += name;
        x += L">\r\n";
    };
    auto num = [&](const wchar_t* name, int value) { element(name, std::to_wstring(value)); };
    auto flag = [&](const wchar_t* name, bool value) { element(name, value ? L"true" : L"false"); };

    num(L"refreshDelayMs", refreshDelayMs);
    num(L"zoomTimeMs", zoomTimeMs);
    flag(L"useRealZoom", useRealZoom);
    flag(L"useDynaSmooth", useDynaSmooth);
    flag(L"treemapDirect2D", treemapDirect2D);
    num(L"minElementSizePx", minElementSizePx);
    num(L"initialDetailLevel", initialDetailLevel);
    num(L"fontSize", fontSize);
    num(L"proportions", proportions);
    flag(L"showFreeSpace", showFreeSpace);
    flag(L"showUnknownSpace", showUnknownSpace);
    flag(L"useSorting", useSorting);
    flag(L"scanADS", scanAds);
    flag(L"darkMode", darkMode);
    flag(L"followSystemTheme", followSystemTheme);
    flag(L"useMftScanner", useMftScanner);
    flag(L"hideAdminHint", hideAdminHint);
    flag(L"alwaysRunAsAdmin", alwaysRunAsAdmin);
    flag(L"shellIntegration", shellIntegration);
    x += L"  <language>" + XmlEscape(language) + L"</language>\r\n";
    flag(L"showTypeHints", showTypeHints);
    flag(L"showFileTooltipDateTime", showTooltipDate);
    flag(L"showFileTooltipAge", showTooltipAge);
    flag(L"mouseHover", mouseHover);
    flag(L"logPopup", logPopup);
    flag(L"logIssue", logIssue);
    flag(L"logWarning", logWarning);
    x += L"  <initialStyle>" + XmlEscape(initialStyle) + L"</initialStyle>\r\n";
    x += L"  <colors>\r\n";
    auto col = [&](const wchar_t* name, COLORREF color)
    {
        x += L"  ";
        element(name, ColorText(color));
    };
    col(L"driveColor", driveColor);
    col(L"folderColor", folderColor);
    col(L"fileColor", fileColor);
    col(L"freeColor", freeColor);
    col(L"unknownColor", unknownColor);
    x += L"    <levelContrast>" + std::to_wstring(levelContrast) + L"</levelContrast>\r\n";
    x += L"    <borderContrast>" + std::to_wstring(borderContrast) + L"</borderContrast>\r\n";
    x += L"  </colors>\r\n";

    x += L"  <fileGroups>\r\n";
    for (auto& c : classes.items)
    {
        std::wstring exts;
        for (size_t i = 0; i < c.extensions.size(); ++i)
        {
            if (i) exts += L';';
            exts += c.extensions[i];
        }
        x += L"    <fileGroup><name>" + XmlEscape(c.name) + L"</name><extensions>" + XmlEscape(exts) +
             L"</extensions><color>" + ColorText(c.color) + L"</color></fileGroup>\r\n";
    }
    x += L"  </fileGroups>\r\n";
    x += L"</SpaceSnifferConfig>\r\n";
    Utf8OutputFile output(path);
    output.Append(x);
    return output.Commit(true);
}

} // namespace ss
