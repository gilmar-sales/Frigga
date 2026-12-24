#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <Freyr/Freyr.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    class Scene;

    /// A named group of top-level entities in the Editor, saved with the scene.
    struct FRI_API SceneLayer
    {
        std::string name;
        /// Drawn in the Editor viewport. Never affects Play or the published game.
        bool visible = true;
        /// Ignored by clicks in the Editor viewport.
        bool locked = false;
    };

    /// Layers belong to top-level entities (LayerComponent); every function resolves an entity to
    /// its top-level ancestor first. An empty name means "no layer".
    namespace SceneLayers
    {
        [[nodiscard]] FRI_API fr::Entity TopLevel(fr::Registry &registry, fr::Entity entity);
        [[nodiscard]] FRI_API std::string LayerOf(fr::Registry &registry, fr::Entity entity);
        [[nodiscard]] FRI_API SceneLayer *Find(Scene &scene, std::string_view name);

        /// Hidden in the Editor viewport, as of the last Refresh. Safe from worker threads.
        [[nodiscard]] FRI_API bool IsHidden(fr::Registry &registry, fr::Entity entity);
        [[nodiscard]] FRI_API bool AnyHidden(fr::Registry &registry);
        [[nodiscard]] FRI_API bool IsLocked(Scene &scene, fr::Registry &registry,
                                            fr::Entity entity);

        /// Adds a layer. False when the name is empty or taken.
        FRI_API bool Create(Scene &scene, std::string_view name);
        /// Renames a layer and moves its entities along. False when the new name is empty or taken.
        FRI_API bool Rename(Scene &scene, fr::Registry &registry, std::string_view from,
                            std::string_view to);
        /// Removes the layer; its entities stay in the scene without a layer.
        FRI_API void Remove(Scene &scene, fr::Registry &registry, std::string_view name);
        /// Structural change: call outside entity iteration.
        FRI_API void Assign(fr::Registry &registry, const std::vector<fr::Entity> &entities,
                            std::string_view name);

        /// Updates LayerComponent::hidden (always false unless @p editing) and lists the layers
        /// used by entities but missing from the scene.
        FRI_API void Refresh(Scene &scene, fr::Registry &registry, bool editing);
    } // namespace SceneLayers

} // namespace FRIGGA_NAMESPACE
