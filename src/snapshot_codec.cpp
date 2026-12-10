#include "snapshot_codec.h"

#include <algorithm>
#include <bit>
// MinGW hides these declarations for the legacy target. Calls resolve at runtime.
#pragma push_macro("NTDDI_VERSION")
#if NTDDI_VERSION < 0x06020000
#undef NTDDI_VERSION
#define NTDDI_VERSION 0x06020000
#endif
#include <compressapi.h>
#pragma pop_macro("NTDDI_VERSION")

namespace ss {
namespace {

constexpr std::string_view kCompressedMagic = "SSZ1";
constexpr size_t kMaxSnapshotBytes = 512u * 1024 * 1024;
constexpr DWORD kAlgorithm = COMPRESS_ALGORITHM_XPRESS_HUFF;

struct CompressionApi {
    HMODULE module = LoadLibraryExW(L"cabinet.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    decltype(&CreateCompressor) create = Get<decltype(create)>("CreateCompressor");
    decltype(&CloseCompressor) close = Get<decltype(close)>("CloseCompressor");
    decltype(&Compress) compress = Get<decltype(compress)>("Compress");
    decltype(&CreateDecompressor) createDecoder = Get<decltype(createDecoder)>("CreateDecompressor");
    decltype(&CloseDecompressor) closeDecoder = Get<decltype(closeDecoder)>("CloseDecompressor");
    decltype(&Decompress) decompress = Get<decltype(decompress)>("Decompress");

    ~CompressionApi() { if (module) FreeLibrary(module); }

    template<typename Fn>
    Fn Get(const char* name) const { return module ? std::bit_cast<Fn>(GetProcAddress(module, name)) : nullptr; }
};

const CompressionApi& Compression()
{
    static const CompressionApi api;
    return api;
}

// Windows x64 and ARM64 both store these wire fields in little-endian order.
struct BlockHeader { uint32_t raw, stored; };
static_assert(sizeof(BlockHeader) == 8 && std::endian::native == std::endian::little);

bool ReadExact(HANDLE file, char* data, size_t bytes)
{
    while (bytes != 0) {
        DWORD read = 0;
        const auto request = static_cast<DWORD>(std::min<size_t>(bytes, 16u * 1024 * 1024));
        if (!ReadFile(file, data, request, &read, nullptr) || read == 0) return false;
        data += read;
        bytes -= read;
    }
    return true;
}

bool ReadBlock(HANDLE file, size_t& remaining, BlockHeader& block)
{
    if (remaining < sizeof(block) || !ReadExact(file, reinterpret_cast<char*>(&block), sizeof(block))) return false;
    remaining -= sizeof(block);
    if (block.raw == 0 || block.raw > kSsxBlockSize || block.stored == 0 ||
        block.stored > block.raw || block.stored > remaining) return false;
    remaining -= block.stored;
    return remaining == 0 || block.raw == kSsxBlockSize;
}

bool ReadCompressedSsx(HANDLE file, size_t bytes, std::string& data, std::wstring& error)
{
    const auto& api = Compression();
    DECOMPRESSOR_HANDLE decoder = nullptr;
    if (!api.createDecoder || !api.decompress || !api.closeDecoder ||
        !api.createDecoder(kAlgorithm, nullptr, &decoder)) {
        error = L"Compressed SSX snapshots require the Windows Compression API";
        return false;
    }
    const bool valid = [&] {
        // Validate framing and the expanded size before allocating the decoded buffer.
        size_t expandedSize = 0;
        size_t remaining = bytes;
        while (remaining != 0) {
            BlockHeader block{};
            if (!ReadBlock(file, remaining, block) || block.raw > kMaxSnapshotBytes - expandedSize ||
                !SetFilePointerEx(file, LARGE_INTEGER{.QuadPart = block.stored}, nullptr, FILE_CURRENT))
                return false;
            expandedSize += block.raw;
        }
        if (expandedSize < 4 || !SetFilePointerEx(file, LARGE_INTEGER{.QuadPart = 4}, nullptr, FILE_BEGIN))
            return false;

        data.resize(expandedSize);
        std::string encoded;
        remaining = bytes;
        size_t offset = 0;
        while (remaining != 0) {
            BlockHeader block{};
            if (!ReadBlock(file, remaining, block) || block.raw > expandedSize - offset) return false;
            char* dest = data.data() + offset;
            if (block.stored == block.raw) {
                if (!ReadExact(file, dest, block.raw)) return false;
            } else {
                encoded.resize(block.stored);
                SIZE_T decoded = 0;
                if (!ReadExact(file, encoded.data(), block.stored) ||
                    !api.decompress(decoder, encoded.data(), encoded.size(), dest, block.raw, &decoded) ||
                    decoded != block.raw) return false;
            }
            offset += block.raw;
        }
        return offset == expandedSize && data.starts_with("SSX1");
    }();
    api.closeDecoder(decoder);
    if (!valid) error = L"Invalid or incomplete compressed SSX snapshot";
    return valid;
}

} // namespace

bool SnapshotCompressionAvailable()
{
    const auto& api = Compression();
    return api.create && api.compress && api.close && api.createDecoder && api.decompress && api.closeDecoder;
}

SsxWriter::SsxWriter(const std::wstring& path, bool compressed) : file(path)
{
    good = file.Good();
    if (good && compressed) {
        const auto& api = Compression();
        COMPRESSOR_HANDLE handle = nullptr;
        good = SnapshotCompressionAvailable() && api.create(kAlgorithm, nullptr, &handle) && file.Write(kCompressedMagic);
        compressor = handle;
        if (good) encoded.resize(kSsxBlockSize);
    }
}

SsxWriter::~SsxWriter()
{
    if (compressor) Compression().close(static_cast<COMPRESSOR_HANDLE>(compressor));
}

bool SsxWriter::Flush(std::string& pending, bool final)
{
    if (!good || pending.size() > kMaxSnapshotBytes - total) return false;
    size_t offset = 0;
    while (pending.size() - offset >= kSsxBlockSize || (final && offset < pending.size())) {
        const auto rawSize = std::min(kSsxBlockSize, pending.size() - offset);
        const std::string_view block(pending.data() + offset, rawSize);
        std::string_view stored = block;
        if (compressor) {
            SIZE_T size = 0;
            if (Compression().compress(static_cast<COMPRESSOR_HANDLE>(compressor), pending.data() + offset,
                                       block.size(), encoded.data(), rawSize, &size)) {
                if (size < rawSize) stored = {encoded.data(), size};
            } else if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return false;
            const BlockHeader header{static_cast<uint32_t>(rawSize), static_cast<uint32_t>(stored.size())};
            if (!file.Write({reinterpret_cast<const char*>(&header), sizeof(header)})) return false;
        }
        if (!file.Write(stored)) return false;
        offset += rawSize;
    }
    pending.erase(0, offset);
    total += offset;
    return !final || file.Commit();
}

bool ReadSnapshotBytes(const std::wstring& path, std::string& data, std::wstring& error)
{
    const auto longPath = ToLongPath(path);
    HANDLE file = CreateFileW(longPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"Could not open snapshot file";
        return false;
    }
    const bool read = [&] {
        LARGE_INTEGER size{};
        constexpr size_t maxContainer = kMaxSnapshotBytes + kMaxSnapshotBytes / kSsxBlockSize * sizeof(BlockHeader) + 4;
        if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) > maxContainer)
            return false;
        const auto bytes = static_cast<size_t>(size.QuadPart);
        char magic[4]{};
        const auto headerSize = std::min(bytes, sizeof(magic));
        if (!ReadExact(file, magic, headerSize)) return false;
        if (std::string_view(magic, headerSize) == kCompressedMagic)
            return ReadCompressedSsx(file, bytes - headerSize, data, error);
        if (bytes > kMaxSnapshotBytes) return false;
        data.assign(magic, headerSize);
        data.resize(bytes);
        return ReadExact(file, data.data() + headerSize, bytes - headerSize);
    }();
    CloseHandle(file);
    if (!read && error.empty()) error = L"Could not read snapshot file or it exceeds the size limit";
    return read;
}

} // namespace ss
