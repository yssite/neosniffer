// Unit test for the NTFS $MFT record parser and run-list decoder.
// Builds synthetic FILE records (the same layout the reader sees on disk) and checks
// that name / parent reference / sizes / attributes / data-run decoding are correct.
// This verifies the algorithm without needing administrator rights or a raw volume read.
#include "../src/core.h"
#include "../src/ui_treemap.h"
#include "../src/ui_legend.h"
#include "../src/ui_treemap_geometry.h"
#include <winioctl.h>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <string_view>
#include <string>
#include <vector>

// hooks exposed by core_scan.cpp when compiled with -DSS_TEST_HOOKS
namespace ss::test {
bool MftParseRecordForTest(void* record, unsigned recSize, int cluster,
                           wchar_t* nameOut, int nameCap, int* isDir,
                           long long* realSize, long long* allocSize,
                           unsigned long long* parentRef, unsigned* attrs,
                           bool scanAds = false, size_t* pathCount = nullptr);
int MftParseRunsForTest(const void* buffer, unsigned len, long long* out, int maxTriples);
long long MftAlignForTest(long long v, int cluster);
}

static int g_failures = 0;

static void Check(bool cond, const char* what)
{
    if (cond) std::printf("  [ok]   %s\n", what);
    else { std::printf("  [FAIL] %s\n", what); ++g_failures; }
}

static bool WriteFixture(const std::wstring& path, std::string_view bytes)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
              written == bytes.size();
    CloseHandle(file);
    return ok;
}

static void CheckSnapshotFixtures(const std::wstring& prefix)
{
    // Fixed SSX1 from its wire layout: root X:\, then a 7-byte file named a.
    const std::string ssx = "SSX1" +
        std::string("\1\3\0\0\0X\0:\0\\\0\0\0\0\0", 15) + std::string(47, '\0') +
        std::string("\1\0\0\0", 4) +
        std::string("\3\1\0\0\0a\0\0\0\0\0\7", 12) + std::string(7, '\0') +
        std::string("\7", 1) + std::string(42, '\0');
    // Legacy SNS records from the documented layout. The file has archive and slack fields.
    const std::string sns = std::string("\2\3\4\0\0\0WDpc", 10) + std::string(48, '\0') +
        std::string("\2\2\4\0\0\0YQ==\1", 11) + std::string(7, '\0') +
        std::string("\xff\x0f\0\0\x20\0\0\0\x2a", 9) + std::string(29, '\0') +
        std::string("\0\0\1\0\1\0", 6);
    const std::string du = "\xef\xbb\xbf<dir> 11 X:\\\r\n<dir> 7 X:\\Foo\\\r\n"
                           "7\tX:\\foo\\\xe6\x96\x87.txt\r\n<dir> 4 X:\\Food\r\n4 X:\\Food\\b\r\n";
    auto check = [&](const wchar_t* name, std::string_view bytes, auto verify, const char* label) {
        std::wstring path = prefix + name;
        if (!WriteFixture(path, bytes)) { Check(false, label); return; }
        ss::Tree loaded;
        std::wstring error;
        bool ok = ss::LoadSnapshot(path, loaded, error);
        Check(verify(ok, loaded), label);
        DeleteFileW(path.c_str());
    };
    check(L"fixed.ssx", ssx, [](bool ok, const ss::Tree& tree) {
        auto child = tree.FindChild(tree.root, L"a");
        return ok && tree.Valid(child) && tree.nodes[child].disk == 7;
    }, "fixed SSX1 preserves file size and hierarchy");
    check(L"partial.ssx", std::string_view(ssx).substr(0, ssx.size() - 1),
        [](bool ok, const ss::Tree& tree) { return !ok && tree.nodes.empty(); },
        "SSX1 with a truncated child is rejected");
    check(L"truncated-ssz.ssx", std::string_view("SSZ1\20\0\0\0\10\0\0\0x", 13),
        [](bool ok, const ss::Tree& tree) { return !ok && tree.nodes.empty(); },
        "compressed SSX with a truncated block is rejected");
    check(L"fixed.sns", sns, [](bool ok, const ss::Tree& tree) {
        auto child = tree.FindChild(tree.root, L"a");
        return ok && tree.Valid(child) && tree.nodes[child].size == 1 && tree.nodes[child].disk == 4096 &&
               tree.nodes[child].attrs == FILE_ATTRIBUTE_ARCHIVE && tree.nodes[child].created.dwLowDateTime == 42;
    }, "fixed SNS preserves slack, attributes and timestamps");
    check(L"partial.sns", std::string_view(sns).substr(0, sns.size() - 9),
        [](bool ok, const ss::Tree&) { return !ok; }, "SNS with a truncated record is rejected");
    check(L"fixed.du", du, [](bool ok, const ss::Tree& tree) {
        auto foo = tree.FindChild(tree.root, L"Foo");
        auto food = tree.FindChild(tree.root, L"Food");
        return ok && tree.Valid(tree.FindChild(foo, L"\u6587.txt")) &&
               tree.Valid(tree.FindChild(food, L"b")) && tree.nodes[tree.root].disk == 11;
    }, "fixed DU handles BOM, Unicode, separators and prefix-sharing siblings");
    check(L"partial.du", "<dir> 7 X:\\\r\n7",
        [](bool ok, const ss::Tree& tree) { return !ok && tree.nodes.empty(); },
        "DU with a truncated record is rejected");

    if (ss::SnapshotCompressionAvailable()) {
        ss::Tree source;
        source.root = source.AddNode(ss::Node::kNone, L"X:\\CompressionFixture", ss::Kind::Folder);
        constexpr int fileCount = 8000;
        for (int i = 0; i < fileCount; ++i) {
            auto child = source.AddNode(source.root, L"repeated-filename-\u6587-" + std::to_wstring(i), ss::Kind::File);
            source.nodes.edit(child).disk = 4096;
            source.nodes.edit(child).size = 130;
            source.nodes.edit(child).modified.dwLowDateTime = 42;
        }
        source.Aggregate();
        const auto path = prefix + L"compressed.ssx";
        const bool written = ss::SaveSnapshot(source, path, ss::SnapshotFormat::CompressedSsx);
        ss::Tree loaded;
        std::wstring error;
        const bool read = written && ss::LoadSnapshot(path, loaded, error);
        const auto child = loaded.FindChild(loaded.root, L"repeated-filename-\u6587-7999");
        Check(read && loaded.nodes.size() == source.nodes.size() && loaded.Valid(child) &&
              loaded.nodes[loaded.root].disk == source.nodes[source.root].disk &&
              loaded.nodes[child].size == 130 && loaded.nodes[child].modified.dwLowDateTime == 42,
              "multi-block compressed SSX preserves hierarchy, bytes and timestamps");
        DeleteFileW(path.c_str());
    }
}

