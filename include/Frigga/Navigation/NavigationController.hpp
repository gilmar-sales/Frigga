#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/ECS/Components/NavigationComponents.hpp"
#include "Frigga/Macro.hpp"

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <vector>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    class NavigationWorld;

    /// Gameplay-facing navigation API. Sets intents on NavAgentComponent and answers queries;
    /// NavigationSystem does the moving.
    class FRI_API NavigationController
    {
      public:
        NavigationController(const skr::Arc<fr::Registry> &registry,
                             const skr::Arc<NavigationWorld> &world);

        /// Returns false when the entity has no NavAgentComponent.
        bool SetDestination(fr::Entity entity, const fra::Vec3 &destination);
        bool Stop(fr::Entity entity);
        [[nodiscard]] NavAgentState GetState(fr::Entity entity) const;

        /// True once a navmesh has been baked in this play session.
        [[nodiscard]] bool IsReady() const;
        [[nodiscard]] bool FindPath(const fra::Vec3 &from, const fra::Vec3 &to,
                                    std::vector<fra::Vec3> &waypoints) const;
        [[nodiscard]] bool FindNearestPoint(const fra::Vec3 &point, fra::Vec3 &result) const;
        /// Re-bake on the next update, e.g. after static geometry changed.
        void RequestRebuild();

      private:
        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<NavigationWorld> mWorld;
    };

} // namespace FRIGGA_NAMESPACE
