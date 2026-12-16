#include "app_cli.h"
#include "app_version.h"
#include "core.h"
#include "i18n.h"

#include <shellapi.h>
#include <algorithm>

namespace ss::cli {
namespace {

std::wstring ScanTarget(std::wstring path)
{
    // Explorer's quoted drive root can leave a literal quote in argv.
    if (!path.empty() && path.back() == L'"') path.back() = L'\\';
    return path;
}

class Console {
public:
    Console()
    {
        output = GetStdHandle(STD_OUTPUT_HANDLE);
        error = GetStdHandle(STD_ERROR_HANDLE);
        const auto redirected = [](HANDLE handle) {
            const DWORD type = GetFileType(handle);
            return type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK;
        };
        const bool outputRedirected = redirected(output);
        const bool errorRedirected = redirected(error);
        // A shell can show a new prompt immediately after launching a Windows-subsystem executable.
        if (!outputRedirected) output = nullptr;
        if (!errorRedirected) error = output;
    }

    bool Ready() const { return output || error; }

    void Write(std::wstring_view line, bool diagnostic = false) const
    {
        HANDLE stream = diagnostic ? error : output;
        if (stream == nullptr || stream == INVALID_HANDLE_VALUE) return;
        int len = WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()),
                                      nullptr, 0, nullptr, nullptr);
        std::string utf8(static_cast<size_t>(len) + 2, '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()),
                            utf8.data(), len, nullptr, nullptr);
        utf8[len] = '\r';
        utf8[len + 1] = '\n';
        DWORD written = 0;
        WriteFile(stream, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    }

private:
    HANDLE output, error;
};

bool RunRequest(const Request& request, const AppConfig& config, const Console& console)
{
    using i18n::T;
    Tree tree;
    if (request.load) {
        console.Write(L"[INFO] Loading snapshot: " + request.target);
        std::wstring error;
        if (!LoadSnapshot(request.target, tree, error)) {
            console.Write(L"[ERROR] Could not load snapshot: " + error, true);
            return false;
        }
    } else {
        console.Write(L"[INFO] Scanning: " + request.target);
        ScanOptions options;
        options.mode = config.useMftScanner ? ScanOptions::Auto : ScanOptions::Fast;
        options.scanAds = config.scanAds;
        ScanProgress progress;
        bool usedMft = false;
        const bool scanned = ScanPath(request.target, options, tree, &progress, &usedMft);
        if (progress.mftIssue.issue != ScanIssue::None)
            console.Write(L"[WARN] MFT direct scan unavailable: " + i18n::DescribeScanIssue(progress.mftIssue), true);
        if (!scanned) {
            const auto detail = i18n::DescribeScanIssue(progress.directoryIssue);
            console.Write(L"[ERROR] Scan failed" + (detail.empty() ? L"." : L": " + detail), true);
            return false;
        }
        if (progress.incompleteDirectories)
            console.Write(L"[WARN] Incomplete directories: " + std::to_wstring(progress.incompleteDirectories) +
                          L". First: " + progress.firstIncompleteDirectory + L" (" +
                          i18n::DescribeScanIssue({ScanIssue::DirectoryRead, progress.firstDirectoryError}) + L")", true);
        console.Write(usedMft ? L"[INFO] Scan mode: MFT direct" : L"[INFO] Scan mode: directory enumeration");
    }

    Projection filtered;
    if (!request.filter.empty()) {
        console.Write(L"[INFO] Applying filter: " + request.filter);
        auto filter = FilterExpr::Parse(request.filter);
        if (filter.empty()) {
            console.Write(L"[ERROR] No valid filter conditions.", true);
            return false;
        }
        if (!ProjectFilter(tree, tree.root, filter, config.classes, filtered)) {
            console.Write(L"[ERROR] Filter could not be applied.", true);
            return false;
        }
    }

    const TreeView view(tree, request.filter.empty() ? nullptr : &filtered);
    const auto& root = view.nodes[view.root];
    console.Write(L"[INFO] Results: " + std::to_wstring(view.nodes.size() - !root.IsFile()) +
                  L" entries, " + std::to_wstring(root.disk) + L" allocated bytes, " +
                  std::to_wstring(root.size) + L" logical bytes.");
    if (request.exportName.empty()) return true;
    const auto match = std::find_if(config.exports.begin(), config.exports.end(), [&](const ExportConfig& report) {
        return _wcsicmp(report.name.c_str(), request.exportName.c_str()) == 0;
    });
    if (match == config.exports.end()) {
        console.Write(L"[ERROR] " + std::wstring(T(L"export.cfg_not_found")) + request.exportName, true);
        return false;
    }
    console.Write(L"[INFO] Exporting " + request.exportName + L": " + request.exportPath);
    if (!ExportRun(view, view.root, *match, config.classes, request.exportPath, nullptr).ok) {
        console.Write(L"[ERROR] Could not write report: " + request.exportPath, true);
        return false;
    }
    console.Write(L"[INFO] Export completed: " + request.exportPath);
    return true;
}

} // namespace