static void CheckConfigSave(const std::wstring& prefix)
{
    std::wstring path = prefix + L"config.xml";
    auto config = ss::AppConfig::Default();
    Check(config.levelContrast == 25, "new configurations use level contrast 25");
    config.path = path;
    Check(config.showTypeHints, "folder type hints default to enabled");
    config.showTypeHints = false;
    config.fontSize = 13;
    config.levelContrast = 10;
    Check(config.Save(), "configuration saved by replacement");
    HANDLE locked = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    config.fontSize = 9;
    Check(locked != INVALID_HANDLE_VALUE && !config.Save(), "locked configuration reports a failed save");
    if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
    auto restored = ss::AppConfig::Default();
    Check(restored.Load(path) && restored.fontSize == 13, "failed replacement preserves the previous configuration");
    Check(!restored.showTypeHints, "disabled folder type hints survive a config reload");
    Check(restored.levelContrast == 10, "existing configurations keep their saved level contrast");
    Check(!restored.Load(path, 16) && restored.fontSize == 13,
          "oversized configuration import is rejected before applying any settings");
    config.classes.items.clear();
    Check(config.Save() && restored.Load(path) && restored.classes.items.empty(),
          "intentionally empty File Types survive a configuration round trip");
    DeleteFileW(path.c_str());
    Check(WriteFixture(path, "<SpaceSnifferConfig><fontSize>16</fontSize>") &&
          !restored.Load(path) && restored.fontSize == 9,
          "incomplete XML is rejected before applying any settings");
    DeleteFileW(path.c_str());
    Check(WriteFixture(path, "<unrelated><!-- <SpaceSnifferConfig><fontSize>16</fontSize></SpaceSnifferConfig> --></unrelated>") &&
          !restored.Load(path) && restored.fontSize == 9,
          "a configuration element inside an unrelated document is rejected");
    DeleteFileW(path.c_str());
}

static void CheckSparseAllocation(const std::wstring& directory)
{
    const std::wstring path = directory + L"\\sparse.bin";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    Check(file != INVALID_HANDLE_VALUE, "isolated sparse test file created");
    if (file == INVALID_HANDLE_VALUE) return;
    constexpr int64_t logicalSize = 16 * 1024 * 1024;
    LARGE_INTEGER end{};
    end.QuadPart = logicalSize;
    FILE_ZERO_DATA_INFORMATION hole{};
    hole.FileOffset.QuadPart = 65536;
    hole.BeyondFinalZero = end;
    DWORD bytes = 0;
    bool sparse = DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &bytes, nullptr) &&
                  SetFilePointerEx(file, end, nullptr, FILE_BEGIN) && SetEndOfFile(file) &&
                  DeviceIoControl(file, FSCTL_SET_ZERO_DATA, &hole, sizeof(hole), nullptr, 0, &bytes, nullptr);
    CloseHandle(file);
    if (sparse)
    {
        DWORD high = 0;
        DWORD low = GetCompressedFileSizeW(path.c_str(), &high);
        const int64_t allocated = (int64_t)(((uint64_t)high << 32) | low);
        ss::ScanOptions options;
        options.mode = ss::ScanOptions::Fast;
        ss::Tree tree;
        ss::ScanProgress progress;
        bool ok = ss::ScanPath(directory, options, tree, &progress, nullptr);
        auto node = tree.FindChild(tree.root, L"sparse.bin");
        Check(ok && tree.Valid(node) && allocated < logicalSize &&
              tree.nodes[node].size == logicalSize && tree.nodes[node].disk == allocated,
              "directory scan uses actual allocation for sparse files");
        Check(progress.GetStage() == ss::ScanProgress::Stage::Enumerating &&
              progress.files == 1 && progress.bytes == logicalSize && progress.mftBytesTotal == 0,
              "directory progress reports enumerated files and bytes");
        if (!ss::CanReadVolume(directory))
        {
            options.mode = ss::ScanOptions::Auto;
            ss::ScanProgress fallback;
            bool usedMft = true;
            Check(ss::ScanPath(directory, options, tree, &fallback, &usedMft) && !usedMft &&
                  fallback.GetStage() == ss::ScanProgress::Stage::Enumerating && fallback.files == 1 &&
                  fallback.mftIssue.issue != ss::ScanIssue::None,
                  "auto scan reports the reason for fallback and directory progress");
        }
        ss::ScanProgress cancelled;
        cancelled.RequestCancel();
        Check(!ss::ScanPath(directory, options, tree, &cancelled, nullptr) && tree.nodes.empty() &&
              cancelled.GetStage() == ss::ScanProgress::Stage::Preparing,
              "a previously cancelled scan produces no tree");
    }
    else std::printf("  [skip] sparse allocation unavailable on the test filesystem\n");
    DeleteFileW(path.c_str());

    ss::Tree missingTree;
    ss::ScanProgress missing;
    ss::ScanOptions opt;
    opt.mode = ss::ScanOptions::Fast;
    Check(!ss::ScanPath(path, opt, missingTree, &missing, nullptr) &&
          missing.directoryIssue.issue == ss::ScanIssue::DirectoryOpen &&
          missing.directoryIssue.error == ERROR_FILE_NOT_FOUND,
          "a missing scan target reports the original Win32 error");
}

