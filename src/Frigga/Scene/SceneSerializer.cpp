#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>
#include <Frigga/Serialization/JsonPretty.hpp>

#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/BillboardComponent.hpp"
#include "Frigga/ECS/Components/BillboardTextComponent.hpp"
#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/PostProcessComponent.hpp"
#include "Frigga/ECS/Components/HealthBarComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/ParticleEmitterComponent.hpp"
#include "Frigga/ECS/Components/PrefabComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"
#include "Frigga/ECS/UserComponentRegistry.hpp"
#include "Frigga/Module/GameplayTypeIds.hpp"
#include "Frigga/Animation/AnimGraphDefinition.hpp"

#define SIMDJSON_STATIC_REFLECTION 1
#include <simdjson.h>

#include <algorithm>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr int64_t kSceneVersion = fg::FormatVersion::Scene;

        struct SceneTransformDto
        {
            // Keep empty: simdjson static reflection appends into existing std::vector
            // values (seeded defaults + JSON => size 6/8 and breaks strict readers).
            std::vector<float> position;
            std::vector<float> scale;
            std::vector<float> rotation; // wxyz
        };

        struct SceneMeshDto
        {
            std::optional<std::string> primitive;
            std::optional<std::string> source;
            std::optional<int64_t>     index;
            std::optional<bool>        castShadows;
        };

        struct SceneMaterialDto
        {
            [[= simdjson::rename<"default">]] bool isDefault = true;
            std::optional<std::string>             albedo;
            std::optional<std::string>             normal;
            std::optional<std::string>             roughness;
            std::optional<std::string>             emissive;
            std::optional<std::string>             metalness;
            std::optional<std::string>             occlusion;
            std::optional<std::vector<float>>      albedoFactor;
            std::optional<float>                   roughnessFactor;
            std::optional<float>                   metalnessFactor;
            std::optional<std::vector<float>>      emissiveFactor;
            std::optional<float>                   aoFactor;
            std::optional<float>                   alphaCutoff;
            std::optional<std::string>             alphaMode;
            std::optional<float>                   clearcoat;
            std::optional<float>                   clearcoatRoughness;
            std::optional<float>                   transmission;
            std::optional<float>                   ior;
            std::optional<bool>                    unlit;
            std::optional<bool>                    doubleSided;
            std::optional<bool>                    receiveShadows;
            std::optional<bool>                    packedMetallicRoughness;
            std::optional<std::uint32_t>           techniqueId;
        };

        struct SceneCameraDto
        {
            float fovDegrees = 60.0f;
            float nearPlane  = 0.1f;
            float farPlane   = 1000.0f;
            bool  primary    = false;
            bool  locked     = false;
        };

        struct SceneLightDto
        {
            std::string        type {"Point"};
            std::vector<float> color;
            float              radius            = 40.0f;
            float              intensity         = 30.0f;
            float              innerAngleDegrees = 25.0f;
            float              outerAngleDegrees = 35.0f;
            // Optional for forward-compat with fixtures that predate these fields.
            std::optional<float> halfWidth;
            std::optional<float> halfHeight;
            std::optional<bool>  castShadows;
        };

        struct SceneRigidBodyDto
        {
            std::string        motion {"Dynamic"};
            std::string        shape {"Box"};
            std::vector<float> halfExtents;
            float              radius           = 0.5f;
            float              height            = 1.0f;
            float              mass              = 1.0f;
            float              friction          = 0.5f;
            float              restitution       = 0.0f;
            int64_t            collisionLayer    = 1;
            int64_t            collideWithLayers = 0xffff;
            std::optional<bool> isSensor;
            /// Injected by MigrateRigidBodyCenterOffset for pre-v6 scenes.
            std::vector<float> centerOffset;
        };

        /// simdjson static reflection rejects missing required vector fields and
        /// optional<vector> next to sibling ints is unreliable here — patch JSON.
        [[nodiscard]] std::string MigrateRigidBodyCenterOffset(std::string json)
        {
            constexpr std::string_view kRigidBody = "\"rigidBody\"";
            constexpr std::string_view kCenterOffset = "\"centerOffset\"";
            constexpr std::string_view kInject = ",\"centerOffset\":[0.0,0.0,0.0]";

            std::size_t searchFrom = 0;
            while(searchFrom < json.size())
            {
                const auto rb = json.find(kRigidBody, searchFrom);
                if(rb == std::string::npos)
                {
                    break;
                }
                const auto brace = json.find('{', rb);
                if(brace == std::string::npos)
                {
                    break;
                }

                int         depth = 0;
                std::size_t end   = brace;
                for(; end < json.size(); ++end)
                {
                    if(json[end] == '{')
                    {
                        ++depth;
                    }
                    else if(json[end] == '}')
                    {
                        --depth;
                        if(depth == 0)
                        {
                            break;
                        }
                    }
                }
                if(end >= json.size())
                {
                    break;
                }

                const auto object = std::string_view(json).substr(brace, end - brace + 1);
                if(object.find(kCenterOffset) == std::string_view::npos)
                {
                    json.insert(end, kInject);
                    searchFrom = end + kInject.size() + 1;
                }
                else
                {
                    searchFrom = end + 1;
                }
            }
            return json;
        }

        /// Pre-v7 billboardText used `fontSource` (Resources path). Rename the key to
        /// `fontId` so the DTO only carries the stable id field; ResolveBillboardFontId
        /// still accepts a path value and maps it to FontAsset.assetId.
        [[nodiscard]] std::string MigrateBillboardTextFontSource(std::string json)
        {
            constexpr std::string_view kFrom = "\"fontSource\":";
            constexpr std::string_view kTo   = "\"fontId\":";
            std::size_t pos = 0;
            while((pos = json.find(kFrom, pos)) != std::string::npos)
            {
                json.replace(pos, kFrom.size(), kTo);
                pos += kTo.size();
            }
            return json;
        }

        /// Pre-v8 entities stored the Frigga HierarchyComponent link as `parent`; v8 mirrors
        /// Freyr's fr::ChildOf. Only SceneEntityDto ever had a `parent` key.
        [[nodiscard]] std::string MigrateParentToChildOf(std::string json)
        {
            constexpr std::string_view kFrom = "\"parent\":";
            constexpr std::string_view kTo   = "\"childOf\":";
            std::size_t pos = 0;
            while((pos = json.find(kFrom, pos)) != std::string::npos)
            {
                json.replace(pos, kFrom.size(), kTo);
                pos += kTo.size();
            }
            return json;
        }

        [[nodiscard]] std::string MigrateSceneJson(std::string json)
        {
            return MigrateParentToChildOf(
                MigrateBillboardTextFontSource(MigrateRigidBodyCenterOffset(std::move(json))));
        }

        struct SceneBillboardDto
        {
            std::vector<float> size;
            std::vector<float> color;
            std::vector<float> uvRect;
            std::optional<std::string> texture;
            std::string        align {"Screen"};
            std::string        blend {"Alpha"};
            std::string        layer {"Vfx"};
            bool               depthTest = true;
            bool               sdf       = false;
            float              clipMax   = 1.0f;
            std::vector<float> localOffset;
        };

        struct SceneParticleEmitterDto
        {
            std::vector<float> velocity;
            std::vector<float> velocityJitter;
            float              spawnRate = 24.0f;
            float              lifetime  = 0.7f;
            float              size0     = 0.12f;
            float              size1     = 0.02f;
            std::vector<float> color0;
            std::vector<float> color1;
            std::string        blend {"Additive"};
            std::optional<std::string> texture;
            int64_t            maxParticles = 256;
            bool               playing      = true;
        };

        struct SceneHealthBarDto
        {
            float              fill   = 1.0f;
            float              width  = 0.85f;
            float              height = 0.08f;
            std::vector<float> offset;
            std::vector<float> background;
            std::vector<float> foreground;
            std::string        align {"Cylindrical"};
        };

        struct SceneBillboardTextDto
        {
            std::string                text;
            /// Stable FontAsset.assetId. Resolved to the catalog font on load.
            std::optional<std::string> fontId;
            float                      heightMeters = 0.16f;
            std::vector<float>         color;
            float                      borderWidth = 0.0f;
            std::vector<float>         borderColor;
            std::vector<float>         offset;
            std::string                align {"Cylindrical"};
            std::string                layer {"Ui"};
        };

        struct ScenePostProcessDto
        {
            std::optional<std::uint32_t> kind;
            std::string                  name {"Cell"};
            std::string                  fragment {"Cell/cell.frag.spv"};
            bool                         enabled = true;
            std::vector<std::uint32_t>   materialMaskIds;
            float                        bands           = 4.0f;
            float                        edgeDepthScale  = 80.0f;
            float                        edgeNormalScale = 2.0f;
            float                        strength        = 1.0f;
            std::vector<float>           edgeColor;
            float                        shadowLift = 0.22f;
            float                        edgeWidth  = 1.0f;
            std::optional<float>         contrast;
            std::optional<float>         saturation;
            std::optional<float>         exposure;
            std::optional<float>         vignette;
            std::optional<float>         glowIntensity;
            std::optional<float>         glowRadius;
            std::optional<float>         muGlowLevel;
        };

        struct SceneAnimatorDto
        {
            std::string                modelSource;
            std::optional<std::string> clipName;
            std::optional<float>       timeSec;
            std::optional<float>       speed;
            std::optional<bool>        playing;
            std::optional<bool>        loop;
            std::optional<bool>        useGpu;
            std::optional<bool>        previewInEdit;
            std::optional<bool>        useAnimGraph;
            std::optional<std::string> footstepEventPath;
            std::optional<bool>        routeClipEvents;
            std::optional<AnimGraphDefinition> animGraph;
        };

        struct SceneAudioSourceDto
        {
            std::string eventPath;
            float       volume       = 1.0f;
            float       pitch        = 1.0f;
            bool        playOnAwake  = false;
            bool        loop         = false;
            bool        is3D         = true;
            float       minDistance  = 1.0f;
            float       maxDistance  = 50.0f;
        };

        struct SceneAudioListenerDto
        {
            bool active = true;
        };

        struct ScenePropertyDto
        {
            std::string                name;
            std::string                kind {"Float"};
            std::optional<bool>        boolValue;
            std::optional<int64_t>     intValue;
            std::optional<float>       floatValue;
            std::optional<std::string> stringValue;
            std::optional<std::vector<float>> vec;
        };

        struct SceneUserComponentDto
        {
            std::string                  typeId;
            std::vector<ScenePropertyDto> properties;
        };

        struct SceneEntityDto
        {
            std::string                        name;
            std::optional<SceneTransformDto>   transform;
            std::optional<SceneMeshDto>        mesh;
            std::optional<SceneMaterialDto>    material;
            std::optional<SceneCameraDto>      camera;
            std::optional<SceneLightDto>       light;
            std::optional<SceneRigidBodyDto>   rigidBody;
            std::optional<SceneAnimatorDto>    animator;
            std::optional<SceneAudioSourceDto> audioSource;
            std::optional<SceneAudioListenerDto> audioListener;
            std::optional<SceneBillboardDto>   billboard;
            std::optional<SceneParticleEmitterDto> particles;
            std::optional<SceneHealthBarDto>   healthBar;
            std::optional<SceneBillboardTextDto> billboardText;
            std::optional<ScenePostProcessDto> postProcess;
            std::optional<std::vector<SceneUserComponentDto>> userComponents;
            std::optional<std::string>             prefabSource;
            /// Index of the fr::ChildOf parent in `entities` (v8+; was `parent`).
            std::optional<int64_t>                 childOf;
        };

        struct SceneEditorCameraDto
        {
            SceneTransformDto transform {};
            float             fovDegrees = 50.0f;
            float             nearPlane  = 0.1f;
            float             farPlane   = 1000.0f;
        };

        struct SceneDocument
        {
            int64_t                     version = kSceneVersion;
            SceneEditorCameraDto        editorCamera {};
            std::vector<SceneEntityDto> entities {};
        };

        struct PrefabDocument
        {
            int64_t                     version = kSceneVersion;
            std::vector<SceneEntityDto> entities {};
        };

        bool ReadVec3(const std::vector<float> &values, glm::vec3 &out)
        {
            if(values.size() == 3)
            {
                out = {values[0], values[1], values[2]};
                return true;
            }
            // simdjson may append into pre-seeded vectors (legacy snapshots / defaults).
            if(values.size() >= 6 && values.size() % 3 == 0)
            {
                const auto base = values.size() - 3;
                out = {values[base], values[base + 1], values[base + 2]};
                return true;
            }
            return false;
        }

        bool ReadQuat(const std::vector<float> &values, glm::quat &out)
        {
            if(values.size() == 4)
            {
                out = glm::quat(values[0], values[1], values[2], values[3]); // wxyz
                return true;
            }
            if(values.size() >= 8 && values.size() % 4 == 0)
            {
                const auto base = values.size() - 4;
                out = glm::quat(values[base], values[base + 1], values[base + 2],
                                values[base + 3]);
                return true;
            }
            return false;
        }

        bool ReadVec4(const std::vector<float> &values, glm::vec4 &out)
        {
            if(values.size() == 4)
            {
                out = {values[0], values[1], values[2], values[3]};
                return true;
            }
            if(values.size() >= 8 && values.size() % 4 == 0)
            {
                const auto base = values.size() - 4;
                out = {values[base], values[base + 1], values[base + 2], values[base + 3]};
                return true;
            }
            return false;
        }

        bool ReadVec2(const std::vector<float> &values, glm::vec2 &out)
        {
            if(values.size() == 2)
            {
                out = {values[0], values[1]};
                return true;
            }
            if(values.size() >= 4 && values.size() % 2 == 0)
            {
                const auto base = values.size() - 2;
                out = {values[base], values[base + 1]};
                return true;
            }
            return false;
        }

        const char *PropertyKindToString(PropertyKind kind)
        {
            switch(kind)
            {
            case PropertyKind::Bool:
                return "Bool";
            case PropertyKind::Int64:
                return "Int64";
            case PropertyKind::Float:
                return "Float";
            case PropertyKind::String:
                return "String";
            case PropertyKind::Vec2:
                return "Vec2";
            case PropertyKind::Vec3:
                return "Vec3";
            case PropertyKind::Vec4:
                return "Vec4";
            case PropertyKind::Entity:
                return "Entity";
            }
            return "Float";
        }

        bool TryParsePropertyKind(std::string_view name, PropertyKind &out)
        {
            if(name == "Bool")
            {
                out = PropertyKind::Bool;
                return true;
            }
            if(name == "Int64")
            {
                out = PropertyKind::Int64;
                return true;
            }
            if(name == "Float")
            {
                out = PropertyKind::Float;
                return true;
            }
            if(name == "String")
            {
                out = PropertyKind::String;
                return true;
            }
            if(name == "Vec2")
            {
                out = PropertyKind::Vec2;
                return true;
            }
            if(name == "Vec3")
            {
                out = PropertyKind::Vec3;
                return true;
            }
            if(name == "Vec4")
            {
                out = PropertyKind::Vec4;
                return true;
            }
            if(name == "Entity")
            {
                out = PropertyKind::Entity;
                return true;
            }
            return false;
        }

        ScenePropertyDto PropertyToDto(const NamedProperty &property)
        {
            ScenePropertyDto dto {.name = property.name,
                                  .kind = PropertyKindToString(property.value.kind)};
            switch(property.value.kind)
            {
            case PropertyKind::Bool:
                dto.boolValue = property.value.boolValue;
                break;
            case PropertyKind::Int64:
            case PropertyKind::Entity:
                dto.intValue = property.value.intValue;
                break;
            case PropertyKind::Float:
                dto.floatValue = property.value.floatValue;
                break;
            case PropertyKind::String:
                dto.stringValue = property.value.stringValue;
                break;
            case PropertyKind::Vec2:
                dto.vec = std::vector<float> {property.value.vec2Value.x,
                                              property.value.vec2Value.y};
                break;
            case PropertyKind::Vec3:
                dto.vec = std::vector<float> {property.value.vec3Value.x,
                                              property.value.vec3Value.y,
                                              property.value.vec3Value.z};
                break;
            case PropertyKind::Vec4:
                dto.vec = std::vector<float> {property.value.vec4Value.x,
                                              property.value.vec4Value.y,
                                              property.value.vec4Value.z,
                                              property.value.vec4Value.w};
                break;
            }
            return dto;
        }

        bool PropertyFromDto(const ScenePropertyDto &dto, NamedProperty &out)
        {
            PropertyKind kind = PropertyKind::Float;
            if(!TryParsePropertyKind(dto.kind, kind))
            {
                return false;
            }

            NamedProperty property {.name = dto.name};
            property.value.kind = kind;
            switch(kind)
            {
            case PropertyKind::Bool:
                property.value.boolValue = dto.boolValue.value_or(false);
                break;
            case PropertyKind::Int64:
                property.value.intValue = dto.intValue.value_or(0);
                break;
            case PropertyKind::Entity:
                property.value.intValue = dto.intValue.value_or(-1);
                break;
            case PropertyKind::Float:
                property.value.floatValue = dto.floatValue.value_or(0.0f);
                break;
            case PropertyKind::String:
                property.value.stringValue = dto.stringValue.value_or(std::string {});
                break;
            case PropertyKind::Vec2:
            {
                glm::vec2 vec {0.0f};
                if(dto.vec && !dto.vec->empty() && !ReadVec2(*dto.vec, vec))
                {
                    return false;
                }
                property.value.vec2Value = vec;
                break;
            }
            case PropertyKind::Vec3:
            {
                glm::vec3 vec {0.0f};
                if(dto.vec && !dto.vec->empty() && !ReadVec3(*dto.vec, vec))
                {
                    return false;
                }
                property.value.vec3Value = vec;
                break;
            }
            case PropertyKind::Vec4:
            {
                glm::vec4 vec {0.0f};
                if(dto.vec && !dto.vec->empty() && !ReadVec4(*dto.vec, vec))
                {
                    return false;
                }
                property.value.vec4Value = vec;
                break;
            }
            }
            out = std::move(property);
            return true;
        }

        SceneTransformDto ToDto(const TransformComponent &transform)
        {
            return SceneTransformDto {
                .position = {transform.position.x, transform.position.y, transform.position.z},
                .scale    = {transform.scale.x, transform.scale.y, transform.scale.z},
                .rotation = {transform.rotation.w, transform.rotation.x, transform.rotation.y,
                             transform.rotation.z},
            };
        }

        bool FromDto(const SceneTransformDto &dto, TransformComponent &out)
        {
            TransformComponent transform {};
            if(dto.position.empty())
            {
                transform.position = {};
            }
            else if(!ReadVec3(dto.position, transform.position))
            {
                return false;
            }

            if(dto.scale.empty())
            {
                transform.scale = {1.0f, 1.0f, 1.0f};
            }
            else if(!ReadVec3(dto.scale, transform.scale))
            {
                return false;
            }

            if(dto.rotation.empty())
            {
                transform.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            }
            else if(!ReadQuat(dto.rotation, transform.rotation))
            {
                return false;
            }

            out = transform;
            return true;
        }

        const char *LightTypeToString(fra::LightType type)
        {
            switch(type)
            {
            case fra::LightType::Point:
                return "Point";
            case fra::LightType::Directional:
                return "Directional";
            case fra::LightType::Spot:
                return "Spot";
            case fra::LightType::Area:
                return "Area";
            }
            return "Point";
        }

        bool TryParseLightType(std::string_view name, fra::LightType &outType)
        {
            if(name == "Point")
            {
                outType = fra::LightType::Point;
                return true;
            }
            if(name == "Directional")
            {
                outType = fra::LightType::Directional;
                return true;
            }
            if(name == "Spot")
            {
                outType = fra::LightType::Spot;
                return true;
            }
            if(name == "Area")
            {
                outType = fra::LightType::Area;
                return true;
            }
            return false;
        }

        const char *MotionToString(BodyMotionType motion)
        {
            switch(motion)
            {
            case BodyMotionType::Static:
                return "Static";
            case BodyMotionType::Kinematic:
                return "Kinematic";
            case BodyMotionType::Dynamic:
                return "Dynamic";
            }
            return "Dynamic";
        }

        bool TryParseMotion(std::string_view name, BodyMotionType &out)
        {
            if(name == "Static")
            {
                out = BodyMotionType::Static;
                return true;
            }
            if(name == "Kinematic")
            {
                out = BodyMotionType::Kinematic;
                return true;
            }
            if(name == "Dynamic")
            {
                out = BodyMotionType::Dynamic;
                return true;
            }
            return false;
        }

        const char *BillboardAlignToString(fra::BillboardAlign align)
        {
            return align == fra::BillboardAlign::Cylindrical ? "Cylindrical" : "Screen";
        }

        bool TryParseBillboardAlign(std::string_view name, fra::BillboardAlign &out)
        {
            if(name == "Cylindrical")
            {
                out = fra::BillboardAlign::Cylindrical;
                return true;
            }
            if(name == "Screen" || name.empty())
            {
                out = fra::BillboardAlign::Screen;
                return true;
            }
            return false;
        }

        const char *BillboardBlendToString(fra::BillboardBlend blend)
        {
            return blend == fra::BillboardBlend::Additive ? "Additive" : "Alpha";
        }

        bool TryParseBillboardBlend(std::string_view name, fra::BillboardBlend &out)
        {
            if(name == "Additive")
            {
                out = fra::BillboardBlend::Additive;
                return true;
            }
            if(name == "Alpha" || name.empty())
            {
                out = fra::BillboardBlend::Alpha;
                return true;
            }
            return false;
        }

        const char *BillboardLayerToString(fra::BillboardLayer layer)
        {
            return layer == fra::BillboardLayer::Ui ? "Ui" : "Vfx";
        }

        bool TryParseBillboardLayer(std::string_view name, fra::BillboardLayer &out)
        {
            if(name == "Ui")
            {
                out = fra::BillboardLayer::Ui;
                return true;
            }
            if(name == "Vfx" || name.empty())
            {
                out = fra::BillboardLayer::Vfx;
                return true;
            }
            return false;
        }

        const char *ShapeToString(ColliderShape shape)
        {
            switch(shape)
            {
            case ColliderShape::Box:
                return "Box";
            case ColliderShape::Sphere:
                return "Sphere";
            case ColliderShape::Capsule:
                return "Capsule";
            case ColliderShape::Mesh:
                return "Mesh";
            }
            return "Box";
        }

        bool TryParseShape(std::string_view name, ColliderShape &out)
        {
            if(name == "Box")
            {
                out = ColliderShape::Box;
                return true;
            }
            if(name == "Sphere")
            {
                out = ColliderShape::Sphere;
                return true;
            }
            if(name == "Capsule")
            {
                out = ColliderShape::Capsule;
                return true;
            }
            if(name == "Mesh")
            {
                out = ColliderShape::Mesh;
                return true;
            }
            return false;
        }

        std::optional<std::string> TexturePathOrNull(const skr::Arc<AssetRegistry> &assets,
                                                     std::optional<std::uint32_t> textureId)
        {
            if(!textureId || !assets)
            {
                return std::nullopt;
            }
            std::string path;
            if(!assets->TryGetTexturePath(*textureId, path))
            {
                return std::nullopt;
            }
            return path;
        }

        /// JSON stores only fontId. Value may be a GUID or (after migration) a legacy path.
        /// Returns the stable FontAsset.assetId to keep on the component.
        /// @p fallbackFont is DefaultBillboardFontId() cached once per
        /// Serialize/Deserialize call (it walks the font catalog).
        std::string ResolveBillboardFontId(const skr::Arc<AssetRegistry> &assets,
                                           const SceneBillboardTextDto &textDto,
                                           const std::string &fallbackFont)
        {
            if(!textDto.fontId || textDto.fontId->empty())
            {
                return assets ? fallbackFont : std::string {};
            }

            const auto &raw = *textDto.fontId;
            if(assets)
            {
                if(assets->FindFontById(raw))
                {
                    return raw;
                }

                // Migrated pre-v7 path still sitting in the fontId field.
                std::string id;
                if(assets->TryGetFontId(raw, id))
                {
                    return id;
                }
                if(assets->LoadFont(raw) && assets->TryGetFontId(raw, id))
                {
                    return id;
                }

                return assets ? fallbackFont : raw;
            }
            return raw;
        }

        SceneMaterialDto MaterialToDto(const skr::Arc<PrimitiveMeshFactory> &primitives,
                                       const skr::Arc<AssetRegistry> &assets,
                                       std::uint32_t materialId)
        {
            if(materialId == primitives->GetDefaultMaterial())
            {
                return SceneMaterialDto {.isDefault = true};
            }

            const auto info = primitives->GetMaterialCreateInfo(materialId);
            SceneMaterialDto dto {.isDefault = false};
            dto.albedo    = TexturePathOrNull(assets, FromTextureSlot(info.albedo));
            dto.normal    = TexturePathOrNull(assets, FromTextureSlot(info.normal));
            dto.roughness = TexturePathOrNull(assets, FromTextureSlot(info.roughness));
            dto.emissive  = TexturePathOrNull(assets, FromTextureSlot(info.emissive));
            dto.metalness = TexturePathOrNull(assets, FromTextureSlot(info.metalness));
            dto.occlusion = TexturePathOrNull(assets, FromTextureSlot(info.occlusion));
            dto.albedoFactor = std::vector<float> {info.albedoFactor.x, info.albedoFactor.y,
                                                   info.albedoFactor.z, info.albedoFactor.w};
            dto.roughnessFactor = info.roughnessFactor;
            dto.metalnessFactor = info.metalnessFactor;
            dto.emissiveFactor =
                std::vector<float> {info.emissiveFactor.x, info.emissiveFactor.y,
                                    info.emissiveFactor.z};
            dto.aoFactor     = info.aoFactor;
            dto.alphaCutoff  = info.alphaCutoff;
            dto.clearcoat    = info.clearcoat;
            dto.clearcoatRoughness = info.clearcoatRoughness;
            dto.transmission       = info.transmission;
            dto.ior                = info.ior;
            dto.unlit          = fra::HasFlag(info.flags, fra::MaterialFlags::Unlit);
            dto.doubleSided    = fra::HasFlag(info.flags, fra::MaterialFlags::DoubleSided);
            dto.receiveShadows = fra::HasFlag(info.flags, fra::MaterialFlags::ReceiveShadow);
            dto.packedMetallicRoughness = fra::HasFlag(info.flags, fra::MaterialFlags::PackedMR);
            dto.techniqueId             = info.techniqueId;
            switch(info.alphaMode)
            {
            case fra::AlphaMode::Mask:
                dto.alphaMode = "mask";
                break;
            case fra::AlphaMode::Blend:
                dto.alphaMode = "blend";
                break;
            case fra::AlphaMode::Opaque:
            default:
                dto.alphaMode = "opaque";
                break;
            }
            return dto;
        }

        bool MaterialFromDto(const skr::Arc<PrimitiveMeshFactory> &primitives,
                             const skr::Arc<AssetRegistry> &assets,
                             const skr::Arc<skr::Logger<Scene>> &logger,
                             const SceneMaterialDto &dto, MaterialComponent &outMaterial)
        {
            if(dto.isDefault)
            {
                outMaterial.materialId = primitives->GetDefaultMaterial();
                return true;
            }

            fra::MaterialCreateInfo info {};
            auto loadSlot = [&](const std::optional<std::string> &path,
                                std::optional<fra::TextureHandle> &slot) {
                if(!path || path->empty())
                {
                    return true;
                }
                std::uint32_t textureId = 0;
                if(!assets || !assets->TryGetTextureId(*path, textureId))
                {
                    logger->LogError("Failed to load material texture '{}'", *path);
                    return false;
                }
                slot = AsTextureHandle(textureId);
                return true;
            };

            if(!loadSlot(dto.albedo, info.albedo) || !loadSlot(dto.normal, info.normal) ||
               !loadSlot(dto.roughness, info.roughness) || !loadSlot(dto.emissive, info.emissive) ||
               !loadSlot(dto.metalness, info.metalness) || !loadSlot(dto.occlusion, info.occlusion))
            {
                return false;
            }

            if(dto.albedoFactor)
            {
                const auto &v = *dto.albedoFactor;
                if(v.size() == 3)
                {
                    info.albedoFactor = {v[0], v[1], v[2], 1.0f};
                }
                else if(v.size() >= 4)
                {
                    info.albedoFactor = {v[0], v[1], v[2], v[3]};
                }
            }
            if(dto.emissiveFactor)
            {
                const auto &v = *dto.emissiveFactor;
                if(v.size() >= 3)
                {
                    info.emissiveFactor = {v[0], v[1], v[2]};
                }
            }
            if(dto.roughnessFactor)
            {
                info.roughnessFactor = *dto.roughnessFactor;
            }
            if(dto.metalnessFactor)
            {
                info.metalnessFactor = *dto.metalnessFactor;
            }
            if(dto.aoFactor)
            {
                info.aoFactor = *dto.aoFactor;
            }
            if(dto.alphaCutoff)
            {
                info.alphaCutoff = *dto.alphaCutoff;
            }
            if(dto.alphaMode)
            {
                if(*dto.alphaMode == "mask")
                {
                    info.alphaMode = fra::AlphaMode::Mask;
                }
                else if(*dto.alphaMode == "blend")
                {
                    info.alphaMode = fra::AlphaMode::Blend;
                }
                else
                {
                    info.alphaMode = fra::AlphaMode::Opaque;
                }
            }
            if(dto.clearcoat)
            {
                info.clearcoat = *dto.clearcoat;
            }
            if(dto.clearcoatRoughness)
            {
                info.clearcoatRoughness = *dto.clearcoatRoughness;
            }
            if(dto.transmission)
            {
                info.transmission = *dto.transmission;
            }
            if(dto.ior)
            {
                info.ior = *dto.ior;
            }
            if(dto.unlit)
            {
                fra::SetFlag(info.flags, fra::MaterialFlags::Unlit, *dto.unlit);
            }
            if(dto.doubleSided)
            {
                fra::SetFlag(info.flags, fra::MaterialFlags::DoubleSided, *dto.doubleSided);
            }
            if(dto.receiveShadows)
            {
                fra::SetFlag(info.flags, fra::MaterialFlags::ReceiveShadow, *dto.receiveShadows);
            }
            if(dto.packedMetallicRoughness)
            {
                fra::SetFlag(info.flags, fra::MaterialFlags::PackedMR, *dto.packedMetallicRoughness);
            }
            if(dto.techniqueId)
            {
                info.techniqueId = *dto.techniqueId;
            }

            if(assets)
            {
                outMaterial.materialId = assets->GetOrCreateSharedMaterial(info);
            }
            else
            {
                outMaterial.materialId = primitives->CreateMaterial(info);
            }
            return true;
        }

        SceneEntityDto FillEntityDto(fr::Registry &registry,
                                     const skr::Arc<PrimitiveMeshFactory> &primitives,
                                     const skr::Arc<AssetRegistry> &assets,
                                     const skr::Arc<skr::Logger<Scene>> &logger,
                                     const skr::Arc<UserComponentRegistry> &userComponents,
                                     fr::Entity entity, std::string_view name)
        {
            SceneEntityDto dto {.name = std::string(name)};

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
                    dto.postProcess = ScenePostProcessDto {
                        .kind              = static_cast<std::uint32_t>(fx.kind),
                        .name              = fx.name,
                        .fragment          = fx.fragment,
                        .enabled           = fx.enabled,
                        .materialMaskIds   = fx.materialMaskIds,
                        .bands             = fx.bands,
                        .edgeDepthScale    = fx.edgeDepthScale,
                        .edgeNormalScale   = fx.edgeNormalScale,
                        .strength          = fx.strength,
                        .edgeColor         = {fx.edgeColor.x, fx.edgeColor.y, fx.edgeColor.z,
                                              fx.edgeColor.w},
                        .shadowLift        = fx.shadowLift,
                        .edgeWidth         = fx.edgeWidth,
                        .contrast          = fx.contrast,
                        .saturation        = fx.saturation,
                        .exposure          = fx.exposure,
                        .vignette          = fx.vignette,
                        .glowIntensity     = fx.glowIntensity,
                        .glowRadius        = fx.glowRadius,
                        .muGlowLevel       = fx.muGlowLevel,
                    };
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

        void AssignChildOfIndices(fr::Registry &registry, const std::vector<fr::Entity> &entities,
                                 std::vector<SceneEntityDto> &dtos)
        {
            std::unordered_map<fr::Entity, int64_t> indexByEntity;
            indexByEntity.reserve(entities.size());
            for(int64_t i = 0; i < static_cast<int64_t>(entities.size()); ++i)
            {
                indexByEntity[entities[static_cast<std::size_t>(i)]] = i;
            }
            registry.FlushHierarchyComponents();
            for(int64_t i = 0; i < static_cast<int64_t>(entities.size()); ++i)
            {
                registry.TryGetComponents<fr::ChildOf>(
                    entities[static_cast<std::size_t>(i)], [&](fr::ChildOf &childOf) {
                        const auto parent = registry.Resolve(childOf.parent);
                        if(!parent)
                        {
                            return;
                        }
                        if(const auto found = indexByEntity.find(*parent);
                           found != indexByEntity.end())
                        {
                            dtos[static_cast<std::size_t>(i)].childOf = found->second;
                        }
                    });
            }
        }

        void AssignEntityRefIndices(const std::vector<fr::Entity> &entities,
                                    std::vector<SceneEntityDto> &dtos)
        {
            std::unordered_map<fr::Entity, int64_t> indexByEntity;
            indexByEntity.reserve(entities.size());
            for(int64_t i = 0; i < static_cast<int64_t>(entities.size()); ++i)
            {
                indexByEntity[entities[static_cast<std::size_t>(i)]] = i;
            }

            for(auto &dto : dtos)
            {
                if(!dto.userComponents)
                {
                    continue;
                }
                for(auto &userDto : *dto.userComponents)
                {
                    for(auto &propertyDto : userDto.properties)
                    {
                        PropertyKind kind = PropertyKind::Float;
                        if(!TryParsePropertyKind(propertyDto.kind, kind) ||
                           kind != PropertyKind::Entity)
                        {
                            continue;
                        }
                        const auto raw = propertyDto.intValue.value_or(-1);
                        if(raw < 0)
                        {
                            propertyDto.intValue = -1;
                            continue;
                        }
                        const auto entity = static_cast<fr::Entity>(raw);
                        if(entity == fr::NullEntity)
                        {
                            propertyDto.intValue = -1;
                            continue;
                        }
                        if(const auto found = indexByEntity.find(entity);
                           found != indexByEntity.end())
                        {
                            propertyDto.intValue = found->second;
                        }
                        else
                        {
                            propertyDto.intValue = -1;
                        }
                    }
                }
            }
        }

        void RemapEntityPropertiesToEntities(UserComponentInstance &instance,
                                             const std::vector<fr::Entity> &createdEntities)
        {
            for(auto &property : instance.properties)
            {
                if(property.value.kind != PropertyKind::Entity)
                {
                    continue;
                }
                if(property.value.intValue < 0 ||
                   static_cast<std::size_t>(property.value.intValue) >= createdEntities.size())
                {
                    property.value.intValue = -1;
                    continue;
                }
                property.value.intValue = static_cast<std::int64_t>(
                    createdEntities[static_cast<std::size_t>(property.value.intValue)]);
            }
        }

        /// Legacy multi-submesh scenes put one Animator per child. Hoist a shared
        /// Animator onto the parent when ≥2 direct children share the same modelSource.
        /// Batched into two flushes (all Adds, then all Removes): each structural op
        /// targets a distinct entity, so one ExecuteTasks per phase is sufficient.
        void HoistSharedChildAnimators(fr::Registry &registry,
                                       const std::function<void()> &flush,
                                       const std::function<void(std::string_view, std::size_t)>
                                           &logHoist)
        {
            std::vector<fr::Entity> parents;
            registry.CreateMutation()->Each([&](fr::Entity entity, NameComponent &) {
                if(!registry.Children(entity).empty())
                {
                    parents.push_back(entity);
                }
            });

            std::vector<std::pair<std::string, std::vector<fr::Entity>>> hoistedBatches;
            for(const auto parent : parents)
            {
                if(registry.HasComponent<AnimatorComponent>(parent))
                {
                    continue;
                }

                std::vector<fr::Entity> animatedChildren;
                std::string             sharedSource;
                bool                    sourcesMatch = true;

                for(const auto child : registry.Children(parent))
                {
                    if(!registry.HasComponent<AnimatorComponent>(child))
                    {
                        continue;
                    }
                    std::string childSource;
                    registry.TryGetComponents<AnimatorComponent>(
                        child,
                        [&](AnimatorComponent &animator) { childSource = animator.modelSource; });
                    if(childSource.empty())
                    {
                        continue;
                    }
                    if(sharedSource.empty())
                    {
                        sharedSource = childSource;
                    }
                    else if(sharedSource != childSource)
                    {
                        sourcesMatch = false;
                        break;
                    }
                    animatedChildren.push_back(child);
                }

                if(!sourcesMatch || animatedChildren.size() < 2)
                {
                    continue;
                }

                AnimatorComponent hoisted {};
                registry.TryGetComponents<AnimatorComponent>(
                    animatedChildren.front(),
                    [&](AnimatorComponent &animator) { hoisted = animator; });
                hoisted.timeSec    = 0.0f;
                hoisted.boneOffset = fra::kNoSkin;
                hoisted.boneCount  = 0;
                hoisted.bonePaletteSource.clear();
                hoisted.lodAccum     = 0.f;
                hoisted.lodTier      = 0;
                hoisted.clipTimePrev = 0.f;

                if(!registry.HasComponent<TransformComponent>(parent))
                {
                    registry.AddComponents(parent, TransformComponent {});
                }
                registry.AddComponents(parent, std::move(hoisted));
                hoistedBatches.emplace_back(sharedSource, std::move(animatedChildren));
            }

            if(!hoistedBatches.empty())
            {
                flush();
                for(const auto &batch : hoistedBatches)
                {
                    for(const auto child : batch.second)
                    {
                        registry.RemoveComponent<AnimatorComponent>(child);
                    }
                }
                flush();
                for(const auto &batch : hoistedBatches)
                {
                    logHoist(batch.first, batch.second.size());
                }
            }
        }

    } // namespace

    bool SceneSerializer::Serialize(Scene &scene, std::string &outJson)
    {
        SceneDocument document {};
        document.version = kSceneVersion;

        const auto &editorCamera = scene.GetEditorCamera();
        document.editorCamera    = SceneEditorCameraDto {
               .transform  = ToDto(editorCamera.transform),
               .fovDegrees = editorCamera.fovDegrees,
               .nearPlane  = editorCamera.nearPlane,
               .farPlane   = editorCamera.farPlane,
        };

        auto registry = scene.mEcsRegistry;

        // Parents before children, siblings in Freyr's child order, so loading re-attaches
        // children (registry.SetParent appends) in the same order.
        std::vector<fr::Entity> named;
        registry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) { named.push_back(entity); });
        const std::unordered_set<fr::Entity> namedSet(named.begin(), named.end());

        std::vector<fr::Entity> serializedEntities;
        serializedEntities.reserve(named.size());
        for(const auto entity : named)
        {
            if(!namedSet.contains(registry->GetParent(entity)))
            {
                serializedEntities.push_back(entity);
                registry->ForEachDescendant(
                    entity, [&](fr::Entity e) { return namedSet.contains(e); },
                    [&](fr::Entity e) { serializedEntities.push_back(e); });
            }
        }

        for(const auto entity : serializedEntities)
        {
            registry->TryGetComponents<NameComponent>(entity, [&](NameComponent &name) {
                document.entities.push_back(FillEntityDto(*registry, scene.mPrimitives,
                                                           scene.mAssets, scene.mLogger,
                                                           scene.mUserComponents, entity,
                                                           name.name));
            });
        }

        AssignChildOfIndices(*registry, serializedEntities, document.entities);
        AssignEntityRefIndices(serializedEntities, document.entities);

        std::string minified;
        if(const auto error = simdjson::to_json(document, minified); error)
        {
            scene.mLogger->LogError("Failed to serialize scene: {}",
                                    simdjson::error_message(error));
            return false;
        }
        outJson = PrettifyJson(minified);

        return true;
    }

    bool SceneSerializer::Save(Scene &scene, const std::filesystem::path &path)
    {
        std::string json;
        if(!Serialize(scene, json))
        {
            return false;
        }

        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if(!file)
        {
            scene.mLogger->LogError("Failed to open scene file for writing: {}", path.string());
            return false;
        }

        file << json;
        if(!json.empty() && json.back() != '\n')
        {
            file << '\n';
        }

        if(!file)
        {
            scene.mLogger->LogError("Failed to write scene file: {}", path.string());
            return false;
        }

        scene.mLogger->LogInformation("Saved scene to {}", path.string());
        return true;
    }

    bool SceneSerializer::Deserialize(Scene &scene, std::string_view json)
    {
        const auto migrated = MigrateSceneJson(std::string(json));
        const simdjson::padded_string padded(migrated);
        SceneDocument document {};
        if(const auto error = simdjson::from(padded).get(document); error)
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

    bool SceneSerializer::Load(Scene &scene, const std::filesystem::path &path)
    {
        simdjson::padded_string json;
        if(const auto error = simdjson::padded_string::load(path.string()).get(json); error)
        {
            scene.mLogger->LogError("Failed to read scene '{}': {}", path.string(),
                                    simdjson::error_message(error));
            return false;
        }

        if(!Deserialize(scene, std::string_view(json.data(), json.size())))
        {
            return false;
        }

        scene.mLogger->LogInformation("Loaded scene from {}", path.string());
        return true;
    }

    namespace
    {
        constexpr int64_t kComponentClipboardVersion = 1;

        struct ComponentClipboardDocument
        {
            int64_t                            version = kComponentClipboardVersion;
            std::string                        kind;
            std::optional<std::string>         userTypeId;
            std::optional<SceneTransformDto>   transform;
            std::optional<SceneCameraDto>      camera;
            std::optional<SceneLightDto>       light;
            std::optional<SceneMeshDto>        mesh;
            std::optional<SceneMaterialDto>    material;
            std::optional<SceneRigidBodyDto>   rigidBody;
            std::optional<SceneAnimatorDto>    animator;
            std::optional<SceneAudioSourceDto> audioSource;
            std::optional<SceneAudioListenerDto> audioListener;
            std::optional<SceneBillboardDto>   billboard;
            std::optional<SceneParticleEmitterDto> particles;
            std::optional<SceneHealthBarDto>   healthBar;
            std::optional<SceneBillboardTextDto> billboardText;
            std::optional<ScenePostProcessDto> postProcess;
            std::optional<SceneUserComponentDto> userComponent;
        };

        [[nodiscard]] bool TryParseUserKind(std::string_view kind, std::string_view &typeIdOut)
        {
            constexpr std::string_view prefix = "user:";
            if(!kind.starts_with(prefix))
            {
                return false;
            }
            typeIdOut = kind.substr(prefix.size());
            return !typeIdOut.empty();
        }

        template<typename T>
        void UpsertComponent(fr::Registry &registry, fr::Entity entity, T component)
        {
            if(registry.HasComponent<T>(entity))
            {
                registry.TryGetComponents<T>(entity,
                                             [&](T &existing) { existing = std::move(component); });
            }
            else
            {
                registry.AddComponents(entity, std::move(component));
            }
        }

        void StripCharacterController(const skr::Arc<UserComponentRegistry> &userComponents,
                                      fr::Registry &registry, fr::Entity entity)
        {
            if(!userComponents)
            {
                return;
            }
            const auto ops = userComponents->Find(kCharacterControllerTypeId);
            if(ops && ops->has && ops->has(registry, entity) && ops->remove)
            {
                ops->remove(registry, entity);
            }
        }

        void StripRigidBody(fr::Registry &registry, fr::Entity entity)
        {
            if(registry.HasComponent<RigidBodyComponent>(entity))
            {
                registry.RemoveComponent<RigidBodyComponent>(entity);
            }
        }
    } // namespace

    bool SceneSerializer::CopyComponent(const Scene &scene, fr::Entity entity, std::string_view kind,
                                        std::string &outJson)
    {
        const auto registry   = scene.mEcsRegistry;
        const auto primitives = scene.mPrimitives;

        ComponentClipboardDocument document {.kind = std::string {kind}};

        std::string_view userTypeId {};
        if(TryParseUserKind(kind, userTypeId))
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
        else if(kind == "transform")
        {
            bool found = false;
            registry->TryGetComponents<TransformComponent>(entity, [&](TransformComponent &transform) {
                document.transform = ToDto(transform);
                found              = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "camera")
        {
            bool found = false;
            registry->TryGetComponents<CameraComponent>(entity, [&](CameraComponent &camera) {
                document.camera = SceneCameraDto {
                    .fovDegrees = camera.fovDegrees,
                    .nearPlane  = camera.nearPlane,
                    .farPlane   = camera.farPlane,
                    .primary    = camera.primary,
                    .locked     = camera.locked,
                };
                found = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "light")
        {
            bool found = false;
            registry->TryGetComponents<LightComponent>(entity, [&](LightComponent &light) {
                document.light = SceneLightDto {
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
                found = true;
            });
            if(!found)
            {
                return false;
            }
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
        else if(kind == "audioSource")
        {
            bool found = false;
            registry->TryGetComponents<AudioSourceComponent>(entity, [&](AudioSourceComponent &audio) {
                document.audioSource = SceneAudioSourceDto {
                    .eventPath   = audio.eventPath,
                    .volume      = audio.volume,
                    .pitch       = audio.pitch,
                    .playOnAwake = audio.playOnAwake,
                    .loop        = audio.loop,
                    .is3D        = audio.is3D,
                    .minDistance = audio.minDistance,
                    .maxDistance = audio.maxDistance,
                };
                found = true;
            });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "audioListener")
        {
            bool found = false;
            registry->TryGetComponents<AudioListenerComponent>(
                entity, [&](AudioListenerComponent &listener) {
                    document.audioListener = SceneAudioListenerDto {.active = listener.active};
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
                    found = true;
                });
            if(!found)
            {
                return false;
            }
        }
        else if(kind == "healthBar")
        {
            bool found = false;
            registry->TryGetComponents<HealthBarComponent>(entity, [&](HealthBarComponent &bar) {
                document.healthBar = SceneHealthBarDto {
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
        else if(kind == "postProcess")
        {
            bool found = false;
            registry->TryGetComponents<PostProcessComponent>(
                entity, [&](PostProcessComponent &fx) {
                    document.postProcess = ScenePostProcessDto {
                        .kind              = static_cast<std::uint32_t>(fx.kind),
                        .name              = fx.name,
                        .fragment          = fx.fragment,
                        .enabled           = fx.enabled,
                        .materialMaskIds   = fx.materialMaskIds,
                        .bands             = fx.bands,
                        .edgeDepthScale    = fx.edgeDepthScale,
                        .edgeNormalScale   = fx.edgeNormalScale,
                        .strength          = fx.strength,
                        .edgeColor         = {fx.edgeColor.x, fx.edgeColor.y, fx.edgeColor.z,
                                              fx.edgeColor.w},
                        .shadowLift        = fx.shadowLift,
                        .edgeWidth         = fx.edgeWidth,
                        .contrast          = fx.contrast,
                        .saturation        = fx.saturation,
                        .exposure          = fx.exposure,
                        .vignette          = fx.vignette,
                        .glowIntensity     = fx.glowIntensity,
                        .glowRadius        = fx.glowRadius,
                        .muGlowLevel       = fx.muGlowLevel,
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
        if(const auto error = simdjson::to_json(document, minified); error)
        {
            return false;
        }
        outJson = PrettifyJson(minified);
        return true;
    }

    bool SceneSerializer::PasteComponent(Scene &scene, fr::Entity entity, std::string_view json)
    {
        const auto migrated = MigrateSceneJson(std::string(json));
        const simdjson::padded_string padded(migrated);
        ComponentClipboardDocument document {};
        if(const auto error = simdjson::from(padded).get(document); error)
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
            glm::vec3 color {1.0f, 1.0f, 1.0f};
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
                return false;
            }
            fx.shadowLift = fxDto.shadowLift;
            fx.edgeWidth  = fx.edgeWidth;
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
            UpsertComponent(*registry, entity, fx);
            scene.FlushEcs();
            return true;
        }

        return false;
    }


    bool SceneSerializer::SerializePrefab(Scene &scene, fr::Entity root, std::string &outJson)
    {
        if(root == fr::NullEntity)
        {
            return false;
        }

        auto registry = scene.mEcsRegistry;
        if(!registry->HasComponent<NameComponent>(root))
        {
            scene.mLogger->LogError("Cannot serialize prefab: entity has no NameComponent");
            return false;
        }

        std::vector<fr::Entity> entities;
        entities.push_back(root);
        registry->ForEachDescendant(root, [&](fr::Entity entity) { entities.push_back(entity); });

        PrefabDocument document {};
        document.version = kSceneVersion;
        document.entities.reserve(entities.size());

        for(const auto entity : entities)
        {
            std::string name;
            registry->TryGetComponents<NameComponent>(
                entity, [&](NameComponent &component) { name = component.name; });
            if(name.empty())
            {
                name = "Entity";
            }
            auto dto = FillEntityDto(*registry, scene.mPrimitives, scene.mAssets,
                                       scene.mLogger, scene.mUserComponents, entity, name);
            dto.prefabSource.reset();
            if(dto.camera)
            {
                dto.camera->primary = false;
                dto.camera->locked  = false;
            }
            if(entity == root && dto.transform)
            {
                const auto world = TransformUtil::GetWorldPose(*registry, root);
                TransformComponent worldTransform {
                    .position = world.position,
                    .scale    = world.scale,
                    .rotation = world.rotation,
                };
                dto.transform = ToDto(worldTransform);
            }
            document.entities.push_back(std::move(dto));
        }

        AssignChildOfIndices(*registry, entities, document.entities);
        AssignEntityRefIndices(entities, document.entities);
        if(!document.entities.empty())
        {
            document.entities.front().childOf.reset();
        }

        std::string minified;
        if(const auto error = simdjson::to_json(document, minified); error)
        {
            scene.mLogger->LogError("Failed to serialize prefab: {}",
                                    simdjson::error_message(error));
            return false;
        }
        outJson = PrettifyJson(minified);
        return true;
    }

    bool SceneSerializer::InstantiatePrefab(Scene &scene, std::string_view json, fr::Entity parent,
                                            fr::Entity &outRoot, std::string_view prefabSource)
    {
        outRoot = fr::NullEntity;
        const auto migrated = MigrateSceneJson(std::string(json));
        const simdjson::padded_string padded(migrated);
        PrefabDocument document {};
        if(const auto error = simdjson::from(padded).get(document); error)
        {
            scene.mLogger->LogError("Failed to parse prefab: {}", simdjson::error_message(error));
            return false;
        }

        if(document.entities.empty())
        {
            scene.mLogger->LogError("Prefab has no entities");
            return false;
        }

        const auto savedEditor = scene.GetEditorCamera();
        const auto savedMain   = scene.mMainCameraEntity;

        SceneDocument sceneDocument {};
        sceneDocument.version      = document.version;
        sceneDocument.entities     = document.entities;
        sceneDocument.editorCamera = SceneEditorCameraDto {
            .transform  = ToDto(savedEditor.transform),
            .fovDegrees = savedEditor.fovDegrees,
            .nearPlane  = savedEditor.nearPlane,
            .farPlane   = savedEditor.farPlane,
        };

        std::string wrapped;
        if(const auto error = simdjson::to_json(sceneDocument, wrapped); error)
        {
            scene.mLogger->LogError("Failed to wrap prefab for instantiate: {}",
                                    simdjson::error_message(error));
            return false;
        }

        std::unordered_set<fr::Entity> before;
        scene.mEcsRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) { before.insert(entity); });

        if(!Deserialize(scene, wrapped))
        {
            scene.mEditorCamera     = savedEditor;
            scene.mMainCameraEntity = savedMain;
            return false;
        }

        scene.mEditorCamera     = savedEditor;
        scene.mMainCameraEntity = savedMain;

        std::vector<fr::Entity> created;
        scene.mEcsRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) {
                if(!before.contains(entity))
                {
                    created.push_back(entity);
                }
            });

        if(created.empty())
        {
            scene.mLogger->LogError("Prefab instantiate produced no entities");
            return false;
        }

        std::vector<fr::Entity> roots;
        for(const auto entity : created)
        {
            const auto entityParent = scene.mEcsRegistry->GetParent(entity);
            if(entityParent == fr::NullEntity || before.contains(entityParent))
            {
                roots.push_back(entity);
            }
        }
        if(roots.empty())
        {
            roots.push_back(created.front());
        }

        outRoot = roots.front();
        if(parent != fr::NullEntity)
        {
            for(const auto root : roots)
            {
                if(!TransformUtil::Reparent(*scene.mEcsRegistry, root, parent, true))
                {
                    scene.mLogger->LogWarning("Failed to parent prefab instance under selection");
                }
            }
        }

        if(!prefabSource.empty())
        {
            const std::string source {prefabSource};
            if(scene.mEcsRegistry->HasComponent<PrefabComponent>(outRoot))
            {
                scene.mEcsRegistry->TryGetComponents<PrefabComponent>(
                    outRoot, [&](PrefabComponent &prefab) { prefab.source = source; });
            }
            else
            {
                scene.mEcsRegistry->AddComponents(outRoot, PrefabComponent {.source = source});
            }
        }

        scene.FlushEcs();
        return true;
    }

} // namespace FRIGGA_NAMESPACE
