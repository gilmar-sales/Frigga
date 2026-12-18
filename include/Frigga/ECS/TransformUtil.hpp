#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/Components/WorldTransformComponent.hpp"

#include <Freyr/Freyr.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

/// Hierarchy is Freyr's native one (fr::ChildOf via registry.SetParent / ClearParent /
/// GetParent / Children). WorldTransformComponent is propagated by TransformPolicy in
/// PostUpdate; these helpers cover world-space reads/writes and reparenting.
namespace FRIGGA_NAMESPACE::TransformUtil
{

    struct FRI_API Pose
    {
        glm::vec3 position {};
        glm::quat rotation {1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 scale {1.0f, 1.0f, 1.0f};
    };

    [[nodiscard]] FRI_API glm::mat4 LocalMatrix(const TransformComponent &transform);
    [[nodiscard]] FRI_API Pose      Decompose(const glm::mat4 &matrix);
    FRI_API void                    ApplyLocalMatrix(TransformComponent &transform, const glm::mat4 &matrix);

    /// registry.MarkHierarchyDirty<TransformComponent>. Not thread-safe: entities written from
    /// EachAsync / ForEachChunkAsync must be marked after the parallel pass.
    FRI_API void MarkDirty(fr::Registry &registry, fr::Entity entity);

    /// Parent's propagated world (identity for roots or parents without transform).
    [[nodiscard]] FRI_API glm::mat4 ParentWorldMatrix(fr::Registry &registry, fr::Entity entity);

    /// Parent's propagated world times the entity's current local. Fresh after edits to the
    /// entity itself since the last propagation; ancestors edited this frame show up after
    /// PostUpdate (or RefreshWorld).
    [[nodiscard]] FRI_API glm::mat4 GetWorldMatrix(fr::Registry &registry, fr::Entity entity);
    [[nodiscard]] FRI_API Pose      GetWorldPose(fr::Registry &registry, fr::Entity entity);

    /// Local that lands on `world` under `parentWorld` (inverse(parentWorld) * world).
    [[nodiscard]] FRI_API glm::mat4 LocalFromWorld(const glm::mat4 &parentWorld, const glm::mat4 &world);

    /// World-space writes: rewrite the local from the parent world, refresh the entity subtree
    /// and mark the hierarchy dirty.
    FRI_API void SetWorldMatrix(fr::Registry &registry, fr::Entity entity, const glm::mat4 &world);
    FRI_API void SetWorldPose(fr::Registry &registry, fr::Entity entity, const glm::vec3 &position,
                      const glm::quat &rotation);
    /// Writes world position only; preserves world rotation and scale.
    FRI_API void SetWorldPosition(fr::Registry &registry, fr::Entity entity, const glm::vec3 &position);

    /// Recomputes WorldTransformComponent for `entity` and its descendants right away (editor
    /// operations and loaders that read world poses before the next PostUpdate).
    FRI_API void RefreshWorld(fr::Registry &registry, fr::Entity entity);
    /// RefreshWorld for every root carrying a transform.
    FRI_API void RefreshAllWorlds(fr::Registry &registry);

    /// registry.SetParent (ClearParent when parent == fr::NullEntity), keeping the world pose
    /// when requested. False for self/cycle/invalid parents.
    FRI_API bool Reparent(fr::Registry &registry, fr::Entity entity, fr::Entity parent,
                  bool preserveWorld = true);

    /// Registers transform synchronization in the hierarchy pipeline once per registry.
    FRI_API void InstallObservers(fr::Registry &registry);

    /// Commit pending structural changes and synchronize worlds outside the frame loop.
    FRI_API void Flush(fr::Registry &registry);

} // namespace FRIGGA_NAMESPACE::TransformUtil