static void CheckNtfsAccounting(const std::wstring& directory)
{
    const auto volume = ss::QueryVolume(directory);
    if (!volume.isNtfs)
    {
        std::printf("  [skip] NTFS hard links, resident data and streams require an NTFS fixture\n");
        return;
    }
    const auto sub = directory + L"\\secondary";
    const auto resident = directory + L"\\tiny.txt";
    const auto original = directory + L"\\payload.bin";
    const auto alias = sub + L"\\alias.bin";
    const int64_t bytes = 2 * volume.bytesPerCluster;
    const std::string payload((size_t)bytes, 'x');
    const bool ready = CreateDirectoryW(sub.c_str(), nullptr) && WriteFixture(resident, "abc") &&
        WriteFixture(original, payload) && CreateHardLinkW(alias.c_str(), original.c_str(), nullptr) &&
        WriteFixture(original + L":one", payload) && WriteFixture(original + L":two", payload) &&
        WriteFixture(original + L":tiny", "abc");
    Check(ready, "NTFS fixture creates a resident file, hard link and three named streams");
    if (ready)
    {
        const bool raw = ss::CanReadVolume(directory);
        for (auto mode : {ss::ScanOptions::Fast, ss::ScanOptions::Mft})
        {
            if (mode == ss::ScanOptions::Mft && !raw)
            {
                std::printf("  [skip] raw NTFS scan requires volume access\n");
                continue;
            }
            ss::ScanOptions opt;
            opt.mode = mode;
            ss::Tree tree;
            bool usedMft = false;
            ss::ScanProgress progress;
            bool withoutAds = ss::ScanPath(directory, opt, tree, &progress, &usedMft);
            if (mode == ss::ScanOptions::Mft)
                std::printf("  [MFT fixture] scanned=%d, used=%d, logical=%lld, alloc=%lld, issue=%d, error=%lu\n",
                            withoutAds, usedMft, tree.Valid(tree.root) ? tree.nodes[tree.root].size : -1,
                            tree.Valid(tree.root) ? tree.nodes[tree.root].disk : -1,
                            (int)progress.mftIssue.issue, progress.mftIssue.error);
            Check(withoutAds &&
                  usedMft == (mode == ss::ScanOptions::Mft) && tree.nodes[tree.root].disk == bytes &&
                  tree.nodes[tree.root].size == 2 * bytes + 3,
                  "two paths retain logical size but share one allocation; resident data adds no clusters");
            opt.scanAds = true;
            bool scanned = ss::ScanPath(directory, opt, tree, nullptr, &usedMft);
            auto first = tree.FindChild(tree.root, L"payload.bin");
            auto second = tree.FindChild(tree.FindChild(tree.root, L"secondary"), L"alias.bin");
            Check(scanned && tree.Valid(first) && tree.Valid(second) &&
                  tree.nodes[first].disk + tree.nodes[second].disk == 3 * bytes &&
                  tree.nodes[tree.root].disk == 3 * bytes,
                  "both non-resident named streams are counted once and the resident stream adds no clusters");
            const auto ads = ss::FilterExpr::Parse(L":attr:ads");
            Check(ads.Matches(tree, first, {}) && ads.Matches(tree, second, {}) &&
                  !ads.Matches(tree, tree.FindChild(tree.root, L"tiny.txt"), {}),
                  "ADS filtering finds both hard-link names and excludes plain files");
            ss::Projection index;
            Check(ss::ProjectFilter(tree, tree.root, ss::FilterExpr::Parse(L"alias.bin"),
                      ss::FileClasses::Default(), index) && ss::TreeView(tree, &index).Disk(0) == 3 * bytes,
                  "filtering to one hard link retains its allocation");
            if (tree.Valid(first) && tree.Valid(second))
            {
                const bool firstOwnsAllocation = tree.nodes[first].disk > 0;
                auto removal = tree.Prune({firstOwnsAllocation ? L"payload.bin" : L"secondary\\alias.bin"});
                Check(removal.chargedLinkRemoved && tree.nodes[firstOwnsAllocation ? second : first].disk == 3 * bytes,
                      "pruning the charged hard link transfers its allocation to a surviving path");
            }
            Check(ss::ScanPath(sub, opt, tree, nullptr, nullptr) && tree.nodes[tree.root].disk == 3 * bytes,
                  "scanning the alias directory alone accounts for its file");
        }
    }
    DeleteFileW(alias.c_str());
    DeleteFileW(original.c_str());
    DeleteFileW(resident.c_str());
    RemoveDirectoryW(sub.c_str());
}

static void W32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }
static void W16(uint8_t* p, uint16_t v) { std::memcpy(p, &v, 2); }
static void W64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, 8); }

// ---- builder helpers -------------------------------------------------------
struct Builder
{
    std::vector<uint8_t> buf;
    explicit Builder(size_t size) : buf(size, 0) {}

    // resident attribute: type/len/nameLen/nameOff/flags/id/residentHdr/vlen/voff/flags/resid
    size_t AddResident(uint32_t type, const void* payload, uint32_t payloadLen, uint16_t id)
    {
        size_t p = FindFree();
        uint32_t total = 0x18 + payloadLen;
        total = (total + 7) & ~7u;
        W32(&buf[p], type);
        W32(&buf[p + 4], total);
        buf[p + 8] = 0;                 // resident
        buf[p + 9] = 0;                 // name len
        W16(&buf[p + 10], 0);           // name offset
        W16(&buf[p + 12], 0);           // flags
        W16(&buf[p + 14], id);
        W32(&buf[p + 16], payloadLen);  // value length
        W16(&buf[p + 20], 0x18);        // value offset
        buf[p + 22] = 0;                // indexed flag
        buf[p + 23] = 0;
        std::memcpy(&buf[p + 0x18], payload, payloadLen);
        m_end = p + total;
        return p;
    }

    // non-resident $DATA: allocated / real / compressed sizes + run list
    size_t AddNonResidentData(int64_t allocated, int64_t real, int64_t compressed,
                              uint16_t attrFlags, const std::vector<uint8_t>& runs, uint16_t id,
                              std::wstring_view stream = {})
    {
        size_t p = FindFree();
        uint32_t hdr = 0x48;          // 0x40 fields + CompressedSize at 0x40
        uint32_t runOffset = (hdr + (uint32_t)stream.size() * 2 + 7) & ~7u;
        uint32_t total = runOffset + (uint32_t)runs.size();
        total = (total + 7) & ~7u;
        W32(&buf[p], 0x80);
        W32(&buf[p + 4], total);
        buf[p + 8] = 1;                 // non-resident
        if (!stream.empty())
        {
            buf[p + 9] = (uint8_t)stream.size();
            W16(&buf[p + 10], hdr);
            std::memcpy(&buf[p + hdr], stream.data(), stream.size() * 2);
        }
        W16(&buf[p + 12], attrFlags);
        W16(&buf[p + 14], id);
        W64(&buf[p + 16], 0);           // start VCN
        W64(&buf[p + 24], 0);           // last VCN
        W16(&buf[p + 32], runOffset);   // run list offset
        W64(&buf[p + 40], (uint64_t)allocated);
        W64(&buf[p + 48], (uint64_t)real);
        W64(&buf[p + 64], (uint64_t)compressed);   // CompressedSize (header >= 0x48)
        std::memcpy(&buf[p + runOffset], runs.data(), runs.size());
        m_end = p + total;
        return p;
    }

    size_t FindFree() const { return m_end; }
    size_t m_end = 0x38;
};

static void Finalize(Builder& b, uint16_t flags, uint16_t usaOffset, uint16_t usaCount)
{
    std::memcpy(&b.buf[0], "FILE", 4);
    W16(&b.buf[4], usaOffset);
    W16(&b.buf[6], usaCount);
    W16(&b.buf[0x14], 0x38);            // first attribute offset
    W16(&b.buf[0x16], flags);           // 0x1 in use, 0x2 directory
    W32(&b.buf[0x18], (uint32_t)b.m_end);
    W32(&b.buf[0x1C], (uint32_t)b.buf.size());
    W32(&b.buf[0x2C], 0);               // record number

    // update sequence array: USN + one replacement per sector
    uint16_t usn = 0x0042;
    W16(&b.buf[usaOffset], usn);
    for (uint16_t i = 1; i < usaCount; ++i)
    {
        size_t end = (size_t)i * 512 - 2;
        uint16_t saved = (uint16_t)(0xA000 + i);
        W16(&b.buf[usaOffset + i * 2], saved);
        W16(&b.buf[end], usn);          // what is on disk
    }
}

