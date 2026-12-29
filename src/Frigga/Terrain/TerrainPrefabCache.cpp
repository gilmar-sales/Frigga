#include "TerrainPrefabCache.hpp"

#include "../Scene/Serialization/SceneBlueprint.hpp"
#include "../Scene/Serialization/SceneSerializerIncludes.hpp"
#include "../Scene/Serialization/SceneSerializerInternal.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <algorithm>
#include <cfloat>

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    TerrainPrefabCache::TerrainPrefabCache(skr::Arc<AssetRegistry> assets,
                                           skr::Arc<PrimitiveMeshFactory> primitives,
                                           skr::Arc<fra::MeshPool> meshes)
        : mAssets(std::move(assets)), mPrimitives(std::move(primitives)), mMeshes(std::move(meshes))
    {
    }

    bool TerrainPrefabCache::IsPrefab(const std::string &asset)
    {
        return asset.ends_with(".prefab");
    }

    std::shared_ptr<const TerrainPrefabCache::Prefab> TerrainPrefabCache::Find(
        Scene &scene, const std::string &path)
    {
        if(!mAssets || path.empty())
        {
            return nullptr;
        }
        const auto json = mAssets->LoadPrefabJson(path);
        if(!json)
        {
            return nullptr;
        }
        auto &entry        = mEntries[path];
        const auto catalog = mAssets->CatalogGeneration() + 1;
        if(entry.json != json || entry.catalog != catalog)
        {
            entry = {.json = json, .catalog = catalog, .prefab = parse(scene, *json)};
        }
        return entry.prefab;
    }

    std::shared_ptr<const TerrainPrefabCache::Prefab> TerrainPrefabCache::parse(
        Scene &scene, const std::string &json)
    {
        const simdjson::padded_string padded(MigrateSceneJson(json));
        PrefabDocument document{};
        if(ReadJson(padded, document) || document.entities.empty())
        {
            return nullptr;
        }
        const auto camera = scene.GetEditorCamera();
        SceneDocument wrapped{};
        wrapped.version      = document.version;
        wrapped.entities     = std::move(document.entities);
        wrapped.editorCamera = {.transform  = ToDto(camera.transform),
                                .fovDegrees = camera.fovDegrees,
                                .nearPlane  = camera.nearPlane,
                                .farPlane   = camera.farPlane};
        auto blueprint       = std::make_shared<SceneBlueprint>();
        std::string error;
        if(!SceneSerializer::Build(scene, wrapped, *blueprint, error))
        {
            return nullptr;
        }

        auto prefab = std::make_shared<Prefab>();
        std::vector<fra::Mat4> worlds(blueprint->entities.size(), fra::Mat4(1.0f));
        const auto local = [](const EntityBlueprint &entity) {
            return entity.transform ? TransformUtil::LocalMatrix(*entity.transform)
                                    : fra::Mat4(1.0f);
        };
        fra::Vec3 low(FLT_MAX), high(-FLT_MAX);
        for(std::size_t i = 0; i < blueprint->entities.size(); ++i)
        {
            auto &entity = blueprint->entities[i];
            // A terrain inside a placed prefab would place prefabs without end.
            entity.terrain.reset();
            entity.camera.reset();
            entity.editorLayer.clear();

            auto matrix = local(entity);
            auto parent = entity.parent;
            for(std::size_t depth = 0; parent && depth < blueprint->entities.size(); ++depth)
            {
                matrix = local(blueprint->entities[*parent]) * matrix;
                parent = blueprint->entities[*parent].parent;
            }
            // The placement replaces the position the root was saved at.
            if(!entity.parent && entity.transform)
            {
                matrix =
                    fra::Translate(fra::Mat4(1.0f), entity.transform->position * -1.0f) * matrix;
            }
            else if(entity.parent)
            {
                std::size_t root = *entity.parent;
                while(blueprint->entities[root].parent) root = *blueprint->entities[root].parent;
                if(const auto &transform = blueprint->entities[root].transform)
                {
                    matrix = fra::Translate(fra::Mat4(1.0f), transform->position * -1.0f) * matrix;
                }
            }
            worlds[i] = matrix;
            if(i == 0)
            {
                prefab->root = matrix;
            }

            prefab->behaves |= entity.light || entity.rigidBody || entity.animator ||
                               entity.audioSource || entity.audioListener ||
                               entity.navMeshSurface || entity.navAgent || entity.navFollow ||
                               entity.navPatrol || entity.physicsJoint || entity.character ||
                               entity.billboard ||
                               entity.particles || entity.healthBar || entity.billboardText ||
                               entity.postProcess || !entity.userComponents.empty();

            if(!entity.mesh || !entity.material)
            {
                continue;
            }
            prefab->parts.push_back({.meshId      = entity.mesh->meshId,
                                     .materialId  = entity.material->materialId,
                                     .local       = matrix,
                                     .castShadows = entity.mesh->castShadows});

            fra::Vec3 min(FLT_MAX), max(-FLT_MAX);
            PrimitiveType primitive{};
            if(mPrimitives && mPrimitives->TryFindPrimitive(entity.mesh->meshId, primitive))
            {
                for(const auto &p: PrimitiveMeshFactory::GetColliderHullPointsRef(primitive))
                {
                    min = fra::Min(min, p);
                    max = fra::Max(max, p);
                }
            }
            else if(mMeshes && mMeshes->Contains(AsMeshHandle(entity.mesh->meshId)))
            {
                const auto mesh = mMeshes->GetMesh(AsMeshHandle(entity.mesh->meshId));
                min             = mesh.aabbMin;
                max             = mesh.aabbMax;
            }
            if(min.x > max.x)
            {
                continue;
            }
            for(int corner = 0; corner < 8; ++corner)
            {
                const auto p =
                    matrix * fra::Vec4(corner & 1 ? max.x : min.x, corner & 2 ? max.y : min.y,
                                       corner & 4 ? max.z : min.z, 1.0f);
                low  = fra::Min(low, fra::Vec3(p.x, p.y, p.z));
                high = fra::Max(high, fra::Vec3(p.x, p.y, p.z));
            }
        }
        if(low.x <= high.x)
        {
            prefab->bounds = {low, high};
        }
        prefab->blueprint = std::move(blueprint);
        return prefab;
    }

    std::vector<fr::Entity> TerrainPrefabCache::Spawn(Scene &scene, fr::Registry &registry)
    {
        struct Placed
        {
            fr::Entity terrain;
            std::shared_ptr<const Prefab> prefab;
            fra::Mat4 matrix;
            std::string source;
        };
        std::vector<std::pair<fr::Entity, TerrainComponent>> terrains;
        registry.CreateMutation()->Each([&](fr::Entity entity, TerrainComponent &terrain) {
            if(!terrain.foliage.empty() || !terrain.splines.empty())
            {
                terrains.emplace_back(entity, terrain);
            }
        });

        std::vector<Placed> placed;
        for(const auto &[entity, terrain]: terrains)
        {
            std::unordered_map<std::string, std::shared_ptr<const Prefab>> found;
            const auto find = [&](const std::string &path) {
                auto it = found.find(path);
                if(it == found.end()) it = found.emplace(path, Find(scene, path)).first;
                return it->second;
            };
            const auto add = [&](const std::string &path, const fra::Mat4 &matrix) {
                if(auto prefab = find(path); prefab && prefab->behaves)
                {
                    placed.push_back({entity, std::move(prefab), matrix, path});
                }
            };
            for(const auto &instance: terrain.foliage)
            {
                if(instance.type >= terrain.foliageTypes.size() ||
                   terrain.data.IsHole({instance.x, instance.z}))
                {
                    continue;
                }
                const auto &type = terrain.foliageTypes[instance.type];
                if(type.kind == TerrainFoliageKind::Prefab && IsPrefab(type.asset))
                {
                    add(type.asset, TerrainFoliageMatrix(terrain, instance));
                }
            }
            for(const auto &spline: terrain.splines)
            {
                for(const auto &placement:
                    LayoutTerrainSpline(terrain, spline, [&](const std::string &path) {
                        const auto prefab = find(path);
                        return prefab ? prefab->bounds : TerrainPieceBounds{};
                    }))
                {
                    add(placement.prefab, placement.matrix);
                }
            }
        }
        if(placed.empty())
        {
            return {};
        }

        // One blueprint for everything: instantiating one by one refreshes the whole scene
        // every time.
        SceneBlueprint all;
        all.editorCamera = scene.GetEditorCamera();
        std::vector<std::size_t> roots;
        for(const auto &item: placed)
        {
            const auto base = all.entities.size();
            for(const auto &source: item.prefab->blueprint->entities)
            {
                auto entity = source;
                if(entity.parent)
                {
                    *entity.parent += base;
                }
                else
                {
                    roots.push_back(all.entities.size());
                    const auto pose  = TransformUtil::Decompose(item.matrix * item.prefab->root);
                    entity.transform = TransformComponent{
                        .position = pose.position, .scale = pose.scale, .rotation = pose.rotation};
                    entity.prefabSource = item.source;
                }
                // References inside the prefab are indices into its own entities.
                for(auto &instance: entity.userComponents)
                {
                    for(auto &property: instance.properties)
                    {
                        if(property.value.kind == PropertyKind::Entity &&
                           property.value.intValue >= 0)
                        {
                            property.value.intValue += static_cast<std::int64_t>(base);
                        }
                    }
                }
                all.entities.push_back(std::move(entity));
            }
        }

        const auto camera     = scene.GetEditorCamera();
        const auto mainCamera = scene.GetMainCameraEntity();
        const auto created    = SceneSerializer::Instantiate(scene, std::move(all));
        SceneSerializer::RestoreCameras(scene, camera, mainCamera);

        std::size_t root = 0;
        for(const auto &item: placed)
        {
            std::size_t count = 0;
            for(const auto &entity: item.prefab->blueprint->entities)
            {
                count += !entity.parent;
            }
            for(std::size_t i = 0; i < count; ++i, ++root)
            {
                // The transform is already relative to the terrain.
                (void)TransformUtil::Reparent(registry, created[roots[root]], item.terrain, false);
            }
        }
        registry.ExecuteTasks();
        TransformUtil::RefreshAllWorlds(registry);
        return created;
    }
} // namespace FRIGGA_NAMESPACE
