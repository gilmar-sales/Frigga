#include <Frigga/ECS/Systems/NavigationSystem.hpp>

#include <Frigga/ECS/Systems/PhysicsSystem.hpp>
#include <Frigga/Navigation/NavigationWorld.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>

#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TerrainComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        [[nodiscard]] float HorizontalDistance(const fra::Vec3 &a, const fra::Vec3 &b)
        {
            const float dx = a.x - b.x;
            const float dz = a.z - b.z;
            return std::sqrt(dx * dx + dz * dz);
        }

        [[nodiscard]] NavCrowdAgentParams ParamsOf(const NavAgentComponent &agent)
        {
            return NavCrowdAgentParams{
                .radius          = agent.radius,
                .height          = agent.height,
                .maxSpeed        = agent.maxSpeed,
                .maxAcceleration = agent.maxAcceleration,
                .avoidance       = agent.avoidance,
            };
        }

        [[nodiscard]] bool SameParams(const NavCrowdAgentParams &a, const NavCrowdAgentParams &b)
        {
            return a.radius == b.radius && a.height == b.height && a.maxSpeed == b.maxSpeed &&
                   a.maxAcceleration == b.maxAcceleration && a.avoidance == b.avoidance;
        }

        /// Terrain triangles for the bake. Samples finer than the voxels or the agent only
        /// slow Recast down, so the heightfield is taken every `stride` samples.
        void AppendTerrain(fr::Registry &registry, const NavMeshSettings &settings,
                           std::vector<fra::Vec3> &vertices, std::vector<std::uint32_t> &indices)
        {
            registry.CreateMutation()->Each([&](fr::Entity entity, const TransformComponent &,
                                                const TerrainComponent &terrain) {
                if(!terrain.collision)
                {
                    return;
                }
                const auto &data      = terrain.data;
                const auto side       = data.Desc().resolution;
                const fra::Mat4 world = TransformUtil::GetWorldMatrix(registry, entity);
                const auto scale      = TransformUtil::GetWorldPose(registry, entity).scale;
                const auto spacing    = data.Spacing();
                const float coarsest  = std::max(spacing.x * std::abs(scale.x),
                                                 spacing.y * std::abs(scale.z));
                const float wanted    = std::max(settings.cellSize, settings.agentRadius);
                const auto stride     = static_cast<std::uint32_t>(
                    std::clamp(wanted / std::max(coarsest, 1e-4f), 1.0f, 64.0f));

                std::vector<std::uint32_t> samples;
                for(std::uint32_t i = 0; i + 1 < side; i += stride)
                {
                    samples.push_back(i);
                }
                samples.push_back(side - 1);

                const auto base  = static_cast<std::uint32_t>(vertices.size());
                const auto count = static_cast<std::uint32_t>(samples.size());
                for(const auto z: samples)
                {
                    for(const auto x: samples)
                    {
                        const auto local = data.SamplePosition(x, z);
                        const fra::Vec4 p =
                            world * fra::Vec4(local.x, data.Height(x, z), local.y, 1.0f);
                        vertices.emplace_back(p.x, p.y, p.z);
                    }
                }
                const auto holed = [&](std::uint32_t i, std::uint32_t j) {
                    for(auto z = samples[j]; z < samples[j + 1]; ++z)
                    {
                        for(auto x = samples[i]; x < samples[i + 1]; ++x)
                        {
                            if(data.CellHole(x, z))
                            {
                                return true;
                            }
                        }
                    }
                    return false;
                };
                for(std::uint32_t z = 0; z + 1 < count; ++z)
                {
                    for(std::uint32_t x = 0; x + 1 < count; ++x)
                    {
                        if(holed(x, z))
                        {
                            continue;
                        }
                        const auto a = base + z * count + x;
                        const auto b = a + count;
                        indices.insert(indices.end(), {a, b, b + 1, a, b + 1, a + 1});
                    }
                }
            });
        }
    } // namespace

    NavBakeSurface FindNavMeshSurface(fr::Registry &registry)
    {
        NavBakeSurface found;
        registry.CreateMutation()->Each(
            [&](fr::Entity entity, const NavMeshSurfaceComponent &surface) {
                if(found.entity == fr::NullEntity)
                {
                    found = {entity, surface.settings, surface.includeLayers};
                }
            });
        return found;
    }

    void CollectNavigationGeometry(fr::Registry &registry, const IPhysicsWorld &physics,
                                   const NavBakeSurface &surface, std::vector<fra::Vec3> &vertices,
                                   std::vector<std::uint32_t> &indices)
    {
        physics.CollectStaticGeometry(surface.layers, vertices, indices);
        AppendTerrain(registry, surface.settings, vertices, indices);
    }

    NavigationSystem::NavigationSystem(const skr::Arc<fr::Registry> &registry,
                                       const skr::Arc<NavigationWorld> &world,
                                       const skr::Arc<IPhysicsWorld> &physicsWorld,
                                       const skr::Arc<SceneSimulationState> &simulation)
        : System(registry), mWorld(world), mPhysicsWorld(physicsWorld), mSimulation(simulation)
    {
    }

    void NavigationSystem::Update(float deltaTime)
    {
        if(!mSimulation->IsRunning())
        {
            return;
        }

        bakeIfNeeded();
        if(!mWorld->Mesh().IsBuilt() || !mWorld->Crowd().IsReady())
        {
            return;
        }

        updateFollowers();
        updatePatrols(deltaTime);
        syncAgents();
        mWorld->Crowd().Update(deltaTime);
        writeBack(deltaTime);
    }

    void NavigationSystem::bakeIfNeeded()
    {
        const NavBakeSurface found     = FindNavMeshSurface(*mRegistry);
        const fr::Entity surfaceEntity = found.entity;
        const NavMeshSettings settings = found.settings;

        if(surfaceEntity == fr::NullEntity)
        {
            if(mWorld->Mesh().IsBuilt() || mWorld->Baking() || mWorld->HasBakeFor(*mRegistry))
            {
                mWorld->Reset();
                mRecords.clear();
            }
            return;
        }
        // Requests made while baking are answered by the bake in progress.
        const bool current = mWorld->HasBakeFor(*mRegistry);
        if(!current || (!mWorld->Baking() && mWorld->RebuildRequested()))
        {
            if(mWorld->Baking() || !current)
            {
                // Another surface (scene switch): its mesh and bake are worthless.
                mWorld->Reset();
                mRecords.clear();
            }
            std::vector<fra::Vec3> vertices;
            std::vector<std::uint32_t> indices;
            CollectNavigationGeometry(*mRegistry, *mPhysicsWorld, found, vertices, indices);
            mSimulation->UseSceneNavigationCache();
            mWorld->Bake(std::move(vertices), std::move(indices), settings);
            // Recorded even if it fails, so a scene without walkable geometry is not re-baked
            // every frame. NavigationController::RequestRebuild retries.
            mWorld->SetBaked(mRegistry->HandleOf(surfaceEntity));
        }

        const auto taken = mWorld->TakeBake();
        if(!taken)
        {
            return;
        }
        mRecords.clear();
        const bool built =
            *taken && mWorld->Crowd().Init(mWorld->Mesh(), NavigationWorld::kMaxAgents,
                                           std::max(2.0f, settings.agentRadius * 2.0f));
        mWorld->SetBaked(mRegistry->HandleOf(surfaceEntity));

        mRegistry->TryGetComponents<NavMeshSurfaceComponent>(
            surfaceEntity, [&](NavMeshSurfaceComponent &surface) {
                surface.built        = built;
                surface.polygonCount = mWorld->Mesh().PolygonCount();
            });
    }

    void NavigationSystem::updateFollowers()
    {
        std::unordered_map<std::string, fr::Entity> names;
        bool anyFollower = false;
        mRegistry->CreateMutation()->Each(
            [&](fr::Entity, const NavFollowComponent &) { anyFollower = true; });
        if(!anyFollower)
        {
            return;
        }
        mRegistry->CreateMutation()->Each([&](fr::Entity entity, const NameComponent &name) {
            names.try_emplace(name.name, entity);
        });

        mRegistry->CreateMutation()->Each([&](fr::Entity, NavAgentComponent &agent,
                                              NavFollowComponent &follow) {
            const auto target = names.find(follow.targetName);
            if(target == names.end() ||
               !mRegistry->HasComponent<TransformComponent>(target->second))
            {
                if(follow.hasLast)
                {
                    follow.hasLast       = false;
                    agent.hasDestination = false;
                    ++agent.destinationRevision;
                }
                return;
            }
            const auto position = TransformUtil::GetWorldPose(*mRegistry, target->second).position;
            if(follow.hasLast &&
               fra::Distance(position, follow.lastTarget) <= follow.repathDistance)
            {
                return;
            }
            follow.hasLast       = true;
            follow.lastTarget    = position;
            agent.hasDestination = true;
            agent.destination    = position;
            ++agent.destinationRevision;
        });
    }

    void NavigationSystem::updatePatrols(float deltaTime)
    {
        mRegistry->CreateMutation()->Each([&](fr::Entity entity, NavAgentComponent &agent,
                                              NavPatrolComponent &patrol) {
            if(patrol.finished || patrol.points.empty() ||
               mRegistry->HasComponent<NavFollowComponent>(entity))
            {
                return;
            }
            if(!patrol.travelling)
            {
                patrol.waited += deltaTime;
                if(patrol.waited < patrol.waitSeconds)
                {
                    return;
                }
                patrol.current %= patrol.points.size();
                agent.hasDestination = true;
                agent.destination    = patrol.points[patrol.current];
                ++agent.destinationRevision;
                patrol.travelling = true;
                return;
            }
            // The state only describes this leg once the system has applied its revision.
            if(agent.appliedRevision != agent.destinationRevision ||
               (agent.state != NavAgentState::Arrived && agent.state != NavAgentState::Unreachable))
            {
                return;
            }
            patrol.travelling = false;
            patrol.waited     = 0.0f;
            if(++patrol.current >= patrol.points.size())
            {
                patrol.current  = 0;
                patrol.finished = !patrol.loop;
            }
        });
    }

    void NavigationSystem::syncAgents()
    {
        NavCrowd &crowd = mWorld->Crowd();
        auto &owners    = mWorld->Agents();

        mRegistry->CreateMutation()->Each([&](fr::Entity entity, const TransformComponent &,
                                              NavAgentComponent &agent) {
            const auto pose      = TransformUtil::GetWorldPose(*mRegistry, entity);
            const fra::Vec3 feet = pose.position - fra::Vec3(0.0f, agent.baseOffset, 0.0f);
            const auto handle    = mRegistry->HandleOf(entity);

            const auto owner = owners.find(agent.crowdAgent);
            if(owner == owners.end() || owner->second != handle)
            {
                agent.crowdAgent = -1;
            }

            NavCrowdAgentState state{};
            if(agent.crowdAgent >= 0 &&
               (!crowd.GetAgent(agent.crowdAgent, state) ||
                HorizontalDistance(state.position, feet) > std::max(1.0f, agent.radius * 2.0f) ||
                std::abs(state.position.y - feet.y) > 2.0f))
            {
                // Teleported (or pushed far) by someone else: restart from where it is.
                crowd.RemoveAgent(agent.crowdAgent);
                owners.erase(agent.crowdAgent);
                mRecords.erase(agent.crowdAgent);
                agent.crowdAgent = -1;
            }

            if(agent.crowdAgent < 0)
            {
                const auto params = ParamsOf(agent);
                agent.crowdAgent  = crowd.AddAgent(feet, params);
                if(agent.crowdAgent < 0)
                {
                    agent.state = NavAgentState::OffMesh;
                    return;
                }
                owners[agent.crowdAgent]   = handle;
                mRecords[agent.crowdAgent] = AgentRecord{.params = params};
                agent.state                = NavAgentState::Idle;
                agent.appliedRevision      = agent.destinationRevision + 1; // apply the intent
            }

            AgentRecord &record = mRecords[agent.crowdAgent];
            if(const auto params = ParamsOf(agent); !SameParams(params, record.params))
            {
                crowd.SetParams(agent.crowdAgent, params);
                record.params = params;
            }

            if(agent.appliedRevision == agent.destinationRevision)
            {
                return;
            }
            agent.appliedRevision = agent.destinationRevision;

            if(!agent.hasDestination)
            {
                crowd.ClearTarget(agent.crowdAgent);
                agent.state = NavAgentState::Idle;
                return;
            }

            fra::Vec3 target{};
            std::vector<fra::Vec3> path;
            if(!mWorld->Mesh().FindNearestPoint(agent.destination, target) ||
               !mWorld->Mesh().FindPath(feet, target, path) ||
               !crowd.SetTarget(agent.crowdAgent, target))
            {
                crowd.ClearTarget(agent.crowdAgent);
                agent.state = NavAgentState::Unreachable;
                return;
            }
            record.target = target;
            agent.state   = NavAgentState::Moving;
        });

        // Agents whose entity or component went away.
        for(auto it = owners.begin(); it != owners.end();)
        {
            bool alive = false;
            if(mRegistry->IsAlive(it->second))
            {
                mRegistry->TryGetComponents<NavAgentComponent>(
                    it->second.entity, [&](const NavAgentComponent &agent) {
                        alive = agent.crowdAgent == it->first &&
                                mRegistry->HasComponent<TransformComponent>(it->second.entity);
                    });
            }
            if(alive)
            {
                ++it;
                continue;
            }
            crowd.RemoveAgent(it->first);
            mRecords.erase(it->first);
            it = owners.erase(it);
        }
    }

    void NavigationSystem::writeBack(float deltaTime)
    {
        NavCrowd &crowd = mWorld->Crowd();
        std::vector<fr::Entity> moved;

        mRegistry->CreateMutation()->Each([&](fr::Entity entity, TransformComponent &transform,
                                              NavAgentComponent &agent) {
            NavCrowdAgentState state{};
            if(agent.crowdAgent < 0 || !crowd.GetAgent(agent.crowdAgent, state))
            {
                return;
            }

            const bool wasMoving  = agent.state == NavAgentState::Moving;
            const bool wasDriving = agent.velocity.x != 0 || agent.velocity.z != 0;
            if(wasMoving)
            {
                const float stop = std::max(agent.stoppingDistance, 0.05f);
                if(fra::Distance(state.position, mRecords[agent.crowdAgent].target) <= stop)
                {
                    crowd.ClearTarget(agent.crowdAgent);
                    agent.state = NavAgentState::Arrived;
                }
                else if(state.targetFailed)
                {
                    crowd.ClearTarget(agent.crowdAgent);
                    agent.state = NavAgentState::Unreachable;
                }
            }
            const bool moving = agent.state == NavAgentState::Moving;
            agent.velocity    = moving ? state.velocity : fra::Vec3(0.0f);

            // Dynamic bodies (characters) are driven through physics, which then writes the
            // transform; everything else follows the crowd directly.
            const bool character = mRegistry->HasComponent<CharacterComponent>(entity);
            PhysicsBodyHandle body{};
            mRegistry->TryGetComponents<RigidBodyComponent>(
                entity, [&](const RigidBodyComponent &rigidBody) {
                    if(character || rigidBody.motion == BodyMotionType::Dynamic)
                    {
                        body = rigidBody.body;
                    }
                });

            const float speed  = std::sqrt(state.velocity.x * state.velocity.x +
                                           state.velocity.z * state.velocity.z);
            const auto pose    = TransformUtil::GetWorldPose(*mRegistry, entity);
            fra::Quat rotation = pose.rotation;
            const bool turn    = agent.updateRotation && moving && speed > 0.1f;
            if(turn)
            {
                const float yaw        = std::atan2(state.velocity.x, state.velocity.z);
                const fra::Quat wanted = fra::AngleAxis(yaw, fra::Vec3(0.0f, 1.0f, 0.0f));
                const float maxStep =
                    agent.turnSpeedDegrees * (std::numbers::pi_v<float> / 180.0f) * deltaTime;
                const float dot   = std::abs(rotation.x * wanted.x + rotation.y * wanted.y +
                                             rotation.z * wanted.z + rotation.w * wanted.w);
                const float angle = 2.0f * std::acos(std::min(dot, 1.0f));
                rotation =
                    angle <= maxStep ? wanted : fra::Slerp(rotation, wanted, maxStep / angle);
            }

            if(body.IsValid() && character)
            {
                // Virtual character: movement goes through its desired velocity (zero once the
                // agent stops); turning writes the Transform, which physics does not own.
                if(moving || wasMoving || wasDriving)
                {
                    mPhysicsWorld->SetCharacterMovement(
                        body, {agent.velocity.x, 0.0f, agent.velocity.z});
                }
                if(turn)
                {
                    WriteBodyPose(*mRegistry, entity, transform, pose.position, rotation);
                    moved.push_back(entity);
                }
                return;
            }

            if(body.IsValid())
            {
                if(moving || wasMoving || wasDriving)
                {
                    const fra::Vec3 current = mPhysicsWorld->GetLinearVelocity(body);
                    mPhysicsWorld->SetLinearVelocity(
                        body, {agent.velocity.x, current.y, agent.velocity.z});
                }
                if(turn)
                {
                    fra::Vec3 position{};
                    fra::Quat unused{};
                    mPhysicsWorld->GetTransform(body, position, unused);
                    mPhysicsWorld->SetTransform(body, position, rotation);
                }
                return;
            }

            if(moving || wasMoving)
            {
                WriteBodyPose(*mRegistry, entity, transform,
                              state.position + fra::Vec3(0.0f, agent.baseOffset, 0.0f), rotation);
                moved.push_back(entity);
            }
        });

        for(const auto entity: moved)
        {
            TransformUtil::MarkDirty(*mRegistry, entity);
        }
    }

} // namespace FRIGGA_NAMESPACE
