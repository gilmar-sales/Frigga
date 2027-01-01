#include <Frigga/Render/SceneRenderer.hpp>

#include "PostProcessSlots.hpp"
#include "TerrainDrawCache.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/ECS/Components/AnimatorComponent.hpp>
#include <Frigga/ECS/Components/BillboardComponent.hpp>
#include <Frigga/ECS/Components/BillboardTextComponent.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/ECS/Components/HealthBarComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/ParticleEmitterComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/WorldTransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>
#include <Frigga/Render/PresentationMath.hpp>
#include <Frigga/Rendering/PostProcessCatalog.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneLayers.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>
#include <Frigga/ECS/EcsLayout.hpp>

#include <unordered_map>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <span>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        bool IsInIsolatedSubtree(fr::Registry &registry, fr::Entity entity, fr::Entity root)
        {
            return entity == root || registry.IsDescendantOf(entity, root);
        }

        fra::Light MakeGpuLight(const TransformUtil::Pose &pose, const LightComponent &light)
        {
            // Match Freya/OpenGL: entity local -Z is the aimed light direction / area normal.
            const fra::Vec3 direction =
                fra::Normalize(pose.rotation * fra::Vec3(0.0f, 0.0f, -1.0f));
            const fra::Vec3 safeDirection =
                fra::Dot(direction, direction) > 1e-6f ? direction : fra::Vec3(0.0f, -1.0f, 0.0f);

            fra::Light gpuLight{};
            switch(light.type)
            {
            case fra::LightType::Point:
                gpuLight =
                    fra::MakePointLight(pose.position, light.color, light.radius, light.intensity);
                break;
            case fra::LightType::Directional:
                gpuLight = fra::MakeDirectionalLight(safeDirection, light.color, light.intensity);
                gpuLight.position = pose.position;
                break;
            case fra::LightType::Spot:
                gpuLight = fra::MakeSpotLight(
                    pose.position, safeDirection, light.color, light.radius,
                    fra::Radians(std::max(light.innerAngleDegrees, 0.0f)),
                    fra::Radians(std::max(light.outerAngleDegrees, 0.0f)), light.intensity);
                break;
            case fra::LightType::Area: {
                const fra::Vec3 tangent = pose.rotation * fra::Vec3(1.0f, 0.0f, 0.0f);
                gpuLight =
                    fra::MakeAreaLight(pose.position, safeDirection, tangent, light.halfWidth,
                                       light.halfHeight, light.color, light.intensity);
                break;
            }
            }

            fra::SetFlag(gpuLight.flags, fra::LightFlags::CastShadows, light.castShadows);
            return gpuLight;
        }
    } // namespace

    SceneRenderer::SceneRenderer(const skr::Arc<fr::Registry> &registry,
                                 const skr::Arc<fra::Renderer> &renderer,
                                 const skr::Arc<fra::Window> &window,
                                 const skr::Arc<fra::LightService> &lightService,
                                 const skr::Arc<Scene> &scene,
                                 const skr::Arc<AssetRegistry> &assets,
                                 const skr::Arc<fra::WindowOptions> &freyaOptions,
                                 const skr::Arc<fra::TexturePool> &textures,
                                 const skr::Arc<fra::PostProcessBuilder> &effectBuilder,
                                 const skr::Arc<IPhysicsWorld> &physicsWorld,
                                 const skr::Arc<SceneSimulationState> &simulation,
                                 const skr::Arc<fra::TerrainPool> &terrainPool,
                                 const skr::Arc<PrimitiveMeshFactory> &primitives,
                                 const skr::Arc<TerrainPrefabCache> &terrainPrefabs,
                                 const skr::Arc<fra::MeshPool> &meshPool,
                                 const skr::Arc<fra::MaterialPool> &materialPool)
        : mRegistry(registry), mRenderer(renderer), mWindow(window), mLightService(lightService),
          mScene(scene), mAssets(assets), mFreyaOptions(freyaOptions), mTextures(textures),
          mEffectBuilder(effectBuilder), mPhysicsWorld(physicsWorld), mSimulation(simulation),
          mMaterialPool(materialPool),
          mTerrains(std::make_unique<TerrainDrawCache>(terrainPool, assets, primitives,
                                                        terrainPrefabs, meshPool,
                                                        materialPool))
    {
    }

    void SceneRenderer::SetFoliageSettings(const FoliageSettings &settings)
    {
        mFoliageQuality = settings.quality;
        // Only here, so gameplay code may still drive the wind afterwards.
        mRenderer->SetWind(settings.wind);
    }

    void SceneRenderer::Draw(float deltaTime)
    {
        // Pipeline systems get their tasks run and awaited by Registry::Update. This runs
        // outside any pipeline, so the async passes below (light uploads, instance uploads,
        // billboards) must be drained here: otherwise they run after Freya closes the upload
        // windows ("Upload outside staging window").
        // Declared before the drain so it is restored after the drain runs the async passes,
        // which read the presented world matrices.
        beginPresentation();
        struct EndPresentationOnExit
        {
            SceneRenderer &renderer;
            ~EndPresentationOnExit() { renderer.endPresentation(); }
        } endPresentation {*this};

        struct DrainOnExit
        {
            fr::Registry &registry;
            ~DrainOnExit() { registry.ExecuteTasks(); }
        } drain {*mRegistry};

        syncLights();
        updateCamera();
        drawMeshes();
        drawTerrains();
        drawBillboards(deltaTime);
        syncPostProcessComponents();
    }

    TerrainBuildStatus SceneRenderer::PrepareTerrains(
        std::span<const fra::TerrainData *const> terrains)
    {
        return mTerrains->Prepare(terrains);
    }

    TerrainBuildStatus SceneRenderer::TerrainBuild() const
    {
        return mTerrains->BuildStatus();
    }

    void SceneRenderer::beginPresentation()
    {
        mPresentedWorlds.clear();
        if(!mPhysicsWorld || !mSimulation || !mSimulation->IsRunning())
        {
            return;
        }

        // While paused the simulation's samples do not move, so the ECS pose is shown as is.
        const auto simulationId = mRegistry->FindPipelineId(kSimulationPipelineName);
        if(!simulationId)
        {
            return;
        }
        const float step  = mRegistry->GetPipeline(*simulationId).Rate;
        const float alpha = ComputePresentationAlpha(
            mRegistry->GetPipelineAccumulator(*simulationId), step);

        struct Body
        {
            fr::Entity entity;
            fra::Mat4  simulationWorld;
            fra::Mat4  presentedWorld;
        };
        std::vector<Body>                      bodies;
        std::unordered_map<fr::Entity, bool>   isBody;

        mRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, WorldTransformComponent &world, RigidBodyComponent &rigidBody) {
                if(!rigidBody.body.IsValid() || rigidBody.motion != BodyMotionType::Dynamic)
                {
                    return;
                }
                fra::Vec3 position;
                fra::Quat rotation;
                if(!mPhysicsWorld->GetInterpolatedBodyPose(rigidBody.body, alpha, position,
                                                           rotation))
                {
                    return;
                }
                bodies.push_back(Body {entity, world.matrix,
                                       PresentedWorldMatrix(position, rotation, world.matrix)});
                isBody[entity] = true;
            });

        auto write = [this](fr::Entity entity, const fra::Mat4 &matrix) {
            mRegistry->TryGetComponents<WorldTransformComponent>(
                entity, [&](WorldTransformComponent &world) {
                    mPresentedWorlds.emplace_back(entity, world.matrix);
                    world.matrix = matrix;
                });
        };

        // Children are moved by their nearest dynamic ancestor's visual delta, so the hierarchy
        // is composed once: each non-body entity is written exactly once. Subtrees of other
        // bodies are left to those bodies.
        auto presentChildren = [&](auto &&self, fr::Entity parent, const fra::Mat4 &delta) -> void {
            mRegistry->ForEachChild(parent, [&](fr::Entity child) {
                if(isBody.contains(child))
                {
                    return;
                }
                fra::Mat4 current(1.0f);
                if(!mRegistry->TryGetComponents<WorldTransformComponent>(
                       child, [&](const WorldTransformComponent &world) { current = world.matrix; }))
                {
                    return;
                }
                write(child, delta * current);
                self(self, child, delta);
            });
        };

        for(const auto &body : bodies)
        {
            fra::Mat4 delta;
            if(!TryComputeVisualDelta(body.presentedWorld, body.simulationWorld, delta))
            {
                continue;
            }
            presentChildren(presentChildren, body.entity, delta);
        }
        for(const auto &body : bodies)
        {
            write(body.entity, body.presentedWorld);
        }
    }

    void SceneRenderer::endPresentation()
    {
        for(auto it = mPresentedWorlds.rbegin(); it != mPresentedWorlds.rend(); ++it)
        {
            const auto matrix = it->second;
            mRegistry->TryGetComponents<WorldTransformComponent>(
                it->first, [&](WorldTransformComponent &world) { world.matrix = matrix; });
        }
        mPresentedWorlds.clear();
    }

    void SceneRenderer::applyCameraPose(const fra::Vec3 &position, const fra::Quat &rotation,
                                       float fovDegrees, float nearPlane, float farPlane)
    {
        // Freya/OpenGL convention: camera looks along local -Z. UpdateCamera must
        // run every frame (the camera header is read by the GPU), so a degenerate
        // or non-finite rotation falls back to the default basis instead of skipping.
        const fra::Vec3 rawForward = rotation * fra::Vec3(0.0f, 0.0f, -1.0f);
        const fra::Vec3 rawUp      = rotation * fra::Vec3(0.0f, 1.0f, 0.0f);
        const float forwardLen2    = fra::Dot(rawForward, rawForward);
        const float upLen2         = fra::Dot(rawUp, rawUp);
        // NaN fails both comparisons, so it takes the fallback too.
        const bool usable = forwardLen2 >= 1e-6f && forwardLen2 < 1e12f && upLen2 >= 1e-6f &&
                            upLen2 < 1e12f;
        const fra::Vec3 forward = usable ? fra::Normalize(rawForward) : fra::Vec3(0.0f, 0.0f, -1.0f);
        const fra::Vec3 up      = usable ? fra::Normalize(rawUp) : fra::Vec3(0.0f, 1.0f, 0.0f);

        const float safeNear = std::max(nearPlane, 1.0e-3f);
        const float safeFar  = std::max(farPlane, safeNear + 1.0e-2f);
        const float safeFov  = std::clamp(fovDegrees, 1.0f, 179.0f);

        mRenderer->UpdateCamera(position, position + forward, up, fra::Radians(safeFov), safeNear,
                                safeFar);

        // Feed ambient from options so the deferred pass keeps its intensity.
        if(mFreyaOptions)
        {
            mRenderer->SetAmbient(mFreyaOptions->ambientColor, mFreyaOptions->ambientIntensity);
        }
    }

    void SceneRenderer::updateCamera()
    {
        mViewCamera = fr::NullEntity;
        if(mScene->IsUsingPreviewCamera())
        {
            const auto &previewCamera = mScene->GetPreviewCamera();
            applyCameraPose(previewCamera.transform.position, previewCamera.transform.rotation,
                            previewCamera.fovDegrees, previewCamera.nearPlane,
                            previewCamera.farPlane);
            return;
        }

        if(mScene->IsUsingEditorCamera())
        {
            const auto &editorCamera = mScene->GetEditorCamera();
            applyCameraPose(editorCamera.transform.position, editorCamera.transform.rotation,
                            editorCamera.fovDegrees, editorCamera.nearPlane, editorCamera.farPlane);
            return;
        }

        bool updated = false;

        auto applyCamera = [this, &updated](fr::Entity entity, const WorldTransformComponent &world,
                                            CameraComponent &camera) {
            if(updated)
            {
                return;
            }

            // World matrix is already available in the query; decomposing it avoids
            // a second hierarchy walk via GetWorldPose.
            const auto pose = TransformUtil::Decompose(world.matrix);
            applyCameraPose(pose.position, pose.rotation, camera.fovDegrees, camera.nearPlane,
                            camera.farPlane);
            mViewCamera = entity;
            updated     = true;
        };

        // Prefer an explicitly marked primary camera.
        mRegistry->CreateMutation()->Each([&applyCamera](fr::Entity entity,
                                                         WorldTransformComponent &world,
                                                         CameraComponent &camera) {
            if(camera.primary)
            {
                applyCamera(entity, world, camera);
            }
        });

        // Fallback: locked Main Camera, then any camera.
        if(!updated)
        {
            mRegistry->CreateMutation()->Each([&applyCamera](fr::Entity entity,
                                                             WorldTransformComponent &world,
                                                             CameraComponent &camera) {
                if(camera.locked)
                {
                    applyCamera(entity, world, camera);
                }
            });
        }

        if(!updated)
        {
            mRegistry->CreateMutation()->Each(
                [&applyCamera](fr::Entity entity, WorldTransformComponent &world,
                               CameraComponent &camera) { applyCamera(entity, world, camera); });
        }

        // No camera entity at all: still write the header from the editor camera so
        // shaders that read it never see an uninitialised frame.
        if(!updated)
        {
            const auto &editorCamera = mScene->GetEditorCamera();
            applyCameraPose(editorCamera.transform.position, editorCamera.transform.rotation,
                            editorCamera.fovDegrees, editorCamera.nearPlane, editorCamera.farPlane);
        }
    }

    void SceneRenderer::syncLights()
    {
        const bool isolate = mScene->IsUsingPreviewCamera() && mScene->HasRenderIsolation();
        const fr::Entity isolatedEntity =
            isolate ? mScene->GetRenderIsolation() : fr::NullEntity;
        const auto maxLights = mLightService->GetMaxLights();

        // Layers hidden in the Editor viewport; every other view shows the whole scene.
        const bool layers =
            mScene->IsUsingEditorCamera() && SceneLayers::AnyHidden(*mRegistry);

        const auto isVisible = [this, isolate, isolatedEntity, layers](fr::Entity entity) {
            return (!isolate || IsInIsolatedSubtree(*mRegistry, entity, isolatedEntity)) &&
                   !(layers && SceneLayers::IsHidden(*mRegistry, entity));
        };

        std::uint32_t visibleCount = 0;
        std::uint32_t handlesInEcs = 0;
        bool setChanged            = false;

        mRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, WorldTransformComponent &, LightComponent &light) {
                if(light.handle)
                {
                    ++handlesInEcs;
                }
                if(!isVisible(entity))
                {
                    if(light.handle)
                    {
                        setChanged = true;
                    }
                    return;
                }
                ++visibleCount;
                if(!light.handle)
                {
                    setChanged = true;
                }
            });

        const auto cappedVisible = std::min(visibleCount, maxLights);
        if(cappedVisible != visibleCount)
        {
            setChanged = true;
        }
        if(handlesInEcs != mLightService->GetLightCount())
        {
            // Destroyed entities left orphan slots in LightService.
            setChanged = true;
        }
        if(cappedVisible != mLightService->GetLightCount())
        {
            setChanged = true;
        }

        if(setChanged)
        {
            mLightService->ClearLights();
            mRegistry->CreateMutation()->Each([&](fr::Entity, WorldTransformComponent &,
                                                  LightComponent &light) { light.handle = {}; });

            std::uint32_t added = 0;
            mRegistry->CreateMutation()->Each(
                [&](fr::Entity entity, WorldTransformComponent &world, LightComponent &light) {
                    if(!isVisible(entity) || added >= maxLights)
                    {
                        return;
                    }
                    light.handle = mLightService->AddLight(
                        MakeGpuLight(TransformUtil::Decompose(world.matrix), light));
                    ++added;
                });
            return;
        }

        mLightService->ReserveLightUploads(cappedVisible);
        mRegistry->CreateMutation()->EachAsync(
            [this, isVisible](fr::Entity entity, WorldTransformComponent &world, LightComponent &light) {
                if(!isVisible(entity) || !light.handle)
                {
                    return;
                }
                const fra::LightUpload upload{
                    .handle = light.handle,
                    .light  = MakeGpuLight(TransformUtil::Decompose(world.matrix), light),
                };
                mLightService->UploadLightUploads(std::span<const fra::LightUpload>(&upload, 1));
            });
    }

    void SceneRenderer::drawMeshes()
    {
        const bool isolate = mScene->IsUsingPreviewCamera() && mScene->HasRenderIsolation();
        const fr::Entity isolatedEntity =
            isolate ? mScene->GetRenderIsolation() : fr::NullEntity;

        // Layers hidden in the Editor viewport; every other view shows the whole scene.
        const bool layers =
            mScene->IsUsingEditorCamera() && SceneLayers::AnyHidden(*mRegistry);

        const auto skip = [this, isolate, isolatedEntity, layers](fr::Entity entity) {
            return (isolate && !IsInIsolatedSubtree(*mRegistry, entity, isolatedEntity)) ||
                   (layers && SceneLayers::IsHidden(*mRegistry, entity));
        };

        // No pre-count Each pass: Application owns Begin/EndSceneInstances and Freya
        // sorts at End; per-chunk batches below reserve incrementally instead.
        mRegistry->CreateQuery()
            ->ForEachChunkAsync<WorldTransformComponent, MeshComponent, MaterialComponent>(
                [this, skip](const fr::ChunkView &chunk) {
                    const auto entities  = chunk.Entities();
                    const auto worlds    = chunk.Column<WorldTransformComponent>();
                    const auto meshes    = chunk.Column<MeshComponent>();
                    const auto materials = chunk.Column<MaterialComponent>();

                    // Reused per worker thread; capacity survives across frames.
                    thread_local std::vector<fra::SceneInstanceUpload> batch;
                    batch.clear();
                    if(batch.capacity() < chunk.size())
                    {
                        batch.reserve(chunk.size());
                    }

                    // Neighbours mostly share a material, so look the pool up only on change.
                    std::optional<std::uint32_t> drawMaterial;
                    fra::MaterialDrawInfo drawInfo{};

                    for(std::size_t i = 0; i < chunk.size(); ++i)
                    {
                        const fr::Entity entity = entities[i];
                        if(skip(entity))
                        {
                            continue;
                        }

                        const auto &mesh     = meshes[i];
                        const auto &material = materials[i];
                        const auto pose      = TransformUtil::Decompose(worlds[i].matrix);

                        fra::SceneInstanceUpload upload{
                            .transform =
                                fra::SceneTransform{
                                                    .position = pose.position,
                                                    .scale    = pose.scale,
                                                    .rotation = pose.rotation,
                                                    },
                            .mesh     = AsMeshHandle(mesh.meshId),
                            .material = AsMaterialHandle(material.materialId),
                            .entityId = static_cast<std::uint32_t>(entity),
                        };
                        // Freya leaves the technique to the caller; without it every
                        // instance takes the stock PBR pipeline.
                        if(drawMaterial != material.materialId)
                        {
                            drawMaterial = material.materialId;
                            drawInfo     = mMaterialPool->GetDrawInfo(upload.material);
                        }
                        upload.techniqueId = drawInfo.techniqueId;

                        bool       skinned    = false;
                        // Rigid submeshes of a skinned import keep their node placement and
                        // must not be deformed by the animator's palette.
                        const bool rigid = mAssets && mAssets->IsRigidMesh(mesh.meshId);
                        fr::Entity skinEntity =
                            rigid ? fr::NullEntity
                                  : mRegistry->FindAncestorWith<AnimatorComponent>(entity);
                        if(skinEntity != fr::NullEntity)
                        {
                            mRegistry->TryGetComponents<AnimatorComponent>(
                                skinEntity, [&](AnimatorComponent &animator) {
                                    if(animator.boneCount > 0 &&
                                       animator.boneOffset != fra::kNoSkin)
                                    {
                                        upload.boneOffset = animator.boneOffset;
                                        upload.boneCount  = animator.boneCount;
                                        skinned           = true;
                                    }
                                });
                        }

                        upload.flags = fra::SceneInstanceFlags::None;
                        fra::SetFlag(upload.flags, fra::SceneInstanceFlags::CastShadows,
                                     mesh.castShadows);
                        fra::SetFlag(upload.flags, fra::SceneInstanceFlags::Skinned, skinned);
                        batch.push_back(upload);
                    }

                    if(!batch.empty())
                    {
                        mRenderer->UploadSceneInstances(batch);
                    }
                });
    }

    void SceneRenderer::drawTerrains()
    {
        const bool isolate = mScene->IsUsingPreviewCamera() && mScene->HasRenderIsolation();
        const fr::Entity isolatedEntity = isolate ? mScene->GetRenderIsolation() : fr::NullEntity;
        const bool layers = mScene->IsUsingEditorCamera() && SceneLayers::AnyHidden(*mRegistry);

        if(!mRenderer)
        {
            return;
        }
        mTerrains->Sync(
            *mRegistry, *mScene, *mRenderer, mSimulation && mSimulation->IsPlaying(),
            [&](fr::Entity entity) {
                return (isolate && !IsInIsolatedSubtree(*mRegistry, entity, isolatedEntity)) ||
                       (layers && SceneLayers::IsHidden(*mRegistry, entity));
            },
            mFoliageQuality);
    }

    std::uint32_t SceneRenderer::textureHeapIndex(std::optional<std::uint32_t> textureId) const
    {
        return fra::TexturePool::BindlessIndex(textureId ? AsTextureHandle(*textureId)
                                                         : fra::TextureHandle{});
    }

    void SceneRenderer::drawBillboards(float deltaTime)
    {
        if(!mRenderer)
        {
            return;
        }

        const bool isolate = mScene->IsUsingPreviewCamera() && mScene->HasRenderIsolation();
        const fr::Entity isolatedEntity =
            isolate ? mScene->GetRenderIsolation() : fr::NullEntity;

        // Layers hidden in the Editor viewport; every other view shows the whole scene.
        const bool layers =
            mScene->IsUsingEditorCamera() && SceneLayers::AnyHidden(*mRegistry);

        const auto skip = [this, isolate, isolatedEntity, layers](fr::Entity entity) {
            return (isolate && !IsInIsolatedSubtree(*mRegistry, entity, isolatedEntity)) ||
                   (layers && SceneLayers::IsHidden(*mRegistry, entity));
        };

        // Cached once per frame: DefaultBillboardFontId walks the font catalog.
        const std::string fallbackFont =
            mAssets ? mAssets->DefaultBillboardFontId() : std::string {};

        // Freya 0.52+: BillboardDraw / ParticleEmitter submits are thread-safe (SpinLock).
        mRegistry->CreateMutation()->EachAsync(
            [this, skip](fr::Entity entity, WorldTransformComponent &world,
                         BillboardComponent &billboard) {
                if(skip(entity))
                {
                    return;
                }
                const auto pose = TransformUtil::Decompose(world.matrix);
                fra::Billboard quad{};
                quad.worldPos     = pose.position;
                quad.size         = {billboard.size.x * std::abs(pose.scale.x),
                                     billboard.size.y * std::abs(pose.scale.y)};
                quad.color        = billboard.color;
                quad.uvRect       = billboard.uvRect;
                quad.textureIndex = textureHeapIndex(billboard.textureId);
                quad.align        = billboard.align;
                quad.blend        = billboard.blend;
                quad.layer        = billboard.layer;
                quad.flags        = fra::BillboardFlags::None;
                fra::SetFlag(quad.flags, fra::BillboardFlags::DepthTest, billboard.depthTest);
                fra::SetFlag(quad.flags, fra::BillboardFlags::Sdf, billboard.sdf);
                quad.clipMax      = billboard.clipMax;
                quad.localOffset  = billboard.localOffset;
                mRenderer->GetBillboardDraw().Quad(quad);
            });

        mRegistry->CreateMutation()->EachAsync([this, skip](fr::Entity entity,
                                                            WorldTransformComponent &world,
                                                            HealthBarComponent &bar) {
            if(skip(entity))
            {
                return;
            }
            const auto pose = TransformUtil::Decompose(world.matrix);
            mRenderer->GetBillboardDraw().HealthBar(pose.position + bar.offset, bar.width,
                                                    bar.height, std::clamp(bar.fill, 0.0f, 1.0f),
                                                    bar.background, bar.foreground, bar.align);
        });

        mRegistry->CreateMutation()->EachAsync([this, skip,
                                               fallbackFont](fr::Entity entity,
                                                             WorldTransformComponent &world,
                                                             BillboardTextComponent &label) {
            if(skip(entity) || label.text.empty() || !mAssets)
            {
                return;
            }
            const auto *font = mAssets->FindFontById(label.fontId);
            if(!font)
            {
                font = mAssets->FindFontById(fallbackFont);
            }

            const auto pose = TransformUtil::Decompose(world.matrix);
            mRenderer->GetBillboardDraw().Text(pose.position + label.offset, label.text, *font,
                                               label.heightMeters, label.color, label.borderWidth,
                                               label.borderColor, label.align, label.layer);
        });

        mRegistry->CreateMutation()->EachAsync(
            [this, skip, deltaTime](fr::Entity entity, WorldTransformComponent &world,
                                    ParticleEmitterComponent &source) {
                if(skip(entity))
                {
                    return;
                }
                // Public fields must not race Tick on the same emitter; one worker per entity.
                auto &emitter        = source.runtime;
                const float authored = emitter.spawnRate;
                if(!source.playing)
                {
                    emitter.spawnRate = 0.0f;
                }
                emitter.origin       = fra::Vec3(world.matrix[3]);
                emitter.textureIndex = textureHeapIndex(source.textureId);
                emitter.Tick(deltaTime, mRenderer->GetBillboardDraw());
                emitter.spawnRate = authored;
            });
    }

    SceneRenderer::~SceneRenderer()
    {
        DisableUnusedPasses(mPostProcessSlots, 0);
    }

    void SceneRenderer::syncPostProcessComponents()
    {
        if(!mRenderer || !mEffectBuilder)
        {
            return;
        }

        // Registry resets can skip removal notifications and reuse entity IDs. Resolve the
        // complete stack each frame, independent of archetype iteration order.
        auto &profile = mPostProcessProfile;
        profile.entries.clear();
        mRegistry->CreateMutation()->Each([&](fr::Entity entity, PostProcessComponent &fx) {
            bool active = false;
            std::optional<std::uint32_t> material;
            if(fx.scope == PostProcessScope::Camera && mViewCamera != fr::NullEntity)
            {
                active = entity == mViewCamera || mRegistry->GetParent(entity) == mViewCamera;
            }
            if(fx.scope == PostProcessScope::Highlight)
            {
                mRegistry->TryGetComponents<MaterialComponent>(entity, [&](MaterialComponent &mat) {
                    const auto handle = AsMaterialHandle(mat.materialId);
                    if(handle.IsValid()) material = handle.Index() & 255u;
                });
            }
            profile.Add(entity, fx, active, material);
        });
        profile.Resolve();
        auto advanced = fra::Advanced(*mRenderer);
        for(std::size_t i = 0; i < profile.entries.size(); ++i)
        {
            const auto &entry = profile.entries[i];
            mRegistry->TryGetComponents<PostProcessComponent>(
                entry.entity, [&](PostProcessComponent &comp) {
                    auto &slot = ResolvePostProcessSlot(
                        mPostProcessSlots, i, comp, [&](const std::string &name) {
                            ConfigurePostProcessBuilder(*mEffectBuilder, name, comp);
                            auto effect = mEffectBuilder->Build();
                            if(effect)
                            {
                                auto stage = effect->MakeStage();
                                if(!advanced.ReplaceFrameStage(name.c_str(), stage) &&
                                   !advanced.InsertFrameStage("BillboardVfx", std::move(stage)))
                                {
                                    return skr::Arc<fra::PostProcess>{};
                                }
                            }
                            return effect;
                        });
                    if(!slot.effect || !comp.enabled)
                    {
                        return;
                    }
                    comp.timeSec += mWindow->GetDeltaTime();
                    ApplyPostProcessPushConstants(
                        *slot.effect,
                        {
                            .timeSec   = comp.timeSec,
                            .reverseZ  = mFreyaOptions && fra::HasFlag(mFreyaOptions->renderFlags,
                                                                       fra::RenderFlags::ReverseZ),
                            .component = &comp,
                        });
                    if(entry.material)
                    {
                        if(slot.masks.size() != 1 || slot.masks.front() != *entry.material)
                        {
                            slot.effect->ClearMaterials();
                            slot.effect->BindMaterial(*entry.material);
                            slot.masks = {*entry.material};
                        }
                    }
                    else if(slot.masks != comp.materialMaskIds)
                    {
                        SyncPostProcessMaterials(*slot.effect, comp);
                        slot.masks = comp.materialMaskIds;
                    }
                });
        }
        DisableUnusedPasses(mPostProcessSlots, profile.entries.size());
    }

} // namespace FRIGGA_NAMESPACE
