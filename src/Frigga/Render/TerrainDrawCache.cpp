#include "TerrainDrawCache.hpp"

#include "../Terrain/TerrainPrefabCache.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/WorldTransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Terrain/Terrain.hpp>

#include <Freya/Asset/MaterialBuilder.hpp>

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

    std::uint32_t TerrainDrawCache::grassMesh(std::uint32_t planes, std::uint32_t columns,
                                              std::uint32_t rows, std::uint32_t tile, bool flipX,
                                              bool flipY)
    {
        planes     = std::clamp(planes, 1u, 4u);
        auto &mesh = mGrassMeshes[{planes, columns, rows, tile,
                                          std::uint32_t(flipX) | std::uint32_t(flipY) << 1}];
        if(mesh == 0)
        {
            const fra::Vec2 size(1.0f / float(columns), 1.0f / float(rows));
            // Freya loads images bottom row first: v = 0 is the bottom of the file, so the first
            // row of tiles sits at the high end of v.
            const fra::Vec2 corner(float(tile % columns) * size.x,
                                   1.0f - float(tile / columns + 1) * size.y);
            // Inset so filtering and mipmaps do not pull in the neighbouring tiles.
            const float inset = columns * rows > 1 ? 0.01f : 0.0f;
            std::vector<fra::Vertex> vertices;
            std::vector<std::uint32_t> indices;
            for(std::uint32_t plane = 0; plane < planes; ++plane)
            {
                const float angle = 3.14159265f * float(plane) / float(planes);
                const fra::Vec3 side(std::cos(angle), 0.0f, std::sin(angle));
                const auto base = static_cast<std::uint32_t>(vertices.size());
                for(const auto &[u, v]: {std::pair{0.0f, 0.0f}, std::pair{1.0f, 0.0f},
                                         std::pair{1.0f, 1.0f}, std::pair{0.0f, 1.0f}})
                {
                    // Normals point up so both sides take the light the ground takes.
                    // `v` runs from the top of the quad down.
                    const float across = flipX ? 1.0f - u : u;
                    const float up     = flipY ? v : 1.0f - v;
                    vertices.push_back(
                        {.position = side * (u - 0.5f) + fra::Vec3(0.0f, 1.0f - v, 0.0f),
                         .color    = fra::Vec3(1.0f),
                         .normal   = {0.0f, 1.0f, 0.0f},
                         .tangent  = side,
                         .texCoord = {corner.x + size.x * (inset + across * (1.0f - 2.0f * inset)),
                                      corner.y + size.y * (inset + up * (1.0f - 2.0f * inset))}});
                }
                // Both windings: a double sided material would flip the normal on the back.
                for(const std::uint32_t i: {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2})
                {
                    indices.push_back(base + i);
                }
            }
            // Simplifying a handful of quads would only remove blades.
            mesh = FromHandle(mMeshes->CreateMesh(vertices, indices, {.enabled = false}));
        }
        return mesh;
    }

    std::vector<TerrainDrawCache::Part> TerrainDrawCache::resolveGrass(Entry &entry,
                                                                       std::uint32_t slot,
                                                                       const TerrainGrass &grass)
    {
        const auto texture = resolveTexture(grass.texture);
        if(!mMeshes || !mMaterials || !texture || !(grass.width > 0.0f) || !(grass.height > 0.0f))
        {
            return {};
        }
        if(slot >= entry.grass.size())
        {
            entry.grass.resize(slot + 1);
        }
        auto &[built, material] = entry.grass[slot];
        if(material == 0 || built != grass)
        {
            auto builder = material ? fra::MaterialBuilder::Edit(mMaterials,
                                                                 AsMaterialHandle(material))
                                    : fra::MaterialBuilder(mMaterials);
            builder.SetAlbedo(*texture)
                .SetAlbedoFactor({grass.tint.x, grass.tint.y, grass.tint.z, 1.0f})
                .SetRoughnessFactor(1.0f)
                .SetMetalnessFactor(0.0f)
                .SetEmissiveFactor({0.0f, 0.0f, 0.0f})
                .SetAlphaMode(fra::AlphaMode::Mask)
                .SetAlphaCutoff(std::clamp(grass.alphaCutoff, 0.01f, 1.0f))
                .SetDebugName("Terrain grass");
            if(material)
            {
                builder.Apply();
            }
            else
            {
                material = FromHandle(builder.Build());
            }
            built = grass;
        }
        // One part per atlas tile in use; each instance draws one of them.
        const auto columns = std::clamp(grass.columns, 1u, 8u);
        const auto rows    = std::clamp(grass.rows, 1u, 8u);
        const auto local = fra::Scale(fra::Mat4(1.0f), {grass.width, grass.height, grass.width});
        std::vector<Part> parts(columns * rows);
        for(std::uint32_t tile = 0; tile < parts.size(); ++tile)
        {
            if(grass.tile == 0 || tile == std::min<std::uint32_t>(grass.tile, columns * rows) - 1)
            {
                parts[tile] = {.meshId      = grassMesh(grass.planes, columns, rows, tile,
                                                        grass.flipX, grass.flipY),
                               .materialId  = material,
                               .local       = local,
                               .castShadows = false};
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
                                       const fra::Mat4 &world, std::uint32_t entityId,
                                       Scene &scene, bool playing)
    {
        const auto catalog = mAssets ? mAssets->CatalogGeneration() + 1 : 1;
        const bool prefabsCurrent =
            std::ranges::all_of(entry.prefabs, [&](const auto &used) {
                return mPrefabs && mPrefabs->Find(scene, used.first) == used.second;
            });
        if(entry.foliageCatalog == catalog && entry.foliageRevision == component.foliageRevision &&
           entry.foliageCount == component.foliage.size() &&
           entry.dataRevision == component.data.Revision() && entry.playing == playing &&
           entry.foliageTypes == component.foliageTypes && entry.splines == component.splines &&
           SameMatrix(entry.foliageWorld, world) && prefabsCurrent)
        {
            return;
        }
        if(entry.foliageCatalog != catalog)
        {
            // A catalog change drops the textures the grass materials point at.
            for(auto &[built, material]: entry.grass)
            {
                built = {};
            }
        }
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

        std::vector<std::vector<Part>> parts;
        for(std::uint32_t i = 0; i < component.foliageTypes.size(); ++i)
        {
            const auto &type = component.foliageTypes[i];
            if(type.kind == TerrainFoliageKind::Grass)
            {
                parts.push_back(resolveGrass(entry, i, type.grass));
                continue;
            }
            else if(TerrainPrefabCache::IsPrefab(type.asset))
            {
                parts.push_back(prefabParts(type.asset));
                continue;
            }
            else
            {
                parts.push_back(resolveMesh(type.asset));
            }
            for(auto &part: parts.back())
            {
                part.castShadows = type.castShadows;
            }
        }
        for(const auto &instance: component.foliage)
        {
            if(instance.type < parts.size() && !component.data.IsHole({instance.x, instance.z}))
            {
                const auto &type  = component.foliageTypes[instance.type];
                const auto matrix = TerrainFoliageMatrix(component, instance);
                std::span<const Part> drawn = parts[instance.type];
                if(type.kind == TerrainFoliageKind::Grass && !drawn.empty())
                {
                    drawn = drawn.subspan(TerrainGrassTile(type.grass, instance), 1);
                }
                add(matrix, drawn);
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
                                bool playing, const std::function<bool(fr::Entity)> &hidden)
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
            for(const auto &[built, material]: item.second.grass)
            {
                if(material) mMaterials->Destroy(AsMaterialHandle(material));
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
                syncFoliage(entry, *item.component, item.world, item.id, scene, playing);
                if(std::exchange(entry.foliageDirty, false))
                {
                    upload(renderer, entry.foliageBatch, entry.foliage);
                }
            }
            show(renderer, entry.chunkBatch, item.drawn && entry.built);
            show(renderer, entry.foliageBatch, item.drawn && entry.built);
        }
    }
} // namespace FRIGGA_NAMESPACE
