#include "core_output.h"

namespace ss {

void Utf8OutputFile::Append(std::wstring_view text)
{
    if (!valid || text.empty()) return;
    buffer.append(text);
    if (buffer.size() >= 16384) Flush();
}

void Utf8OutputFile::Flush()
{
    if (!valid || buffer.empty()) return;
    if (buffer.size() > INT_MAX) { valid = false; return; }
    const int count = static_cast<int>(buffer.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, buffer.data(), count, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) { valid = false; return; }
    encoded.resize(bytes);
    valid = WideCharToMultiByte(CP_UTF8, 0, buffer.data(), count, encoded.data(), bytes,
                                nullptr, nullptr) == bytes && file.Write(encoded);
    if (valid) written += bytes;
    buffer.clear();
}

bool Utf8OutputFile::Commit(bool durable)
{
    Flush();
    return valid && file.Commit(durable);
}

} // namespace ss
