#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/Scene.hpp"

#include <Freyr/Freyr.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace FRIGGA_NAMESPACE
{

    class FRI_API Prefab
    {
      public:
        /// Serialize `root` and its descendants to JSON (no editor camera).
        static bool Serialize(Scene &scene, fr::Entity root, std::string &outJson);

        /// Instantiate a prefab JSON blob into `scene`. Roots are parented to `parent`
        /// when it is a valid entity. `outRoot` is the first root entity created.
        static bool Instantiate(Scene &scene, std::string_view json, fr::Entity parent,
                                fr::Entity &outRoot);

        /// Writes `root` to `path` and drops that path's cached JSON from `assets`. Saving
        /// over an existing prefab also updates its instances in `scene` (PropagatePrefab).
        static bool Save(AssetRegistry &assets, Scene &scene, fr::Entity root,
                         const std::filesystem::path &path);
        /// Instantiates the prefab at `path`, reading it through `assets`' prefab cache.
        static bool Load(AssetRegistry &assets, Scene &scene, const std::filesystem::path &path,
                         fr::Entity parent, fr::Entity &outRoot);

        [[nodiscard]] static bool IsPrefabExtension(std::string_view extension);
        [[nodiscard]] static std::filesystem::path DefaultDirectory(const AssetRegistry &assets);
        [[nodiscard]] static std::filesystem::path SanitizeFileStem(std::string_view name);
        /// `directory/stem.prefab`, or `stem_2.prefab` if that file already exists.
        [[nodiscard]] static std::filesystem::path UniqueAssetPath(
            const std::filesystem::path &directory, std::string_view stem);
    };

    /// Pulls Prefab.o into Editor / Runtime / published game hosts so gameplay
    /// modules can resolve Prefab::* at dlopen (static archives otherwise GC it).
    FRI_API void FriKeepPrefabSymbols();

} // namespace FRIGGA_NAMESPACE
