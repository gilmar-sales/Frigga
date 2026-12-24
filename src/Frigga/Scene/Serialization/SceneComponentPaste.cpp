#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    bool SceneSerializer::PasteComponent(Scene &scene, fr::Entity entity, std::string_view json)
    {
        const auto migrated = MigrateSceneJson(std::string(json));
        const simdjson::padded_string padded(migrated);
        ComponentClipboardDocument document {};
        if(const auto error = ReadJson(padded, document); error)
        {
            scene.mLogger->LogError("Failed to parse component clipboard: {}",
                                    simdjson::error_message(error));
            return false;
        }

        if(document.version > kComponentClipboardVersion)
        {
            scene.mLogger->LogWarning("Component clipboard version {} is newer than supported {}",
                                      document.version, kComponentClipboardVersion);
        }

        auto registry   = scene.mEcsRegistry;
        auto primitives = scene.mPrimitives;

        const auto loadOptionalTexture = [&](const std::optional<std::string> &path,
                                             std::optional<std::uint32_t> &outId) {
            if(!path || path->empty())
            {
                return true;
            }
            std::uint32_t textureId = 0;
            if(!scene.mAssets || !scene.mAssets->TryGetTextureId(*path, textureId))
            {
                scene.mLogger->LogWarning("Failed to load texture '{}' while pasting component",
                                          *path);
                return true;
            }
            outId = textureId;
            return true;
        };

        if(document.kind == "user")
        {
            if(!document.userComponent || !scene.mUserComponents)
            {
                return false;
            }
            const auto &userDto = *document.userComponent;
            if(userDto.typeId.empty())
            {
                return false;
            }

            UserComponentInstance instance {.typeId = userDto.typeId};
            instance.properties.reserve(userDto.properties.size());
            for(const auto &propertyDto : userDto.properties)
            {
                NamedProperty property {};
                if(!PropertyFromDto(propertyDto, property))
                {
                    scene.mLogger->LogError("Invalid user component property '{}' ({})",
                                            propertyDto.name, userDto.typeId);
                    return false;
                }
                instance.properties.push_back(std::move(property));
            }

            const auto ops = scene.mUserComponents->Find(userDto.typeId);
            if(!ops || !ops->fromInstance)
            {
                scene.mUserComponents->EnqueueDeferred(entity, std::move(instance));
                scene.mLogger->LogWarning(
                    "Deferred gameplay component '{}' until the module registers it",
                    userDto.typeId);
                scene.FlushEcs();
                return true;
            }

            if(userDto.typeId == kCharacterControllerTypeId)
            {
                // CharacterController requires a Dynamic RigidBody.
                if(!registry->HasComponent<RigidBodyComponent>(entity))
                {
                    RigidBodyComponent rb {};
                    rb.motion            = BodyMotionType::Dynamic;
                    rb.shape             = ColliderShape::Capsule;
                    rb.radius            = 0.5f;
                    rb.height            = 1.0f;
                    rb.mass              = 70.0f;
                    rb.collisionLayer    = 1;
                    rb.collideWithLayers = 0xffff;
                    registry->AddComponents(entity, rb);
                }
                else
                {
                    registry->TryGetComponents<RigidBodyComponent>(
                        entity, [&](RigidBodyComponent &rb) {
                            rb.motion = BodyMotionType::Dynamic;
                        });
                }
            }

            ops->fromInstance(*registry, entity, instance);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "transform" && document.transform)
        {
            TransformComponent parsed {};
            if(!FromDto(*document.transform, parsed))
            {
                return false;
            }
            UpsertComponent(*registry, entity, parsed);
            scene.FlushEcs();
            TransformUtil::RefreshWorld(*registry, entity);
            TransformUtil::MarkDirty(*registry, entity);
            return true;
        }

        if(document.kind == "camera" && document.camera)
        {
            const auto &cameraDto = *document.camera;
            const bool preserveFlags =
                scene.IsMainCamera(entity) ||
                [&] {
                    bool locked = false;
                    registry->TryGetComponents<CameraComponent>(
                        entity, [&](CameraComponent &camera) { locked = camera.locked; });
                    return locked;
                }();

            CameraComponent camera {
                .fovDegrees = cameraDto.fovDegrees,
                .nearPlane  = cameraDto.nearPlane,
                .farPlane   = cameraDto.farPlane,
                .primary    = preserveFlags ? false : cameraDto.primary,
                .locked     = preserveFlags ? false : cameraDto.locked,
            };

            if(registry->HasComponent<CameraComponent>(entity))
            {
                registry->TryGetComponents<CameraComponent>(entity, [&](CameraComponent &existing) {
                    existing.fovDegrees = camera.fovDegrees;
                    existing.nearPlane  = camera.nearPlane;
                    existing.farPlane   = camera.farPlane;
                    if(!preserveFlags)
                    {
                        existing.primary = camera.primary;
                        existing.locked  = camera.locked;
                    }
                });
            }
            else
            {
                if(preserveFlags)
                {
                    camera.primary = false;
                    camera.locked  = false;
                }
                registry->AddComponents(entity, camera);
            }

            if(!preserveFlags && camera.primary)
            {
                registry->CreateMutation()->Each(
                    [entity](fr::Entity candidate, CameraComponent &cam) {
                        cam.primary = (candidate == entity);
                    });
            }

            scene.FlushEcs();
            return true;
        }

        if(document.kind == "light" && document.light)
        {
            const auto &lightDto = *document.light;
            fra::LightType type  = fra::LightType::Point;
            if(!TryParseLightType(lightDto.type, type))
            {
                return false;
            }
            fra::Vec3 color {1.0f, 1.0f, 1.0f};
            if(!lightDto.color.empty() && !ReadVec3(lightDto.color, color))
            {
                return false;
            }
            UpsertComponent(*registry, entity,
                            LightComponent {
                                .type              = type,
                                .color             = color,
                                .radius            = lightDto.radius,
                                .intensity         = lightDto.intensity,
                                .innerAngleDegrees = lightDto.innerAngleDegrees,
                                .outerAngleDegrees = lightDto.outerAngleDegrees,
                                .halfWidth         = lightDto.halfWidth.value_or(1.0f),
                                .halfHeight        = lightDto.halfHeight.value_or(1.0f),
                                .castShadows       = lightDto.castShadows.value_or(false),
                            });
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "mesh" && document.mesh)
        {
            const auto &meshDto = *document.mesh;
            std::uint32_t meshId = 0;
            if(meshDto.source && !meshDto.source->empty())
            {
                const auto submesh = static_cast<std::uint32_t>(meshDto.index.value_or(0));
                if(!scene.mAssets || !scene.mAssets->TryGetMeshId(*meshDto.source, submesh, meshId))
                {
                    return false;
                }
            }
            else
            {
                const std::string primitiveName = meshDto.primitive.value_or(std::string {"Cube"});
                PrimitiveType primitive       = PrimitiveType::Cube;
                if(!PrimitiveMeshFactory::TryParsePrimitive(primitiveName, primitive))
                {
                    return false;
                }
                meshId = primitives->GetMesh(primitive);
            }

            UpsertComponent(*registry, entity,
                            MeshComponent {.meshId     = meshId,
                                           .castShadows = meshDto.castShadows.value_or(true)});
            if(!registry->HasComponent<MaterialComponent>(entity))
            {
                registry->AddComponents(entity, MaterialComponent {
                                                     .materialId = primitives->GetDefaultMaterial(),
                                                 });
            }
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "material" && document.material)
        {
            MaterialComponent parsed {};
            if(!MaterialFromDto(primitives, scene.mAssets, scene.mLogger, *document.material,
                                parsed))
            {
                return false;
            }
            UpsertComponent(*registry, entity, parsed);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "rigidBody" && document.rigidBody)
        {
            // RigidBody can coexist with CharacterController (CC requires RB).

            const auto &rbDto = *document.rigidBody;
            RigidBodyComponent rb {};
            if(!TryParseMotion(rbDto.motion, rb.motion) || !TryParseShape(rbDto.shape, rb.shape))
            {
                return false;
            }
            if(rbDto.halfExtents.empty())
            {
                rb.halfExtents = {0.5f, 0.5f, 0.5f};
            }
            else if(!ReadVec3(rbDto.halfExtents, rb.halfExtents))
            {
                return false;
            }
            if(!rbDto.centerOffset.empty() && !ReadVec3(rbDto.centerOffset, rb.centerOffset))
            {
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
            rb.body.Reset();
            UpsertComponent(*registry, entity, rb);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "animator" && document.animator)
        {
            const auto &animDto = *document.animator;
            if(animDto.modelSource.empty())
            {
                return false;
            }
            if(scene.mAssets)
            {
                (void)scene.mAssets->LoadModel(animDto.modelSource);
            }
            AnimatorComponent animator {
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
            UpsertComponent(*registry, entity, animator);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "audioSource" && document.audioSource)
        {
            const auto &audioDto = *document.audioSource;
            AudioSourceComponent audio {
                .eventPath   = audioDto.eventPath,
                .volume      = audioDto.volume,
                .pitch       = audioDto.pitch,
                .playOnAwake = audioDto.playOnAwake,
                .loop        = audioDto.loop,
                .is3D        = audioDto.is3D,
                .minDistance = audioDto.minDistance,
                .maxDistance = audioDto.maxDistance,
            };
            UpsertComponent(*registry, entity, audio);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "audioListener" && document.audioListener)
        {
            AudioListenerComponent listener {.active = document.audioListener->active};
            UpsertComponent(*registry, entity, listener);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "navMeshSurface" && document.navMeshSurface)
        {
            NavMeshSurfaceComponent component;
            if(!FromDto(*document.navMeshSurface, component))
            {
                return false;
            }
            UpsertComponent(*registry, entity, std::move(component));
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "navAgent" && document.navAgent)
        {
            NavAgentComponent component;
            if(!FromDto(*document.navAgent, component))
            {
                return false;
            }
            UpsertComponent(*registry, entity, std::move(component));
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "navFollow" && document.navFollow)
        {
            NavFollowComponent component;
            if(!FromDto(*document.navFollow, component))
            {
                return false;
            }
            UpsertComponent(*registry, entity, std::move(component));
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "navPatrol" && document.navPatrol)
        {
            NavPatrolComponent component;
            if(!FromDto(*document.navPatrol, component))
            {
                return false;
            }
            UpsertComponent(*registry, entity, std::move(component));
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "physicsJoint" && document.physicsJoint)
        {
            PhysicsJointComponent component;
            if(!FromDto(*document.physicsJoint, component))
            {
                return false;
            }
            UpsertComponent(*registry, entity, std::move(component));
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "billboard" && document.billboard)
        {
            const auto &bbDto = *document.billboard;
            BillboardComponent bb {};
            if(!bbDto.size.empty() && !ReadVec2(bbDto.size, bb.size))
            {
                return false;
            }
            if(!bbDto.color.empty() && !ReadVec4(bbDto.color, bb.color))
            {
                return false;
            }
            if(!bbDto.uvRect.empty() && !ReadVec4(bbDto.uvRect, bb.uvRect))
            {
                return false;
            }
            if(!TryParseBillboardAlign(bbDto.align, bb.align) ||
               !TryParseBillboardBlend(bbDto.blend, bb.blend) ||
               !TryParseBillboardLayer(bbDto.layer, bb.layer))
            {
                return false;
            }
            loadOptionalTexture(bbDto.texture, bb.textureId);
            bb.depthTest = bbDto.depthTest;
            bb.sdf       = bbDto.sdf;
            bb.clipMax   = bbDto.clipMax;
            if(!bbDto.localOffset.empty() && !ReadVec2(bbDto.localOffset, bb.localOffset))
            {
                return false;
            }
            UpsertComponent(*registry, entity, bb);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "particles" && document.particles)
        {
            const auto &pDto = *document.particles;
            ParticleEmitterComponent p {};
            auto &e = p.runtime;
            if(!pDto.velocity.empty() && !ReadVec3(pDto.velocity, e.velocity))
            {
                return false;
            }
            if(!pDto.velocityJitter.empty() && !ReadVec3(pDto.velocityJitter, e.velocityJitter))
            {
                return false;
            }
            e.spawnRate = pDto.spawnRate;
            e.lifetime  = pDto.lifetime;
            e.size0     = pDto.size0;
            e.size1     = pDto.size1;
            if(!pDto.color0.empty() && !ReadVec4(pDto.color0, e.color0))
            {
                return false;
            }
            if(!pDto.color1.empty() && !ReadVec4(pDto.color1, e.color1))
            {
                return false;
            }
            if(!TryParseBillboardBlend(pDto.blend, e.blend))
            {
                return false;
            }
            loadOptionalTexture(pDto.texture, p.textureId);
            e.maxParticles = static_cast<std::uint32_t>(std::max<int64_t>(pDto.maxParticles, 1));
            p.playing      = pDto.playing;
            UpsertComponent(*registry, entity, p);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "healthBar" && document.healthBar)
        {
            const auto &barDto = *document.healthBar;
            HealthBarComponent bar {};
            bar.fill   = barDto.fill;
            bar.width  = barDto.width;
            bar.height = barDto.height;
            if(!barDto.offset.empty() && !ReadVec3(barDto.offset, bar.offset))
            {
                return false;
            }
            if(!barDto.background.empty() && !ReadVec4(barDto.background, bar.background))
            {
                return false;
            }
            if(!barDto.foreground.empty() && !ReadVec4(barDto.foreground, bar.foreground))
            {
                return false;
            }
            if(!barDto.align.empty() && !TryParseBillboardAlign(barDto.align, bar.align))
            {
                return false;
            }
            UpsertComponent(*registry, entity, bar);
            scene.FlushEcs();
            return true;
        }

        if(document.kind == "billboardText" && document.billboardText)
        {
            const auto &textDto = *document.billboardText;
            BillboardTextComponent label {};
            label.text         = textDto.text;
            label.fontId       = ResolveBillboardFontId(scene.mAssets, textDto,
                                                       scene.mAssets
                                                           ? scene.mAssets->DefaultBillboardFontId()
                                                           : std::string {});
            label.heightMeters = textDto.heightMeters;
            if(!textDto.color.empty() && !ReadVec4(textDto.color, label.color))
            {
                return false;
            }
            label.borderWidth = textDto.borderWidth;
            if(!textDto.borderColor.empty() && !ReadVec4(textDto.borderColor, label.borderColor))
            {
                return false;
            }
            if(!textDto.offset.empty() && !ReadVec3(textDto.offset, label.offset))
            {
                return false;
            }
            if(!TryParseBillboardAlign(textDto.align, label.align) ||
               !TryParseBillboardLayer(textDto.layer, label.layer))
            {
                return false;
            }
            UpsertComponent(*registry, entity, label);
            scene.FlushEcs();
            return true;
        }

        if((document.kind == "postProcess" || document.kind == "fullscreenEffect") &&
           document.postProcess)
        {
            const auto &fxDto = *document.postProcess;
            PostProcessComponent fx {};
            if(!ReadPostProcess(fxDto, fx))
            {
                return false;
            }
            UpsertComponent(*registry, entity, fx);
            scene.FlushEcs();
            return true;
        }

        return false;
    }

} // namespace FRIGGA_NAMESPACE
