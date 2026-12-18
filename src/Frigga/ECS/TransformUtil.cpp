#include "Frigga/ECS/TransformUtil.hpp"

#include "Frigga/ECS/EcsLayout.hpp"

#include <vector>

namespace FRIGGA_NAMESPACE::TransformUtil
{
    namespace
    {
        struct WorldChanges
        {
            bool pending         = false;
            bool affectsChildren = false;
        };

        // Freyr queues structural changes until the next phase boundary, so these
        // synchronous queries can enqueue changes without invalidating their chunks.
        WorldChanges QueueWorldChanges(fr::Registry &registry)
        {
            WorldChanges changes;
            registry.CreateMutation()
                ->Excluding<WorldTransformComponent>()
                .IncludingDisabled()
                .IncludingPrefabs()
                .Each([&](fr::Entity entity, TransformComponent &local) {
                    registry.AddComponents(
                        entity,
                        WorldTransformComponent{.matrix = ParentWorldMatrix(registry, entity) *
                                                          LocalMatrix(local)});
                    MarkDirty(registry, entity);
                    changes.pending = true;
                    changes.affectsChildren |= !registry.Children(entity).empty();
                });

            // Drop orphaned caches so reattaching a local transform initializes a fresh world.
            registry.CreateMutation()
                ->Excluding<TransformComponent>()
                .IncludingDisabled()
                .IncludingPrefabs()
                .Each([&](fr::Entity entity, WorldTransformComponent &) {
                    registry.RemoveComponent<WorldTransformComponent>(entity);
                    changes.pending = true;
                    for(const auto child: registry.Children(entity))
                    {
                        MarkDirty(registry, child);
                        changes.affectsChildren = true;
                    }
                });
            return changes;
        }

        class TransformSyncSystem final: public fr::System
        {
          public:
            explicit TransformSyncSystem(const skr::Arc<fr::Registry> &registry)
                : fr::System(registry)
            {
            }

            void Update(float) override
            {
                // Freyr applies these changes before hierarchy propagation in PostUpdate.
                QueueWorldChanges(*mRegistry);
            }
        };

        void StoreWorld(fr::Registry &registry, fr::Entity entity, const glm::mat4 &parentWorld)
        {
            registry.TryGetComponents<TransformComponent, WorldTransformComponent>(
                entity, [&](TransformComponent &local, WorldTransformComponent &world) {
                    world.matrix = parentWorld * LocalMatrix(local);
                });
        }
    } // namespace

    glm::mat4 LocalMatrix(const TransformComponent &transform)
    {
        glm::mat4 model = glm::translate(glm::mat4(1.0f), transform.position);
        model           = model * glm::mat4_cast(transform.rotation);
        model           = glm::scale(model, transform.scale);
        return model;
    }

    Pose Decompose(const glm::mat4 &matrix)
    {
        Pose pose {};
        pose.position = glm::vec3(matrix[3]);

        glm::vec3 col0(matrix[0]);
        glm::vec3 col1(matrix[1]);
        glm::vec3 col2(matrix[2]);
        pose.scale = {glm::length(col0), glm::length(col1), glm::length(col2)};

        if(pose.scale.x > 1e-8f)
        {
            col0 /= pose.scale.x;
        }
        else
        {
            col0 = {1.0f, 0.0f, 0.0f};
        }
        if(pose.scale.y > 1e-8f)
        {
            col1 /= pose.scale.y;
        }
        else
        {
            col1 = {0.0f, 1.0f, 0.0f};
        }
        if(pose.scale.z > 1e-8f)
        {
            col2 /= pose.scale.z;
        }
        else
        {
            col2 = {0.0f, 0.0f, 1.0f};
        }

        glm::mat3 rotation(col0, col1, col2);
        if(glm::determinant(rotation) < 0.0f)
        {
            pose.scale.x = -pose.scale.x;
            rotation[0]  = -rotation[0];
        }
        pose.rotation = glm::normalize(glm::quat_cast(rotation));
        return pose;
    }

    void ApplyLocalMatrix(TransformComponent &transform, const glm::mat4 &matrix)
    {
        const auto pose    = Decompose(matrix);
        transform.position = pose.position;
        transform.rotation = pose.rotation;
        transform.scale    = pose.scale;
    }

    void MarkDirty(fr::Registry &registry, fr::Entity entity)
    {
        registry.MarkHierarchyDirty<TransformComponent>(entity);
    }

    glm::mat4 ParentWorldMatrix(fr::Registry &registry, fr::Entity entity)
    {
        glm::mat4 parentWorld(1.0f);
        const auto parent = registry.GetParent(entity);
        if(parent != fr::NullEntity)
        {
            registry.TryGetComponents<WorldTransformComponent>(
                parent, [&](WorldTransformComponent &world) { parentWorld = world.matrix; });
        }
        return parentWorld;
    }

