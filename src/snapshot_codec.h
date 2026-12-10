#pragma once
#include "core_output.h"

namespace ss {

inline constexpr size_t kSsxBlockSize = 1024 * 1024;

class SsxWriter {
public:
    SsxWriter(const std::wstring& path, bool compressed);
    ~SsxWriter();
    bool Good() const { return good; }
    bool Flush(std::string& pending, bool final);

private:
    AtomicOutputFile file;
    HANDLE compressor = nullptr;
    std::string encoded;
    size_t total = 0;
    bool good = false;
};

bool ReadSnapshotBytes(const std::wstring& path, std::string& data, std::wstring& error);

} // namespace ss
