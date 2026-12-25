#include "SceneSerializerInternal.hpp"


#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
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
        switch(align)
        {
        case fra::BillboardAlign::Cylindrical:
            return "Cylindrical";
        case fra::BillboardAlign::Spherical:
            return "Spherical";
        default:
            return "Screen";
        }
    }

    bool TryParseBillboardAlign(std::string_view name, fra::BillboardAlign &out)
    {
        if(name == "Cylindrical")
        {
            out = fra::BillboardAlign::Cylindrical;
            return true;
        }
        if(name == "Spherical")
        {
            out = fra::BillboardAlign::Spherical;
            return true;
        }
        if(name == "Screen" || name.empty())
        {
            out = fra::BillboardAlign::Screen;
            return true;
        }
        return false;
    }

    const char *EmitterShapeToString(fra::EmitterShape shape)
    {
        switch(shape)
        {
        case fra::EmitterShape::Sphere:
            return "Sphere";
        case fra::EmitterShape::Box:
            return "Box";
        case fra::EmitterShape::Cone:
            return "Cone";
        default:
            return "Point";
        }
    }

    bool TryParseEmitterShape(std::string_view name, fra::EmitterShape &out)
    {
        for(const auto shape: {fra::EmitterShape::Point, fra::EmitterShape::Sphere,
                               fra::EmitterShape::Box, fra::EmitterShape::Cone})
        {
            if(name == EmitterShapeToString(shape))
            {
                out = shape;
                return true;
            }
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
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
