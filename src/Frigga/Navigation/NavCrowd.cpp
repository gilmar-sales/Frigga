#include <Frigga/Navigation/NavCrowd.hpp>

#include "NavMeshImpl.hpp"

#include <DetourCrowd.h>

#include <algorithm>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        struct DtCrowdDeleter
        {
            void operator()(dtCrowd *p) const
            {
                dtFreeCrowd(p);
            }
        };

        [[nodiscard]] dtCrowdAgentParams ToDetour(const NavCrowdAgentParams &p)
        {
            dtCrowdAgentParams out{};
            out.radius                = p.radius;
            out.height                = p.height;
            out.maxSpeed              = p.maxSpeed;
            out.maxAcceleration       = p.maxAcceleration;
            out.collisionQueryRange   = p.radius * 12.0f;
            out.pathOptimizationRange = p.radius * 30.0f;
            out.separationWeight      = 2.0f;
            out.updateFlags =
                DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS | DT_CROWD_OPTIMIZE_TOPO;
            if(p.avoidance)
            {
                out.updateFlags |= DT_CROWD_OBSTACLE_AVOIDANCE | DT_CROWD_SEPARATION;
            }
            out.obstacleAvoidanceType = 3;
            return out;
        }
    } // namespace

    struct NavCrowd::Impl
    {
        std::unique_ptr<dtCrowd, DtCrowdDeleter> crowd;
        int maxAgents = 0;

        [[nodiscard]] const dtCrowdAgent *Agent(int index) const
        {
            if(!crowd || index < 0 || index >= maxAgents)
            {
                return nullptr;
            }
            const dtCrowdAgent *agent = crowd->getAgent(index);
            return agent && agent->active ? agent : nullptr;
        }
    };

    NavCrowd::NavCrowd(): mImpl(std::make_unique<Impl>()) {}

    NavCrowd::~NavCrowd() = default;

    bool NavCrowd::Init(const NavMesh &navMesh, int maxAgents, float maxAgentRadius)
    {
        Clear();
        if(!navMesh.IsBuilt() || maxAgents <= 0 || !(maxAgentRadius > 0))
        {
            return false;
        }
        std::unique_ptr<dtCrowd, DtCrowdDeleter> crowd(dtAllocCrowd());
        if(!crowd || !crowd->init(maxAgents, maxAgentRadius, navMesh.mImpl->mesh.get()))
        {
            return false;
        }
        mImpl->crowd     = std::move(crowd);
        mImpl->maxAgents = maxAgents;
        return true;
    }

    void NavCrowd::Clear()
    {
        mImpl->crowd.reset();
        mImpl->maxAgents = 0;
    }

    bool NavCrowd::IsReady() const
    {
        return mImpl->crowd != nullptr;
    }

    int NavCrowd::AddAgent(const fra::Vec3 &position, const NavCrowdAgentParams &params)
    {
        if(!mImpl->crowd || !(params.radius > 0 && params.height > 0 && params.maxSpeed >= 0 &&
                              params.maxAcceleration >= 0))
        {
            return -1;
        }
        const float pos[3]              = {position.x, position.y, position.z};
        const dtCrowdAgentParams detour = ToDetour(params);
        const int index                 = mImpl->crowd->addAgent(pos, &detour);
        if(index < 0)
        {
            return -1;
        }
        const dtCrowdAgent *agent = mImpl->Agent(index);
        if(!agent || agent->state == DT_CROWDAGENT_STATE_INVALID)
        {
            mImpl->crowd->removeAgent(index);
            return -1;
        }
        return index;
    }

    void NavCrowd::RemoveAgent(int agent)
    {
        if(mImpl->Agent(agent))
        {
            mImpl->crowd->removeAgent(agent);
        }
    }

    void NavCrowd::SetParams(int agent, const NavCrowdAgentParams &params)
    {
        if(mImpl->Agent(agent))
        {
            const dtCrowdAgentParams detour = ToDetour(params);
            mImpl->crowd->updateAgentParameters(agent, &detour);
        }
    }

    bool NavCrowd::SetTarget(int agent, const fra::Vec3 &target)
    {
        if(!mImpl->Agent(agent))
        {
            return false;
        }
        const float pos[3] = {target.x, target.y, target.z};
        dtPolyRef ref      = 0;
        float nearest[3];
        const dtNavMeshQuery *query = mImpl->crowd->getNavMeshQuery();
        if(dtStatusFailed(query->findNearestPoly(pos, mImpl->crowd->getQueryExtents(),
                                                 mImpl->crowd->getFilter(0), &ref, nearest)) ||
           ref == 0)
        {
            return false;
        }
        return mImpl->crowd->requestMoveTarget(agent, ref, nearest);
    }

    void NavCrowd::ClearTarget(int agent)
    {
        if(mImpl->Agent(agent))
        {
            mImpl->crowd->resetMoveTarget(agent);
        }
    }

    void NavCrowd::Update(float deltaTime)
    {
        if(mImpl->crowd && deltaTime > 0.0f)
        {
            // A hitch must not fling agents across the level.
            mImpl->crowd->update(std::min(deltaTime, 0.1f), nullptr);
        }
    }

    bool NavCrowd::GetAgent(int agent, NavCrowdAgentState &state) const
    {
        const dtCrowdAgent *a = mImpl->Agent(agent);
        if(!a)
        {
            return false;
        }
        state.position     = fra::Vec3(a->npos[0], a->npos[1], a->npos[2]);
        state.velocity     = fra::Vec3(a->vel[0], a->vel[1], a->vel[2]);
        state.targetFailed = a->targetState == DT_CROWDAGENT_TARGET_FAILED;
        return true;
    }

} // namespace FRIGGA_NAMESPACE
