#include "SceneSerializerInternal.hpp"
#include "SceneSerializerIncludes.hpp"

#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    SceneEntityDto FillEntityDto(fr::Registry &registry,
                                 const skr::Arc<PrimitiveMeshFactory> &primitives,
                                 const skr::Arc<AssetRegistry> &assets,
                                 const skr::Arc<skr::Logger<Scene>> &logger,
                                 const skr::Arc<UserComponentRegistry> &userComponents,
                                 fr::Entity entity, std::string_view name,
                                 bool keepRuntimeMaterialIds)
    {
        SceneEntityDto dto {.name = std::string(name)};
        registry.TryGetComponents<TerrainComponent>(entity, [&](TerrainComponent &terrain) {
            auto &samples = dto.terrainHeights.emplace();
            constexpr auto side = TerrainComponent::Side;
            samples.reserve(side * side);
            for(unsigned z = 0; z < side; ++z)
                for(unsigned x = 0; x < side; ++x)
                    samples.push_back(terrain.data.Height(x, z));
        });

        registry.TryGetComponents<TransformComponent>(
            entity, [&](TransformComponent &transform) { dto.transform = ToDto(transform); });

        registry.TryGetComponents<MeshComponent>(entity, [&](MeshComponent &mesh) {
            SceneMeshDto meshDto {.castShadows = mesh.castShadows};

            PrimitiveType primitive = PrimitiveType::Cube;
            if(primitives->TryFindPrimitive(mesh.meshId, primitive))
            {
                meshDto.primitive = PrimitiveMeshFactory::GetDisplayName(primitive);
            }
            else
            {
                const ModelAsset *model = nullptr;
                std::uint32_t submesh = 0;
                if(assets &&
                   assets->TryFindModelByMeshId(mesh.meshId, model, submesh))
                {
                    meshDto.source = model->relativePath;
                    meshDto.index  = static_cast<int64_t>(submesh);
                }
                else
                {
                    logger->LogWarning(
                        "Scene save: meshId {} on '{}' is not a known primitive or imported "
                        "model; defaulting to Cube",
                        mesh.meshId, name);
                    meshDto.primitive = PrimitiveMeshFactory::GetDisplayName(PrimitiveType::Cube);
                }
            }

            dto.mesh = std::move(meshDto);
        });

        registry.TryGetComponents<MaterialComponent>(entity, [&](MaterialComponent &material) {
            dto.material = MaterialToDto(primitives, assets, material.materialId);
            if(keepRuntimeMaterialIds)
            {
                dto.material->runtimeMaterialId = material.materialId;
            }
        });

        registry.TryGetComponents<CameraComponent>(entity, [&](CameraComponent &camera) {
            dto.camera = SceneCameraDto {
                .fovDegrees = camera.fovDegrees,
                .nearPlane  = camera.nearPlane,
                .farPlane   = camera.farPlane,
                .primary    = camera.primary,
                .locked     = camera.locked,
            };
        });

        registry.TryGetComponents<LightComponent>(entity, [&](LightComponent &light) {
            dto.light = SceneLightDto {
                .type              = LightTypeToString(light.type),
                .color             = {light.color.x, light.color.y, light.color.z},
                .radius            = light.radius,
                .intensity         = light.intensity,
                .innerAngleDegrees = light.innerAngleDegrees,
                .outerAngleDegrees = light.outerAngleDegrees,
                .halfWidth         = light.halfWidth,
                .halfHeight        = light.halfHeight,
                .castShadows       = light.castShadows,
            };
        });

        registry.TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
            dto.rigidBody = SceneRigidBodyDto {
                .motion            = MotionToString(rb.motion),
                .shape             = ShapeToString(rb.shape),
                .halfExtents       = {rb.halfExtents.x, rb.halfExtents.y, rb.halfExtents.z},
                .radius            = rb.radius,
                .height            = rb.height,
                .mass              = rb.mass,
                .friction          = rb.friction,
                .restitution       = rb.restitution,
                .collisionLayer    = rb.collisionLayer,
                .collideWithLayers = rb.collideWithLayers,
                .isSensor          = rb.isSensor,
                .centerOffset      = {rb.centerOffset.x, rb.centerOffset.y, rb.centerOffset.z},
            };
        });

        registry.TryGetComponents<AnimatorComponent>(entity, [&](AnimatorComponent &animator) {
            dto.animator = SceneAnimatorDto {
                .modelSource       = animator.modelSource,
                .clipName          = animator.clipName,
                .timeSec           = animator.timeSec,
                .speed             = animator.speed,
                .playing           = animator.playing,
                .loop              = animator.loop,
                .useGpu            = animator.useGpu,
                .previewInEdit     = animator.previewInEdit,
                .useAnimGraph      = animator.useAnimGraph,
                .footstepEventPath = animator.footstepEventPath,
                .routeClipEvents   = animator.routeClipEvents,
                .animGraph         = animator.animGraph,
            };
        });

        registry.TryGetComponents<AudioSourceComponent>(entity, [&](AudioSourceComponent &audio) {
            dto.audioSource = SceneAudioSourceDto {
                .eventPath    = audio.eventPath,
                .volume       = audio.volume,
                .pitch        = audio.pitch,
                .playOnAwake  = audio.playOnAwake,
                .loop         = audio.loop,
                .is3D         = audio.is3D,
                .minDistance  = audio.minDistance,
                .maxDistance  = audio.maxDistance,
            };
        });

        registry.TryGetComponents<AudioListenerComponent>(entity, [&](AudioListenerComponent &listener) {
            dto.audioListener = SceneAudioListenerDto {.active = listener.active};
        });

        registry.TryGetComponents<NavMeshSurfaceComponent>(
            entity, [&](NavMeshSurfaceComponent &component) { dto.navMeshSurface = ToDto(component); });

        registry.TryGetComponents<NavAgentComponent>(
            entity, [&](NavAgentComponent &component) { dto.navAgent = ToDto(component); });

        registry.TryGetComponents<NavFollowComponent>(
            entity, [&](NavFollowComponent &component) { dto.navFollow = ToDto(component); });

        registry.TryGetComponents<NavPatrolComponent>(
            entity, [&](NavPatrolComponent &component) { dto.navPatrol = ToDto(component); });

        registry.TryGetComponents<PhysicsJointComponent>(
            entity, [&](PhysicsJointComponent &component) { dto.physicsJoint = ToDto(component); });

        registry.TryGetComponents<BillboardComponent>(entity, [&](BillboardComponent &bb) {
            dto.billboard = SceneBillboardDto {
                .size        = {bb.size.x, bb.size.y},
                .color       = {bb.color.x, bb.color.y, bb.color.z, bb.color.w},
                .uvRect      = {bb.uvRect.x, bb.uvRect.y, bb.uvRect.z, bb.uvRect.w},
                .texture     = TexturePathOrNull(assets, bb.textureId),
                .align       = BillboardAlignToString(bb.align),
                .blend       = BillboardBlendToString(bb.blend),
                .layer       = BillboardLayerToString(bb.layer),
                .depthTest   = bb.depthTest,
                .sdf         = bb.sdf,
                .clipMax     = bb.clipMax,
                .localOffset = {bb.localOffset.x, bb.localOffset.y},
            };
        });

        registry.TryGetComponents<ParticleEmitterComponent>(
            entity, [&](ParticleEmitterComponent &p) {
                const auto &e = p.runtime;
                dto.particles = SceneParticleEmitterDto {
                    .velocity       = {e.velocity.x, e.velocity.y, e.velocity.z},
                    .velocityJitter = {e.velocityJitter.x, e.velocityJitter.y,
                                       e.velocityJitter.z},
                    .spawnRate      = e.spawnRate,
                    .lifetime       = e.lifetime,
                    .size0          = e.size0,
                    .size1          = e.size1,
                    .color0         = {e.color0.x, e.color0.y, e.color0.z, e.color0.w},
                    .color1         = {e.color1.x, e.color1.y, e.color1.z, e.color1.w},
                    .blend          = BillboardBlendToString(e.blend),
                    .texture        = TexturePathOrNull(assets, p.textureId),
                    .maxParticles   = e.maxParticles,
                    .playing        = p.playing,
                };
            });

        registry.TryGetComponents<HealthBarComponent>(entity, [&](HealthBarComponent &bar) {
            dto.healthBar = SceneHealthBarDto {
                .fill        = bar.fill,
                .width       = bar.width,
                .height      = bar.height,
                .offset      = {bar.offset.x, bar.offset.y, bar.offset.z},
                .background  = {bar.background.x, bar.background.y, bar.background.z,
                                bar.background.w},
                .foreground  = {bar.foreground.x, bar.foreground.y, bar.foreground.z,
                                bar.foreground.w},
                .align       = BillboardAlignToString(bar.align),
            };
        });

        registry.TryGetComponents<BillboardTextComponent>(
            entity, [&](BillboardTextComponent &label) {
                dto.billboardText = SceneBillboardTextDto {
                    .text         = label.text,
                    .fontId       = label.fontId.empty()
                                        ? std::optional<std::string> {}
                                        : std::optional<std::string> {label.fontId},
                    .heightMeters = label.heightMeters,
                    .color        = {label.color.x, label.color.y, label.color.z, label.color.w},
                    .borderWidth  = label.borderWidth,
                    .borderColor  = {label.borderColor.x, label.borderColor.y,
                                     label.borderColor.z, label.borderColor.w},
                    .offset       = {label.offset.x, label.offset.y, label.offset.z},
                    .align        = BillboardAlignToString(label.align),
                    .layer        = BillboardLayerToString(label.layer),
                };
            });

        registry.TryGetComponents<PostProcessComponent>(
            entity, [&](PostProcessComponent &fx) {
                dto.postProcess = ToPostProcessDto(fx);
            });

        registry.TryGetComponents<LayerComponent>(entity, [&](LayerComponent &component) {
            // Descendants follow their top-level ancestor.
            if(!component.layer.empty() && registry.GetParent(entity) == fr::NullEntity)
            {
                dto.editorLayer = component.layer;
            }
        });

        registry.TryGetComponents<PrefabComponent>(entity, [&](PrefabComponent &prefab) {
            if(!prefab.source.empty())
            {
                dto.prefabSource = prefab.source;
            }
        });

        if(userComponents)
        {
            std::vector<SceneUserComponentDto> components;
            for(const auto &ops : userComponents->GetTypesRef())
            {
                if(!ops.has || !ops.has(registry, entity) || !ops.toInstance)
                {
                    continue;
                }
                UserComponentInstance instance {};
                if(!ops.toInstance(registry, entity, instance))
                {
                    continue;
                }
                SceneUserComponentDto userDto {.typeId = instance.typeId};
                userDto.properties.reserve(instance.properties.size());
                for(const auto &property : instance.properties)
                {
                    userDto.properties.push_back(PropertyToDto(property));
                }
                components.push_back(std::move(userDto));
            }

            for(const auto &deferred : userComponents->GetDeferredForEntity(entity))
            {
                const bool already =
                    std::ranges::any_of(components, [&](const SceneUserComponentDto &dto) {
                        return dto.typeId == deferred.instance.typeId;
                    });
                if(already)
                {
                    continue;
                }
                SceneUserComponentDto userDto {.typeId = deferred.instance.typeId};
                userDto.properties.reserve(deferred.instance.properties.size());
                for(const auto &property : deferred.instance.properties)
                {
                    userDto.properties.push_back(PropertyToDto(property));
                }
                components.push_back(std::move(userDto));
            }

            if(!components.empty())
            {
                dto.userComponents = std::move(components);
            }
        }

        return dto;
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
