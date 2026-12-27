#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/// How saved files name an asset, shared by "Find References" and renaming.
namespace editorassets
{
    [[nodiscard]] std::string ReadText(const std::filesystem::path &file);
    /// Scenes, prefabs, material libraries, banks and sidecars of the project.
    [[nodiscard]] std::vector<std::filesystem::path> ReferencingFiles(
        const std::filesystem::path &projectRoot, bool requireComplete = false);

    /// A JSON file that may name terrain sidecars (a scene, or a file that looks like one).
    [[nodiscard]] bool IsSceneJson(const std::filesystem::path &path);

    /// The terrain sidecars (.fgterrain) that the scene names and that exist beside it.
    [[nodiscard]] std::vector<std::filesystem::path> SceneSidecars(
        const std::filesystem::path &scene);

    /// True when a JSON file in @p sidecar's folder, other than @p except, names the sidecar.
    /// Without @p except every such file counts. Errors count as shared, so nothing is removed
    /// on a failed scan.
    [[nodiscard]] bool SidecarNamedByOthers(const std::filesystem::path &sidecar,
                                            const std::filesystem::path &except = {});

    /// Replaces every reference to @p from with @p to. A reference is the whole path inside a
    /// JSON string, optionally after "model:" or "Resources/" and before "#index" (model owned
    /// materials). Returns true when something matched.
    [[nodiscard]] bool RewriteReferences(std::string &text, std::string_view from,
                                         std::string_view to);
} // namespace editorassets
