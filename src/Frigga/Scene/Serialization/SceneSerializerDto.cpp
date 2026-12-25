#include "SceneSerializerInternal.hpp"


#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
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
            fra::Vec2 vec {0.0f};
            if(dto.vec && !dto.vec->empty() && !ReadVec2(*dto.vec, vec))
            {
                return false;
            }
            property.value.vec2Value = vec;
            break;
        }
        case PropertyKind::Vec3:
        {
            fra::Vec3 vec {0.0f};
            if(dto.vec && !dto.vec->empty() && !ReadVec3(*dto.vec, vec))
            {
                return false;
            }
            property.value.vec3Value = vec;
            break;
        }
        case PropertyKind::Vec4:
        {
            fra::Vec4 vec {0.0f};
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
            transform.rotation = fra::Quat(0.0f, 0.0f, 0.0f, 1.0f);
        }
        else if(!ReadQuat(dto.rotation, transform.rotation))
        {
            return false;
        }

        out = transform;
        return true;
    }

    void WriteParticleTuning(const fra::ParticleEmitter &emitter, SceneParticleEmitterDto &dto)
    {
        dto.gravity = std::vector<float> {emitter.gravity.x, emitter.gravity.y, emitter.gravity.z};
        dto.drag    = emitter.drag;
        dto.angularVelocity       = emitter.angularVelocity;
        dto.angularVelocityJitter = emitter.angularVelocityJitter;
        dto.turbulenceStrength    = emitter.turbulenceStrength;
        dto.turbulenceScale       = emitter.turbulenceScale;
        dto.turbulenceSpeed       = emitter.turbulenceSpeed;
        dto.shape                 = EmitterShapeToString(emitter.shape);
        dto.shapeRadius           = emitter.shapeRadius;
        dto.shapeConeAngle        = emitter.shapeConeAngle;
        dto.shapeExtents          = std::vector<float> {
            emitter.shapeExtents.x, emitter.shapeExtents.y, emitter.shapeExtents.z};
        dto.atlasColumns = emitter.atlasColumns;
        dto.atlasRows    = emitter.atlasRows;
        dto.animFps      = emitter.animFps;
    }

    std::string_view ReadParticleTuning(const SceneParticleEmitterDto &dto,
                                        fra::ParticleEmitter &emitter)
    {
        if(dto.gravity && !ReadVec3(*dto.gravity, emitter.gravity))
        {
            return "gravity";
        }
        if(dto.shape && !TryParseEmitterShape(*dto.shape, emitter.shape))
        {
            return "shape";
        }
        if(dto.shapeExtents && !ReadVec3(*dto.shapeExtents, emitter.shapeExtents))
        {
            return "shapeExtents";
        }
        emitter.drag                  = dto.drag.value_or(emitter.drag);
        emitter.angularVelocity       = dto.angularVelocity.value_or(emitter.angularVelocity);
        emitter.angularVelocityJitter =
            dto.angularVelocityJitter.value_or(emitter.angularVelocityJitter);
        emitter.turbulenceStrength = dto.turbulenceStrength.value_or(emitter.turbulenceStrength);
        emitter.turbulenceScale    = dto.turbulenceScale.value_or(emitter.turbulenceScale);
        emitter.turbulenceSpeed    = dto.turbulenceSpeed.value_or(emitter.turbulenceSpeed);
        emitter.shapeRadius        = dto.shapeRadius.value_or(emitter.shapeRadius);
        emitter.shapeConeAngle     = dto.shapeConeAngle.value_or(emitter.shapeConeAngle);
        const auto tiles           = [](std::optional<int64_t> value, std::uint32_t fallback) {
            return value ? static_cast<std::uint32_t>(std::max<int64_t>(*value, 1)) : fallback;
        };
        emitter.atlasColumns = tiles(dto.atlasColumns, emitter.atlasColumns);
        emitter.atlasRows    = tiles(dto.atlasRows, emitter.atlasRows);
        emitter.animFps      = dto.animFps.value_or(emitter.animFps);
        return {};
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
