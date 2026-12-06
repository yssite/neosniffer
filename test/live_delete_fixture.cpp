// Windows Shell operations on the files created by ui_smoke.ps1 -LiveDeleteOnly.
#include <windows.h>
#include <shobjidl.h>
#include <cstdio>
#include <string>

struct DeleteProgress final : IFileOperationProgressSink
{
    bool cancelAfterFirst = false;
    unsigned succeeded = 0;
    bool cancelled = false;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
    {
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IFileOperationProgressSink) return E_NOINTERFACE;
        *out = static_cast<IFileOperationProgressSink*>(this);
        AddRef();
        return S_OK;
    }
    // The operation and all its references are released before this stack object.
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD, IShellItem*) override
    {
        if (!cancelAfterFirst || !succeeded) return S_OK;
        cancelled = true;
        return HRESULT_FROM_WIN32(ERROR_CANCELLED);
    }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT result, IShellItem*) override
    {
        if (SUCCEEDED(result)) ++succeeded;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }

private:
    ULONG refs = 1;
};

static bool Exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 3) return 1;
    const std::wstring mode = argv[1], root = argv[2];
    const auto name = root.find_last_of(L"\\/");
    if (name == root.npos || !root.substr(name + 1).starts_with(L"live-fixture-")) return 1;
    const bool partial = mode == L"partial";
    if (!partial && mode != L"locked") return 1;
    const std::wstring first = root + (partial ? L"\\Batch\\first.txt" : L"\\locked.txt");
    const std::wstring second = root + L"\\Batch\\second.txt";
    if (!Exists(first) || (partial && !Exists(second))) return 1;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;

    HANDLE locked = partial ? INVALID_HANDLE_VALUE : CreateFileW(first.c_str(), GENERIC_READ,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (!partial && locked == INVALID_HANDLE_VALUE) { CoUninitialize(); return 1; }

    DeleteProgress progress;
    progress.cancelAfterFirst = partial;
    IFileOperation* shell = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell));
    const auto queue = [&](const std::wstring& path)
    {
        IShellItem* item = nullptr;
        HRESULT result = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
        if (SUCCEEDED(result))
        {
            result = shell->DeleteItem(item, &progress);
            item->Release();
        }
        return result;
    };
    BOOL aborted = FALSE;
    if (SUCCEEDED(hr)) hr = shell->SetOperationFlags(FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI);
    if (SUCCEEDED(hr)) hr = queue(first);
    if (SUCCEEDED(hr) && partial) hr = queue(second);
    if (SUCCEEDED(hr))
    {
        hr = shell->PerformOperations();
        shell->GetAnyOperationsAborted(&aborted);
    }
    if (shell) shell->Release();
    if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
    CoUninitialize();

    const bool firstExists = Exists(first);
    const bool pass = partial ? (progress.cancelled && progress.succeeded == 1 && firstExists != Exists(second))
                              : (firstExists && !progress.succeeded && (FAILED(hr) || aborted));
    std::printf("Shell %s: result=0x%08lx aborted=%d completed=%u first-exists=%d\n",
                partial ? "cancel" : "sharing violation", (unsigned long)hr, (int)aborted, progress.succeeded, firstExists);
    return pass ? 0 : 1;
}
