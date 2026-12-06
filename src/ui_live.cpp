#include "ui_live.h"
#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace ss::ui {
namespace {

constexpr size_t kMaxPendingPaths = 16384;
constexpr DWORD kBatchWaitMs = 240;
constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr DWORD kNames = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME;
constexpr size_t kNotifyHeader = offsetof(FILE_NOTIFY_INFORMATION, FileName);
constexpr size_t kMaxCaseRenames = 128;

struct CaseRename
{
    std::wstring previous;
    std::wstring current;
};

bool CollectRemoved(const DWORD* buffer, DWORD bytes, std::vector<std::wstring>& paths,
                    std::wstring& precedingRename, std::vector<CaseRename>& renames)
{
    if (!bytes)
    {
        precedingRename.clear();
        return false; // Windows discarded the change list.
    }
    const auto* data = reinterpret_cast<const BYTE*>(buffer);
    for (size_t offset = 0; bytes - offset >= kNotifyHeader;)
    {
        const auto& change = *reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(data + offset);
        if (change.FileNameLength % sizeof(wchar_t) != 0 ||
            change.FileNameLength > bytes - offset - kNotifyHeader)
            return false;
        const std::wstring_view name(change.FileName, change.FileNameLength / sizeof(wchar_t));
        if (change.Action == FILE_ACTION_RENAMED_NEW_NAME && !precedingRename.empty() &&
            name != precedingRename && CompareStringOrdinal(precedingRename.data(), (int)precedingRename.size(),
                name.data(), (int)name.size(), TRUE) == CSTR_EQUAL)
        {
            // Keep original spellings from observed rename pairs. Confirm
            // absence for each spelling; case-sensitive siblings can coexist.
            if (renames.size() == kMaxCaseRenames) renames.erase(renames.begin());
            renames.push_back({std::move(precedingRename), std::wstring(name)});
        }
        if (change.Action == FILE_ACTION_RENAMED_OLD_NAME) precedingRename = name;
        else precedingRename.clear();
        if (change.Action == FILE_ACTION_REMOVED || change.Action == FILE_ACTION_RENAMED_OLD_NAME)
        {
            if (paths.size() == kMaxPendingPaths) return false;
            paths.emplace_back(name);
        }
        if (!change.NextEntryOffset) return true;
        if (change.NextEntryOffset < kNotifyHeader + change.FileNameLength ||
            change.NextEntryOffset > bytes - offset || change.NextEntryOffset % alignof(DWORD) != 0)
            return false;
        offset += change.NextEntryOffset;
    }
    return false;
}

bool AppendCaseAliases(std::vector<std::wstring>& candidates, const std::vector<CaseRename>& renames)
{
    const size_t events = candidates.size();
    for (size_t i = 0; i < events && !renames.empty(); ++i)
    {
        std::wstring spelling;
        std::wstring_view name = candidates[i];
        for (auto rename = renames.rbegin(); rename != renames.rend(); ++rename)
        {
            const size_t length = rename->current.size();
            if (!name.starts_with(rename->current) || (name.size() > length && name[length] != L'\\'))
                continue;
            if (candidates.size() == kMaxPendingPaths) return false;
            spelling = rename->previous + std::wstring(name.substr(length));
            candidates.push_back(spelling);
            name = spelling;
        }
    }
    return true;
}

bool StillSameDirectory(HANDLE watched, const std::wstring& path)
{
    HANDLE current = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, kShare, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (current == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION before{}, now{};
    const bool ok = GetFileInformationByHandle(watched, &before) && GetFileInformationByHandle(current, &now);
    CloseHandle(current);
    return ok && before.dwVolumeSerialNumber == now.dwVolumeSerialNumber &&
           before.nFileIndexHigh == now.nFileIndexHigh && before.nFileIndexLow == now.nFileIndexLow;
}

} // namespace

std::shared_ptr<DirectoryWatch> DirectoryWatch::Start(const std::wstring& path)
{
    auto watch = std::make_shared<DirectoryWatch>();
    watch->path_ = ToLongPath(path);
    if (watch->path_.empty()) return {};
    watch->wholeVolume_ = IsWholeVolumePath(path);
    if (watch->wholeVolume_ && watch->path_.back() == L':') watch->path_ += L'\\';
    if (!watch->wholeVolume_)
        while (watch->path_.size() > 1 && watch->path_.back() == L'\\') watch->path_.pop_back();
    watch->stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!watch->stop_) return {};
    auto* owner = new std::shared_ptr<DirectoryWatch>(watch);
    HANDLE thread = CreateThread(nullptr, 0, Run, owner, 0, nullptr);
    if (!thread)
    {
        delete owner;
        return {};
    }
    CloseHandle(thread);
    return watch;
}

DirectoryWatch::~DirectoryWatch()
{
    if (stop_) CloseHandle(stop_);
}

void DirectoryWatch::Stop()
{
    SetEvent(stop_);
}

DWORD WINAPI DirectoryWatch::Run(void* context)
{
    std::unique_ptr<std::shared_ptr<DirectoryWatch>> owner(static_cast<std::shared_ptr<DirectoryWatch>*>(context));
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, nullptr);
    (*owner)->Watch();
    return 0;
}