static void CheckFolderTypes()
{
    using namespace ss;
    using namespace ss::ui;
    static_assert(sizeof(Node) == 72 && sizeof(Projection::Detail) == 24);
    using geometry::TypeFoldSide;
    Check(TypeFoldSide(200, 100, 1, 96, false, false) == 8 &&
          TypeFoldSide(200, 100, 1, 192, false, false) == 17 &&
          TypeFoldSide(20, 14, 4, 96, false, true) == 5 &&
          !TypeFoldSide(19, 14, 2, 96, false, false) && !TypeFoldSide(34, 24, 1, 96, true, false) &&
          !TypeFoldSide(50, 13, 1, 96, false, false), "corner DPI scaling, size floor and clipping thresholds");
    auto classes = FileClasses::Default();
    Tree tree;
    tree.root = tree.AddNode(Node::kNone, L"X:\\", Kind::Drive);
    auto a = tree.AddNode(0, L"A", Kind::Folder);
    auto b = tree.AddNode(0, L"B", Kind::Folder);
    auto add = [&](uint32_t parent, const wchar_t* name, int64_t disk) {
        auto id = tree.AddNode(parent, name, Kind::File);
        tree.nodes.edit(id).disk = disk;
        tree.nodes.edit(id).size = 1000000 - disk;
        return id;
    };
    add(a, L"one.mov", 60);
    add(b, L"two.png", 60);
    add(a, L"three.zip", 45);
    add(b, L"four.zip", 45);
    auto sparse = add(a, L".hidden", 0);
    tree.nodes.edit(tree.AddNode(0, L"Free", Kind::FreeSpace)).disk = 100000;
    tree.nodes.edit(tree.AddNode(0, L"Unknown", Kind::Unknown)).disk = 100000;
    tree.Aggregate();
    tree.ApplyGroups(classes);
    std::atomic<bool> cancel{false};
    TypeIndex index;
    const int zip = classes.IndexOf(L"zip"), mov = classes.IndexOf(L"mov"), png = classes.IndexOf(L"png");
    Check(index.Build(tree, cancel) && index.Find(a).Leader() == mov && index.Find(b).Leader() == png &&
          index.Find(0).Leader() == zip, "child runners-up can be the largest type in the parent");
    auto totals = index.Find(0).totals;
    Check(totals.size() == 4 && totals.front().disk == 90 && totals.front().files == 2 &&
          totals.back().disk == 0 && totals.back().files == 1 && tree.nodes[0].disk == 210,
          "recursive totals exclude virtual space, count sparse files and use allocated bytes");
    auto unclassified = FilterExpr::Parse(TypeFilterTerm(-1, classes));
    Check(unclassified.Matches(tree, sparse, classes) &&
          !unclassified.Matches(tree, tree.FindChild(a, L"one.mov"), classes),
          "unclassified filter includes extensionless names only when no rule matches");
    auto hidden = FilterExpr::Parse(L"|:class:\"Archives/Disk images\"");
    auto assigned = hidden;
    assigned.useAssignedGroups = true;
    bool equivalent = true;
    for (uint32_t i = 0; i < tree.nodes.size(); ++i)
        equivalent &= hidden.Matches(tree, i, classes) == assigned.Matches(tree, i, classes);
    Check(equivalent, "classified view and standalone filter agree on names, sparse files and virtual nodes");
    Projection p;
    Check(ProjectFilter(tree, 0, hidden, classes, p) && index.Build({tree, &p}, cancel) &&
          index.Find(0).Leader() == NoType && index.Find(0).totals.size() == 3,
          "ties have no colored corner in a filtered directory");
    const auto alias = add(b, L"alias.png", 0), owner = add(a, L"owner.mov", 0);
    for (auto id : {alias, owner}) tree.RegisterLink(id, {owner, 400});
    tree.Aggregate();
    tree.ApplyGroups(classes);
    Check(index.Build(tree, cancel) && index.Find(0).Leader() == mov && index.Find(0).totals[0].disk == 460,
          "the charged name sets the hard link type");
    auto onlyB = FilterExpr::Parse(L"\\B");
    Check(ProjectFilter(tree, 0, onlyB, classes, p) && index.Build({tree, &p}, cancel) &&
          index.Find(0).Leader() == png && index.Find(0).totals[0].disk == 460,
          "a filter transfers allocation to the visible alias type");
    ProjectFilter(tree, 0, hidden, classes, p);
    p.Prune(tree, {L"A\\owner.mov", L"A\\.hidden"});
    tree.Prune({L"A\\owner.mov", L"A\\.hidden"});
    TreeView view(tree, &p);
    Check(index.Build(view, cancel) && index.Find(0).Leader() == png && index.Find(0).totals[0].disk == 460 &&
          view.nodes[view.FindChild(0,L"A")].childCount == 1 && tree.nodes[a].childCount == 2,
          "deleting a charged alias and a zero-byte file updates projected types and immediate child counts");
    classes.items.insert(classes.items.begin(), {L"Custom & shots", {L"png"}, RGB(120, 3, 4)});
    tree.ApplyGroups(classes);
    Check(index.Build(view, cancel) && index.Find(0).Leader() == 0 &&
          FilterExpr::Parse(TypeFilterTerm(0, classes)).Matches(tree, alias, classes) &&
          TypeColor(0, classes.items, 0) == RGB(120,3,4), "reclassification, custom colors and filters agree");
    classes.items.push_back(classes.items.front());
    Check(TypeFilterTerm(0, classes).empty(), "ambiguous type names cannot silently broaden a draft filter");
    cancel = true;
    Check(!index.Build(view, cancel), "cancelled type summaries cannot publish");
}