CommandLine ParseCommandLine()
{
    CommandLine command;
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return command;
    auto setError = [&](std::wstring error) {
        if (command.error.empty()) command.error = std::move(error);
    };
    for (int i = 1; i < argc; ++i) {
        const auto token = Lowercase(argv[i]);
        if (token == L"nogui") command.noGui = true;
        else if (token == L"autoclose") command.autoClose = true;
        else if (token == L"help" || token == L"/?" || token == L"-h" || token == L"--help") command.help = true;
        else if (token == L"scan" || token == L"path" || token == L"load") {
            if (i + 1 >= argc || !argv[i + 1][0]) setError(L"Missing path for " + token + L".");
            else command.requests.push_back({token == L"load", ScanTarget(argv[++i])});
        } else if (token == L"filter" || token == L"export") {
            const int operands = token == L"filter" ? 1 : 2;
            if (argc - i <= operands) setError(L"Missing argument for " + token + L".");
            else if (command.requests.empty()) setError(token + L" requires a preceding scan or load.");
            else if (operands == 1) command.requests.back().filter = argv[i + 1];
            else {
                command.requests.back().exportName = argv[i + 1];
                command.requests.back().exportPath = argv[i + 2];
                if (!argv[i + 1][0] || !argv[i + 2][0]) setError(L"Export requires a name and output path.");
            }
            i += std::min(operands, argc - i - 1);
        } else if (!token.empty() && token.front() != L'-' && token.front() != L'/') {
            // Explorer passes bare files and directories when opening paths.
            auto path = ScanTarget(argv[i]);
            DWORD attr = GetFileAttributesW(ToLongPath(path).c_str());
            command.requests.push_back({attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY),
                                        std::move(path)});
        } else setError(L"Unknown argument: " + std::wstring(argv[i]));
    }
    LocalFree(argv);
    return command;
}

const wchar_t* HelpText()
{
    return L"NeoSniffer " NEOSNIFFER_VERSION_TEXT L"\r\n"
           L"Usage: NeoSniffer.exe nogui scan <path> [filter <expression>] [export <name> <output>]\r\n"
           L"       NeoSniffer.exe nogui load <snapshot> [filter <expression>] [export <name> <output>]\r\n"
           L"       NeoSniffer.exe help\r\n"
           L"\r\n"
           L"  nogui       Run in terminal mode and exit when the work is complete.\r\n"
           L"  scan, path  Scan a drive or a directory.\r\n"
           L"  load        Load a .ssx, .sns, or .du snapshot.\r\n"
           L"  filter      Apply a SpaceSniffer-compatible filter to the preceding scan or load.\r\n"
           L"  export      Export that result using a named template.\r\n"
           L"              Built-in names: Summary, Simple file list, File report, First level, CSV.\r\n"
           L"  help        Print this help. Aliases: /?, -h, --help.\r\n"
           L"\r\n"
           L"PowerShell: .\\NeoSniffer.exe nogui scan D:\\ filter \">100mb\" export Summary report.txt | Out-Host\r\n"
           L"PowerShell: .\\NeoSniffer.exe help | Out-Host\r\n"
           L"CMD:        NeoSniffer.exe help | more";
}

int Run(const CommandLine& command, const AppConfig* config)
{
    const Console console;
    if (!console.Ready()) return 2;
    if (command.help) {
        console.Write(HelpText());
        return 0;
    }
    if (!command.error.empty() || command.requests.empty() || !config) {
        console.Write(L"[ERROR] " + (command.error.empty() ? L"Supply a scan or load request." : command.error), true);
        console.Write(L"Run NeoSniffer.exe help with redirected output for usage.", true);
        return 2;
    }

    i18n::Init(L"en");
    bool ok = true;
    for (const auto& request : command.requests)
        if (!RunRequest(request, *config, console)) ok = false;
    return ok ? 0 : 1;
}

} // namespace ss::cli
