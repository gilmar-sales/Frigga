#include "TerrainDrawCache.hpp"

#include "../Terrain/TerrainPrefabCache.hpp"
#include "TextureAverage.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/WorldTransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Terrain/Grass.hpp>
#include <Frigga/Terrain/Terrain.hpp>

#include <Freya/Asset/MaterialBuilder.hpp>
#include <Freya/Core/Atmosphere.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <span>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        /// A new terrain takes several frames, so the application can report it meanwhile.
        constexpr std::chrono::milliseconds kBuildBudget{40};
    } // namespace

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

        bool SameInstance(const fra::SceneInstanceUpload &a, const fra::SceneInstanceUpload &b)
        {
            const auto &s = a.transform;
            const auto &t = b.transform;
            return a.mesh == b.mesh && a.material == b.material && a.entityId == b.entityId &&
                   a.techniqueId == b.techniqueId && a.flags == b.flags &&
                   s.position.x == t.position.x && s.position.y == t.position.y &&
                   s.position.z == t.position.z && s.scale.x == t.scale.x &&
                   s.scale.y == t.scale.y && s.scale.z == t.scale.z &&
                   s.rotation.x == t.rotation.x && s.rotation.y == t.rotation.y &&
                   s.rotation.z == t.rotation.z && s.rotation.w == t.rotation.w;
        }
    } // namespace

    TerrainDrawCache::TerrainDrawCache(skr::Arc<fra::TerrainPool> pool,
                                       skr::Arc<AssetRegistry> assets,
                                       skr::Arc<PrimitiveMeshFactory> primitives,
                                       skr::Arc<TerrainPrefabCache> prefabs,
                                       skr::Arc<fra::MeshPool> meshes,
                                       skr::Arc<fra::MaterialPool> materials)
        : mPool(std::move(pool)), mAssets(std::move(assets)), mPrimitives(std::move(primitives)),
          mPrefabs(std::move(prefabs)), mMeshes(std::move(meshes)),
          mMaterials(std::move(materials))
    {
    }

    std::optional<fra::TextureHandle> TerrainDrawCache::resolveTexture(const std::string &path)
    {
        if(path.empty() || !mAssets)
        {
            return std::nullopt;
        }
        const auto *texture = mAssets->Resolve(mAssets->AcquireTexture(path));
        if(!texture)
        {
            return std::nullopt;
        }
        const auto handle = AsTextureHandle(texture->textureId);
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
        const auto *model = mAssets->Resolve(mAssets->AcquireModel(mesh));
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

    std::uint32_t TerrainDrawCache::grassMesh(Grass &grass, std::uint32_t planes,
                                              std::uint32_t variant, std::uint32_t tile)
    {
        auto &mesh = grass.meshes[{planes, variant, tile}];
        if(mesh == 0)
        {
            const auto data =
                BuildGrassMesh(grass.built, planes, variant, tile, grass.baseColor);
            // Simplifying a handful of quads would only remove blades.
            mesh = FromHandle(mMeshes->CreateMesh(data.vertices, data.indices, {.enabled = false}));
        }
        return mesh;
    }

    bool TerrainDrawCache::resolveGrass(Entry &entry, std::uint32_t slot, const TerrainGrass &grass)
    {
        if(slot >= entry.grass.size())
        {
            entry.grass.resize(slot + 1);
        }
        auto &cached       = entry.grass[slot];
        const auto texture = resolveTexture(grass.texture);
        if(!mMeshes || !mMaterials || !texture || !(grass.width > 0.0f) || !(grass.height > 0.0f))
        {
            return false;
        }
        if(cached.material != 0 && !entry.catalogChanged && cached.built == grass)
        {
            return true;
        }
        for(const auto &[key, mesh]: cached.meshes)
        {
            entry.retiredMeshes.push_back(mesh);
        }
        cached.meshes.clear();
        cached.baseColor.reset();
        if(grass.matchGround)
        {
            if(const auto average = AverageOpaqueColor(
                   mAssets->ToAbsoluteResourcePath(grass.texture), grass.alphaCutoff))
            {
                cached.baseColor = GrassBaseColor(grass.groundColor, *average, grass.tint);
            }
        }
        auto builder =
            cached.material
                ? fra::MaterialBuilder::Edit(mMaterials, AsMaterialHandle(cached.material))
                : fra::MaterialBuilder(mMaterials);
        builder.SetAlbedo(*texture)
            .SetAlbedoFactor({grass.tint.x, grass.tint.y, grass.tint.z, 1.0f})
            .SetRoughnessFactor(1.0f)
            .SetMetalnessFactor(0.0f)
            .SetEmissiveFactor({0.0f, 0.0f, 0.0f})
            .SetAlphaMode(fra::AlphaMode::Mask)
            .SetAlphaCutoff(std::clamp(grass.alphaCutoff, 0.01f, 1.0f))
            .SetDebugName("Terrain grass");
        if(cached.material)
        {
            builder.Apply();
        }
        else
        {
            cached.material = FromHandle(builder.Build());
        }
        cached.built = grass;
        return true;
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
                                       const fra::Mat4 &world, std::uint32_t entityId, Scene &scene,
                                       bool playing, FoliageQuality quality)
    {
        const auto catalog = mAssets ? mAssets->CatalogGeneration() + 1 : 1;
        const bool prefabsCurrent =
            std::ranges::all_of(entry.prefabs, [&](const auto &used) {
                return mPrefabs && mPrefabs->Find(scene, used.first) == used.second;
            });
        if(entry.foliageCatalog == catalog && entry.foliageRevision == component.foliageRevision &&
           entry.foliageCount == component.foliage.size() &&
           entry.dataRevision == component.data.Revision() && entry.playing == playing &&
           entry.quality == quality && entry.foliageTypes == component.foliageTypes &&
           entry.splines == component.splines && SameMatrix(entry.foliageWorld, world) &&
           prefabsCurrent)
        {
            return;
        }
        // A catalog change drops the textures the grass materials point at.
        entry.catalogChanged  = entry.foliageCatalog != catalog;
        entry.quality         = quality;
        entry.foliageCatalog  = catalog;
        entry.foliageRevision = component.foliageRevision;
        entry.foliageCount    = component.foliage.size();
        entry.dataRevision    = component.data.Revision();
        entry.foliageTypes    = component.foliageTypes;
        entry.splines         = component.splines;
        entry.playing         = playing;
        entry.foliageWorld    = world;
        entry.foliageDirty = true;
        entry.foliage.clear();
        entry.prefabs.clear();

        const auto findPrefab = [&](const std::string &path) {
            const auto used = std::ranges::find(entry.prefabs, path,
                                                [](const auto &item) { return item.first; });
            if(used != entry.prefabs.end())
            {
                return std::static_pointer_cast<const TerrainPrefabCache::Prefab>(used->second);
            }
            auto prefab = mPrefabs ? mPrefabs->Find(scene, path) : nullptr;
            entry.prefabs.emplace_back(path, prefab);
            return prefab;
        };
        const auto prefabParts = [&](const std::string &path) {
            std::vector<Part> parts;
            if(const auto prefab = findPrefab(path); prefab && !(playing && prefab->behaves))
            {
                for(const auto &part: prefab->parts)
                {
                    parts.push_back({.meshId      = part.meshId,
                                     .materialId  = part.materialId,
                                     .local       = part.local,
                                     .castShadows = part.castShadows});
                }
            }
            return parts;
        };
        const auto add = [&](const fra::Mat4 &local, std::span<const Part> parts) {
            const auto matrix = world * local;
            for(const auto &part: parts)
            {
                entry.foliage.push_back(
                    {.transform = ToSceneTransform(matrix * part.local),
                     .mesh      = AsMeshHandle(part.meshId),
                     .material  = AsMaterialHandle(part.materialId),
                     .entityId  = entityId,
                     .flags     = part.castShadows ? fra::SceneInstanceFlags::CastShadows
                                                   : fra::SceneInstanceFlags::None});
            }
        };

        std::vector<std::vector<Part>> parts(component.foliageTypes.size());
        std::vector<bool> grass(component.foliageTypes.size(), false);
        for(std::uint32_t i = 0; i < component.foliageTypes.size(); ++i)
        {
            const auto &type = component.foliageTypes[i];
            if(type.kind == TerrainFoliageKind::Grass)
            {
                grass[i] = quality != FoliageQuality::Off && resolveGrass(entry, i, type.grass);
                continue;
            }
            if(TerrainPrefabCache::IsPrefab(type.asset))
            {
                parts[i] = prefabParts(type.asset);
                continue;
            }
            parts[i] = resolveMesh(type.asset);
            for(auto &part: parts[i])
            {
                part.castShadows = type.castShadows;
            }
        }

        const auto addGrass = [&](const TerrainFoliageInstance &instance) {
            const auto &type   = component.foliageTypes[instance.type];
            const auto preset  = FoliagePresetFor(quality, type.grass.planes);
            const auto tile    = TerrainGrassTile(type.grass, instance);
            auto &cached       = entry.grass[instance.type];
            const auto shadows = preset.shadows ? fra::SceneInstanceFlags::CastShadows
                                                : fra::SceneInstanceFlags::None;
            for(const auto &tuft: TerrainGrassTufts(component, instance, quality))
            {
                const auto size   = fra::Vec3(type.grass.width * tuft.widthScale,
                                              type.grass.height * tuft.heightScale,
                                              type.grass.width * tuft.widthScale);
                const auto matrix = world * TerrainFoliageMatrix(component, tuft.instance) *
                                    fra::Scale(fra::Mat4(1.0f), size);
                entry.foliage.push_back(
                    {.transform = ToSceneTransform(matrix),
                     .mesh     = AsMeshHandle(grassMesh(cached, preset.planes, tuft.variant, tile)),
                     .material = AsMaterialHandle(cached.material),
                     .entityId = entityId,
                     .flags    = fra::PackWind(shadows, 1.0f)});
            }
        };
        for(const auto &instance: component.foliage)
        {
            if(instance.type >= parts.size() || component.data.IsHole({instance.x, instance.z}))
            {
                continue;
            }
            if(grass[instance.type])
            {
                addGrass(instance);
            }
            else
            {
                add(TerrainFoliageMatrix(component, instance), parts[instance.type]);
            }
        }

        std::unordered_map<std::string, std::vector<Part>> pieces;
        for(const auto &spline: component.splines)
        {
            for(const auto &placement: LayoutTerrainSpline(
                    component, spline, [&](const std::string &path) {
                        const auto prefab = findPrefab(path);
                        return prefab ? prefab->bounds : TerrainPieceBounds{};
                    }))
            {
                auto it = pieces.find(placement.prefab);
                if(it == pieces.end())
                {
                    it = pieces.emplace(placement.prefab, prefabParts(placement.prefab)).first;
                }
                add(placement.matrix, it->second);
            }
        }
    }

    TerrainBuildStatus TerrainDrawCache::Prepare(std::span<const fra::TerrainData *const> terrains)
    {
        if(terrains.empty())
        {
            mPrepared.clear();
            return {};
        }
        if(mPrepared.size() != terrains.size())
        {
            mPrepared.clear();
            for(const auto *data: terrains)
            {
                mPrepared.push_back({.terrain  = mPool ? mPool->Create() : nullptr,
                                     .desc     = data->Desc(),
                                     .revision = data->Revision()});
            }
        }
        const auto deadline = std::chrono::steady_clock::now() + kBuildBudget;
        TerrainBuildStatus status;
        for(std::size_t i = 0; i < terrains.size(); ++i)
        {
            auto &terrain = mPrepared[i].terrain;
            if(!terrain)
            {
                continue;
            }
            bool stored = true;
            do
            {
                stored = terrain->Sync(*terrains[i], 1);
            } while(stored && terrain->PendingChunks() > 0 &&
                    std::chrono::steady_clock::now() < deadline);
            if(!stored)
            {
                terrain.reset();
                continue;
            }
            status.total += terrain->ChunkCount();
            status.built += terrain->ChunkCount() - terrain->PendingChunks();
        }
        return status;
    }

    std::unique_ptr<fra::Terrain> TerrainDrawCache::takeTerrain(const fra::TerrainData &data)
    {
        // Equal revisions mean equal content, so nothing is uploaded again.
        for(auto &prepared: mPrepared)
        {
            if(prepared.terrain && prepared.revision == data.Revision() &&
               prepared.desc == data.Desc())
            {
                return std::move(prepared.terrain);
            }
        }
        return mPool ? mPool->Create() : nullptr;
    }

    void TerrainDrawCache::upload(fra::Renderer &renderer, Batch &batch,
                                  std::span<const fra::SceneInstanceUpload> instances)
    {
        // A stale handle fails to update, for instance after the renderer was recreated.
        if(batch.handle.IsValid() && renderer.UpdateStaticInstances(batch.handle, instances))
        {
            return;
        }
        batch = {};
        if(!instances.empty())
        {
            batch.handle = renderer.CreateStaticInstances(instances);
        }
    }

    void TerrainDrawCache::show(fra::Renderer &renderer, Batch &batch, bool visible)
    {
        if(batch.handle.IsValid() && batch.visible != visible &&
           renderer.SetStaticInstancesVisible(batch.handle, visible))
        {
            batch.visible = visible;
        }
    }

    void TerrainDrawCache::Sync(fr::Registry &registry, Scene &scene, fra::Renderer &renderer,
                                bool playing, const std::function<bool(fr::Entity)> &hidden,
                                FoliageQuality quality)
    {
        for(auto &[entity, entry]: mEntries)
        {
            entry.seen = false;
        }
        // Preparing a prefab can load assets, so it happens outside the query.
        struct Found
        {
            Entry *entry;
            const TerrainComponent *component;
            fra::Mat4 world;
            std::uint32_t id;
            bool drawn;
            TerrainCursorState cursor;
        };
        std::vector<Found> found;
        registry.CreateMutation()->Each(
            [&](fr::Entity entity, WorldTransformComponent &world, TerrainComponent &component) {
                auto &entry       = mEntries[entity];
                entry.seen        = true;
                const auto cursor = std::exchange(component.cursor, {});
                const auto id     = static_cast<std::uint32_t>(entity);
                found.push_back({&entry, &component, world.matrix, id, false, cursor});
                if(hidden(entity))
                {
                    return;
                }
                if(!entry.terrain)
                {
                    entry.terrain = takeTerrain(component.data);
                    if(!entry.terrain)
                    {
                        return;
                    }
                    entry.layerCatalog = 0;
                }
                found.back().drawn = true;
            });
        std::erase_if(mEntries, [&](const auto &item) {
            if(item.second.seen) return false;
            // The batches go before the materials they use.
            for(const auto handle: {item.second.chunkBatch.handle, item.second.foliageBatch.handle})
            {
                if(handle.IsValid()) renderer.DestroyStaticInstances(handle);
            }
            for(const auto &grass: item.second.grass)
            {
                if(grass.material) mMaterials->Destroy(AsMaterialHandle(grass.material));
                for(const auto &[key, mesh]: grass.meshes)
                {
                    mMeshes->Destroy(AsMeshHandle(mesh));
                }
            }
            for(const auto mesh: item.second.retiredMeshes)
            {
                mMeshes->Destroy(AsMeshHandle(mesh));
            }
            return true;
        });
        // A new terrain takes several frames, so the application can report it meanwhile.
        constexpr std::chrono::milliseconds kBuildBudget{40};
        const auto deadline = std::chrono::steady_clock::now() + kBuildBudget;
        mBuildStatus        = {};
        for(auto &item: found)
        {
            auto &entry = *item.entry;
            if(item.drawn)
            {
                const auto &component = *item.component;
                if(entry.built)
                {
                    item.drawn = entry.terrain->Sync(component.data);
                }
                else
                {
                    do
                    {
                        item.drawn = entry.terrain->Sync(component.data, 1);
                    } while(item.drawn && entry.terrain->PendingChunks() > 0 &&
                            std::chrono::steady_clock::now() < deadline);
                    entry.built = item.drawn && entry.terrain->PendingChunks() == 0;
                }
                // One that cannot be stored is not waited for.
                if(item.drawn)
                {
                    mBuildStatus.total += entry.terrain->ChunkCount();
                    mBuildStatus.built +=
                        entry.terrain->ChunkCount() - entry.terrain->PendingChunks();
                }
            }
            // Shown once complete.
            if(item.drawn && entry.built)
            {
                syncLayers(entry, *item.component);
                entry.terrain->SetAppearance({.antiTiling     = item.component->antiTiling,
                                              .macroVariation = item.component->macroVariation});
                const auto &cursor = item.cursor;
                entry.terrain->SetCursor({.visible  = cursor.visible,
                                          .center   = cursor.center,
                                          .radius   = cursor.radius,
                                          .hardness = cursor.hardness});
                // Sculpting can change a chunk's mesh in place, hence the revision check.
                mScratch.clear();
                entry.terrain->Append(mScratch, ToSceneTransform(item.world), item.id,
                                      item.component->castShadows);
                if(entry.chunkRevision != item.component->data.Revision() ||
                   !std::ranges::equal(mScratch, entry.chunks, SameInstance))
                {
                    entry.chunks        = mScratch;
                    entry.chunkRevision = item.component->data.Revision();
                    upload(renderer, entry.chunkBatch, entry.chunks);
                }
                syncFoliage(entry, *item.component, item.world, item.id, scene, playing, quality);
                if(std::exchange(entry.foliageDirty, false))
                {
                    upload(renderer, entry.foliageBatch, entry.foliage);
                    // Nothing draws them now.
                    for(const auto mesh: std::exchange(entry.retiredMeshes, {}))
                    {
                        mMeshes->Destroy(AsMeshHandle(mesh));
                    }
                }
            }
            show(renderer, entry.chunkBatch, item.drawn && entry.built);
            show(renderer, entry.foliageBatch, item.drawn && entry.built);
        }
    }
} // namespace FRIGGA_NAMESPACE