int wmain()
{
    CheckFolderTypes();
    const int kCluster = 4096;
    const DWORD kRecSize = 1024;

    std::printf("MFT record parser unit test (synthetic FILE records)\n");

    // ---------------------------------------------------------------- case 1: regular file
    {
        Builder b(kRecSize);

        // $STANDARD_INFORMATION (resident, 0x48 bytes)
        std::vector<uint8_t> si(0x48, 0);
        int64_t ftCreate = 132000000000000000LL;   // arbitrary FILETIME
        int64_t ftModify = 132000000010000000LL;
        int64_t ftAccess = 132000000020000000LL;
        std::memcpy(&si[0], &ftCreate, 8);
        std::memcpy(&si[8], &ftModify, 8);
        std::memcpy(&si[24], &ftAccess, 8);
        uint32_t fileAttrs = 0x20;                 // ARCHIVE
        std::memcpy(&si[0x20], &fileAttrs, 4);
        b.AddResident(0x10, si.data(), (uint32_t)si.size(), 0);

        // $FILE_NAME (resident)
        const wchar_t* name = L"test.bin";
        uint32_t nameChars = 8;
        std::vector<uint8_t> fn(0x42 + nameChars * 2, 0);
        uint64_t parentRef = (5ull << 48) | 5ull;  // record 5 = volume root
        std::memcpy(&fn[0], &parentRef, 8);
        std::memcpy(&fn[8], &ftCreate, 8);
        std::memcpy(&fn[16], &ftModify, 8);
        int64_t allocSz = 16384, realSz = 12345;
        std::memcpy(&fn[40], &allocSz, 8);
        std::memcpy(&fn[48], &realSz, 8);
        fn[0x40] = (uint8_t)nameChars;             // name length in chars
        fn[0x41] = 1;                              // Win32 namespace
        std::memcpy(&fn[0x42], name, nameChars * 2);
        b.AddResident(0x30, fn.data(), (uint32_t)fn.size(), 1);

        // $DATA (non-resident): allocated 16384, real 12345
        std::vector<uint8_t> runs = { 0x11, 0x04, 0x20, 0x00 };  // 4 clusters @ LCN 0x20
        b.AddNonResidentData(allocSz, realSz, 0, 0x0000, runs, 2);

        // terminate attribute list
        W32(&b.buf[b.m_end], 0xFFFFFFFF);
        Finalize(b, 0x0001, 0x30, 0x03);

        wchar_t outName[128] = {};
        int isDir = -1;
        long long realOut = 0, allocOut = 0;
        unsigned long long parentOut = 0;
        unsigned attrsOut = 0;
        bool ok = ss::test::MftParseRecordForTest(b.buf.data(), kRecSize, kCluster,
                                                 outName, 128, &isDir, &realOut, &allocOut,
                                                 &parentOut, &attrsOut);
        Check(ok, "record parsed");
        Check(std::wstring(outName) == L"test.bin", "file name decoded (UTF-16, namespace 1)");
        Check(isDir == 0, "type = file");
        Check(realOut == 12345, "logical size = 12345");
        Check(allocOut == 16384, "allocated size = 16384 (from $DATA)");
        Check(parentOut == parentRef, "parent reference = record 5");
        Check(attrsOut == 0x20, "attributes = ARCHIVE");
    }

    // Resident default data and additional names/streams on the same record.
    {
        Builder b(kRecSize);
        auto addName = [&](std::wstring_view name, uint64_t parent, uint8_t ns, uint16_t id)
        {
            std::vector<uint8_t> value(0x42 + name.size() * 2);
            W64(value.data(), parent);
            value[0x40] = (uint8_t)name.size();
            value[0x41] = ns;
            std::memcpy(value.data() + 0x42, name.data(), name.size() * 2);
            b.AddResident(0x30, value.data(), (uint32_t)value.size(), id);
        };
        addName(L"PRIMARY", 5, 2, 0);
        addName(L"primary.txt", 5, 1, 1);
        addName(L"alternate.txt", 40, 1, 2);
        b.AddResident(0x80, "abc", 3, 3);
        b.AddNonResidentData(kCluster, kCluster, 0, 0, {0x11, 1, 0x20, 0}, 4, L"one");
        b.AddNonResidentData(2 * kCluster, 2 * kCluster, 0, 0, {0x11, 2, 0x30, 0}, 5, L"two");
        W32(&b.buf[b.m_end], 0xFFFFFFFF);
        Finalize(b, 0x0001, 0x30, 0x03);
        unsigned streamAttrs = 0;
        auto noAds = b.buf;
        long long size = 0, disk = 0;
        size_t names = 0;
        Check(ss::test::MftParseRecordForTest(noAds.data(), kRecSize, kCluster, nullptr, 0, nullptr,
                  &size, &disk, nullptr, nullptr, false, &names) && size == 3 && disk == 0 && names == 2,
              "MFT preserves both real names, omits the DOS alias and charges zero clusters for resident data");
        Check(ss::test::MftParseRecordForTest(b.buf.data(), kRecSize, kCluster, nullptr, 0, nullptr,
                  &size, &disk, nullptr, &streamAttrs, true) && size == 3 && disk == 3 * kCluster &&
                  (streamAttrs & ss::kHasNamedStream),
              "MFT sums the separate allocated sizes of named streams when enabled");
    }

    // ---------------------------------------------------------------- case 2: directory
    {
        Builder b(kRecSize);
        std::vector<uint8_t> si(0x48, 0);
        uint32_t fa = 0x10;                        // DIRECTORY
        std::memcpy(&si[0x20], &fa, 4);
        b.AddResident(0x10, si.data(), (uint32_t)si.size(), 0);

        const wchar_t* name = L"src";
        uint32_t n = 3;
        std::vector<uint8_t> fn(0x42 + n * 2, 0);
        uint64_t parentRef = (42ull << 48) | 42ull;
        std::memcpy(&fn[0], &parentRef, 8);
        fn[0x40] = (uint8_t)n;
        fn[0x41] = 3;                              // Win32&DOS
        std::memcpy(&fn[0x42], name, n * 2);
        b.AddResident(0x30, fn.data(), (uint32_t)fn.size(), 1);
        W32(&b.buf[b.m_end], 0xFFFFFFFF);
        Finalize(b, 0x0003, 0x30, 0x03);           // in use + directory

        wchar_t outName[128] = {};
        int isDir = -1;
        long long realOut = -1, allocOut = -1;
        bool ok = ss::test::MftParseRecordForTest(b.buf.data(), kRecSize, kCluster,
                                                 outName, 128, &isDir, &realOut, &allocOut,
                                                 nullptr, nullptr);
        Check(ok, "directory record parsed");
        Check(std::wstring(outName) == L"src", "directory name decoded");
        Check(isDir == 1, "type = directory");
        Check(realOut == 0 && allocOut == 0, "directory sizes are 0");
    }

    // ---------------------------------------------------------------- case 3: metadata + free records are skipped
    {
        Builder b(kRecSize);
        const wchar_t* name = L"$MFT";
        uint32_t n = 4;
        std::vector<uint8_t> fn(0x42 + n * 2, 0);
        fn[0x40] = (uint8_t)n;
        fn[0x41] = 1;
        std::memcpy(&fn[0x42], name, n * 2);
        b.AddResident(0x30, fn.data(), (uint32_t)fn.size(), 0);
        W32(&b.buf[b.m_end], 0xFFFFFFFF);
        Finalize(b, 0x0001, 0x30, 0x03);
        wchar_t out[64] = {};
        Check(!ss::test::MftParseRecordForTest(b.buf.data(), kRecSize, kCluster, out, 64,
                                               nullptr, nullptr, nullptr, nullptr, nullptr),
              "$MFT metadata record skipped");

        Builder f(kRecSize);
        std::memcpy(&f.buf[0], "FILE", 4);
        W16(&f.buf[0x14], 0x38);
        W16(&f.buf[0x16], 0x0000);                 // not in use
        W32(&f.buf[0x1C], kRecSize);
        Check(!ss::test::MftParseRecordForTest(f.buf.data(), kRecSize, kCluster, out, 64,
                                               nullptr, nullptr, nullptr, nullptr, nullptr),
              "free record skipped");
    }

    // ---------------------------------------------------------------- case 4: compressed file
    {
        Builder b(kRecSize);
        std::vector<uint8_t> si(0x48, 0);
        b.AddResident(0x10, si.data(), (uint32_t)si.size(), 0);
        const wchar_t* name = L"packed.dat";
        uint32_t n = 10;
        std::vector<uint8_t> fn(0x42 + n * 2, 0);
        fn[0x40] = (uint8_t)n;
        fn[0x41] = 1;
        std::memcpy(&fn[0x42], name, n * 2);
        b.AddResident(0x30, fn.data(), (uint32_t)fn.size(), 1);
        std::vector<uint8_t> runs = { 0x11, 0x02, 0x40, 0x00 };  // 2 clusters @ LCN 0x40
        b.AddNonResidentData(8192, 100000, 3000, 0x0001, runs, 2);   // attr flag COMPRESSED
        W32(&b.buf[b.m_end], 0xFFFFFFFF);
        Finalize(b, 0x0001, 0x30, 0x03);

        wchar_t out[64] = {};
        long long realOut = 0, allocOut = 0;
        bool ok = ss::test::MftParseRecordForTest(b.buf.data(), kRecSize, kCluster, out, 64,
                                                  nullptr, &realOut, &allocOut, nullptr, nullptr);
        Check(ok, "compressed record parsed");
        Check(realOut == 100000, "logical size = 100000");
        Check(allocOut == 3000, "compressed -> on-disk size = compressed size (3000)");
    }

    // ---------------------------------------------------------------- case 5: run-list decoder
    {
        // run 1: length 4  at LCN +0x20       -> vcn 0,  lcn 0x20
        // run 2: length 3  at LCN +0x10       -> vcn 4,  lcn 0x30
        // run 3: length 2  at LCN -0x08 (neg) -> vcn 7,  lcn 0x28
        std::vector<uint8_t> runs = {
            0x11, 0x04, 0x20,          // length 4, offset +0x20
            0x11, 0x03, 0x10,          // length 3, offset +0x10
            0x11, 0x02, 0xF8,          // length 2, offset -8 (0xF8 as int8)
            0x00                       // terminator
        };
        long long out[9] = {};
        int n = ss::test::MftParseRunsForTest(runs.data(), (unsigned)runs.size(), out, 3);
        Check(n == 3, "3 runs decoded");
        Check(out[0] == 0 && out[1] == 0x20 && out[2] == 4, "run1: vcn0 lcn0x20 len4");
        Check(out[3] == 4 && out[4] == 0x30 && out[5] == 3, "run2: vcn4 lcn0x30 len3");
        Check(out[6] == 7 && out[7] == 0x28 && out[8] == 2, "run3: negative delta handled (lcn 0x28)");
    }

    // ---------------------------------------------------------------- case 6: cluster alignment
    {
        Check(ss::test::MftAlignForTest(0, 4096) == 0, "align(0) = 0");
        Check(ss::test::MftAlignForTest(1, 4096) == 4096, "align(1) = 4096");
        Check(ss::test::MftAlignForTest(4096, 4096) == 4096, "align(4096) = 4096");
        Check(ss::test::MftAlignForTest(200002, 4096) == 200704, "align(200002) = 200704");
    }

    {
        const auto classes = ss::FileClasses::Default();
        Check(classes.IndexOf(L"WEBM") == classes.IndexOfName(L"Video/Movies") &&
              classes.IndexOf(std::wstring_view(L"MXF-extra", 3)) == classes.IndexOfName(L"Video/Movies") &&
              classes.IndexOf(L"HEIC") == classes.IndexOfName(L"Pictures/Images") &&
              classes.IndexOf(L"VHDX") == classes.IndexOfName(L"Archives/Disk images") &&
              classes.IndexOf(L"FLAC") == classes.IndexOfName(L"Audio/Music") &&
              classes.IndexOf(L"DOCX") == classes.IndexOfName(L"Documents/Office") &&
              classes.IndexOf(L"TS") == -1, "expanded file classes match case-insensitively and avoid ambiguous TS");
    }

    // Live removal preserves surviving identities and independently accounts
    // for the visible projection and unfiltered tree.
    {
        ss::Tree tree;
        const auto root = tree.root = tree.AddNode(ss::Node::kNone, L"X:\\", ss::Kind::Drive);
        const auto docs = tree.AddNode(root, L"Docs", ss::Kind::Folder);
        const auto gone = tree.AddNode(docs, L"gone.txt", ss::Kind::File);
        const auto locked = tree.AddNode(docs, L"locked.txt", ss::Kind::File);
        const auto bin = tree.AddNode(root, L"keep.bin", ss::Kind::File);
        const auto empty = tree.AddNode(root, L"Empty", ss::Kind::Folder);
        const auto freeNode = tree.AddNode(root, L"Free Space", ss::Kind::FreeSpace);
        tree.nodes.edit(gone).disk = 4096;
        tree.nodes.edit(locked).disk = 8192;
        tree.nodes.edit(locked).tag = 2;
        tree.nodes.edit(bin).disk = 16384;
        tree.nodes.edit(freeNode).disk = 65536;
        tree.Aggregate();
        ss::Projection index;
        ss::ProjectFilter(tree, root, ss::FilterExpr::Parse(L"*.txt"), {}, index);
        const ss::TreeView projection(tree, &index);
        const auto projectedDocs = projection.FindChild(projection.root, L"Docs");
        const auto projectedLocked = projection.FindChild(projectedDocs, L"locked.txt");
        const std::vector<std::wstring> partial{L"Docs\\gone.txt", L"Docs\\gone.txt", L"never existed"};
        index.Prune(tree, partial);
        const auto removed = tree.Prune(partial);
        Check(removed.files == 1 && !removed.folders && !tree.Attached(gone) && tree.Attached(locked) &&
              tree.nodes[locked].tag == 2 && projection.nodes.Source(projectedLocked) == locked,
              "partial removal leaves other entries, tags, and projected identities intact");
        Check(tree.nodes[root].disk == 24576 && projection.nodes[projection.root].disk == 8192 &&
              tree.nodes[freeNode].disk == 65536,
              "raw and filtered usage update without counting virtual free space");

        const auto filteredLast = index.Prune(tree, {L"Docs\\locked.txt"});
        const auto realLast = tree.Prune({L"Docs\\locked.txt"});
        Check(filteredLast.files == 1 && filteredLast.folders == 1 &&
              !projection.Attached(projectedDocs) && projection.nodes[projection.root].firstChild == ss::Node::kNone &&
              realLast.files == 1 && realLast.folders == 0 && tree.Attached(docs),
              "last match drops projected folders but keeps real directories");
        const auto batch = tree.Prune({L"Docs\\gone.txt", L"Docs", L"Empty"});
        Check(batch.folders == 2 && !batch.files && !tree.Attached(empty) && !tree.Attached(docs) &&
              tree.nodes[root].disk == 16384,
              "overlapping parent and child removals update the tree only once");
    }

    // The filtered owner can differ from the scan owner. Retained readers
    // must see both old assignments while a deletion and tag edit take place.
    {
        ss::Tree tree;
        const auto root = tree.root = tree.AddNode(ss::Node::kNone, L"X:\\", ss::Kind::Drive);
        const auto a = tree.AddNode(root, L"a.bin", ss::Kind::File);
        const auto dir = tree.AddNode(root, L"b", ss::Kind::Folder);
        const auto b = tree.AddNode(dir, L"alias.txt", ss::Kind::File);
        const auto c = tree.AddNode(root, L"c.txt", ss::Kind::File);
        tree.nodes.edit(dir).tag = 1;
        for (const auto i : {a, b, c})
        {
            tree.nodes.edit(i).size = 2020;
            tree.RegisterLink(i, {a, 4096});
        }
        tree.Aggregate();
        ss::Projection index;
        const auto filter = ss::FilterExpr::Parse(L"*.txt");
        const bool ok = ss::ProjectFilter(tree, root, filter, {}, index);
        ss::TreeView view(tree, &index);
        const auto folder = view.FindChild(view.root, L"b");
        const auto alias = view.FindChild(folder, L"alias.txt");
        const auto last = view.FindChild(view.root, L"c.txt");
        Check(ok && view.Valid(alias) && view.Valid(last) && view.Disk(alias) == 4096 && view.Disk(last) == 0 &&
              view.nodes[view.root].size == 4040 && tree.nodes[a].disk == 4096 &&
              view.NameView(alias).data() == tree.NameView(b).data(),
              "filtered aliases share names and charge the first visible path exactly once");
        const ss::Tree saved = tree;
        const ss::Projection savedIndex = index;
        const ss::TreeView old(saved, &savedIndex);
        tree.nodes.edit(dir).tag = 2;
        const auto tag = ss::FilterExpr::Parse(L":red");
        Check(tag.Matches(saved, b, {}) && !tag.Matches(tree, b, {}) && view.nodes[folder].tag == 2 &&
              old.nodes[folder].tag == 1, "tag inheritance changes only in the edited generation");
        const auto removed = index.Prune(tree, {L"b"});
        tree.Prune({L"b"});
        Check(removed.chargedLinkRemoved && !view.Attached(alias) && view.Disk(last) == 4096 &&
              view.Disk(view.root) == 4096 && tree.nodes[a].disk == 4096 && tree.nodes[c].disk == 0 &&
              old.Disk(alias) == 4096 && old.Disk(last) == 0 && old.Attached(alias),
              "removing a filtered owner transfers its charge independently of raw and background views");
        tree.Prune({L"a.bin"});
        Check(tree.nodes[c].disk == 4096 && tree.nodes[root].disk == 4096 && view.Disk(last) == 4096 &&
              tree.files == 1 && tree.folders == 1 && index.files == 1 && index.folders == 1,
              "raw owner removal, counts and projected allocation remain consistent");
        ss::Projection fresh;
        Check(ss::ProjectFilter(tree, root, filter, {}, fresh) && fresh.rows.size() == 2 &&
              ss::TreeView(tree, &fresh).Disk(0) == 4096, "detached descendants never reappear on refilter");
        const std::atomic<bool> cancel{true};
        Check(!ss::ProjectFilter(tree, root, filter, {}, fresh, &cancel), "cancelled filter is not published");
        Check(ss::WildcardMatch(L"long.Mixed.TXT", L"*.t?t") && ss::WildcardMatch(L"a.bb.cc", L"*.*.c?") &&
              !ss::WildcardMatch(L"a", L"*??") && ss::WildcardMatch(L"", L"*"), "fixed and variable wildcard suffixes");
    }

    {
        ss::Tree tree;
        tree.root = tree.AddNode(ss::Node::kNone, L"X:\\", ss::Kind::Drive);
        const std::wstring name(202, L'\u754c');
        for (int i = 0; i < 3100; ++i) tree.AddNode(tree.root, name, ss::Kind::File);
        const ss::Tree held = tree;
        tree.nodes.edit(2048).tag = 3;
        const auto next = tree.AddNode(tree.root, L"Free Space", ss::Kind::FreeSpace);
        Check(tree.Name(325) == name && tree.Name(3100) == name && tree.Name(next) == L"Free Space" &&
              held.nodes[2048].tag == 0 && &held.nodes[2048] != &tree.nodes[2048] &&
              &held.nodes[1024] == &tree.nodes[1024] && held.NameView(3100).data() == tree.NameView(3100).data() &&
              !held.Valid(next), "page boundaries and appends preserve shared names and untouched node pages");
    }

    // Logical bytes must not displace allocated bytes, even for a huge sparse file.
    {
        ss::Tree tree;
        tree.root = tree.AddNode(ss::Node::kNone, L"X:\\", ss::Kind::Drive);
        auto sparse = tree.AddNode(tree.root, L"virtual.bin", ss::Kind::File);
        auto real = tree.AddNode(tree.root, L"real.bin", ss::Kind::File);
        tree.nodes.edit(sparse).size = 1LL << 30;
        tree.nodes.edit(real).size = tree.nodes.edit(real).disk = 4 << 20;
        tree.Aggregate();
        std::vector<ss::ui::TreemapBox> boxes;
        ss::ui::LayoutTreemap(tree, tree.root, 0, 0, 800, 400, {}, boxes);
        Check(boxes.size() == 1 && boxes.front().node == real &&
              ss::ui::HitTestTreemap(boxes, {799, 399}) == real,
              "layout and hit test give all space to the allocated file");
        auto logical = ss::FilterExpr::Parse(L"s>1mb");
        auto disk = ss::FilterExpr::Parse(L"|<1mb");
        Check(logical.Matches(tree, sparse, {}) && !logical.Uses(ss::FilterTerm::Size) &&
              !disk.Matches(tree, sparse, {}) && disk.Uses(ss::FilterTerm::Size),
              "only allocation filters depend on hard-link owner changes");
        tree.nodes.edit(real).disk = 0;
        tree.Aggregate();
        ss::ui::LayoutTreemap(tree, tree.root, 0, 0, 800, 400, {}, boxes);
        Check(boxes.empty(), "all-zero allocations do not create phantom tiles");
    }

    // Folder totals and filters share the same tree model as the UI and MCP.
    {
        ss::Tree tree;
        ss::FileClasses classes;
        tree.root = tree.AddNode(ss::Node::kNone, L"X:\\", ss::Kind::Drive);
        auto folder = tree.AddNode(tree.root, L"Tagged", ss::Kind::Folder);
        tree.nodes.edit(folder).tag = 1;
        auto file = tree.AddNode(folder, L"disk.iso", ss::Kind::File);
        tree.nodes.edit(file).size = tree.nodes.edit(file).disk = 2LL * 1024 * 1024 * 1024;
        tree.nodes.edit(file).modified = FILETIME{0x34130000, 0x01d4f511};
        tree.nodes.edit(file).attrs = FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_HIDDEN;
        auto freeSpace = tree.AddNode(tree.root, L"Free Space", ss::Kind::FreeSpace);
        tree.nodes.edit(freeSpace).disk = 1024;
        tree.AddNode(tree.root, L"Empty", ss::Kind::Folder);
        tree.Aggregate();
        Check(tree.nodes[tree.root].disk == tree.nodes[file].disk, "volume totals exclude virtual space");
        auto filter = ss::FilterExpr::Parse(L"*.iso;>1gb;>2weeks;:red;:attr:a+h-s");
        Check(filter.Matches(tree, file, classes), "bare size and age filters and inherited tags");
        ss::Projection index;
        Check(ss::ProjectFilter(tree, tree.root, filter, classes, index) && index.rows.size() == 3,
              "filter retains only matching files and ancestor folders");
        const ss::TreeView projected(tree, &index);
        Check(index.rows.size() == 3 && projected.nodes.Source(0) == tree.root &&
              projected.nodes.Source(1) == folder && projected.nodes.Source(2) == file,
              "filter maps retained nodes to their source after dropping folders and virtual nodes");
        auto config = ss::AppConfig::Default();
        for (const auto& item : config.exports)
        {
            if (item.name != L"Simple file list" && item.name != L"File report" && item.name != L"First level")
                continue;
            bool truncated = false;
            auto report = ss::ExportPreview(projected, projected.root, item, classes, 10, 4096, truncated);
            if (item.name == L"Simple file list")
                Check(!truncated && report.find(L"X:\\Tagged\\disk.iso") != std::wstring::npos,
                      "simple file list evaluates its conditional and writes the file path");
            if (item.name == L"File report")
                Check(!truncated && report.find(L"disk.iso") != std::wstring::npos &&
                      report.find(L"if ") == std::wstring::npos,
                      "file report evaluates its nested conditional");
            if (item.name == L"First level")
                Check(!truncated && report.find(L"Tagged") != std::wstring::npos &&
                      report.find(L"disk.iso") == std::wstring::npos,
                      "first level export excludes deeper nodes");
        }
        tree.nodes.edit(file).attrs |= FILE_ATTRIBUTE_SYSTEM;
        Check(!filter.Matches(tree, file, classes), "compact negative attribute excludes system files");
        Check(!ss::FilterExpr::Parse(L":attr:a,h,-s").Matches(tree, file, classes),
              "comma-separated negative attribute excludes system files");

        // Unmatched filter yields empty projected root (no silent fallback to unmatched files).
        ss::Projection emptyIndex;
        auto miss = ss::FilterExpr::Parse(L"*.does_not_exist");
        bool projOk = ss::ProjectFilter(tree, tree.root, miss, classes, emptyIndex);
        const ss::TreeView emptyProj(tree, &emptyIndex);
        Check(projOk && emptyProj.Valid(emptyProj.root) && emptyProj.nodes[emptyProj.root].firstChild == ss::Node::kNone,
              "unmatched filter produces root with zero children");

        // .du and .ssx snapshot save/load round-trip preserves relative names & full paths.
        wchar_t tmpDir[MAX_PATH]{};
        DWORD tempLength = GetTempPathW(MAX_PATH, tmpDir);
        std::wstring testDir = std::wstring(tmpDir) + L"neosniffer-test-" +
            std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
        bool tempReady = tempLength > 0 && tempLength < MAX_PATH && CreateDirectoryW(testDir.c_str(), nullptr);
        if (tempReady) {
            std::wstring prefix = testDir + L"\\";
            std::wstring duPath = prefix + L"roundtrip.du";
            std::wstring ssxPath = prefix + L"roundtrip.ssx";
            Check(ss::SaveSnapshot(tree, duPath), ".du snapshot saved as text");
            ss::Tree duLoaded;
            std::wstring err;
            Check(ss::LoadSnapshot(duPath, duLoaded, err), ".du snapshot loaded");
            uint32_t duFolder = duLoaded.FindChild(duLoaded.root, L"Tagged");
            uint32_t duFile = duLoaded.Valid(duFolder) ? duLoaded.FindChild(duFolder, L"disk.iso") : ss::Node::kNone;
            Check(duLoaded.Valid(duFile) && duLoaded.Path(duFile) == L"X:\\Tagged\\disk.iso",
                  ".du snapshot preserves exact nested path without doubling");
            DeleteFileW(duPath.c_str());

            Check(ss::SaveSnapshot(tree, ssxPath), ".ssx snapshot saved");
            ss::Tree ssxLoaded;
            Check(ss::LoadSnapshot(ssxPath, ssxLoaded, err) && ssxLoaded.nodes[ssxLoaded.root].disk == tree.nodes[tree.root].disk,
                  ".ssx snapshot round-trip preserves total disk size");
            DeleteFileW(ssxPath.c_str());
            CheckSnapshotFixtures(prefix);
            CheckConfigSave(prefix);
            CheckSparseAllocation(testDir);
            CheckNtfsAccounting(testDir);
            RemoveDirectoryW(testDir.c_str());
        }
        else Check(false, "isolated test directory is available");
    }

    std::printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