    glm::mat4 GetWorldMatrix(fr::Registry &registry, fr::Entity entity)
    {
        glm::mat4 local(1.0f);
        registry.TryGetComponents<TransformComponent>(
            entity, [&](TransformComponent &transform) { local = LocalMatrix(transform); });
        return ParentWorldMatrix(registry, entity) * local;
    }

    Pose GetWorldPose(fr::Registry &registry, fr::Entity entity)
    {
        return Decompose(GetWorldMatrix(registry, entity));
    }

    glm::mat4 LocalFromWorld(const glm::mat4 &parentWorld, const glm::mat4 &world)
    {
        return glm::inverse(parentWorld) * world;
    }

    void SetWorldMatrix(fr::Registry &registry, fr::Entity entity, const glm::mat4 &world)
    {
        const glm::mat4 local = LocalFromWorld(ParentWorldMatrix(registry, entity), world);
        const bool      written = registry.TryGetComponents<TransformComponent>(
            entity, [&](TransformComponent &transform) { ApplyLocalMatrix(transform, local); });
        if(!written)
        {
            return;
        }
        RefreshWorld(registry, entity);
        MarkDirty(registry, entity);
    }

    void SetWorldPose(fr::Registry &registry, fr::Entity entity, const glm::vec3 &position,
                      const glm::quat &rotation)
    {
        const auto current = GetWorldPose(registry, entity);
        glm::mat4 world    = glm::translate(glm::mat4(1.0f), position);
        world              = world * glm::mat4_cast(rotation);
        world              = glm::scale(world, current.scale);
        SetWorldMatrix(registry, entity, world);
    }

    void SetWorldPosition(fr::Registry &registry, fr::Entity entity, const glm::vec3 &position)
    {
        const auto current = GetWorldPose(registry, entity);
        SetWorldPose(registry, entity, position, current.rotation);
    }

    void RefreshWorld(fr::Registry &registry, fr::Entity entity)
    {
        StoreWorld(registry, entity, ParentWorldMatrix(registry, entity));
        // Pre-order: parent is stored before children read it; parent passed directly.
        registry.ForEachDescendantWithParent(entity, [&](fr::Entity child, fr::Entity parent) {
            glm::mat4 parentMatrix(1.0f);
            registry.TryGetComponents<WorldTransformComponent>(
                parent, [&](WorldTransformComponent &world) { parentMatrix = world.matrix; });
            StoreWorld(registry, child, parentMatrix);
        });
    }

    void RefreshAllWorlds(fr::Registry &registry)
    {
        std::vector<fr::Entity> roots;
        registry.ForEachRoot([&](fr::Entity entity) {
            // A root can lose its transform while its descendants still need fresh worlds.
            if(!registry.Children(entity).empty() ||
               registry.HasComponents<TransformComponent, WorldTransformComponent>(entity))
                roots.push_back(entity);
        });
        for(const auto root : roots)
        {
            RefreshWorld(registry, root);
        }
    }

    bool Reparent(fr::Registry &registry, fr::Entity entity, fr::Entity parent,
                  bool preserveWorld)
    {
        if(entity == fr::NullEntity || entity == parent || !registry.IsAlive(entity))
        {
            return false;
        }
        if(parent != fr::NullEntity && !registry.IsAlive(parent))
        {
            return false;
        }

        const bool      hasTransform = registry.HasComponent<TransformComponent>(entity);
        const glm::mat4 world = hasTransform ? GetWorldMatrix(registry, entity) : glm::mat4(1.0f);

        const bool linked = parent == fr::NullEntity ? registry.ClearParent(entity)
                                                     : registry.SetParent(entity, parent);
        if(!linked)
        {
            return false;
        }

        if(hasTransform)
        {
            if(preserveWorld)
            {
                const glm::mat4 parentWorld =
                    parent == fr::NullEntity ? glm::mat4(1.0f) : GetWorldMatrix(registry, parent);
                registry.TryGetComponents<TransformComponent>(
                    entity, [&](TransformComponent &transform) {
                        ApplyLocalMatrix(transform, LocalFromWorld(parentWorld, world));
                    });
            }
            RefreshWorld(registry, entity);
            MarkDirty(registry, entity);
        }
        return true;
    }

    void InstallObservers(fr::Registry &registry)
    {
        const auto pipeline = registry.FindPipelineId(std::string(kHierarchyPipelineName));
        if(pipeline && !registry.IsSystemRegistered<TransformSyncSystem>())
        {
            registry.RegisterSystem<TransformSyncSystem>(*pipeline);
        }
    }

    void Flush(fr::Registry &registry)
    {
        registry.ExecuteTasks();
        const auto changes = QueueWorldChanges(registry);
        if(changes.pending)
        {
            registry.ExecuteTasks();
        }
        if(changes.affectsChildren)
        {
            RefreshAllWorlds(registry);
        }
    }

} // namespace FRIGGA_NAMESPACE::TransformUtil
