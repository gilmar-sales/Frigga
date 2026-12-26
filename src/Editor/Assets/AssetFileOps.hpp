#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Creating, copying and deleting files and folders from the Content Browser. Paths are relative
/// to the project's Resources/ folder and engine reserved entries are refused.
namespace editorassets
{
    /// Returns the new folder's path, or nothing and fills @p error.
    [[nodiscard]] std::optional<std::string> CreateFolder(const std::filesystem::path &resources,
                                                          std::string_view parent,
                                                          std::string_view name,
                                                          std::string &error);

    /// Copies a file or a folder into @p folder, adding "_copy" when the name is taken. A model
    /// takes its animation sidecars and the files it reads with it. Returns the new path.
    [[nodiscard]] std::optional<std::string> CopyAsset(const std::filesystem::path &resources,
                                                       std::string_view from,
                                                       std::string_view folder, std::string &error);

    /// Permanently deletes a file (with its animation sidecars) or a folder and its contents.
    [[nodiscard]] bool DeleteAsset(const std::filesystem::path &resources, std::string_view path,
                                   std::string &error);

    /// Saved files of the project that name something inside @p folder.
    [[nodiscard]] std::vector<std::string> FindFolderReferences(
        const std::filesystem::path &projectRoot, std::string_view folder);

    /// A file:// URI for handing @p absolute to the operating system's file manager.
    [[nodiscard]] std::string FileUri(const std::filesystem::path &absolute);
} // namespace editorassets
