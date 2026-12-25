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

    /// Replaces every reference to @p from with @p to. A reference is the whole path inside a
    /// JSON string, optionally after "model:" or "Resources/" and before "#index" (model owned
    /// materials). Returns true when something matched.
    [[nodiscard]] bool RewriteReferences(std::string &text, std::string_view from,
                                         std::string_view to);
} // namespace editorassets
