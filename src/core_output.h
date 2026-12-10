#pragma once
#include "core.h"

namespace ss {

// Preserve the previous destination if an output worker fails before committing.
class AtomicOutputFile {
public:
    explicit AtomicOutputFile(const std::wstring& path) : destination(ToLongPath(path))
    {
        const auto slash = destination.find_last_of(L'\\');
        temporary = (slash == std::wstring::npos ? L"" : destination.substr(0, slash + 1)) +
                    L".NeoSniffer-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                    std::to_wstring(GetCurrentThreadId()) + L"-" + std::to_wstring(GetTickCount64()) + L".tmp";
        file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) temporary.clear();
    }

    AtomicOutputFile(const AtomicOutputFile&) = delete;
    AtomicOutputFile& operator=(const AtomicOutputFile&) = delete;

    ~AtomicOutputFile()
    {
        if (Good()) CloseHandle(file);
        if (!temporary.empty()) DeleteFileW(temporary.c_str());
    }

    bool Good() const { return file != INVALID_HANDLE_VALUE; }

    bool Write(std::string_view data)
    {
        if (data.empty()) return Good();
        DWORD written = 0;
        return Good() && WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
               written == data.size();
    }

    bool Commit()
    {
        if (!Good()) return false;
        const bool closed = CloseHandle(file) != FALSE;
        file = INVALID_HANDLE_VALUE;
        if (!closed || !MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING))
            return false;
        temporary.clear();
        return true;
    }

private:
    std::wstring destination, temporary;
    HANDLE file = INVALID_HANDLE_VALUE;
};

} // namespace ss
