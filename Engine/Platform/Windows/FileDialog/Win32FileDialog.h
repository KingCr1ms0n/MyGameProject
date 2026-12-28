#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Aether::Platform
{

struct FileDialogFilter
{
    std::string Name;
    std::string Pattern; // e.g. "*.scene.json"
};

// Thin Win32 Common Item Dialog (IFileDialog) wrapper used by the editor.
// The owner handle is passed as void* so callers do not need Windows headers.
class Win32FileDialog
{
public:
    static bool IsValidFilter(const FileDialogFilter& filter);
    static std::string BuildDefaultExtension(
        const std::vector<FileDialogFilter>& filters);

    static std::optional<std::filesystem::path> OpenFile(
        void* ownerHandle,
        std::string_view title,
        const std::vector<FileDialogFilter>& filters,
        const std::filesystem::path& initialDirectory = {});

    static std::optional<std::filesystem::path> SaveFile(
        void* ownerHandle,
        std::string_view title,
        const std::vector<FileDialogFilter>& filters,
        std::string_view defaultFileName = {},
        const std::filesystem::path& initialDirectory = {});
};

} // namespace Aether::Platform
