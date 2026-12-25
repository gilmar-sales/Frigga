#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"
#include "ComponentCodec.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    bool SceneSerializer::CopyComponent(const Scene &scene, fr::Entity entity, std::string_view kind,
                                        std::string &outJson)
    {
        const auto registry   = scene.mEcsRegistry;
        const auto primitives = scene.mPrimitives;

        ComponentClipboardDocument document {.kind = std::string {kind}};

        // Codec-backed kinds first; the user kind prefix never matches a codec key.
        const auto codecHandled =
            CopyCodecKind(CodecComponents {}, kind, *registry, entity, document);
        std::string_view userTypeId {};
        if(codecHandled)
        {
            if(!*codecHandled)
            {
                return false;
            }
        }
        else if(TryParseUserKind(kind, userTypeId))
        {
            if(!scene.mUserComponents)
            {
                return false;
            }
            const auto ops = scene.mUserComponents->Find(userTypeId);
            if(!ops || !ops->has || !ops->has(*registry, entity) || !ops->toInstance)
            {
                return false;
            }
            UserComponentInstance instance {};
            if(!ops->toInstance(*registry, entity, instance))
            {
                return false;
            }
            document.kind       = "user";
            document.userTypeId = std::string {userTypeId};
            SceneUserComponentDto userDto {.typeId = instance.typeId};
            userDto.properties.reserve(instance.properties.size());
            for(const auto &property : instance.properties)
            {
                userDto.properties.push_back(PropertyToDto(property));
            }
            document.userComponent = std::move(userDto);
        }
        else if(kind == "mesh")
        {
            bool found = false;
            registry->TryGetComponents<MeshComponent>(entity, [&](MeshComponent &mesh) {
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
                    if(scene.mAssets &&
                       scene.mAssets->TryFindModelByMeshId(mesh.meshId, model, submesh))
                    {
                        meshDto.source = model->relativePath;
                        meshDto.index  = static_cast<int64_t>(submesh);
                    }
                }
                document.mesh = std::move(meshDto);
                found         = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "material")
        {
            bool found = false;
            registry->TryGetComponents<MaterialComponent>(entity, [&](MaterialComponent &material) {
                document.material = MaterialToDto(primitives, scene.mAssets, material.materialId);
                found             = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "rigidBody")
        {
            bool found = false;
            registry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
                document.rigidBody = SceneRigidBodyDto {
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
                found = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "animator")
        {
            bool found = false;
            registry->TryGetComponents<AnimatorComponent>(entity, [&](AnimatorComponent &animator) {
                document.animator = SceneAnimatorDto {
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
                found = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "billboard")
        {
            bool found = false;
            registry->TryGetComponents<BillboardComponent>(entity, [&](BillboardComponent &bb) {
                document.billboard = SceneBillboardDto {
                    .size        = {bb.size.x, bb.size.y},
                    .color       = {bb.color.x, bb.color.y, bb.color.z, bb.color.w},
                    .uvRect      = {bb.uvRect.x, bb.uvRect.y, bb.uvRect.z, bb.uvRect.w},
                    .texture     = TexturePathOrNull(scene.mAssets, bb.textureId),
                    .align       = BillboardAlignToString(bb.align),
                    .blend       = BillboardBlendToString(bb.blend),
                    .layer       = BillboardLayerToString(bb.layer),
                    .depthTest   = bb.depthTest,
                    .sdf         = bb.sdf,
                    .clipMax     = bb.clipMax,
                    .localOffset = {bb.localOffset.x, bb.localOffset.y},
                };
                found = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "particles")
        {
            bool found = false;
            registry->TryGetComponents<ParticleEmitterComponent>(
                entity, [&](ParticleEmitterComponent &p) {
                    const auto &e = p.runtime;
                    document.particles = SceneParticleEmitterDto {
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
                        .texture        = TexturePathOrNull(scene.mAssets, p.textureId),
                        .maxParticles   = e.maxParticles,
                        .playing        = p.playing,
                    };
                    WriteParticleTuning(e, *document.particles);
                    found = true;
                });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "billboardText")
        {
            bool found = false;
            registry->TryGetComponents<BillboardTextComponent>(
                entity, [&](BillboardTextComponent &label) {
                    document.billboardText = SceneBillboardTextDto {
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
                    found = true;
                });
            if(!found)
            {
                return false;
            }
        }
        else
        {
            return false;
        }

        std::string minified;
        if(const auto error = WriteJson(document, minified); error)
        {
            return false;
        }
        outJson = PrettifyJson(minified);
        return true;
    }

} // namespace FRIGGA_NAMESPACE
