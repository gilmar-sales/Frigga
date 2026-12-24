#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Navigation/NavCrowd.hpp"
#include "Frigga/Navigation/NavMesh.hpp"

#include <Freyr/Freyr.hpp>

#include <unordered_map>

namespace FRIGGA_NAMESPACE
{

    /// The navigation state of the running scene (DI singleton). NavigationSystem is the only
    /// writer; gameplay reads it through NavigationController.
    class FRI_API NavigationWorld
    {
      public:
        static constexpr int kMaxAgents = 256;

        [[nodiscard]] NavMesh &Mesh()
        {
            return mMesh;
        }
        [[nodiscard]] const NavMesh &Mesh() const
        {
            return mMesh;
        }
        [[nodiscard]] NavCrowd &Crowd()
        {
            return mCrowd;
        }

        /// Drops the mesh and every agent. Called when a play session ends or the scene changes.
        void Reset();

        void RequestRebuild()
        {
            mRebuildRequested = true;
        }
        [[nodiscard]] bool RebuildRequested() const
        {
            return mRebuildRequested;
        }
        /// Marks that a bake was attempted for this surface, successful or not.
        void SetBaked(fr::EntityHandle surface);
        [[nodiscard]] bool HasBakeFor(fr::Registry &registry) const;

        /// Crowd index to the entity that owns it.
        [[nodiscard]] std::unordered_map<int, fr::EntityHandle> &Agents()
        {
            return mAgents;
        }

      private:
        NavMesh mMesh;
        NavCrowd mCrowd;
        std::unordered_map<int, fr::EntityHandle> mAgents;
        fr::EntityHandle mSurface{};
        bool mBaked            = false;
        bool mRebuildRequested = false;
    };

} // namespace FRIGGA_NAMESPACE
