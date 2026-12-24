#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Navigation/NavMesh.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    enum class NavAgentState : std::uint8_t
    {
        Idle = 0,
        Moving,
        Arrived,
        /// No complete path to the destination.
        Unreachable,
        /// The agent is too far from the navmesh to be simulated.
        OffMesh,
    };

    /// Bakes the navmesh used by every agent of the scene from the static colliders. The first
    /// surface found wins.
    struct FRI_API NavMeshSurfaceComponent
    {
        NavMeshSettings settings{};
        /// Collision layers whose static bodies are walkable geometry or obstacles.
        std::uint16_t includeLayers = 0xffff;
        bool drawDebug              = false;

        // --- Runtime, not serialized ---
        bool built       = false;
        int polygonCount = 0;
    };

    /// An entity that walks the navmesh. NavigationSystem is the sole owner of the crowd agent;
    /// gameplay sets intents through NavigationController.
    struct FRI_API NavAgentComponent
    {
        float radius          = 0.5f;
        float height          = 2.0f;
        float maxSpeed        = 3.5f;
        float maxAcceleration = 8.0f;
        /// Horizontal distance from the destination that counts as arrived.
        float stoppingDistance = 0.3f;
        /// Height of the entity origin above its feet.
        float baseOffset = 0.0f;
        /// Turn to face the movement direction (+Z forward).
        bool updateRotation    = true;
        float turnSpeedDegrees = 540.0f;
        /// Steer around other agents.
        bool avoidance = true;

        // --- Runtime intents and state, not serialized ---
        bool hasDestination = false;
        fra::Vec3 destination{0.0f, 0.0f, 0.0f};
        /// Bumped on every new intent so the system can tell it changed.
        std::uint32_t destinationRevision = 0;
        std::uint32_t appliedRevision     = 0;
        NavAgentState state               = NavAgentState::Idle;
        fra::Vec3 velocity{0.0f, 0.0f, 0.0f};
        int crowdAgent = -1;
    };

    /// Keeps a NavAgent heading to another entity, found by name.
    struct FRI_API NavFollowComponent
    {
        std::string targetName;
        /// The target must move this far before a new path is requested.
        float repathDistance = 0.75f;

        // --- Runtime, not serialized ---
        bool hasLast = false;
        fra::Vec3 lastTarget{0.0f, 0.0f, 0.0f};
    };

    /// Walks a NavAgent through a list of world-space points.
    struct FRI_API NavPatrolComponent
    {
        std::vector<fra::Vec3> points;
        bool loop         = true;
        float waitSeconds = 0.0f;

        // --- Runtime, not serialized ---
        std::size_t current = 0;
        float waited        = 0.0f;
        bool travelling     = false;
        bool finished       = false;
    };

} // namespace FRIGGA_NAMESPACE
