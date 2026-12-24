#include "Frigga/Physics/MeshColliderHull.hpp"

#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Physics/JoltPhysicsWorld.hpp"

#include "ColliderCooking.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <map>
#include <mutex>
#include <span>
#include <unordered_map>
#include <utility>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        using HullPtr = skr::Arc<const ConvexHull>;

        /// Geometry shared by the meshes of one file (or a single primitive).
        struct HullSource
        {
            std::once_flag once;
            MeshPointLoader loader;
            std::vector<HullPtr> hulls;
        };

        struct HullEntry
        {
            skr::Arc<HullSource> source;
            std::size_t index = 0;
        };

        std::mutex gHullMutex;

        std::unordered_map<std::uint32_t, HullEntry> &HullEntries()
        {
            static std::unordered_map<std::uint32_t, HullEntry> entries;
            return entries;
        }

        HullPtr CookHull(std::span<const fra::Vec3> points)
        {
            auto hull = JoltPhysicsWorld::BuildConvexHull(points);
            return hull.edges.empty() ? HullPtr {}
                                      : HullPtr(skr::MakeArc<ConvexHull>(std::move(hull)));
        }

        std::mutex gCookedMutex;

        std::vector<CookedCollider> &CookedColliders()
        {
            static std::vector<CookedCollider> colliders;
            return colliders;
        }

        /// Makes part lists comparable: siblings have no defined order.
        void SortParts(std::vector<ColliderPart> &parts)
        {
            std::ranges::sort(parts, [](const ColliderPart &a, const ColliderPart &b) {
                if(a.meshId != b.meshId)
                {
                    return a.meshId < b.meshId;
                }
                return std::memcmp(&a.transform, &b.transform, sizeof(a.transform)) < 0;
            });
        }

        void CollectParts(fr::Registry &registry, fr::Entity entity, const fra::Mat4 &transform,
                          std::vector<ColliderPart> &parts)
        {
            registry.TryGetComponents<MeshComponent>(entity, [&](MeshComponent &mesh) {
                parts.push_back({.meshId = mesh.meshId, .transform = transform});
            });
            registry.ForEachChild(entity, [&](fr::Entity child) {
                if(registry.HasComponent<RigidBodyComponent>(child))
                {
                    return;
                }
                fra::Mat4 local(1.0f);
                registry.TryGetComponents<TransformComponent>(
                    child, [&](TransformComponent &t) { local = TransformUtil::LocalMatrix(t); });
                CollectParts(registry, child, transform * local, parts);
            });
        }

        /// The hull of the parts' hull vertices is the hull of all their geometry.
        HullPtr CookParts(const std::vector<ColliderPart> &parts)
        {
            std::vector<fra::Vec3> points;
            HullPtr single;
            for(const auto &part: parts)
            {
                const auto hull = FindMeshHull(part.meshId);
                if(!hull)
                {
                    continue;
                }
                if(parts.size() == 1 && part.transform == fra::Mat4(1.0f))
                {
                    single = hull;
                    break;
                }
                for(const auto &p: hull->points)
                {
                    points.push_back(fra::Vec3(part.transform * fra::Vec4(p, 1.0f)));
                }
            }
            if(!single)
            {
                single = CookHull(points);
            }
            if(!single)
            {
                static const HullPtr kCube =
                    CookHull(PrimitiveMeshFactory::GetColliderHullPointsRef(PrimitiveType::Cube));
                single = kCube;
            }
            return single;
        }
    } // namespace

    void RegisterMeshHulls(std::vector<std::uint32_t> meshIds, MeshPointLoader loader)
    {
        auto source    = skr::MakeArc<HullSource>();
        source->loader = std::move(loader);

        std::lock_guard lock(gHullMutex);
        for(std::size_t i = 0; i < meshIds.size(); ++i)
        {
            HullEntries().insert_or_assign(meshIds[i], HullEntry {.source = source, .index = i});
        }
    }

    skr::Arc<const ConvexHull> FindMeshHull(std::uint32_t meshId)
    {
        HullEntry entry;
        {
            std::lock_guard lock(gHullMutex);
            const auto it = HullEntries().find(meshId);
            if(it == HullEntries().end())
            {
                return {};
            }
            entry = it->second;
        }

        // Outside the table lock: loading a file must not block lookups of other meshes.
        auto &source = *entry.source;
        std::call_once(source.once, [&] {
            const auto clouds = source.loader();
            source.hulls.reserve(clouds.size());
            for(const auto &cloud: clouds)
            {
                source.hulls.push_back(CookHull(cloud));
            }
            source.loader = nullptr;
        });
        return entry.index < source.hulls.size() ? source.hulls[entry.index] : HullPtr {};
    }

    CookedCollider CookCollider(std::vector<ColliderPart> parts)
    {
        SortParts(parts);
        auto hull = CookParts(parts);
        return {.parts = std::move(parts), .hull = std::move(hull)};
    }

    void SetCookedColliders(std::vector<CookedCollider> colliders)
    {
        std::lock_guard lock(gCookedMutex);
        CookedColliders() = std::move(colliders);
    }

    skr::Arc<const ConvexHull> MeshColliderHull(fr::Registry &registry, fr::Entity entity,
                                                bool keepCooked)
    {
        static std::mutex mutex;
        static std::map<std::pair<const fr::Registry *, fr::Entity>, CookedCollider> cache;

        const auto key = std::pair {static_cast<const fr::Registry *>(&registry), entity};
        if(keepCooked)
        {
            std::lock_guard lock(mutex);
            if(const auto it = cache.find(key); it != cache.end())
            {
                return it->second.hull;
            }
        }

        std::vector<ColliderPart> parts;
        CollectParts(registry, entity, fra::Mat4(1.0f), parts);
        SortParts(parts);
        {
            std::lock_guard lock(mutex);
            if(const auto it = cache.find(key); it != cache.end() && it->second.parts == parts)
            {
                return it->second.hull;
            }
        }

        HullPtr hull;
        {
            std::lock_guard lock(gCookedMutex);
            const auto it = std::ranges::find(CookedColliders(), parts, &CookedCollider::parts);
            if(it != CookedColliders().end())
            {
                hull = it->hull;
            }
        }
        if(!hull)
        {
            // Cooked outside the lock: it may read model files.
            hull = CookParts(parts);
        }
        std::lock_guard lock(mutex);
        cache.insert_or_assign(key, CookedCollider {.parts = std::move(parts), .hull = hull});
        return hull;
    }

} // namespace FRIGGA_NAMESPACE
