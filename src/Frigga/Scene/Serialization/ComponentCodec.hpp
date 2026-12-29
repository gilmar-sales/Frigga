#pragma once

// Per-component codec for the scene serializer. One specialization per component owns the
// DTO <-> component conversion, so the entity fill, the component clipboard (copy/paste) and
// the scene deserializer all share it. Adding a component means adding a specialization here
// and listing it in CodecComponents; the call sites fold over that list.
//
// Hooks a specialization may provide (all optional unless marked required):
//   Dto, kKey                       required. Dto type and the clipboard/JSON kind name.
//   kEntityMember                   required. Member of SceneEntityDto holding the DTO.
//   kClipboardMember                required. Member of ComponentClipboardDocument holding it.
//   Encode(const Component&)        required. Component -> DTO.
//   Decode(const Dto&, Component&)  required. Returns an empty view on success, otherwise the
//                                   invalid field, or kKey when the failure is not one field.
//                                   @p out is always a freshly value-initialised component.
//   DescribeError(dto, part, name)  Scene-load error text for a failed Decode (default:
//                                   "Invalid <kKey> on '<name>'").
//   kLegacyKind                     Extra clipboard kind accepted on paste only.
//   Store(target, component)        How a pasted component is written (default: upsert).
//   AfterPaste(registry, entity)    Runs after the paste flush (default: nothing).

#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/HealthBarComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/NavigationComponents.hpp"
#include "Frigga/ECS/Components/PhysicsJointComponent.hpp"
#include "Frigga/ECS/Components/PostProcessComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "SceneSerializationData.hpp"
#include "SceneSerializerInternal.hpp"

#include <Freyr/Freyr.hpp>

