#include "TerrainDrawCache.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/WorldTransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Terrain/Terrain.hpp>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        fra::SceneTransform ToSceneTransform(const fra::Mat4 &matrix)
        {
            const auto pose = TransformUtil::Decompose(matrix);
            return {.position = pose.position, .scale = pose.scale, .rotation = pose.rotation};
        }

        bool SameMatrix(const fra::Mat4 &a, const fra::Mat4 &b)
        {
            for(int c = 0; c < 4; ++c)
            {
                if(a[c].x != b[c].x || a[c].y != b[c].y || a[c].z != b[c].z || a[c].w != b[c].w)
                {
                    return false;
                }
            }
            return true;
        }
    } // namespace

    TerrainDrawCache::TerrainDrawCache(skr::Arc<fra::TerrainPool> pool,
                                       skr::Arc<AssetRegistry> assets,
                                       skr::Arc<PrimitiveMeshFactory> primitives)
        : mPool(std::move(pool)), mAssets(std::move(assets)), mPrimitives(std::move(primitives))
    {
    }

    std::optional<fra::TextureHandle> TerrainDrawCache::resolveTexture(const std::string &path)
    {
        if(path.empty() || !mAssets)
        {
            return std::nullopt;
        }
        std::uint32_t id = 0;
        if(!mAssets->TryGetTextureId(path, id))
        {
            const auto loaded = mAssets->LoadTexture(path);
            if(!loaded)
            {
                return std::nullopt;
            }
            id = loaded->textureId;
        }
        const auto handle = AsTextureHandle(id);
        return handle.IsValid() ? std::optional(handle) : std::nullopt;
    }

    std::vector<TerrainDrawCache::Part> TerrainDrawCache::resolveMesh(const std::string &mesh)
    {
        PrimitiveType primitive{};
        if(mPrimitives && PrimitiveMeshFactory::TryParsePrimitive(mesh, primitive))
        {
            // Primitives are centred on their pivot; foliage stands on its base.
            float bottom = 0.0f;
            for(const auto &point: PrimitiveMeshFactory::GetColliderHullPointsRef(primitive))
            {
                bottom = std::min(bottom, point.y);
            }
            return {
                {.meshId     = mPrimitives->GetMesh(primitive),
                 .materialId = mPrimitives->GetDefaultMaterial(),
                 .local      = fra::Translate(fra::Mat4(1.0f), {0.0f, -bottom, 0.0f})}
            };
        }
        if(!mAssets || mesh.empty())
        {
            return {};
        }
        const ModelAsset *model = mAssets->FindModel(mesh);
        if(!model)
        {
            if(!mAssets->LoadModel(mesh))
            {
                return {};
            }
            model = mAssets->FindModel(mesh);
        }
        if(!model || model->skinned)
        {
            return {};
        }

        std::vector<Part> parts;
        const auto add = [&](std::size_t index, const fra::Mat4 &local) {
            if(index < model->submeshes.size())
            {
                const auto &submesh = model->submeshes[index];
                parts.push_back({.meshId     = submesh.meshId,
                                 .materialId = submesh.materialId
                                                   ? submesh.materialId
                                                   : mPrimitives->GetDefaultMaterial(),
                                 .local      = local});
            }
        };
        std::vector<fra::Mat4> worlds;
        for(const auto &node: model->nodes)
        {
            worlds.push_back(node.parent < 0 ? node.restLocal
                                             : worlds[node.parent] * node.restLocal);
            for(const auto index: node.submeshes)
            {
                add(index, worlds.back());
            }
        }
        if(model->nodes.empty())
        {
            for(std::size_t i = 0; i < model->submeshes.size(); ++i)
            {
                add(i, fra::Mat4(1.0f));
            }
        }
        return parts;
    }

    void TerrainDrawCache::syncLayers(Entry &entry, const TerrainComponent &component)
    {
        const auto catalog = mAssets ? mAssets->CatalogGeneration() + 1 : 1;
        if(entry.layerCatalog == catalog && entry.layers == component.layers)
        {
            return;
        }
        std::vector<fra::TerrainLayer> layers;
        for(const auto &layer: component.layers)
        {
            layers.push_back({.albedo         = resolveTexture(layer.albedo),
                              .normal         = resolveTexture(layer.normal),
                              .orm            = resolveTexture(layer.orm),
                              .tint           = layer.tint,
                              .tileSize       = layer.tileSize,
                              .roughness      = layer.roughness,
                              .metalness      = layer.metalness,
                              .normalStrength = layer.normalStrength,
                              .heightBlend    = layer.heightBlend,
                              .triplanar      = layer.triplanar});
        }
        entry.terrain->SetLayers(layers);
        entry.layers       = component.layers;
        entry.layerCatalog = catalog;
    }

    void TerrainDrawCache::syncFoliage(Entry &entry, const TerrainComponent &component,
                                       const fra::Mat4 &world, std::uint32_t entityId)
    {
        const auto catalog = mAssets ? mAssets->CatalogGeneration() + 1 : 1;
        if(entry.foliageCatalog == catalog && entry.foliageRevision == component.foliageRevision &&
           entry.foliageCount == component.foliage.size() &&
           entry.dataRevision == component.data.Revision() &&
           entry.foliageTypes == component.foliageTypes && SameMatrix(entry.foliageWorld, world))
        {
            return;
        }
        entry.foliageCatalog  = catalog;
        entry.foliageRevision = component.foliageRevision;
        entry.foliageCount    = component.foliage.size();
        entry.dataRevision    = component.data.Revision();
        entry.foliageTypes    = component.foliageTypes;
        entry.foliageWorld    = world;
        entry.foliage.clear();

        std::vector<std::vector<Part>> parts;
        for(const auto &type: component.foliageTypes)
        {
            parts.push_back(resolveMesh(type.mesh));
        }
        for(const auto &instance: component.foliage)
        {
            if(instance.type >= parts.size() || component.data.IsHole({instance.x, instance.z}))
            {
                continue;
            }
            const auto matrix = world * TerrainFoliageMatrix(component, instance);
            for(const auto &part: parts[instance.type])
            {
                entry.foliage.push_back({.transform = ToSceneTransform(matrix * part.local),
                                         .mesh      = AsMeshHandle(part.meshId),
                                         .material  = AsMaterialHandle(part.materialId),
                                         .entityId  = entityId,
                                         .flags = component.foliageTypes[instance.type].castShadows
                                                      ? fra::SceneInstanceFlags::CastShadows
                                                      : fra::SceneInstanceFlags::None});
            }
        }
    }

    void TerrainDrawCache::Collect(fr::Registry &registry,
                                   const std::function<bool(fr::Entity)> &hidden,
                                   std::vector<fra::SceneInstanceUpload> &out)
    {
        for(auto &[entity, entry]: mEntries)
        {
            entry.seen = false;
        }
        registry.CreateMutation()->Each([&](fr::Entity entity, WorldTransformComponent &world,
                                            TerrainComponent &component) {
            auto &entry       = mEntries[entity];
            entry.seen        = true;
            const auto cursor = std::exchange(component.cursor, {});
            if(hidden(entity))
            {
                return;
            }
            if(!entry.terrain)
            {
                entry.terrain = mPool ? mPool->Create() : nullptr;
                if(!entry.terrain)
                {
                    return;
                }
                entry.layerCatalog = 0;
            }
            if(!entry.terrain->Sync(component.data))
            {
                return;
            }
            syncLayers(entry, component);
            entry.terrain->SetAppearance(
                {.antiTiling = component.antiTiling, .macroVariation = component.macroVariation});
            entry.terrain->SetCursor({.visible  = cursor.visible,
                                      .center   = cursor.center,
                                      .radius   = cursor.radius,
                                      .hardness = cursor.hardness});
            const auto id = static_cast<std::uint32_t>(entity);
            entry.terrain->Append(out, ToSceneTransform(world.matrix), id, component.castShadows);
            syncFoliage(entry, component, world.matrix, id);
            out.insert(out.end(), entry.foliage.begin(), entry.foliage.end());
        });
        std::erase_if(mEntries, [](const auto &item) { return !item.second.seen; });
    }
} // namespace FRIGGA_NAMESPACE
