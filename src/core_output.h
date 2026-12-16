#pragma once
#include "core.h"
#include <algorithm>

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
        if (!Good()) return false;
        while (!data.empty())
        {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size(), 16u * 1024 * 1024));
            DWORD written = 0;
            if (!WriteFile(file, data.data(), chunk, &written, nullptr) || !written) return false;
            data.remove_prefix(written);
        }
        return true;
    }

    bool Commit(bool durable = false)
    {
        if (!Good() || (durable && !FlushFileBuffers(file))) return false;
        const bool closed = CloseHandle(file) != FALSE;
        file = INVALID_HANDLE_VALUE;
        if (!closed || !MoveFileExW(temporary.c_str(), destination.c_str(),
                                    MOVEFILE_REPLACE_EXISTING | (durable ? MOVEFILE_WRITE_THROUGH : 0)))
            return false;
        temporary.clear();
        return true;
    }

private:
    std::wstring destination, temporary;
    HANDLE file = INVALID_HANDLE_VALUE;
};

// Buffer UTF-16 rows so large exports need neither a second full copy nor
// a conversion call for every field. Config saves also request durable commit.
class Utf8OutputFile {
public:
    explicit Utf8OutputFile(const std::wstring& path) : file(path), valid(file.Good()) {}
    bool Good() const { return valid; }
    int64_t BytesWritten() const { return written; }
    void Append(std::wstring_view text);
    bool Commit(bool durable = false);

private:
    void Flush();
    AtomicOutputFile file;
    std::wstring buffer;
    std::string encoded;
    int64_t written = 0;
    bool valid;
};

} // namespace ss
