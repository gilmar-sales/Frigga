#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    bool SceneSerializer::Deserialize(Scene &scene, std::string_view json)
    {
        const auto migrated = MigrateSceneJson(std::string(json));
        const simdjson::padded_string padded(migrated);
        SceneDocument document {};
        if(const auto error = ReadJson(padded, document); error)
        {
            scene.mLogger->LogError("Failed to parse scene snapshot: {}",
                                    simdjson::error_message(error));
            return false;
        }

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

        scene.mEditorCamera = EditorCamera {
            .transform  = editorTransform,
            .fovDegrees = document.editorCamera.fovDegrees,
            .nearPlane  = document.editorCamera.nearPlane,
            .farPlane   = document.editorCamera.farPlane,
        };

        auto registry   = scene.mEcsRegistry;
        auto primitives = scene.mPrimitives;

        scene.mMainCameraEntity       = {};
        fr::Entity firstPrimaryCamera = {};
        bool foundLockedCamera        = false;
        bool foundPrimaryCamera       = false;
        std::vector<fr::Entity> createdEntities;
        std::vector<std::optional<int64_t>> parentIndices;
        struct PendingUserComponent
        {
            fr::Entity            entity = 0;
            std::string           entityName;
            UserComponentInstance instance {};
        };
        std::vector<PendingUserComponent> pendingUserComponents;
        createdEntities.reserve(document.entities.size());
        parentIndices.reserve(document.entities.size());

        // Deduplicate model loads: collect every referenced model source once so the
        // per-entity LoadModel calls below hit the registry cache instead of disk.
        if(scene.mAssets)
        {
            std::unordered_set<std::string> modelSources;
            modelSources.reserve(document.entities.size());
            for(const auto &entityDto : document.entities)
            {
                if(entityDto.animator && !entityDto.animator->modelSource.empty())
                {
                    modelSources.insert(entityDto.animator->modelSource);
                }
                if(entityDto.mesh && entityDto.mesh->source && !entityDto.mesh->source->empty())
                {
                    modelSources.insert(*entityDto.mesh->source);
                }
            }
            for(const auto &source : modelSources)
            {
                (void)scene.mAssets->LoadModel(source);
            }
        }

        // Cached once per Deserialize: DefaultBillboardFontId walks the font catalog.
        const std::string fallbackFont =
            scene.mAssets ? scene.mAssets->DefaultBillboardFontId() : std::string {};

        for(const auto &entityDto : document.entities)
        {
            NameComponent name {.name = entityDto.name};

            std::optional<TransformComponent> transform;
            if(entityDto.transform)
            {
                TransformComponent parsed {};
                if(!FromDto(*entityDto.transform, parsed))
                {
                    scene.mLogger->LogError("Invalid transform for entity '{}'", entityDto.name);
                    return false;
                }
                transform = parsed;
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
                    if(!scene.mAssets ||
                       !scene.mAssets->TryGetMeshId(*meshDto.source, submesh, meshId))
                    {
                        scene.mLogger->LogError(
                            "Failed to load mesh source '{}' (index {}) on entity '{}'",
                            *meshDto.source, submesh, entityDto.name);
                        return false;
                    }
                    resolved = true;
                }
                else
                {
                    const std::string primitiveName =
                        meshDto.primitive.value_or(std::string {"Cube"});
                    PrimitiveType primitive = PrimitiveType::Cube;
                    if(!PrimitiveMeshFactory::TryParsePrimitive(primitiveName, primitive))
                    {
                        scene.mLogger->LogError("Unknown primitive '{}' on entity '{}'",
                                                primitiveName, entityDto.name);
                        return false;
                    }
                    meshId   = primitives->GetMesh(primitive);
                    resolved = true;
                }

                if(!resolved)
                {
                    scene.mLogger->LogError("Mesh on entity '{}' has neither primitive nor source",
                                            entityDto.name);
                    return false;
                }

                mesh = MeshComponent {.meshId = meshId,
                                      .castShadows = meshDto.castShadows.value_or(true)};

                if(entityDto.material)
                {
                    MaterialComponent parsed {};
                    if(!MaterialFromDto(primitives, scene.mAssets, scene.mLogger,
                                        *entityDto.material, parsed))
                    {
                        return false;
                    }
                    material = parsed;
                }
                else
                {
                    material =
                        MaterialComponent {.materialId = primitives->GetDefaultMaterial()};
                }
            }
            else if(entityDto.material)
            {
                MaterialComponent parsed {};
                if(!MaterialFromDto(primitives, scene.mAssets, scene.mLogger, *entityDto.material,
                                    parsed))
                {
                    return false;
                }
                material = parsed;
            }

            std::optional<CameraComponent> camera;
            if(entityDto.camera)
            {
                const auto &cameraDto = *entityDto.camera;
                camera                = CameraComponent {
                                   .fovDegrees = cameraDto.fovDegrees,
                                   .nearPlane  = cameraDto.nearPlane,
                                   .farPlane   = cameraDto.farPlane,
                                   .primary    = cameraDto.primary,
                                   .locked     = cameraDto.locked,
                };
            }

            std::optional<LightComponent> light;
            if(entityDto.light)
            {
                const auto &lightDto = *entityDto.light;
                fra::LightType type  = fra::LightType::Point;
                if(!TryParseLightType(lightDto.type, type))
                {
                    scene.mLogger->LogError("Unknown light type '{}' on entity '{}'", lightDto.type,
                                            entityDto.name);
                    return false;
                }

                glm::vec3 color {1.0f, 1.0f, 1.0f};
                if(!lightDto.color.empty() && !ReadVec3(lightDto.color, color))
                {
                    scene.mLogger->LogError("Invalid light color on entity '{}'", entityDto.name);
                    return false;
                }

                light = LightComponent {
                    .type              = type,
                    .color             = color,
                    .radius            = lightDto.radius,
                    .intensity         = lightDto.intensity,
                    .innerAngleDegrees = lightDto.innerAngleDegrees,
                    .outerAngleDegrees = lightDto.outerAngleDegrees,
                    .halfWidth         = lightDto.halfWidth.value_or(1.0f),
                    .halfHeight        = lightDto.halfHeight.value_or(1.0f),
                    .castShadows       = lightDto.castShadows.value_or(false),
                };
            }

            std::optional<RigidBodyComponent> rigidBody;
            if(entityDto.rigidBody)
            {
                const auto &rbDto = *entityDto.rigidBody;
                RigidBodyComponent rb {};
                if(!TryParseMotion(rbDto.motion, rb.motion))
                {
                    scene.mLogger->LogError("Unknown rigid body motion '{}' on '{}'", rbDto.motion,
                                            entityDto.name);
                    return false;
                }
                if(!TryParseShape(rbDto.shape, rb.shape))
                {
                    scene.mLogger->LogError("Unknown collider shape '{}' on '{}'", rbDto.shape,
                                            entityDto.name);
                    return false;
                }
                if(rbDto.halfExtents.empty())
                {
                    rb.halfExtents = {0.5f, 0.5f, 0.5f};
                }
                else if(!ReadVec3(rbDto.halfExtents, rb.halfExtents))
                {
                    scene.mLogger->LogError("Invalid halfExtents on '{}'", entityDto.name);
                    return false;
                }
                if(!rbDto.centerOffset.empty() && !ReadVec3(rbDto.centerOffset, rb.centerOffset))
                {
                    scene.mLogger->LogError("Invalid centerOffset on '{}'", entityDto.name);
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
                    scene.mLogger->LogError("Animator on '{}' missing modelSource", entityDto.name);
                    return false;
                }
                if(scene.mAssets)
                {
                    (void)scene.mAssets->LoadModel(animDto.modelSource);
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
            if(entityDto.audioSource)
            {
                const auto &audioDto = *entityDto.audioSource;
                audioSource = AudioSourceComponent {
                    .eventPath   = audioDto.eventPath,
                    .volume      = audioDto.volume,
                    .pitch       = audioDto.pitch,
                    .playOnAwake = audioDto.playOnAwake,
                    .loop        = audioDto.loop,
                    .is3D        = audioDto.is3D,
                    .minDistance = audioDto.minDistance,
                    .maxDistance = audioDto.maxDistance,
                };
            }

            std::optional<AudioListenerComponent> audioListener;
            if(entityDto.audioListener)
            {
                audioListener = AudioListenerComponent {.active = entityDto.audioListener->active};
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
                    scene.mLogger->LogError("Invalid billboard.size on '{}'", entityDto.name);
                    return false;
                }
                if(!bbDto.color.empty() && !ReadVec4(bbDto.color, bb.color))
                {
                    scene.mLogger->LogError("Invalid billboard.color on '{}'", entityDto.name);
                    return false;
                }
                if(!bbDto.uvRect.empty() && !ReadVec4(bbDto.uvRect, bb.uvRect))
                {
                    scene.mLogger->LogError("Invalid billboard.uvRect on '{}'", entityDto.name);
                    return false;
                }
                if(!TryParseBillboardAlign(bbDto.align, bb.align) ||
                   !TryParseBillboardBlend(bbDto.blend, bb.blend) ||
                   !TryParseBillboardLayer(bbDto.layer, bb.layer))
                {
                    scene.mLogger->LogError("Invalid billboard align/blend/layer on '{}'",
                                            entityDto.name);
                    return false;
                }
                loadOptionalTexture(bbDto.texture, bb.textureId);
                bb.depthTest = bbDto.depthTest;
                bb.sdf       = bbDto.sdf;
                bb.clipMax   = bbDto.clipMax;
                if(!bbDto.localOffset.empty() && !ReadVec2(bbDto.localOffset, bb.localOffset))
                {
                    scene.mLogger->LogError("Invalid billboard.localOffset on '{}'", entityDto.name);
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
                    scene.mLogger->LogError("Invalid particles.velocity on '{}'", entityDto.name);
                    return false;
                }
                if(!pDto.velocityJitter.empty() &&
                   !ReadVec3(pDto.velocityJitter, e.velocityJitter))
                {
                    scene.mLogger->LogError("Invalid particles.velocityJitter on '{}'",
                                            entityDto.name);
                    return false;
                }
                e.spawnRate = pDto.spawnRate;
                e.lifetime  = pDto.lifetime;
                e.size0     = pDto.size0;
                e.size1     = pDto.size1;
                if(!pDto.color0.empty() && !ReadVec4(pDto.color0, e.color0))
                {
                    scene.mLogger->LogError("Invalid particles.color0 on '{}'", entityDto.name);
                    return false;
                }
                if(!pDto.color1.empty() && !ReadVec4(pDto.color1, e.color1))
                {
                    scene.mLogger->LogError("Invalid particles.color1 on '{}'", entityDto.name);
                    return false;
                }
                if(!TryParseBillboardBlend(pDto.blend, e.blend))
                {
                    scene.mLogger->LogError("Invalid particles.blend on '{}'", entityDto.name);
                    return false;
                }
                loadOptionalTexture(pDto.texture, p.textureId);
                e.maxParticles = static_cast<std::uint32_t>(
                    std::max<int64_t>(pDto.maxParticles, 1));
                p.playing = pDto.playing;
                particles = p;
            }

            std::optional<HealthBarComponent> healthBar;
            if(entityDto.healthBar)
            {
                const auto &barDto = *entityDto.healthBar;
                HealthBarComponent bar {};
                bar.fill   = barDto.fill;
                bar.width  = barDto.width;
                bar.height = barDto.height;
                if(!barDto.offset.empty() && !ReadVec3(barDto.offset, bar.offset))
                {
                    scene.mLogger->LogError("Invalid healthBar.offset on '{}'", entityDto.name);
                    return false;
                }
                if(!barDto.background.empty() && !ReadVec4(barDto.background, bar.background))
                {
                    scene.mLogger->LogError("Invalid healthBar.background on '{}'", entityDto.name);
                    return false;
                }
                if(!barDto.foreground.empty() && !ReadVec4(barDto.foreground, bar.foreground))
                {
                    scene.mLogger->LogError("Invalid healthBar.foreground on '{}'", entityDto.name);
                    return false;
                }
                if(!barDto.align.empty() && !TryParseBillboardAlign(barDto.align, bar.align))
                {
                    scene.mLogger->LogError("Invalid healthBar.align on '{}'", entityDto.name);
                    return false;
                }
                healthBar = bar;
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
                    scene.mLogger->LogError("Invalid billboardText.color on '{}'", entityDto.name);
                    return false;
                }
                label.borderWidth = textDto.borderWidth;
                if(!textDto.borderColor.empty() && !ReadVec4(textDto.borderColor, label.borderColor))
                {
                    scene.mLogger->LogError("Invalid billboardText.borderColor on '{}'",
                                            entityDto.name);
                    return false;
                }
                if(!textDto.offset.empty() && !ReadVec3(textDto.offset, label.offset))
                {
                    scene.mLogger->LogError("Invalid billboardText.offset on '{}'", entityDto.name);
                    return false;
                }
                if(!TryParseBillboardAlign(textDto.align, label.align) ||
                   !TryParseBillboardLayer(textDto.layer, label.layer))
                {
                    scene.mLogger->LogError("Invalid billboardText align/layer on '{}'",
                                            entityDto.name);
                    return false;
                }
                billboardText = label;
            }

            std::optional<PostProcessComponent> postProcess;
            if(entityDto.postProcess)
            {
                const auto &fxDto = *entityDto.postProcess;
                PostProcessComponent fx {};
                if(fxDto.kind.has_value())
                {
                    fx.kind = static_cast<PostProcessKind>(*fxDto.kind);
                }
                if(!fxDto.name.empty())
                {
                    fx.name = fxDto.name;
                }
                if(!fxDto.fragment.empty())
                {
                    fx.fragment = fxDto.fragment;
                }
                fx.enabled           = fxDto.enabled;
                fx.materialMaskIds   = fxDto.materialMaskIds;
                fx.bands             = fxDto.bands;
                fx.edgeDepthScale    = fxDto.edgeDepthScale;
                fx.edgeNormalScale   = fxDto.edgeNormalScale;
                fx.strength          = fxDto.strength;
                if(!fxDto.edgeColor.empty() && !ReadVec4(fxDto.edgeColor, fx.edgeColor))
                {
                    scene.mLogger->LogError("Invalid postProcess.edgeColor on '{}'",
                                            entityDto.name);
                    return false;
                }
                fx.shadowLift = fxDto.shadowLift;
                fx.edgeWidth  = fxDto.edgeWidth;
                if(fxDto.contrast.has_value())
                {
                    fx.contrast = *fxDto.contrast;
                }
                if(fxDto.saturation.has_value())
                {
                    fx.saturation = *fxDto.saturation;
                }
                if(fxDto.exposure.has_value())
                {
                    fx.exposure = *fxDto.exposure;
                }
                if(fxDto.vignette.has_value())
                {
                    fx.vignette = *fxDto.vignette;
                }
                if(fxDto.glowIntensity.has_value())
                {
                    fx.glowIntensity = *fxDto.glowIntensity;
                }
                if(fxDto.glowRadius.has_value())
                {
                    fx.glowRadius = *fxDto.glowRadius;
                }
                if(fxDto.muGlowLevel.has_value())
                {
                    fx.muGlowLevel = *fxDto.muGlowLevel;
                }
                postProcess = fx;
            }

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
            const bool hasFx = billboard.has_value() || particles.has_value() ||
                               healthBar.has_value() || billboardText.has_value() ||
                               postProcess.has_value();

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

            if(entityDto.prefabSource && !entityDto.prefabSource->empty())
            {
                registry->AddComponents(entity,
                                        PrefabComponent {.source = *entityDto.prefabSource});
                scene.FlushEcs();
            }

            // Plugin gameplay components (Freyr SoA) via type-erased ops.
            // Entity refs are scene indices until createdEntities is complete — apply later.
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
                            scene.mLogger->LogError("userComponents entry on '{}' missing typeId",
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
                                scene.mLogger->LogError(
                                    "Invalid user component property '{}' on '{}' ({})",
                                    propertyDto.name, entityDto.name, userDto.typeId);
                                return false;
                            }
                            instance.properties.push_back(std::move(property));
                        }
                        pendingUserComponents.push_back(
                            PendingUserComponent {.entity       = entity,
                                                  .entityName   = entityDto.name,
                                                  .instance     = std::move(instance)});
                    }
                }
            }

            createdEntities.push_back(entity);
            parentIndices.push_back(entityDto.childOf);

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
            if(!parentIndices[i].has_value())
            {
                continue;
            }
            const auto parentIndex = *parentIndices[i];
            if(parentIndex < 0 ||
               static_cast<std::size_t>(parentIndex) >= createdEntities.size() ||
               static_cast<std::size_t>(parentIndex) == i)
            {
                scene.mLogger->LogError("Invalid parent index on '{}'",
                                        document.entities[i].name);
                return false;
            }
            if(!TransformUtil::Reparent(*registry, createdEntities[i],
                                         createdEntities[static_cast<std::size_t>(parentIndex)],
                                         false))
            {
                scene.mLogger->LogError("Failed to parent '{}' (cycle or invalid parent)",
                                        document.entities[i].name);
                return false;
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

        // Observers attach WorldTransformComponent on the first flush; compute worlds now so
        // readers do not wait for the next PostUpdate propagation.
        scene.FlushEcs();
        scene.FlushEcs();
        TransformUtil::RefreshAllWorlds(*registry);
        return true;
    }

} // namespace FRIGGA_NAMESPACE