void DirectoryWatch::Merge(DirectoryChanges update)
{
    AcquireSRWLockExclusive(&lock_);
    const size_t available = kMaxPendingPaths - changes_.removed.size();
    changes_.stale |= update.stale || update.removed.size() > available;
    for (size_t i = 0; i < std::min(available, update.removed.size()); ++i)
        changes_.removed.push_back(std::move(update.removed[i]));
    if (update.volumeTotal > 0)
    {
        changes_.volumeTotal = update.volumeTotal;
        changes_.volumeFree = update.volumeFree;
    }
    changesReady_.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&lock_);
}

DirectoryChanges DirectoryWatch::TakeChanges()
{
    if (!changesReady_.load(std::memory_order_acquire)) return {};
    AcquireSRWLockExclusive(&lock_);
    auto result = std::exchange(changes_, {});
    changesReady_.store(false, std::memory_order_release);
    ReleaseSRWLockExclusive(&lock_);
    return result;
}

void DirectoryWatch::Watch()
{
    if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return;
    const HANDLE dir = CreateFileW(path_.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, kShare,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (dir == INVALID_HANDLE_VALUE)
    {
        Merge({.stale = true});
        return;
    }
    OVERLAPPED io{};
    io.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!io.hEvent)
    {
        CloseHandle(dir);
        Merge({.stale = true});
        return;
    }

    DWORD buffer[16 * 1024]; // 64 KiB is the maximum for remote directory watches.
    const HANDLE waitHandles[] = {stop_, io.hEvent};
    std::vector<std::wstring> candidates;
    std::vector<CaseRename> renames;
    std::wstring precedingRename;
    ULONGLONG deadline = 0;
    bool pending = false;
    bool stale = false;
    for (;;)
    {
        if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) break;
        if (!pending)
        {
            ResetEvent(io.hEvent);
            if (!ReadDirectoryChangesW(dir, buffer, sizeof(buffer), TRUE, kNames, nullptr, &io, nullptr))
            {
                Merge({.stale = true});
                break;
            }
            pending = true;
        }

        const ULONGLONG now = GetTickCount64();
        if (deadline && now >= deadline)
        {
            DirectoryChanges verified;
            verified.stale = stale;
            if (!candidates.empty())
            {
                if (!StillSameDirectory(dir, path_))
                {
                    Merge({.stale = true});
                    break;
                }
                if (!AppendCaseAliases(candidates, renames)) verified.stale = true;
                std::sort(candidates.begin(), candidates.end());
                candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
                std::wstring full = path_;
                if (full.back() != L'\\') full += L'\\';
                const size_t rootLength = full.size();
                for (auto& name : candidates)
                {
                    if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) break;
                    full.resize(rootLength);
                    full += name;
                    const auto extended = full.size() >= 240 ? ToLongPath(full) : std::wstring();
                    if (GetFileAttributesW(extended.empty() ? full.c_str() : extended.c_str()) != INVALID_FILE_ATTRIBUTES)
                        continue;
                    DWORD error = GetLastError();
                    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
                        verified.removed.push_back(std::move(name));
                    else
                        verified.stale = true;
                }
                if (!verified.removed.empty() && !StillSameDirectory(dir, path_))
                {
                    Merge({.stale = true});
                    break;
                }
                if (wholeVolume_ && !verified.removed.empty())
                {
                    ULARGE_INTEGER total{}, free{};
                    if (GetDiskFreeSpaceExW(path_.c_str(), nullptr, &total, &free) && total.QuadPart <= INT64_MAX &&
                        free.QuadPart <= total.QuadPart)
                    {
                        verified.volumeTotal = static_cast<int64_t>(total.QuadPart);
                        verified.volumeFree = static_cast<int64_t>(free.QuadPart);
                    }
                    else verified.stale = true;
                }
            }
            if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) break;
            if (verified.stale || !verified.removed.empty()) Merge(std::move(verified));
            candidates.clear();
            stale = false;
            deadline = 0;
        }

        const DWORD timeout = deadline ? static_cast<DWORD>(deadline - now) : INFINITE;
        const DWORD signal = WaitForMultipleObjects(2, waitHandles, FALSE, timeout);
        if (signal == WAIT_OBJECT_0) break;
        if (signal == WAIT_TIMEOUT) continue;
        if (signal != WAIT_OBJECT_0 + 1)
        {
            Merge({.stale = true});
            break;
        }
        DWORD bytes = 0;
        const BOOL ok = GetOverlappedResult(dir, &io, &bytes, FALSE);
        const DWORD error = ok ? ERROR_SUCCESS : GetLastError();
        pending = false;
        if (!ok && error != ERROR_NOTIFY_ENUM_DIR)
        {
            Merge({.stale = true});
            break;
        }
        if (!ok || bytes > sizeof(buffer) || !CollectRemoved(buffer, bytes, candidates, precedingRename, renames))
        {
            precedingRename.clear();
            stale = true;
        }
        if (!deadline && (!candidates.empty() || stale)) deadline = GetTickCount64() + kBatchWaitMs;
    }

    if (pending)
    {
        CancelIoEx(dir, &io);
        DWORD ignored;
        GetOverlappedResult(dir, &io, &ignored, TRUE);
    }
    CloseHandle(io.hEvent);
    CloseHandle(dir);
}

} // namespace ss::ui
