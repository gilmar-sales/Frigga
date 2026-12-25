#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/ECS/Components/NavigationComponents.hpp"
#include "Frigga/Navigation/NavCrowd.hpp"
#include "Frigga/Physics/PhysicsFwd.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freyr/Freyr.hpp>

#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    class NavigationWorld;
    struct TransformComponent;

    /// The first NavMeshSurface of the scene, the one that is baked.
    struct NavBakeSurface
    {
        fr::Entity entity    = fr::NullEntity;
        NavMeshSettings settings {};
        std::uint16_t layers = 0xffff;
    };
    [[nodiscard]] FRI_API NavBakeSurface FindNavMeshSurface(fr::Registry &registry);

    /// Triangles a bake walks on: static colliders of the surface's layers and terrains.
    FRI_API void CollectNavigationGeometry(fr::Registry &registry, const IPhysicsWorld &physics,
                                           const NavBakeSurface &surface,
                                           std::vector<fra::Vec3> &vertices,
                                           std::vector<std::uint32_t> &indices);

    /// Bakes the navmesh, runs patrol/follow behaviours and moves NavAgents. Sole owner of the
    /// crowd in NavigationWorld. Lives in the Main pipeline (Play only).
    class FRI_API NavigationSystem: public fr::System
    {
      public:
        NavigationSystem(const skr::Arc<fr::Registry> &registry,
                         const skr::Arc<NavigationWorld> &world,
                         const skr::Arc<IPhysicsWorld> &physicsWorld,
                         const skr::Arc<SceneSimulationState> &simulation);
        ~NavigationSystem() override = default;

        void Update(float deltaTime) override;

      private:
        struct FRI_API AgentRecord
        {
            fra::Vec3 target{0.0f};
            NavCrowdAgentParams params{};
        };

        void bakeIfNeeded();
        void updateFollowers();
        void updatePatrols(float deltaTime);
        void syncAgents();
        void writeBack(float deltaTime);

        skr::Arc<NavigationWorld> mWorld;
        skr::Arc<IPhysicsWorld> mPhysicsWorld;
        skr::Arc<SceneSimulationState> mSimulation;
        std::unordered_map<int, AgentRecord> mRecords;
    };

} // namespace FRIGGA_NAMESPACE
