#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/// Renaming and moving assets inside a project, rewriting the saved references to them, as the
/// Content Browser and the Project window do. Works on disk only: the caller saves the open
/// scene first and reloads it afterwards.
namespace editorassets
{
    struct MoveReport
    {
        std::vector<std::string> updated; ///< Rewritten files, relative to the project.
        std::vector<std::string> sources; ///< C++ files naming the old path; never edited.
    };

    /// The part of a file name a rename must keep: ".png", ".audiobank.json".
    [[nodiscard]] std::string AssetSuffix(std::string_view path);

    /// Files a model reads by a path relative to itself (buffers, material libraries,
    /// textures), as paths that exist on disk.
    [[nodiscard]] std::vector<std::filesystem::path> ModelDependencies(
        const std::filesystem::path &model);

    /// Animation event and mask files of a model, relative like the model path itself.
    [[nodiscard]] std::vector<std::filesystem::path> ModelSidecars(
        const std::filesystem::path &model);

    /// Sidecars are named after the stem, so "a.glb" and "a.fbx" share them.
    [[nodiscard]] bool HasSiblingModel(const std::filesystem::path &model);

    /// Why @p from cannot become @p to (both relative to Resources/), or an empty string.
    [[nodiscard]] std::string CheckMove(const std::filesystem::path &projectRoot,
                                        std::string_view from, std::string_view to);

    /// Moves the asset, its sidecars and its manifest record, and rewrites the references in
    /// scenes, prefabs, material libraries and banks. Returns false and fills @p error.
    [[nodiscard]] bool MoveAsset(const std::filesystem::path &projectRoot, std::string_view from,
                                 std::string_view to, MoveReport &report, std::string &error);
} // namespace editorassets
