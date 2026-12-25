#pragma once

#include "Placement.hpp"

#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/TerrainComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Scene/SceneLayers.hpp"

#include <Freya/Asset/MeshPool.hpp>
#include <Freya/Config.hpp>
#include <Freyr/Freyr.hpp>

#include <algorithm>
#include <vector>

namespace EditorViewport
{
    /// World box of the meshes and terrains of @p root and its children; invalid without any.
    [[nodiscard]] inline FocusBounds GeometryBounds(fr::Registry &registry, fra::MeshPool &meshes,
                                                    fr::Entity root)
    {
        FocusBounds bounds;
        std::vector<fr::Entity> pending{root};
        while(!pending.empty())
        {
            const fr::Entity entity = pending.back();
            pending.pop_back();
            const auto children = registry.Children(entity);
            pending.insert(pending.end(), children.begin(), children.end());
            if(!registry.HasComponent<fg::TransformComponent>(entity))
            {
                continue;
            }

            const fra::Mat4 world = fg::TransformUtil::GetWorldMatrix(registry, entity);
            registry.TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &component) {
                const auto handle = fg::AsMeshHandle(component.meshId);
                if(meshes.Contains(handle))
                {
                    const auto &mesh = meshes.GetMesh(handle);
                    bounds.Add(world, mesh.aabbMin, mesh.aabbMax);
                }
            });
            registry.TryGetComponents<fg::TerrainComponent>(
                entity, [&](fg::TerrainComponent &terrain) {
                    const auto &desc       = terrain.data.Desc();
                    const auto heights     = terrain.data.Heights();
                    const auto [low, high] = std::ranges::minmax(heights);
                    bounds.Add(world, {-desc.width * 0.5f, low, -desc.depth * 0.5f},
                               {desc.width * 0.5f, high, desc.depth * 0.5f});
                });
        }
        return bounds;
    }

    /// Nearest visible surface under @p ray within @p maxDistance: mesh boxes, terrains and the
    /// Y=0 grid.
    [[nodiscard]] inline std::optional<SurfacePoint> RaycastScene(fr::Registry &registry,
                                                                  fra::MeshPool &meshes,
                                                                  const fra::Ray &ray,
                                                                  float maxDistance)
    {
        float nearest = maxDistance;
        std::optional<SurfacePoint> result;
        const auto offer = [&](float distance, const fra::Vec3 &normal) {
            if(distance >= 0.0f && distance < nearest)
            {
                nearest = distance;
                result  = SurfacePoint{ray.At(distance), normal};
            }
        };

        if(ray.direction.y < -1e-4f)
        {
            offer(-ray.origin.y / ray.direction.y, {0.0f, 1.0f, 0.0f});
        }

        // The ray in the local space of an entity; distances stay in world units.
        const auto toLocal = [&](const fra::Mat4 &inverse) {
            return fra::Ray{fra::Vec3(inverse * fra::Vec4(ray.origin, 1.0f)),
                            fra::Vec3(inverse * fra::Vec4(ray.direction, 0.0f))};
        };
        registry.CreateMutation()->Each([&](fr::Entity entity, fg::MeshComponent &component) {
            const auto handle = fg::AsMeshHandle(component.meshId);
            if(!meshes.Contains(handle) || fg::SceneLayers::IsHidden(registry, entity))
            {
                return;
            }
            const auto inverse = fra::Inverse(fg::TransformUtil::GetWorldMatrix(registry, entity));
            const auto &mesh   = meshes.GetMesh(handle);
            if(const auto hit = RayBox(toLocal(inverse), mesh.aabbMin, mesh.aabbMax))
            {
                const auto &n = hit->normal;
                // Normals go to world space by the inverse transpose.
                offer(hit->distance, fra::Normalize(fra::Vec3(fra::Dot(fra::Vec3(inverse[0]), n),
                                                              fra::Dot(fra::Vec3(inverse[1]), n),
                                                              fra::Dot(fra::Vec3(inverse[2]), n))));
            }
        });
        registry.CreateMutation()->Each([&](fr::Entity entity, fg::TerrainComponent &terrain) {
            if(fg::SceneLayers::IsHidden(registry, entity))
            {
                return;
            }
            const auto world = fg::TransformUtil::GetWorldMatrix(registry, entity);
            auto local       = toLocal(fra::Inverse(world));
            local.direction  = fra::Normalize(local.direction);
            if(const auto distance = terrain.data.Raycast(local))
            {
                const auto point = fra::Vec3(world * fra::Vec4(local.At(*distance), 1.0f));
                offer(fra::Dot(point - ray.origin, ray.direction), {0.0f, 1.0f, 0.0f});
            }
        });
        return result;
    }
} // namespace EditorViewport
