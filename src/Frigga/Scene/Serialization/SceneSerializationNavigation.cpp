#include "SceneSerializationJson.hpp"
#include "SceneSerializerInternal.hpp"

#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/NavigationComponents.hpp"
#include "Frigga/ECS/Components/PhysicsJointComponent.hpp"

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
#define FG_REFLECTED_DTO(Type)                                                                     \
    simdjson::error_code ReadDto(od::value &value, Type &out)                                      \
    {                                                                                              \
        return value.get(out);                                                                     \
    }                                                                                              \
    simdjson::error_code WriteDto(const Type &dto, std::string &json)                              \
    {                                                                                              \
        return simdjson::to_json(dto, json);                                                       \
    }

    FG_REFLECTED_DTO(SceneNavMeshSurfaceDto)
    FG_REFLECTED_DTO(SceneNavAgentDto)
    FG_REFLECTED_DTO(SceneNavFollowDto)
    FG_REFLECTED_DTO(SceneNavPatrolDto)
    FG_REFLECTED_DTO(ScenePhysicsJointDto)
    FG_REFLECTED_DTO(SceneCharacterDto)
#undef FG_REFLECTED_DTO

    namespace
    {
        constexpr std::string_view kJointTypes[] = {"Fixed",  "Hinge", "Point",     "Distance",
                                                    "Slider", "Cone",  "SwingTwist"};
        constexpr std::string_view kMotorModes[] = {"Off", "Velocity", "Position"};

        template<typename Enum, std::size_t N>
        bool ParseName(const std::string_view (&names)[N], std::string_view name, Enum &out)
        {
            for(std::size_t i = 0; i < N; ++i)
            {
                if(names[i] == name)
                {
                    out = static_cast<Enum>(i);
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] std::vector<float> Flat(const fra::Vec3 &v)
        {
            return {v.x, v.y, v.z};
        }
    } // namespace

    SceneNavMeshSurfaceDto ToDto(const NavMeshSurfaceComponent &surface)
    {
        const NavMeshSettings &s = surface.settings;
        return SceneNavMeshSurfaceDto{
            .agentRadius            = s.agentRadius,
            .agentHeight            = s.agentHeight,
            .agentMaxClimb          = s.agentMaxClimb,
            .agentMaxSlopeDegrees   = s.agentMaxSlopeDegrees,
            .cellSize               = s.cellSize,
            .cellHeight             = s.cellHeight,
            .tileSize               = static_cast<int64_t>(s.tileSize),
            .maxEdgeLength          = s.maxEdgeLength,
            .maxSimplificationError = s.maxSimplificationError,
            .minRegionArea          = s.minRegionArea,
            .mergeRegionArea        = s.mergeRegionArea,
            .maxVerticesPerPoly     = s.maxVerticesPerPoly,
            .detailSampleDistance   = s.detailSampleDistance,
            .detailSampleMaxError   = s.detailSampleMaxError,
            .includeLayers          = surface.includeLayers,
            .drawDebug              = surface.drawDebug,
        };
    }

    bool FromDto(const SceneNavMeshSurfaceDto &dto, NavMeshSurfaceComponent &surface)
    {
        // Recast divides by the cell sizes and Detour supports at most 6 vertices per polygon.
        if(!(dto.cellSize > 0.0f) || !(dto.cellHeight > 0.0f) || dto.maxVerticesPerPoly < 3 ||
           dto.maxVerticesPerPoly > 6 || dto.agentRadius < 0 || dto.agentHeight <= 0 ||
           dto.agentMaxClimb < 0 || dto.agentMaxSlopeDegrees < 0 ||
           dto.agentMaxSlopeDegrees >= 90 || dto.minRegionArea < 0 || dto.minRegionArea > 46340 ||
           dto.mergeRegionArea < 0 || dto.mergeRegionArea > 46340 || dto.includeLayers < 0 ||
           dto.includeLayers > 65535 || dto.tileSize.value_or(64) < 4 ||
           dto.tileSize.value_or(64) > 1024)
        {
            return false;
        }
        surface.settings = NavMeshSettings{
            .agentRadius            = dto.agentRadius,
            .agentHeight            = dto.agentHeight,
            .agentMaxClimb          = dto.agentMaxClimb,
            .agentMaxSlopeDegrees   = dto.agentMaxSlopeDegrees,
            .cellSize               = dto.cellSize,
            .cellHeight             = dto.cellHeight,
            .tileSize               = static_cast<int>(dto.tileSize.value_or(64)),
            .maxEdgeLength          = dto.maxEdgeLength,
            .maxSimplificationError = dto.maxSimplificationError,
            .minRegionArea          = static_cast<int>(dto.minRegionArea),
            .mergeRegionArea        = static_cast<int>(dto.mergeRegionArea),
            .maxVerticesPerPoly     = static_cast<int>(dto.maxVerticesPerPoly),
            .detailSampleDistance   = dto.detailSampleDistance,
            .detailSampleMaxError   = dto.detailSampleMaxError,
        };
        surface.includeLayers = static_cast<std::uint16_t>(dto.includeLayers);
        surface.drawDebug     = dto.drawDebug;
        return true;
    }

    SceneNavAgentDto ToDto(const NavAgentComponent &agent)
    {
        return SceneNavAgentDto{
            .radius           = agent.radius,
            .height           = agent.height,
            .maxSpeed         = agent.maxSpeed,
            .maxAcceleration  = agent.maxAcceleration,
            .stoppingDistance = agent.stoppingDistance,
            .baseOffset       = agent.baseOffset,
            .updateRotation   = agent.updateRotation,
            .turnSpeedDegrees = agent.turnSpeedDegrees,
            .avoidance        = agent.avoidance,
        };
    }

    bool FromDto(const SceneNavAgentDto &dto, NavAgentComponent &agent)
    {
        if(!(dto.radius > 0.0f) || !(dto.height > 0.0f))
        {
            return false;
        }
        agent = NavAgentComponent{
            .radius           = dto.radius,
            .height           = dto.height,
            .maxSpeed         = std::max(dto.maxSpeed, 0.0f),
            .maxAcceleration  = std::max(dto.maxAcceleration, 0.0f),
            .stoppingDistance = dto.stoppingDistance,
            .baseOffset       = dto.baseOffset,
            .updateRotation   = dto.updateRotation,
            .turnSpeedDegrees = dto.turnSpeedDegrees,
            .avoidance        = dto.avoidance,
        };
        return true;
    }

    SceneNavFollowDto ToDto(const NavFollowComponent &follow)
    {
        return SceneNavFollowDto{.targetName     = follow.targetName,
                                 .repathDistance = follow.repathDistance};
    }

    bool FromDto(const SceneNavFollowDto &dto, NavFollowComponent &follow)
    {
        follow =
            NavFollowComponent{.targetName = dto.targetName, .repathDistance = dto.repathDistance};
        return true;
    }

    SceneNavPatrolDto ToDto(const NavPatrolComponent &patrol)
    {
        SceneNavPatrolDto dto;
        dto.points.reserve(patrol.points.size() * 3);
        for(const auto &point: patrol.points)
        {
            dto.points.insert(dto.points.end(), {point.x, point.y, point.z});
        }
        dto.loop        = patrol.loop;
        dto.waitSeconds = patrol.waitSeconds;
        return dto;
    }

    bool FromDto(const SceneNavPatrolDto &dto, NavPatrolComponent &patrol)
    {
        if(dto.points.size() % 3 != 0)
        {
            return false;
        }
        patrol = NavPatrolComponent{.loop = dto.loop, .waitSeconds = dto.waitSeconds};
        for(std::size_t i = 0; i < dto.points.size(); i += 3)
        {
            patrol.points.emplace_back(dto.points[i], dto.points[i + 1], dto.points[i + 2]);
        }
        return true;
    }

    ScenePhysicsJointDto ToDto(const PhysicsJointComponent &joint)
    {
        return ScenePhysicsJointDto{
            .type                = std::string(kJointTypes[static_cast<std::size_t>(joint.type)]),
            .connectedEntity     = joint.connectedEntity,
            .anchor              = Flat(joint.anchor),
            .connectedAnchor     = Flat(joint.connectedAnchor),
            .autoConnectedAnchor = joint.autoConnectedAnchor,
            .axis                = Flat(joint.axis),
            .useLimits           = joint.useLimits,
            .limitMin            = joint.limitMin,
            .limitMax            = joint.limitMax,
            .coneHalfAngle       = joint.coneHalfAngle,
            .motorMode     = std::string(kMotorModes[static_cast<std::size_t>(joint.motorMode)]),
            .motorTarget   = joint.motorTarget,
            .motorMaxForce = joint.motorMaxForce,
        };
    }

    bool FromDto(const ScenePhysicsJointDto &dto, PhysicsJointComponent &joint)
    {
        PhysicsJointComponent parsed;
        if(!ParseName(kJointTypes, dto.type, parsed.type) ||
           !ParseName(kMotorModes, dto.motorMode, parsed.motorMode) ||
           !ReadVec3(dto.anchor, parsed.anchor) ||
           !ReadVec3(dto.connectedAnchor, parsed.connectedAnchor) ||
           !ReadVec3(dto.axis, parsed.axis))
        {
            return false;
        }
        parsed.connectedEntity     = dto.connectedEntity;
        parsed.autoConnectedAnchor = dto.autoConnectedAnchor;
        parsed.useLimits           = dto.useLimits;
        parsed.limitMin            = dto.limitMin;
        parsed.limitMax            = dto.limitMax;
        parsed.coneHalfAngle       = dto.coneHalfAngle;
        parsed.motorTarget         = dto.motorTarget;
        parsed.motorMaxForce       = dto.motorMaxForce;
        joint                      = parsed;
        return true;
    }

    SceneCharacterDto ToDto(const CharacterComponent &character)
    {
        return SceneCharacterDto{
            .maxSlopeDegrees      = character.maxSlopeDegrees,
            .stepHeight           = character.stepHeight,
            .stickToFloorDistance = character.stickToFloorDistance,
            .maxPushForce         = character.maxPushForce,
        };
    }

    bool FromDto(const SceneCharacterDto &dto, CharacterComponent &character)
    {
        character = CharacterComponent{
            .maxSlopeDegrees      = dto.maxSlopeDegrees,
            .stepHeight           = dto.stepHeight,
            .stickToFloorDistance = dto.stickToFloorDistance,
            .maxPushForce         = dto.maxPushForce,
        };
        return true;
    }

} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
