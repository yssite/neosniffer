#pragma once
#include <string>
#include <vector>

namespace ss {
struct AppConfig;

namespace cli {

struct Request {
    bool load = false;
    std::wstring target, filter, exportName, exportPath;
};

struct CommandLine {
    std::vector<Request> requests;
    std::wstring error;
    bool noGui = false;
    bool help = false;
    bool autoClose = false;
};

CommandLine ParseCommandLine();
const wchar_t* HelpText();
int Run(const CommandLine& command, const AppConfig* config = nullptr);

} // namespace cli
} // namespace ss