#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    template <typename Component>
    struct ComponentCodec;

    template <typename... Components>
    struct ComponentTypeList
    {
    };

    /// Context handed to Store: the live registry, the target entity, and whether the entity is
    /// the scene's main camera (a pasted camera then keeps the target's primary/locked flags).
    struct ComponentPasteTarget
    {
        fr::Registry &registry;
        fr::Entity    entity;
        bool          isMainCamera;
    };

    template <>
    struct ComponentCodec<TransformComponent>
    {
        using Dto = SceneTransformDto;

        static constexpr std::string_view kKey = "transform";
        static constexpr auto kEntityMember    = &SceneEntityDto::transform;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::transform;

        static Dto Encode(const TransformComponent &transform) { return ToDto(transform); }

        static std::string_view Decode(const Dto &dto, TransformComponent &out)
        {
            return FromDto(dto, out) ? std::string_view {} : kKey;
        }

        static std::string DescribeError(const Dto &, std::string_view, std::string_view entity)
        {
            return std::format("Invalid transform for entity '{}'", entity);
        }

        /// Paste refreshes the world matrix once the component is in the registry.
        static void AfterPaste(fr::Registry &registry, fr::Entity entity)
        {
            TransformUtil::RefreshWorld(registry, entity);
            TransformUtil::MarkDirty(registry, entity);
        }
    };

    template <>
    struct ComponentCodec<CameraComponent>
    {
        using Dto = SceneCameraDto;

        static constexpr std::string_view kKey = "camera";
        static constexpr auto kEntityMember    = &SceneEntityDto::camera;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::camera;

        static Dto Encode(const CameraComponent &camera)
        {
            return Dto {
                .fovDegrees = camera.fovDegrees,
                .nearPlane  = camera.nearPlane,
                .farPlane   = camera.farPlane,
                .primary    = camera.primary,
                .locked     = camera.locked,
            };
        }

        static std::string_view Decode(const Dto &dto, CameraComponent &out)
        {
            out = CameraComponent {
                .fovDegrees = dto.fovDegrees,
                .nearPlane  = dto.nearPlane,
                .farPlane   = dto.farPlane,
                .primary    = dto.primary,
                .locked     = dto.locked,
            };
            return {};
        }

        /// Paste never lets a camera steal primary/locked from the main camera or from a
        /// locked camera already on the entity. Otherwise the flags come from the clipboard,
        /// and a newly primary camera clears primary on every other camera.
        static void Store(const ComponentPasteTarget &target, CameraComponent camera)
        {
            auto &registry           = target.registry;
            const auto entity        = target.entity;
            const bool preserveFlags = target.isMainCamera || [&] {
                bool locked = false;
                registry.TryGetComponents<CameraComponent>(
                    entity, [&](CameraComponent &existing) { locked = existing.locked; });
                return locked;
            }();

            if(preserveFlags)
            {
                camera.primary = false;
                camera.locked  = false;
            }

            if(registry.HasComponent<CameraComponent>(entity))
            {
                registry.TryGetComponents<CameraComponent>(entity, [&](CameraComponent &existing) {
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
                registry.AddComponents(entity, camera);
            }

            if(!preserveFlags && camera.primary)
            {
                registry.CreateMutation()->Each(
                    [entity](fr::Entity candidate, CameraComponent &cam) {
                        cam.primary = (candidate == entity);
                    });
            }
        }
    };

    template <>
    struct ComponentCodec<LightComponent>
    {
        using Dto = SceneLightDto;

        static constexpr std::string_view kKey = "light";
        static constexpr auto kEntityMember    = &SceneEntityDto::light;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::light;

        static Dto Encode(const LightComponent &light)
        {
            return Dto {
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
        }

        /// Returns "type" or "color" for the field that failed.
        static std::string_view Decode(const Dto &dto, LightComponent &out)
        {
            fra::LightType type = fra::LightType::Point;
            if(!TryParseLightType(dto.type, type))
            {
                return "type";
            }
            fra::Vec3 color {1.0f, 1.0f, 1.0f};
            if(!dto.color.empty() && !ReadVec3(dto.color, color))
            {
                return "color";
            }
            out = LightComponent {
                .type              = type,
                .color             = color,
                .radius            = dto.radius,
                .intensity         = dto.intensity,
                .innerAngleDegrees = dto.innerAngleDegrees,
                .outerAngleDegrees = dto.outerAngleDegrees,
                .halfWidth         = dto.halfWidth.value_or(1.0f),
                .halfHeight        = dto.halfHeight.value_or(1.0f),
                .castShadows       = dto.castShadows.value_or(false),
            };
            return {};
        }

        static std::string DescribeError(const Dto &dto, std::string_view part,
                                         std::string_view entity)
        {
            if(part == "type")
            {
                return std::format("Unknown light type '{}' on entity '{}'", dto.type, entity);
            }
            return std::format("Invalid light color on entity '{}'", entity);
        }
    };

    template <>
    struct ComponentCodec<AudioSourceComponent>
    {
        using Dto = SceneAudioSourceDto;

        static constexpr std::string_view kKey = "audioSource";
        static constexpr auto kEntityMember    = &SceneEntityDto::audioSource;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::audioSource;

        static Dto Encode(const AudioSourceComponent &audio)
        {
            return Dto {
                .eventPath   = audio.eventPath,
                .volume      = audio.volume,
                .pitch       = audio.pitch,
                .playOnAwake = audio.playOnAwake,
                .loop        = audio.loop,
                .is3D        = audio.is3D,
                .minDistance = audio.minDistance,
                .maxDistance = audio.maxDistance,
            };
        }

        static std::string_view Decode(const Dto &dto, AudioSourceComponent &out)
        {
            out = AudioSourceComponent {
                .eventPath   = dto.eventPath,
                .volume      = dto.volume,
                .pitch       = dto.pitch,
                .playOnAwake = dto.playOnAwake,
                .loop        = dto.loop,
                .is3D        = dto.is3D,
                .minDistance = dto.minDistance,
                .maxDistance = dto.maxDistance,
            };
            return {};
        }
    };

    template <>
    struct ComponentCodec<AudioListenerComponent>
    {
        using Dto = SceneAudioListenerDto;

        static constexpr std::string_view kKey = "audioListener";
        static constexpr auto kEntityMember    = &SceneEntityDto::audioListener;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::audioListener;

        static Dto Encode(const AudioListenerComponent &listener)
        {
            return Dto {.active = listener.active};
        }

        static std::string_view Decode(const Dto &dto, AudioListenerComponent &out)
        {
            out = AudioListenerComponent {.active = dto.active};
            return {};
        }
    };

    template <>
    struct ComponentCodec<AudioZoneComponent>
    {
        using Dto = SceneAudioZoneDto;

        static constexpr std::string_view kKey = "audioZone";
        static constexpr auto kEntityMember    = &SceneEntityDto::audioZone;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::audioZone;

        static Dto Encode(const AudioZoneComponent &zone)
        {
            return Dto {
                .shape         = zone.shape == AudioZoneShape::Sphere ? "Sphere" : "Box",
                .halfExtents   = {zone.halfExtents.x, zone.halfExtents.y, zone.halfExtents.z},
                .radius        = zone.radius,
                .blendDistance = zone.blendDistance,
                .priority      = zone.priority,
                .snapshot      = zone.snapshot,
                .reverbBus     = zone.reverbBus,
                .sendDb        = zone.sendDb,
                .ambienceEvent = zone.ambienceEvent,
            };
        }

        static std::string_view Decode(const Dto &dto, AudioZoneComponent &out)
        {
            out = AudioZoneComponent {
                .radius        = dto.radius,
                .blendDistance = dto.blendDistance,
                .priority      = static_cast<int>(dto.priority),
                .snapshot      = dto.snapshot,
                .reverbBus     = dto.reverbBus,
                .sendDb        = dto.sendDb,
                .ambienceEvent = dto.ambienceEvent,
            };
            if(dto.shape == "Sphere")
            {
                out.shape = AudioZoneShape::Sphere;
            }
            else if(!dto.shape.empty() && dto.shape != "Box")
            {
                return "shape";
            }
            if(!dto.halfExtents.empty() && !ReadVec3(dto.halfExtents, out.halfExtents))
            {
                return "halfExtents";
            }
            return {};
        }

        static std::string DescribeError(const Dto &, std::string_view part,
                                         std::string_view entity)
        {
            return std::format("Invalid audioZone.{} on '{}'", part, entity);
        }
    };

    template <>
    struct ComponentCodec<NavMeshSurfaceComponent>
    {
        using Dto = SceneNavMeshSurfaceDto;

        static constexpr std::string_view kKey = "navMeshSurface";
        static constexpr auto kEntityMember    = &SceneEntityDto::navMeshSurface;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::navMeshSurface;

        static Dto Encode(const NavMeshSurfaceComponent &component) { return ToDto(component); }

        static std::string_view Decode(const Dto &dto, NavMeshSurfaceComponent &out)
        {
            return FromDto(dto, out) ? std::string_view {} : kKey;
        }
    };

    template <>
    struct ComponentCodec<NavAgentComponent>
    {
        using Dto = SceneNavAgentDto;

        static constexpr std::string_view kKey = "navAgent";
        static constexpr auto kEntityMember    = &SceneEntityDto::navAgent;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::navAgent;

        static Dto Encode(const NavAgentComponent &component) { return ToDto(component); }

        static std::string_view Decode(const Dto &dto, NavAgentComponent &out)
        {
            return FromDto(dto, out) ? std::string_view {} : kKey;
        }
    };

    template <>
    struct ComponentCodec<NavFollowComponent>
    {
        using Dto = SceneNavFollowDto;

        static constexpr std::string_view kKey = "navFollow";
        static constexpr auto kEntityMember    = &SceneEntityDto::navFollow;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::navFollow;

        static Dto Encode(const NavFollowComponent &component) { return ToDto(component); }

        static std::string_view Decode(const Dto &dto, NavFollowComponent &out)
        {
            return FromDto(dto, out) ? std::string_view {} : kKey;
        }
    };

    template <>
    struct ComponentCodec<NavPatrolComponent>
    {
        using Dto = SceneNavPatrolDto;

        static constexpr std::string_view kKey = "navPatrol";
        static constexpr auto kEntityMember    = &SceneEntityDto::navPatrol;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::navPatrol;

        static Dto Encode(const NavPatrolComponent &component) { return ToDto(component); }

        static std::string_view Decode(const Dto &dto, NavPatrolComponent &out)
        {
            return FromDto(dto, out) ? std::string_view {} : kKey;
        }
    };

    template <>
    struct ComponentCodec<PhysicsJointComponent>
    {
        using Dto = ScenePhysicsJointDto;

        static constexpr std::string_view kKey = "physicsJoint";
        static constexpr auto kEntityMember    = &SceneEntityDto::physicsJoint;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::physicsJoint;

        static Dto Encode(const PhysicsJointComponent &component) { return ToDto(component); }

        static std::string_view Decode(const Dto &dto, PhysicsJointComponent &out)
        {
            return FromDto(dto, out) ? std::string_view {} : kKey;
        }
    };

    template <>
    struct ComponentCodec<PostProcessComponent>
    {
        using Dto = ScenePostProcessDto;

        static constexpr std::string_view kKey        = "postProcess";
        static constexpr std::string_view kLegacyKind = "fullscreenEffect";
        static constexpr auto kEntityMember           = &SceneEntityDto::postProcess;
        static constexpr auto kClipboardMember        = &ComponentClipboardDocument::postProcess;

        static Dto Encode(const PostProcessComponent &fx) { return ToPostProcessDto(fx); }

        static std::string_view Decode(const Dto &dto, PostProcessComponent &out)
        {
            return ReadPostProcess(dto, out) ? std::string_view {} : kKey;
        }
    };

    template <>
    struct ComponentCodec<HealthBarComponent>
    {
        using Dto = SceneHealthBarDto;

        static constexpr std::string_view kKey = "healthBar";
        static constexpr auto kEntityMember    = &SceneEntityDto::healthBar;
        static constexpr auto kClipboardMember = &ComponentClipboardDocument::healthBar;

        static Dto Encode(const HealthBarComponent &bar)
        {
            return Dto {
                .fill       = bar.fill,
                .width      = bar.width,
                .height     = bar.height,
                .offset     = {bar.offset.x, bar.offset.y, bar.offset.z},
                .background = {bar.background.x, bar.background.y, bar.background.z,
                               bar.background.w},
                .foreground = {bar.foreground.x, bar.foreground.y, bar.foreground.z,
                               bar.foreground.w},
                .align      = BillboardAlignToString(bar.align),
            };
        }

        /// Writes @p dto into @p out (reset to defaults first; an empty vector or align name
        /// keeps the default). Returns an empty view on success, otherwise the name of the
        /// first invalid field.
        static std::string_view Decode(const Dto &dto, HealthBarComponent &out)
        {
            out        = HealthBarComponent {};
            out.fill   = dto.fill;
            out.width  = dto.width;
            out.height = dto.height;
            if(!dto.offset.empty() && !ReadVec3(dto.offset, out.offset))
            {
                return "offset";
            }
            if(!dto.background.empty() && !ReadVec4(dto.background, out.background))
            {
                return "background";
            }
            if(!dto.foreground.empty() && !ReadVec4(dto.foreground, out.foreground))
            {
                return "foreground";
            }
            if(!dto.align.empty() && !TryParseBillboardAlign(dto.align, out.align))
            {
                return "align";
            }
            return {};
        }

        static std::string DescribeError(const Dto &, std::string_view part,
                                         std::string_view entity)
        {
            return std::format("Invalid healthBar.{} on '{}'", part, entity);
        }
    };

    /// Every component with a codec. The entity fill, copy, paste and deserializer fold over it.
    using CodecComponents = ComponentTypeList<TransformComponent, CameraComponent, LightComponent,
                                              AudioSourceComponent, AudioListenerComponent,
                                              AudioZoneComponent,
                                              NavMeshSurfaceComponent, NavAgentComponent,
                                              NavFollowComponent, NavPatrolComponent,
                                              PhysicsJointComponent, PostProcessComponent,
                                              HealthBarComponent>;

    /// Encodes the first @p Component on @p entity into @p field. Returns false if the entity
    /// has no such component (@p field is left untouched).
    template <typename Component, typename Registry>
    bool EncodeComponentInto(
        Registry &registry, fr::Entity entity,
        std::optional<typename ComponentCodec<Component>::Dto> &field)
    {
        bool found = false;
        registry.template TryGetComponents<Component>(entity, [&](Component &component) {
            field = ComponentCodec<Component>::Encode(component);
            found = true;
        });
        return found;
    }

    /// Scene-load error text for a Decode failure on @p Codec.
    template <typename Codec>
    std::string DecodeErrorText(const typename Codec::Dto &dto, std::string_view part,
                                std::string_view entity)
    {
        if constexpr(requires { Codec::DescribeError(dto, part, entity); })
        {
            return Codec::DescribeError(dto, part, entity);
        }
        else
        {
            return std::format("Invalid {} on '{}'", Codec::kKey, entity);
        }
    }

    /// Entity fill: encodes every codec component present on @p entity into @p dto.
    template <typename... Components>
    void EncodeCodecComponents(ComponentTypeList<Components...>, fr::Registry &registry,
                               fr::Entity entity, SceneEntityDto &dto)
    {
        (EncodeComponentInto<Components>(registry, entity,
                                         dto.*ComponentCodec<Components>::kEntityMember),
         ...);
    }

    /// Component copy: if @p kind names a codec component, encodes it into the clipboard
    /// document. Returns nullopt when @p kind is not a codec kind, otherwise whether the entity
    /// had the component.
    template <typename Component>
    std::optional<bool> CopyCodecIfKind(std::string_view kind, fr::Registry &registry,
                                        fr::Entity entity, ComponentClipboardDocument &document)
    {
        using Codec = ComponentCodec<Component>;
        if(kind != Codec::kKey)
        {
            return std::nullopt;
        }
        return EncodeComponentInto<Component>(registry, entity,
                                              document.*Codec::kClipboardMember);
    }

    template <typename... Components>
    std::optional<bool> CopyCodecKind(ComponentTypeList<Components...>, std::string_view kind,
                                      fr::Registry &registry, fr::Entity entity,
                                      ComponentClipboardDocument &document)
    {
        std::optional<bool> handled;
        ((handled = CopyCodecIfKind<Components>(kind, registry, entity, document)).has_value() ||
         ...);
        return handled;
    }

    /// Component removal: if @p kind names a codec component, queues its removal. Returns nullopt
    /// when @p kind is not a codec kind, otherwise whether the entity had the component.
    template <typename Component>
    std::optional<bool> RemoveCodecIfKind(std::string_view kind, fr::Registry &registry,
                                          fr::Entity entity)
    {
        using Codec = ComponentCodec<Component>;
        if(kind != Codec::kKey)
        {
            return std::nullopt;
        }
        const bool had = registry.HasComponent<Component>(entity);
        if(had)
        {
            registry.RemoveComponent<Component>(entity);
        }
        return had;
    }

    template <typename... Components>
    std::optional<bool> RemoveCodecKind(ComponentTypeList<Components...>, std::string_view kind,
                                        fr::Registry &registry, fr::Entity entity)
    {
        std::optional<bool> handled;
        ((handled = RemoveCodecIfKind<Components>(kind, registry, entity)).has_value() || ...);
        return handled;
    }

    /// Component paste: writes one decoded component. Returns false when the DTO is invalid.
    template <typename Component, typename Flush>
    bool PasteCodecComponent(const ComponentPasteTarget &target,
                             const typename ComponentCodec<Component>::Dto &dto,
                             const Flush &flush)
    {
        using Codec = ComponentCodec<Component>;
        Component parsed {};
        if(!Codec::Decode(dto, parsed).empty())
        {
            return false;
        }
        if constexpr(requires { Codec::Store(target, parsed); })
        {
            Codec::Store(target, std::move(parsed));
        }
        else
        {
            UpsertComponent(target.registry, target.entity, std::move(parsed));
        }
        flush();
        if constexpr(requires { Codec::AfterPaste(target.registry, target.entity); })
        {
            Codec::AfterPaste(target.registry, target.entity);
        }
        return true;
    }

    template <typename Component>
    bool ClipboardKindMatches(std::string_view kind)
    {
        using Codec = ComponentCodec<Component>;
        if(kind == Codec::kKey)
        {
            return true;
        }
        if constexpr(requires { Codec::kLegacyKind; })
        {
            return kind == Codec::kLegacyKind;
        }
        else
        {
            return false;
        }
    }

    /// Returns nullopt when @p kind is not this codec's kind. A matching kind with no DTO
    /// in the document is rejected.
    template <typename Component, typename Flush>
    std::optional<bool> PasteCodecIfKind(std::string_view kind,
                                         const ComponentClipboardDocument &document,
                                         const ComponentPasteTarget &target, const Flush &flush)
    {
        using Codec = ComponentCodec<Component>;
        if(!ClipboardKindMatches<Component>(kind))
        {
            return std::nullopt;
        }
        const auto &dto = document.*Codec::kClipboardMember;
        if(!dto)
        {
            return false;
        }
        return PasteCodecComponent<Component>(target, *dto, flush);
    }

    template <typename... Components, typename Flush>
    std::optional<bool> PasteCodecKind(ComponentTypeList<Components...>, std::string_view kind,
                                       const ComponentClipboardDocument &document,
                                       const ComponentPasteTarget &target, const Flush &flush)
    {
        std::optional<bool> handled;
        ((handled = PasteCodecIfKind<Components>(kind, document, target, flush)).has_value() ||
         ...);
        return handled;
    }

} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
