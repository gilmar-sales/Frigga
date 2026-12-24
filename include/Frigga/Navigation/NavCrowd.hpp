#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Navigation/NavMesh.hpp"

#include <memory>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    struct FRI_API NavCrowdAgentParams
    {
        float radius          = 0.5f;
        float height          = 2.0f;
        float maxSpeed        = 3.5f;
        float maxAcceleration = 8.0f;
        bool avoidance        = true;
    };

    struct FRI_API NavCrowdAgentState
    {
        fra::Vec3 position{0.0f};
        fra::Vec3 velocity{0.0f};
        /// Detour gave up on the current target.
        bool targetFailed = false;
    };

    /// Steering and local avoidance for many agents on one NavMesh (DetourCrowd).
    /// Clear() before the NavMesh it was initialised with is rebuilt or destroyed.
    class FRI_API NavCrowd
    {
      public:
        NavCrowd();
        ~NavCrowd();
        NavCrowd(const NavCrowd &)            = delete;
        NavCrowd &operator=(const NavCrowd &) = delete;

        bool Init(const NavMesh &navMesh, int maxAgents, float maxAgentRadius);
        void Clear();
        [[nodiscard]] bool IsReady() const;

        /// Returns the agent index, or -1 when full or the position is off the mesh.
        [[nodiscard]] int AddAgent(const fra::Vec3 &position, const NavCrowdAgentParams &params);
        void RemoveAgent(int agent);
        void SetParams(int agent, const NavCrowdAgentParams &params);
        bool SetTarget(int agent, const fra::Vec3 &target);
        void ClearTarget(int agent);
        void Update(float deltaTime);
        [[nodiscard]] bool GetAgent(int agent, NavCrowdAgentState &state) const;

      private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FRIGGA_NAMESPACE
