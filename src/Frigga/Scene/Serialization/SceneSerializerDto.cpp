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
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
