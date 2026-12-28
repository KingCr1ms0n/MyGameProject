#include "Platform/Windows/FileDialog/Win32FileDialog.h"

#include <algorithm>
#include <cctype>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shlobj_core.h>
#include <shobjidl_core.h>

namespace Aether::Platform
{

namespace
{

std::wstring Wide(std::string_view text)
{
    std::wstring result;
    result.reserve(text.size());
    for (unsigned char ch : text)
    {
        result.push_back(static_cast<wchar_t>(ch));
    }
    return result;
}

struct ComScope
{
    bool initialized = false;
    ComScope()
    {
        const HRESULT hr = CoInitializeEx(
            nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        initialized = SUCCEEDED(hr);
    }
    ~ComScope()
    {
        if (initialized)
        {
            CoUninitialize();
        }
    }
};

template <typename T>
struct ComPtr
{
    T* ptr = nullptr;
    ~ComPtr() { if (ptr) ptr->Release(); }
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    T** operator&() { return &ptr; }
    T* operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

std::optional<std::filesystem::path> ShowDialog(
    void* ownerHandle,
    std::string_view title,
    const std::vector<FileDialogFilter>& filters,
    bool isSave,
    std::string_view defaultFileName,
    const std::filesystem::path& initialDirectory)
{
    if (filters.empty() ||
        std::none_of(filters.begin(), filters.end(), &Win32FileDialog::IsValidFilter))
    {
        return std::nullopt;
    }

    ComScope com;
    if (!com.initialized)
    {
        return std::nullopt;
    }

    const CLSID clsid = isSave ? CLSID_FileSaveDialog : CLSID_FileOpenDialog;
    const IID iid = isSave ? IID_IFileSaveDialog : IID_IFileOpenDialog;
    ComPtr<IFileDialog> dialog;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_ALL, iid,
            reinterpret_cast<void**>(&dialog.ptr))))
    {
        return std::nullopt;
    }

    std::vector<std::wstring> names;
    std::vector<std::wstring> patterns;
    std::vector<COMDLG_FILTERSPEC> specs;
    names.reserve(filters.size());
    patterns.reserve(filters.size());
    specs.reserve(filters.size());
    for (const auto& filter : filters)
    {
        if (!Win32FileDialog::IsValidFilter(filter))
        {
            continue;
        }
        names.push_back(Wide(filter.Name));
        patterns.push_back(Wide(filter.Pattern));
        specs.push_back({ names.back().c_str(), patterns.back().c_str() });
    }
    if (specs.empty() || FAILED(dialog->SetFileTypes(
            static_cast<UINT>(specs.size()), specs.data())))
    {
        return std::nullopt;
    }

    dialog->SetTitle(Wide(title).c_str());
    const std::string defaultExt = Win32FileDialog::BuildDefaultExtension(filters);
    if (!defaultExt.empty())
    {
        dialog->SetDefaultExtension(Wide(defaultExt).c_str());
    }
    if (!defaultFileName.empty())
    {
        dialog->SetFileName(Wide(defaultFileName).c_str());
    }
    if (!initialDirectory.empty())
    {
        IShellItem* folder = nullptr;
        const std::wstring wideDir = initialDirectory.wstring();
        if (SUCCEEDED(SHCreateItemFromParsingName(
                wideDir.c_str(), nullptr, IID_PPV_ARGS(&folder))))
        {
            dialog->SetFolder(folder);
            folder->Release();
        }
    }

    if (FAILED(dialog->Show(static_cast<HWND>(ownerHandle))))
    {
        return std::nullopt;
    }

    ComPtr<IShellItem> result;
    if (FAILED(dialog->GetResult(&result)))
    {
        return std::nullopt;
    }
    PWSTR pathText = nullptr;
    if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &pathText)))
    {
        return std::nullopt;
    }
    std::filesystem::path selected(pathText);
    CoTaskMemFree(pathText);
    return selected;
}

} // namespace

bool Win32FileDialog::IsValidFilter(const FileDialogFilter& filter)
{
    return !filter.Name.empty() && !filter.Pattern.empty() &&
           filter.Pattern.find('*') != std::string::npos;
}

std::string Win32FileDialog::BuildDefaultExtension(
    const std::vector<FileDialogFilter>& filters)
{
    for (const auto& filter : filters)
    {
        if (!IsValidFilter(filter))
        {
            continue;
        }
        const std::size_t dot = filter.Pattern.rfind('.');
        if (dot == std::string::npos)
        {
            continue;
        }
        std::string ext = filter.Pattern.substr(dot + 1);
        std::transform(ext.begin(), ext.end(), ext.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        return ext;
    }
    return {};
}

std::optional<std::filesystem::path> Win32FileDialog::OpenFile(
    void* ownerHandle,
    std::string_view title,
    const std::vector<FileDialogFilter>& filters,
    const std::filesystem::path& initialDirectory)
{
    return ShowDialog(ownerHandle, title, filters, false, {}, initialDirectory);
}

std::optional<std::filesystem::path> Win32FileDialog::SaveFile(
    void* ownerHandle,
    std::string_view title,
    const std::vector<FileDialogFilter>& filters,
    std::string_view defaultFileName,
    const std::filesystem::path& initialDirectory)
{
    return ShowDialog(ownerHandle, title, filters, true, defaultFileName, initialDirectory);
}

} // namespace Aether::Platform
