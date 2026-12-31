#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

/// Duplicating, renaming and deleting scene files, as the Scenes panel does. A scene takes its
/// baked navmesh ("<stem>.navmesh") and its terrain sidecars with it. Works on disk only: the
/// caller keeps the open scene and the startup scene consistent.
namespace editorassets
{
    /// The file stem a typed scene name becomes: ASCII letters, digits, '_' and '-', with spaces
    /// turned into '_'. Empty when nothing is left.
    [[nodiscard]] std::string SceneFileStem(std::string_view name);

    /// Copies the scene beside itself as "<stem>_copy". Terrain sidecars are named by content,
    /// so both scenes share them until one saves a change. Returns the copy, or fills @p error.
    [[nodiscard]] std::optional<std::filesystem::path> DuplicateScene(
        const std::filesystem::path &scene, std::string &error);

    /// Renames the scene within its folder, never over another one. Returns the new path, or
    /// fills @p error.
    [[nodiscard]] std::optional<std::filesystem::path> RenameScene(
        const std::filesystem::path &scene, std::string_view name, std::string &error);

    /// Permanently deletes the scene and the terrain sidecars no other scene names.
    [[nodiscard]] bool DeleteScene(const std::filesystem::path &scene, std::string &error);
} // namespace editorassets
