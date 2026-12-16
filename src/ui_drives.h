#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace ss::ui {
struct DriveRow
{
    std::wstring root, label, fs, freeTotal;
    int64_t totalBytes = 0;
    int64_t freeBytes = 0;
    int64_t usedBytes = 0;
    bool ready = false;
    bool usb = false;
    bool remote = false;
    RECT rect{};
};

struct DriveRefresh
{
    DWORD mask;
    std::vector<DriveRow> rows;
    std::atomic<bool> ready{false};

    static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context);
};
} // namespace ss::ui
