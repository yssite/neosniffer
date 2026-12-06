#pragma once

#include "core.h"
#include <atomic>
#include <memory>

namespace ss::ui {

struct DirectoryChanges
{
    std::vector<std::wstring> removed;
    int64_t volumeTotal = 0;
    int64_t volumeFree = 0;
    bool stale = false;
};

// The worker owns its watch handle and never accesses a window or a tree.
class DirectoryWatch
{
public:
    static std::shared_ptr<DirectoryWatch> Start(const std::wstring& path);
    ~DirectoryWatch();
    void Stop();
    DirectoryChanges TakeChanges();

private:
    static DWORD WINAPI Run(void* context);
    void Watch();
    void Merge(DirectoryChanges changes);

    std::wstring path_;
    bool wholeVolume_ = false;
    HANDLE stop_ = nullptr;
    SRWLOCK lock_ = SRWLOCK_INIT;
    std::atomic<bool> changesReady_{false};
    DirectoryChanges changes_;
};

} // namespace ss::ui
