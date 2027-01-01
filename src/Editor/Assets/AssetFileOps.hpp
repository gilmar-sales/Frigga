#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Creating, copying and deleting files and folders from the Content Browser. Paths are relative
/// to the project's Resources/ folder and engine reserved entries are refused.
namespace editorassets
{
    /// What the Content Browser can add to a folder, as bit flags.
    enum FolderAction : std::uint32_t
    {
        NewMaterial   = 1U << 0,
        NewPrefab     = 1U << 1,
        NewAudioBank  = 1U << 2,
        ImportModel   = 1U << 3,
        ImportTexture = 1U << 4,
        ImportAudio   = 1U << 5,
        ImportFont    = 1U << 6,
    };

    /// The FolderAction flags that make sense in @p folder (relative to Resources/). The root and
    /// the user's own folders take everything, the standard folders only their own kind.
    [[nodiscard]] std::uint32_t FolderActions(const std::filesystem::path &folder);

    /// Where an import of the kind @p action lands while @p folder is open: that folder when it
    /// takes the kind, otherwise the kind's standard folder.
    [[nodiscard]] std::string ImportFolder(const std::filesystem::path &folder,
                                           FolderAction action);

    /// Copies an outside file into @p folder without overwriting, with the files a model reads
    /// from beside it. A file already in Resources stays where it is. Returns its path.
    [[nodiscard]] std::optional<std::string> ImportFile(const std::filesystem::path &resources,
                                                        const std::filesystem::path &source,
                                                        std::string_view folder,
                                                        std::string &error);

    /// A bank path in Audio/Banks that no file has yet.
    [[nodiscard]] std::string FreeBankPath(const std::filesystem::path &resources);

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
