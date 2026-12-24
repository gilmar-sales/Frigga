#include <Frigga/Navigation/NavigationController.hpp>

#include <Frigga/Navigation/NavigationWorld.hpp>

namespace FRIGGA_NAMESPACE
{

    NavigationController::NavigationController(const skr::Arc<fr::Registry> &registry,
                                               const skr::Arc<NavigationWorld> &world)
        : mRegistry(registry), mWorld(world)
    {
    }

    bool NavigationController::SetDestination(fr::Entity entity, const fra::Vec3 &destination)
    {
        bool found = false;
        mRegistry->TryGetComponents<NavAgentComponent>(entity, [&](NavAgentComponent &agent) {
            agent.hasDestination = true;
            agent.destination    = destination;
            ++agent.destinationRevision;
            found = true;
        });
        return found;
    }

    bool NavigationController::Stop(fr::Entity entity)
    {
        bool found = false;
        mRegistry->TryGetComponents<NavAgentComponent>(entity, [&](NavAgentComponent &agent) {
            agent.hasDestination = false;
            ++agent.destinationRevision;
            found = true;
        });
        return found;
    }

    NavAgentState NavigationController::GetState(fr::Entity entity) const
    {
        NavAgentState state = NavAgentState::Idle;
        mRegistry->TryGetComponents<NavAgentComponent>(
            entity, [&](const NavAgentComponent &agent) { state = agent.state; });
        return state;
    }

    bool NavigationController::IsReady() const
    {
        return mWorld->Mesh().IsBuilt();
    }

    bool NavigationController::FindPath(const fra::Vec3 &from, const fra::Vec3 &to,
                                        std::vector<fra::Vec3> &waypoints) const
    {
        return mWorld->Mesh().FindPath(from, to, waypoints);
    }

    bool NavigationController::FindNearestPoint(const fra::Vec3 &point, fra::Vec3 &result) const
    {
        return mWorld->Mesh().FindNearestPoint(point, result);
    }

    void NavigationController::RequestRebuild()
    {
        mWorld->RequestRebuild();
    }

} // namespace FRIGGA_NAMESPACE
