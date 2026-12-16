// Volume queries run off the UI thread, including network and USB metadata.
#include "ui_drives.h"
#include "core.h"
#include <winioctl.h>
#include <algorithm>
#include <memory>

namespace ss::ui {
static bool IsUsbDrive(const wchar_t* root)
{
    // Query the storage bus even for removable media to distinguish USB from SD.
    wchar_t path[] = L"\\\\.\\X:";
    path[4] = root[0];
    HANDLE device = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                OPEN_EXISTING, 0, nullptr);
    if (device == INVALID_HANDLE_VALUE) return false;
    STORAGE_PROPERTY_QUERY query{ StorageDeviceProperty, PropertyStandardQuery, {} };
    alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE descriptor[1024]{};
    DWORD returned = 0;
    const bool ok = DeviceIoControl(device, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                                    descriptor, sizeof(descriptor), &returned, nullptr) != FALSE;
    CloseHandle(device);
    STORAGE_BUS_TYPE bus{};
    const auto offset = offsetof(STORAGE_DEVICE_DESCRIPTOR, BusType);
    if (!ok || returned < offset + sizeof(bus)) return false;
    memcpy(&bus, descriptor + offset, sizeof(bus));
    return bus == BusTypeUsb;
}

static std::vector<DriveRow> ReadDriveRows(const std::vector<DriveRow>& previous, DWORD refreshMask)
{
    const DWORD mask = GetLogicalDrives();
    if (!mask) return previous;
    std::vector<DriveRow> rows;
    for (int i = 0; i < 26; ++i)
    {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        if (!(refreshMask & (1u << i)))
        {
            const auto cached = std::find_if(previous.begin(), previous.end(),
                [&](const DriveRow& row) { return row.root == root; });
            if (cached != previous.end())
            {
                rows.push_back(*cached);
                continue;
            }
        }
        UINT type = GetDriveTypeW(root);
        if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN) continue;
        wchar_t label[MAX_PATH] = {}, fs[MAX_PATH] = {};
        GetVolumeInformationW(root, label, MAX_PATH, nullptr, nullptr, nullptr, fs, MAX_PATH);
        ULARGE_INTEGER avail{}, total{}, freeAll{};
        BOOL gotSpace = GetDiskFreeSpaceExW(root, &avail, &total, &freeAll);
        DriveRow r;
        r.root = root;
        r.label = label;
        r.fs = fs;
        r.remote = type == DRIVE_REMOTE;
        r.usb = (type == DRIVE_FIXED || type == DRIVE_REMOVABLE) && IsUsbDrive(root);
        if (gotSpace && total.QuadPart > 0)
        {
            r.ready = true;
            r.totalBytes = (int64_t)total.QuadPart;
            r.freeBytes = (int64_t)freeAll.QuadPart;
            r.usedBytes = std::max<int64_t>(0, r.totalBytes - r.freeBytes);
            r.freeTotal = FmtSize(r.freeBytes) + L" / " + FmtSize(r.totalBytes);
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

void CALLBACK DriveRefresh::Run(PTP_CALLBACK_INSTANCE, void* context)
{
    // The callback retains its own reference if the window closes during I/O.
    std::unique_ptr<std::shared_ptr<DriveRefresh>> ref(static_cast<std::shared_ptr<DriveRefresh>*>(context));
    auto& job = **ref;
    DWORD previousMode = 0;
    const BOOL modeChanged = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previousMode);
    job.rows = ReadDriveRows(job.rows, job.mask);
    if (modeChanged) SetThreadErrorMode(previousMode, nullptr);
    job.ready.store(true, std::memory_order_release);
}
} // namespace ss::ui
