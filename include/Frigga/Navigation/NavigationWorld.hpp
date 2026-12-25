#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Navigation/NavCrowd.hpp"
#include "Frigga/Navigation/NavMesh.hpp"

#include <Freyr/Freyr.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{

    /// The navigation state of the running scene (DI singleton). NavigationSystem is the only
    /// writer; gameplay reads it through NavigationController.
    class FRI_API NavigationWorld
    {
      public:
        static constexpr int kMaxAgents = 256;

        NavigationWorld();
        ~NavigationWorld();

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

        /// Bakes on a worker thread, for hosts that show BakeProgress. Off by default: the
        /// bake then finishes inside Bake.
        void SetAsyncBake(bool async)
        {
            mAsyncBake = async;
        }
        /// Starts a bake with BuildOrLoad; the current mesh stays until TakeBake.
        void Bake(std::vector<fra::Vec3> vertices, std::vector<std::uint32_t> indices,
                  const NavMeshSettings &settings);
        [[nodiscard]] bool Baking() const
        {
            return mJob != nullptr;
        }
        /// Once the bake ends, swaps its mesh in, drops the crowd and returns whether it
        /// produced one. Empty while there is nothing to take.
        std::optional<bool> TakeBake();
        /// 0..1 while a bake is running.
        [[nodiscard]] std::optional<float> BakeProgress() const;

        /// Drops the mesh and every agent, cancelling a running bake. Called when a play session ends or the scene changes.
        void Reset();

        /// File that keeps the last bake of the scene being played; empty turns it off.
        void SetCacheFile(std::filesystem::path file)
        {
            mCacheFile = std::move(file);
        }
        /// Builds the mesh, or loads the cached bake when the triangles and settings are the
        /// ones it was made from (in any order).
        bool BuildOrLoad(std::span<const fra::Vec3> vertices,
                         std::span<const std::uint32_t> indices, const NavMeshSettings &settings);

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
        struct BakeJob;

        std::unique_ptr<BakeJob> mJob;
        bool mAsyncBake = false;
        NavMesh mMesh;
        NavCrowd mCrowd;
        std::filesystem::path mCacheFile;
        std::unordered_map<int, fr::EntityHandle> mAgents;
        fr::EntityHandle mSurface{};
        bool mBaked            = false;
        bool mRebuildRequested = false;
    };

} // namespace FRIGGA_NAMESPACE
