#include "SceneBlueprint.hpp"
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"
#include "ComponentCodec.hpp"
#include "SceneSerializerTerrain.hpp"
#include "TerrainSidecar.hpp"
#include <Frigga/Scene/SceneSidecar.hpp>
#include <fstream>
#include <iterator>
#include <span>
#include <memory>
#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <cmath>
#include <format>

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    namespace
    {
        /// Decodes the codec component of @p entityDto into @p out. Returns false and sets @p error
        /// when the DTO is invalid. An absent DTO leaves @p out empty.
        template <typename Component>
        bool DecodeInto(const SceneEntityDto &entityDto, std::optional<Component> &out,
                        std::string &error)
        {
            using Codec     = ComponentCodec<Component>;
            const auto &dto = entityDto.*Codec::kEntityMember;
            if(!dto)
            {
                return true;
            }
            Component parsed {};
            if(const auto part = Codec::Decode(*dto, parsed); !part.empty())
            {
                error = DecodeErrorText<Codec>(*dto, part, entityDto.name);
                return false;
            }
            out = std::move(parsed);
            return true;
        }
    } // namespace

    bool SceneSerializationDetail::ParseScene(std::string_view json, SceneDocument &document,
                                              std::string &error,
                                              const std::filesystem::path &directory)
    {
        const auto migrated = MigrateSceneJson(std::string(json));
        const simdjson::padded_string padded(migrated);
        if(const auto code = ReadJson(padded, document); code)
        {
            error = std::format("Failed to parse scene: {}", simdjson::error_message(code));
            return false;
        }
        // Before any other check, so everything below sees inline values only.
        if(!ExpandShared(document, error))
        {
            return false;
        }

        for(auto &entity : document.entities)
        {
            if(!entity.terrain || !entity.terrain->file)
            {
                continue;
            }
            const auto &file = *entity.terrain->file;
            if(!IsPlainSceneSidecarName(file))
            {
                error = std::format("Invalid terrain file '{}' on '{}'", file, entity.name);
                return false;
            }
            if(directory.empty())
            {
                error = std::format("Terrain file '{}' on '{}' needs the scene's folder", file,
                                    entity.name);
                return false;
            }
            std::ifstream input(directory / file, std::ios::binary);
            const std::string text(std::istreambuf_iterator<char>(input), {});
            const auto *bytes = reinterpret_cast<const std::byte *>(text.data());
            auto sidecar      = input ? DecodeTerrainSidecar(std::span(bytes, text.size()))
                                      : std::nullopt;
            if(!sidecar)
            {
                error = std::format("Missing or corrupt terrain file '{}' on '{}'", file,
                                    entity.name);
                return false;
            }
            entity.terrain->sidecar =
                std::make_shared<const TerrainSidecar>(std::move(*sidecar));
        }

        for(const auto &entity : document.entities)
        {
            std::optional<TerrainComponent> terrain;
            if(!TerrainFromDto(entity, terrain))
            {
                error = std::format("Invalid terrain on '{}'", entity.name);
                return false;
            }
        }

        const auto parentOf = [&](std::size_t index) -> std::optional<std::size_t> {
            const auto &parent = document.entities[index].childOf;
            return parent ? std::optional(static_cast<std::size_t>(*parent)) : std::nullopt;
        };
        const auto count = document.entities.size();
        for(std::size_t i = 0; i < count; ++i)
        {
            if(const auto parent = document.entities[i].childOf;
               parent && (*parent < 0 || static_cast<std::size_t>(*parent) >= count))
            {
                error = std::format("Invalid parent index on '{}'", document.entities[i].name);
                return false;
            }
        }
        // 0: not visited, 1: on the current chain, 2: known to reach a root.
        std::vector<std::uint8_t> state(count, 0);
        for(std::size_t i = 0; i < count; ++i)
        {
            std::vector<std::size_t> chain;
            for(std::optional it = i; it && state[*it] != 2; it = parentOf(*it))
            {
                if(state[*it] == 1)
                {
                    error = std::format("Parent cycle on '{}'", document.entities[*it].name);
                    return false;
                }
                state[*it] = 1;
                chain.push_back(*it);
            }
            for(const auto index : chain)
            {
                state[index] = 2;
            }
        }
        return true;
    }

    SceneAssetList SceneSerializationDetail::CollectAssets(const SceneDocument &document)
    {
        SceneAssetList list;
        std::unordered_map<std::string, std::size_t> models;
        std::unordered_set<std::string> textures;
        const auto addModel = [&](const std::string &path, bool collider) {
            if(path.empty())
            {
                return;
            }
            const auto [it, added] = models.try_emplace(path, list.models.size());
            if(added)
            {
                list.models.push_back({.path = path});
            }
            list.models[it->second].collider |= collider;
        };
        const auto addTexture = [&](const std::optional<std::string> &path) {
            if(path && !path->empty() && textures.insert(*path).second)
            {
                list.textures.push_back(*path);
            }
        };

        // A Mesh collider encloses the meshes of its descendants too.
        const auto hasMeshCollider = [&](std::size_t index) {
            for(std::optional<int64_t> it = static_cast<int64_t>(index); it;
                it = document.entities[static_cast<std::size_t>(*it)].childOf)
            {
                const auto &body = document.entities[static_cast<std::size_t>(*it)].rigidBody;
                if(body)
                {
                    ColliderShape shape {};
                    return TryParseShape(body->shape, shape) && shape == ColliderShape::Mesh;
                }
            }
            return false;
        };

        for(std::size_t i = 0; i < document.entities.size(); ++i)
        {
            const auto &entity = document.entities[i];
            if(entity.animator)
            {
                addModel(entity.animator->modelSource, false);
            }
            if(entity.mesh && entity.mesh->source)
            {
                addModel(*entity.mesh->source, hasMeshCollider(i));
            }
            // Materials owned by a model come back with it, whatever the entity stores.
            if(const auto &material = entity.material;
               material && !material->isDefault &&
               !(material->guid && material->guid->starts_with("model:")))
            {
                addTexture(material->albedo);
                addTexture(material->normal);
                addTexture(material->roughness);
                addTexture(material->emissive);
                addTexture(material->metalness);
                addTexture(material->occlusion);
            }
            if(entity.billboard)
            {
                addTexture(entity.billboard->texture);
            }
            if(entity.particles)
            {
                addTexture(entity.particles->texture);
            }
            if(const auto &terrain = entity.terrain)
            {
                const auto addPrefab = [&](const std::string &path) {
                    if(path.ends_with(".prefab") && !std::ranges::contains(list.prefabs, path))
                    {
                        list.prefabs.push_back(path);
                    }
                };
                for(const auto &layer: terrain->layers)
                {
                    addTexture(layer.albedo);
                    addTexture(layer.normal);
                    addTexture(layer.orm);
                }
                for(const auto &type: terrain->foliageTypes)
                {
                    if(type.grass)
                    {
                        addTexture(type.grass->texture);
                        continue;
                    }
                    const auto &asset = type.asset ? type.asset : type.mesh;
                    if(!asset)
                    {
                        continue;
                    }
                    if(asset->ends_with(".prefab"))
                    {
                        addPrefab(*asset);
                    }
                    // Primitives are named without an extension and need no file.
                    else if(std::filesystem::path(*asset).has_extension())
                    {
                        addModel(*asset, false);
                    }
                }
                if(terrain->splines)
                {
                    for(const auto &spline: *terrain->splines)
                    {
                        for(const auto &piece: spline.pieces)
                        {
                            addPrefab(piece.prefab);
                        }
                        addPrefab(spline.post);
                        addPrefab(spline.startCap);
                        addPrefab(spline.endCap);
                    }
                }
            }
        }
        return list;
    }

    void SceneSerializationDetail::CollectPrefabAssets(std::string_view json, SceneAssetList &list)
    {
        const simdjson::padded_string padded(MigrateSceneJson(std::string(json)));
        PrefabDocument prefab{};
        if(ReadJson(padded, prefab))
        {
            return;
        }
        SceneDocument document{};
        document.entities = std::move(prefab.entities);
        // Only the files matter here, so unchecked parent indices are not followed.
        for(auto &entity: document.entities)
        {
            entity.childOf.reset();
            entity.terrain.reset();
        }

        auto found = CollectAssets(document);
        for(auto &model: found.models)
        {
            if(!std::ranges::contains(list.models, model.path, &SceneAssetList::Model::path))
            {
                list.models.push_back(std::move(model));
            }
        }
        for(auto &texture: found.textures)
        {
            if(!std::ranges::contains(list.textures, texture))
            {
                list.textures.push_back(std::move(texture));
            }
        }
    }

    bool SceneSerializer::Deserialize(Scene &scene, std::string_view json)
    {
        return DeserializeAt(scene, json, {});
    }

    bool SceneSerializer::DeserializeAt(Scene &scene, std::string_view json,
                                        const std::filesystem::path &directory)
    {
        SceneDocument document {};
        SceneBlueprint blueprint;
        std::string error;
        if(!ParseScene(json, document, error, directory) ||
           !Build(scene, document, blueprint, error))
        {
            scene.mLogger->LogError("{}", error);
            return false;
        }
        Instantiate(scene, std::move(blueprint));
        return true;
    }

    bool SceneSerializer::Build(Scene &scene, const SceneDocument &document,
                                SceneBlueprint &blueprint, std::string &error)
    {
        if(document.version > kSceneVersion)
        {
            scene.mLogger->LogWarning("Scene version {} is newer than supported {}",
                                      document.version, kSceneVersion);
        }

        TransformComponent editorTransform {};
        if(!FromDto(document.editorCamera.transform, editorTransform))
        {
            scene.mLogger->LogWarning(
                "Invalid editorCamera.transform; using identity defaults");
            editorTransform = {};
        }

        blueprint.editorCamera = EditorCamera {
            .transform  = editorTransform,
            .fovDegrees = document.editorCamera.fovDegrees,
            .nearPlane  = document.editorCamera.nearPlane,
            .farPlane   = document.editorCamera.farPlane,
        };

        // Absent through v11 (no layers) and in prefabs.
        if(document.layers)
        {
            auto &layers = blueprint.layers.emplace();
            for(const auto &layer : *document.layers)
            {
                layers.push_back({.name    = layer.name,
                                  .visible = layer.visible.value_or(true),
                                  .locked  = layer.locked.value_or(false)});
            }
        }

        const auto &primitives = scene.mPrimitives;

        blueprint.entities.reserve(document.entities.size());

        // Deduplicate model loads: collect every referenced model source once so the
        // per-entity LoadModel calls below hit the registry cache instead of disk.
        if(scene.mAssets)
        {
            for(const auto &model : CollectAssets(document).models)
            {
                (void)scene.mAssets->LoadModel(model.path);
            }
        }

        // Cached once per Deserialize: DefaultBillboardFontId walks the font catalog.
        const std::string fallbackFont =
            scene.mAssets ? scene.mAssets->DefaultBillboardFontId() : std::string {};

        for(const auto &entityDto : document.entities)
        {
            NameComponent name {.name = entityDto.name};

            std::optional<TransformComponent> transform;
            if(!DecodeInto(entityDto, transform, error))
            {
                return false;
            }

            std::optional<MeshComponent> mesh;
            std::optional<MaterialComponent> material;
            if(entityDto.mesh)
            {
                const auto &meshDto = *entityDto.mesh;
                std::uint32_t meshId = 0;
                bool resolved        = false;

                if(meshDto.source && !meshDto.source->empty())
                {
                    const auto submesh = static_cast<std::uint32_t>(meshDto.index.value_or(0));
                    if(scene.mAssets &&
                       scene.mAssets->TryGetMeshId(*meshDto.source, submesh, meshId))
                    {
                        resolved = true;
                    }
                    else
                    {
                        // Stale reference (e.g. model re-imported with fewer submeshes). Drop only
                        // this mesh so the entity and the rest of the scene still load.
                        scene.mLogger->LogWarning(
                            "Skipping mesh '{}' (index {}) on entity '{}': not found in model",
                            *meshDto.source, submesh, entityDto.name);
                    }
                }
                else
                {
                    const std::string primitiveName =
                        meshDto.primitive.value_or(std::string {"Cube"});
                    PrimitiveType primitive = PrimitiveType::Cube;
                    if(PrimitiveMeshFactory::TryParsePrimitive(primitiveName, primitive))
                    {
                        meshId   = primitives->GetMesh(primitive);
                        resolved = true;
                    }
                    else
                    {
                        scene.mLogger->LogWarning(
                            "Skipping mesh on entity '{}': unknown primitive '{}'", entityDto.name,
                            primitiveName);
                    }
                }

                if(resolved)
                {
                    mesh = MeshComponent {.meshId = meshId,
                                          .castShadows = meshDto.castShadows.value_or(true)};
                }
            }

            // Material is independent of the mesh, so a dropped mesh keeps its material.
            if(entityDto.material)
            {
                MaterialComponent parsed {};
                if(MaterialFromDto(primitives, scene.mAssets, scene.mLogger, *entityDto.material,
                                   parsed))
                {
                    material = parsed;
                }
                else
                {
                    scene.mLogger->LogWarning("Skipping material on entity '{}'", entityDto.name);
                }
            }
            if(mesh && !material)
            {
                material = MaterialComponent {.materialId = primitives->GetDefaultMaterial()};
            }

            std::optional<CameraComponent> camera;
            if(!DecodeInto(entityDto, camera, error))
            {
                return false;
            }

            std::optional<LightComponent> light;
            if(!DecodeInto(entityDto, light, error))
            {
                return false;
            }

            std::optional<RigidBodyComponent> rigidBody;
            if(entityDto.rigidBody)
            {
                const auto &rbDto = *entityDto.rigidBody;
                RigidBodyComponent rb {};
                if(!TryParseMotion(rbDto.motion, rb.motion))
                {
                    error = std::format("Unknown rigid body motion '{}' on '{}'", rbDto.motion,
                                            entityDto.name);
                    return false;
                }
                if(!TryParseShape(rbDto.shape, rb.shape))
                {
                    error = std::format("Unknown collider shape '{}' on '{}'", rbDto.shape,
                                            entityDto.name);
                    return false;
                }
                if(rbDto.halfExtents.empty())
                {
                    rb.halfExtents = {0.5f, 0.5f, 0.5f};
                }
                else if(!ReadVec3(rbDto.halfExtents, rb.halfExtents))
                {
                    error = std::format("Invalid halfExtents on '{}'", entityDto.name);
                    return false;
                }
                if(!rbDto.centerOffset.empty() && !ReadVec3(rbDto.centerOffset, rb.centerOffset))
                {
                    error = std::format("Invalid centerOffset on '{}'", entityDto.name);
                    return false;
                }
                rb.radius            = rbDto.radius;
                rb.height            = rbDto.height;
                rb.mass              = rbDto.mass;
                rb.friction          = rbDto.friction;
                rb.restitution       = rbDto.restitution;
                rb.collisionLayer    = static_cast<std::uint8_t>(
                    std::clamp<int64_t>(rbDto.collisionLayer, 0, 15));
                rb.collideWithLayers = static_cast<std::uint16_t>(
                    std::clamp<int64_t>(rbDto.collideWithLayers, 0, 0xffff));
                rb.isSensor          = rbDto.isSensor.value_or(false);
                rigidBody = rb;
            }

            std::optional<AnimatorComponent> animator;
            if(entityDto.animator)
            {
                const auto &animDto = *entityDto.animator;
                if(animDto.modelSource.empty())
                {
                    error = std::format("Animator on '{}' missing modelSource", entityDto.name);
                    return false;
                }
                animator = AnimatorComponent {
                    .modelSource   = animDto.modelSource,
                    .clipName      = animDto.clipName.value_or(std::string {}),
                    .timeSec       = animDto.timeSec.value_or(0.0f),
                    .speed         = animDto.speed.value_or(1.0f),
                    .playing       = animDto.playing.value_or(true),
                    .loop          = animDto.loop.value_or(true),
                    .useGpu        = animDto.useGpu.value_or(false),
                    .previewInEdit = animDto.previewInEdit.value_or(true),
                    .useAnimGraph  = animDto.useAnimGraph.value_or(false),
                    .animGraph     = animDto.animGraph.value_or(AnimGraphDefinition {}),
                    .footstepEventPath = animDto.footstepEventPath.value_or(std::string {}),
                    .routeClipEvents   = animDto.routeClipEvents.value_or(true),
                };
            }

            std::optional<AudioSourceComponent> audioSource;
            if(!DecodeInto(entityDto, audioSource, error))
            {
                return false;
            }

            std::optional<AudioListenerComponent> audioListener;
            if(!DecodeInto(entityDto, audioListener, error))
            {
                return false;
            }

            std::optional<AudioZoneComponent> audioZone;
            if(!DecodeInto(entityDto, audioZone, error))
            {
                return false;
            }

            std::optional<NavMeshSurfaceComponent> navMeshSurface;
            if(!DecodeInto(entityDto, navMeshSurface, error))
            {
                return false;
            }

            std::optional<NavAgentComponent> navAgent;
            if(!DecodeInto(entityDto, navAgent, error))
            {
                return false;
            }

            std::optional<NavFollowComponent> navFollow;
            if(!DecodeInto(entityDto, navFollow, error))
            {
                return false;
            }

            std::optional<NavPatrolComponent> navPatrol;
            if(!DecodeInto(entityDto, navPatrol, error))
            {
                return false;
            }

            std::optional<PhysicsJointComponent> physicsJoint;
            if(!DecodeInto(entityDto, physicsJoint, error))
            {
                return false;
            }

            auto loadOptionalTexture = [&](const std::optional<std::string> &path,
                                           std::optional<std::uint32_t> &outId) {
                if(!path || path->empty())
                {
                    return true;
                }
                std::uint32_t textureId = 0;
                if(!scene.mAssets || !scene.mAssets->TryGetTextureId(*path, textureId))
                {
                    scene.mLogger->LogWarning("Failed to load texture '{}' on '{}'", *path,
                                              entityDto.name);
                    return true;
                }
                outId = textureId;
                return true;
            };

            std::optional<BillboardComponent> billboard;
            if(entityDto.billboard)
            {
                const auto &bbDto = *entityDto.billboard;
                BillboardComponent bb {};
                if(!bbDto.size.empty() && !ReadVec2(bbDto.size, bb.size))
                {
                    error = std::format("Invalid billboard.size on '{}'", entityDto.name);
                    return false;
                }
                if(!bbDto.color.empty() && !ReadVec4(bbDto.color, bb.color))
                {
                    error = std::format("Invalid billboard.color on '{}'", entityDto.name);
                    return false;
                }
                if(!bbDto.uvRect.empty() && !ReadVec4(bbDto.uvRect, bb.uvRect))
                {
                    error = std::format("Invalid billboard.uvRect on '{}'", entityDto.name);
                    return false;
                }
                if(!TryParseBillboardAlign(bbDto.align, bb.align) ||
                   !TryParseBillboardBlend(bbDto.blend, bb.blend) ||
                   !TryParseBillboardLayer(bbDto.layer, bb.layer))
                {
                    error = std::format("Invalid billboard align/blend/layer on '{}'",
                                            entityDto.name);
                    return false;
                }
                loadOptionalTexture(bbDto.texture, bb.textureId);
                bb.depthTest = bbDto.depthTest;
                bb.sdf       = bbDto.sdf;
                bb.clipMax   = bbDto.clipMax;
                if(!bbDto.localOffset.empty() && !ReadVec2(bbDto.localOffset, bb.localOffset))
                {
                    error = std::format("Invalid billboard.localOffset on '{}'", entityDto.name);
                    return false;
                }
                billboard = bb;
            }

            std::optional<ParticleEmitterComponent> particles;
            if(entityDto.particles)
            {
                const auto &pDto = *entityDto.particles;
                ParticleEmitterComponent p {};
                auto &e = p.runtime;
                if(!pDto.velocity.empty() && !ReadVec3(pDto.velocity, e.velocity))
                {
                    error = std::format("Invalid particles.velocity on '{}'", entityDto.name);
                    return false;
                }
                if(!pDto.velocityJitter.empty() &&
                   !ReadVec3(pDto.velocityJitter, e.velocityJitter))
                {
                    error = std::format("Invalid particles.velocityJitter on '{}'",
                                            entityDto.name);
                    return false;
                }
                e.spawnRate = pDto.spawnRate;
                e.lifetime  = pDto.lifetime;
                e.size0     = pDto.size0;
                e.size1     = pDto.size1;
                if(!pDto.color0.empty() && !ReadVec4(pDto.color0, e.color0))
                {
                    error = std::format("Invalid particles.color0 on '{}'", entityDto.name);
                    return false;
                }
                if(!pDto.color1.empty() && !ReadVec4(pDto.color1, e.color1))
                {
                    error = std::format("Invalid particles.color1 on '{}'", entityDto.name);
                    return false;
                }
                if(!TryParseBillboardBlend(pDto.blend, e.blend))
                {
                    error = std::format("Invalid particles.blend on '{}'", entityDto.name);
                    return false;
                }
                if(const auto field = ReadParticleTuning(pDto, e); !field.empty())
                {
                    error = std::format("Invalid particles.{} on '{}'", field, entityDto.name);
                    return false;
                }
                loadOptionalTexture(pDto.texture, p.textureId);
                e.maxParticles = static_cast<std::uint32_t>(
                    std::max<int64_t>(pDto.maxParticles, 1));
                p.playing = pDto.playing;
                particles = p;
            }

            std::optional<HealthBarComponent> healthBar;
            if(!DecodeInto(entityDto, healthBar, error))
            {
                return false;
            }

            std::optional<BillboardTextComponent> billboardText;
            if(entityDto.billboardText)
            {
                const auto &textDto = *entityDto.billboardText;
                BillboardTextComponent label {};
                label.text         = textDto.text;
                label.fontId       = ResolveBillboardFontId(scene.mAssets, textDto, fallbackFont);
                label.heightMeters = textDto.heightMeters;
                if(!textDto.color.empty() && !ReadVec4(textDto.color, label.color))
                {
                    error = std::format("Invalid billboardText.color on '{}'", entityDto.name);
                    return false;
                }
                label.borderWidth = textDto.borderWidth;
                if(!textDto.borderColor.empty() && !ReadVec4(textDto.borderColor, label.borderColor))
                {
                    error = std::format("Invalid billboardText.borderColor on '{}'",
                                            entityDto.name);
                    return false;
                }
                if(!textDto.offset.empty() && !ReadVec3(textDto.offset, label.offset))
                {
                    error = std::format("Invalid billboardText.offset on '{}'", entityDto.name);
                    return false;
                }
                if(!TryParseBillboardAlign(textDto.align, label.align) ||
                   !TryParseBillboardLayer(textDto.layer, label.layer))
                {
                    error = std::format("Invalid billboardText align/layer on '{}'",
                                            entityDto.name);
                    return false;
                }
                billboardText = label;
            }

            std::optional<PostProcessComponent> postProcess;
            if(!DecodeInto(entityDto, postProcess, error))
            {
                return false;
            }

            std::vector<UserComponentInstance> userComponents;
            if(entityDto.userComponents && !entityDto.userComponents->empty())
            {
                if(!scene.mUserComponents)
                {
                    scene.mLogger->LogWarning(
                        "Entity '{}' has userComponents but no UserComponentRegistry; skipped",
                        entityDto.name);
                }
                else
                {
                    for(const auto &userDto : *entityDto.userComponents)
                    {
                        if(userDto.typeId.empty())
                        {
                            error = std::format("userComponents entry on '{}' missing typeId",
                                                entityDto.name);
                            return false;
                        }
                        UserComponentInstance instance {.typeId = userDto.typeId};
                        instance.properties.reserve(userDto.properties.size());
                        for(const auto &propertyDto : userDto.properties)
                        {
                            NamedProperty property {};
                            if(!PropertyFromDto(propertyDto, property))
                            {
                                error = std::format(
                                    "Invalid user component property '{}' on '{}' ({})",
                                    propertyDto.name, entityDto.name, userDto.typeId);
                                return false;
                            }
                            instance.properties.push_back(std::move(property));
                        }
                        userComponents.push_back(std::move(instance));
                    }
                }
            }

            std::optional<TerrainComponent> terrain;
            if(!TerrainFromDto(entityDto, terrain))
            {
                error = std::format("Invalid terrain on '{}'", entityDto.name);
                return false;
            }

            blueprint.entities.push_back(EntityBlueprint{
                .name           = std::move(name),
                .transform      = transform,
                .mesh           = mesh,
                .material       = material,
                .camera         = camera,
                .light          = light,
                .rigidBody      = rigidBody,
                .animator       = std::move(animator),
                .audioSource    = std::move(audioSource),
                .audioListener  = audioListener,
                .audioZone      = std::move(audioZone),
                .navMeshSurface = std::move(navMeshSurface),
                .navAgent       = std::move(navAgent),
                .navFollow      = std::move(navFollow),
                .navPatrol      = std::move(navPatrol),
                .physicsJoint   = std::move(physicsJoint),
                .terrain        = std::move(terrain),
                .billboard      = billboard,
                .particles      = particles,
                .healthBar      = healthBar,
                .billboardText  = std::move(billboardText),
                .postProcess    = std::move(postProcess),
                .userComponents = std::move(userComponents),
                .prefabSource   = entityDto.prefabSource.value_or(std::string{}),
                .editorLayer    = entityDto.editorLayer.value_or(std::string{}),
                .parent         = entityDto.childOf
                                      ? std::optional(static_cast<std::size_t>(*entityDto.childOf))
                                      : std::nullopt,
            });
        }
        return true;
    }

    void SceneSerializer::RestoreCameras(Scene &scene, const EditorCamera &editor, fr::Entity main)
    {
        scene.mEditorCamera     = editor;
        scene.mMainCameraEntity = main;
    }

    std::vector<fr::Entity> SceneSerializer::Instantiate(Scene &scene, SceneBlueprint blueprint)
    {
        scene.mEditorCamera = blueprint.editorCamera;
        if(blueprint.layers)
        {
            scene.mLayers.clear();
            for(const auto &layer : *blueprint.layers)
            {
                if(SceneLayers::Create(scene, layer.name))
                {
                    scene.mLayers.back() = layer;
                }
            }
        }

        auto registry = scene.mEcsRegistry;

        scene.mMainCameraEntity       = {};
        fr::Entity firstPrimaryCamera = {};
        bool foundLockedCamera        = false;
        bool foundPrimaryCamera       = false;
        std::vector<fr::Entity> createdEntities;
        struct PendingUserComponent
        {
            fr::Entity            entity = 0;
            std::string           entityName;
            UserComponentInstance instance {};
        };
        std::vector<PendingUserComponent> pendingUserComponents;
        createdEntities.reserve(blueprint.entities.size());

        for(auto &[name, transform, mesh, material, camera, light, rigidBody, animator, audioSource,
                   audioListener, audioZone, navMeshSurface, navAgent, navFollow, navPatrol,
                   physicsJoint,
                   terrain, billboard, particles, healthBar, billboardText, postProcess,
                   userComponents, prefabSource, editorLayer, parent]: blueprint.entities)
        {
            // Prefer a single CreateEntity(Name, ...) so Freyr writes one archetype row.
            // Piecewise AddComponents without per-step flush corrupt deferred migrations.
            fr::Entity entity {};
            const bool hasT  = transform.has_value();
            const bool hasM  = mesh.has_value();
            const bool hasMat = material.has_value();
            const bool hasC  = camera.has_value();
            const bool hasL  = light.has_value();
            const bool hasR  = rigidBody.has_value();
            const bool hasA  = animator.has_value();
            const bool hasFx  = billboard.has_value() || particles.has_value() ||
                                healthBar.has_value() || billboardText.has_value() ||
                                postProcess.has_value() || terrain.has_value();

            if(hasT && hasM && hasMat && !hasC && !hasL && hasR && hasA && !hasFx)
            {
                entity = registry->CreateEntity(name, *transform, *mesh, *material, *rigidBody,
                                                *animator);
            }
            else if(hasT && hasM && hasMat && !hasC && !hasL && !hasR && hasA && !hasFx)
            {
                entity = registry->CreateEntity(name, *transform, *mesh, *material, *animator);
            }
            else if(hasT && hasM && hasMat && !hasC && !hasL && hasR && !hasA && !hasFx)
            {
                entity = registry->CreateEntity(name, *transform, *mesh, *material, *rigidBody);
            }
            else if(hasT && hasM && hasMat && !hasC && !hasL && !hasR && !hasA && !hasFx)
            {
                entity = registry->CreateEntity(name, *transform, *mesh, *material);
            }
            else if(hasT && !hasM && !hasMat && hasC && !hasL && !hasR && !hasA && !hasFx)
            {
                entity = registry->CreateEntity(name, *transform, *camera);
            }
            else if(hasT && !hasM && !hasMat && !hasC && hasL && !hasR && !hasA && !hasFx)
            {
                entity = registry->CreateEntity(name, *transform, *light);
            }
            else if(hasT && !hasM && !hasMat && !hasC && !hasL && !hasR && !hasA && !hasFx)
            {
                entity = registry->CreateEntity(name, *transform);
            }
            else if(!hasT && !hasM && !hasMat && !hasC && !hasL && !hasR && !hasA && !hasFx)
            {
                entity = registry->CreateEntity(name);
            }
            else
            {
                // Uncommon combo: Name + flush between each attach.
                entity = registry->CreateEntity(name);
                scene.FlushEcs();
                const auto attach = [&](const auto &... comps) {
                    registry->AddComponents(entity, comps...);
                    scene.FlushEcs();
                };
                if(hasT)
                {
                    attach(*transform);
                }
                if(hasM && hasMat)
                {
                    attach(*mesh, *material);
                }
                else
                {
                    if(hasM)
                    {
                        attach(*mesh);
                    }
                    if(hasMat)
                    {
                        attach(*material);
                    }
                }
                if(hasC)
                {
                    attach(*camera);
                }
                if(hasL)
                {
                    attach(*light);
                }
                if(hasR)
                {
                    attach(*rigidBody);
                }
                if(hasA)
                {
                    attach(*animator);
                }
                if(terrain)
                {
                    attach(*terrain);
                }
                if(billboard)
                {
                    attach(*billboard);
                }
                if(particles)
                {
                    attach(*particles);
                }
                if(healthBar)
                {
                    attach(*healthBar);
                }
                if(billboardText)
                {
                    attach(*billboardText);
                }
                if(postProcess)
                {
                    attach(*postProcess);
                }
            }

            scene.FlushEcs();

            if(audioSource)
            {
                registry->AddComponents(entity, *audioSource);
                scene.FlushEcs();
            }
            if(audioListener)
            {
                registry->AddComponents(entity, *audioListener);
                scene.FlushEcs();
            }
            if(audioZone)
            {
                registry->AddComponents(entity, *audioZone);
                scene.FlushEcs();
            }

            if(navMeshSurface)
            {
                registry->AddComponents(entity, *navMeshSurface);
                scene.FlushEcs();
            }
            if(navAgent)
            {
                registry->AddComponents(entity, *navAgent);
                scene.FlushEcs();
            }
            if(navFollow)
            {
                registry->AddComponents(entity, *navFollow);
                scene.FlushEcs();
            }
            if(navPatrol)
            {
                registry->AddComponents(entity, *navPatrol);
                scene.FlushEcs();
            }
            if(physicsJoint)
            {
                registry->AddComponents(entity, *physicsJoint);
                scene.FlushEcs();
            }

            if(!prefabSource.empty())
            {
                registry->AddComponents(entity,
                                        PrefabComponent {.source = prefabSource});
                scene.FlushEcs();
            }

            if(!editorLayer.empty())
            {
                registry->AddComponents(entity, LayerComponent {.layer = editorLayer});
                scene.FlushEcs();
            }

            // Entity refs are scene indices until createdEntities is complete — apply later.
            for(auto &instance : userComponents)
            {
                pendingUserComponents.push_back(
                    {.entity = entity, .entityName = name.name, .instance = std::move(instance)});
            }

            createdEntities.push_back(entity);

            if(camera)
            {
                if(camera->locked)
                {
                    scene.mMainCameraEntity = entity;
                    foundLockedCamera       = true;
                }
                else if(camera->primary && !foundPrimaryCamera)
                {
                    firstPrimaryCamera = entity;
                    foundPrimaryCamera = true;
                }
            }
        }

        if(!foundLockedCamera && foundPrimaryCamera)
        {
            scene.mMainCameraEntity = firstPrimaryCamera;
        }

        for(std::size_t i = 0; i < createdEntities.size(); ++i)
        {
            const auto &entity = blueprint.entities[i];
            if(entity.parent &&
               !TransformUtil::Reparent(*registry, createdEntities[i],
                                        createdEntities[*entity.parent], false))
            {
                // ParseScene rejects cycles and bad indices, so this is not expected.
                scene.mLogger->LogError("Failed to parent '{}'", entity.name.name);
            }
        }

        for(auto &pending : pendingUserComponents)
        {
            RemapEntityPropertiesToEntities(pending.instance, createdEntities);
            const auto ops = scene.mUserComponents->Find(pending.instance.typeId);
            if(!ops || !ops->fromInstance)
            {
                scene.mUserComponents->EnqueueDeferred(pending.entity, std::move(pending.instance));
                scene.mLogger->LogWarning(
                    "Deferred gameplay component '{}' on '{}' until the module registers it",
                    pending.instance.typeId, pending.entityName);
                continue;
            }
            ops->fromInstance(*registry, pending.entity, pending.instance);
            scene.FlushEcs();
        }

        HoistSharedChildAnimators(
            *registry, [&] { scene.FlushEcs(); },
            [&](std::string_view source, std::size_t count) {
                scene.mLogger->LogInformation(
                    "Hoisted shared Animator ({}) onto parent from {} child meshes", source,
                    count);
            });

        // Resolve restored parent links before readers access the scene outside PostUpdate.
        scene.FlushEcs();
        TransformUtil::RefreshAllWorlds(*registry);
        return createdEntities;
    }

} // namespace FRIGGA_NAMESPACE
