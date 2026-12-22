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

        void StoreWorld(fr::Registry &registry, fr::Entity entity, const fra::Mat4 &parentWorld)
        {
            registry.TryGetComponents<TransformComponent, WorldTransformComponent>(
                entity, [&](TransformComponent &local, WorldTransformComponent &world) {
                    world.matrix = parentWorld * LocalMatrix(local);
                });
        }
    } // namespace

    fra::Mat4 LocalMatrix(const TransformComponent &transform)
    {
        fra::Mat4 model = fra::Translate(fra::Mat4(1.0f), transform.position);
        model           = model * fra::ToMat4(transform.rotation);
        model           = fra::Scale(model, transform.scale);
        return model;
    }

    Pose Decompose(const fra::Mat4 &matrix)
    {
        Pose pose {};
        pose.position = fra::Vec3(matrix[3]);

        fra::Vec3 col0(matrix[0]);
        fra::Vec3 col1(matrix[1]);
        fra::Vec3 col2(matrix[2]);
        pose.scale = {fra::Length(col0), fra::Length(col1), fra::Length(col2)};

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

        fra::Mat3 rotation(col0, col1, col2);
        if(fra::Determinant(rotation) < 0.0f)
        {
            pose.scale.x = -pose.scale.x;
            rotation[0]  = -rotation[0];
        }
        pose.rotation = fra::Normalize(fra::ToQuat(rotation));
        return pose;
    }

    void ApplyLocalMatrix(TransformComponent &transform, const fra::Mat4 &matrix)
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

    fra::Mat4 ParentWorldMatrix(fr::Registry &registry, fr::Entity entity)
    {
        fra::Mat4 parentWorld(1.0f);
        const auto parent = registry.GetParent(entity);
        if(parent != fr::NullEntity)
        {
            registry.TryGetComponents<WorldTransformComponent>(
                parent, [&](WorldTransformComponent &world) { parentWorld = world.matrix; });
        }
        return parentWorld;
    }

    fra::Mat4 GetWorldMatrix(fr::Registry &registry, fr::Entity entity)
    {
        fra::Mat4 local(1.0f);
        registry.TryGetComponents<TransformComponent>(
            entity, [&](TransformComponent &transform) { local = LocalMatrix(transform); });
        return ParentWorldMatrix(registry, entity) * local;
    }

    Pose GetWorldPose(fr::Registry &registry, fr::Entity entity)
    {
        return Decompose(GetWorldMatrix(registry, entity));
    }

    fra::Mat4 LocalFromWorld(const fra::Mat4 &parentWorld, const fra::Mat4 &world)
    {
        return fra::Inverse(parentWorld) * world;
    }

    void SetWorldMatrix(fr::Registry &registry, fr::Entity entity, const fra::Mat4 &world)
    {
        const fra::Mat4 local = LocalFromWorld(ParentWorldMatrix(registry, entity), world);
        const bool      written = registry.TryGetComponents<TransformComponent>(
            entity, [&](TransformComponent &transform) { ApplyLocalMatrix(transform, local); });
        if(!written)
        {
            return;
        }
        RefreshWorld(registry, entity);
        MarkDirty(registry, entity);
    }

    void SetWorldPose(fr::Registry &registry, fr::Entity entity, const fra::Vec3 &position,
                      const fra::Quat &rotation)
    {
        const auto current = GetWorldPose(registry, entity);
        fra::Mat4 world    = fra::Translate(fra::Mat4(1.0f), position);
        world              = world * fra::ToMat4(rotation);
        world              = fra::Scale(world, current.scale);
        SetWorldMatrix(registry, entity, world);
    }

    void SetWorldPosition(fr::Registry &registry, fr::Entity entity, const fra::Vec3 &position)
    {
        const auto current = GetWorldPose(registry, entity);
        SetWorldPose(registry, entity, position, current.rotation);
    }

    void RefreshWorld(fr::Registry &registry, fr::Entity entity)
    {
        StoreWorld(registry, entity, ParentWorldMatrix(registry, entity));
        // Pre-order: parent is stored before children read it; parent passed directly.
        registry.ForEachDescendantWithParent(entity, [&](fr::Entity child, fr::Entity parent) {
            fra::Mat4 parentMatrix(1.0f);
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
        const fra::Mat4 world = hasTransform ? GetWorldMatrix(registry, entity) : fra::Mat4(1.0f);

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
                const fra::Mat4 parentWorld =
                    parent == fr::NullEntity ? fra::Mat4(1.0f) : GetWorldMatrix(registry, parent);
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
