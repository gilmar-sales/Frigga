#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/Navigation/NavigationWorld.hpp>

namespace FRIGGA_NAMESPACE
{

    void NavigationWorld::Reset()
    {
        mCrowd.Clear();
        mMesh.Clear();
        mAgents.clear();
        mBaked            = false;
        mRebuildRequested = false;
    }

    void NavigationWorld::SetBaked(fr::EntityHandle surface)
    {
        mSurface          = surface;
        mBaked            = true;
        mRebuildRequested = false;
    }

    bool NavigationWorld::HasBakeFor(fr::Registry &registry) const
    {
        return mBaked && registry.IsAlive(mSurface) &&
               registry.HasComponent<NavMeshSurfaceComponent>(mSurface.entity);
    }

} // namespace FRIGGA_NAMESPACE
