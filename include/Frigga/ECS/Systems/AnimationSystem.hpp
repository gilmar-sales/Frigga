#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Animation/AnimationController.hpp"
#include "Frigga/Animation/AnimationEventRouter.hpp"
#include "Frigga/Animation/AnimationEvents.hpp"
#include "Frigga/Animation/BonePalette.hpp"
#include "Frigga/Animation/GpuClipStreamQueue.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Asset/BakedAnimation.hpp>
#include <Freya/Asset/GpuAnimation.hpp>
#include <Freya/Asset/AnimationClip.hpp>
#include <Freya/Debug/GpuAnimDebug.hpp>
#include <Freyr/Concurrency/UnboundedMPMCQueue.hpp>
#include <Freyr/Freyr.hpp>
#include <Freya/Math/Math.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    class FRI_API AnimationSystem: public fr::System
    {
      public:
        AnimationSystem(const skr::Arc<fr::Registry> &registry,
                        const skr::Arc<fra::Renderer> &renderer,
                        const skr::Arc<AssetRegistry> &assets, const skr::Arc<Scene> &scene,
                        const skr::Arc<SceneSimulationState> &simulation,
                        const skr::Arc<fra::WindowOptions> &options,
                        const skr::Arc<AnimationController> &controller,
                        const skr::Arc<AnimationEventRouter> &eventRouter,
                        const skr::Arc<AnimationEvents> &events,
                        const skr::Arc<skr::Logger<AnimationSystem>> &logger);

        ~AnimationSystem() override = default;

        /// Evaluates poses before the Freyr Update barrier.
        void Update(float deltaTime) override;
        /// Packs the evaluated poses after physics writeback and hierarchy propagation.
        void PostUpdate(float deltaTime) override;

        /// Commits GPU playback and dispatches clip events after frame workers finish.
        void CommitGpuAnimationFrame();

        /// Runs between frames, before the GPU upload staging opens: preloads the
        /// clips of new models into free space, uploads queued cache misses (may
        /// evict LRU clips), and logs cache pressure periodically. Call from the
        /// application loop before BeginFrame.
        void ServiceGpuStreaming();

      private:
        /// What one worker found for one entity. Published in this order: state change,
        /// markers, one-shot end, clip end. Must be nothrow move-constructible for
        /// rigtorp::UnboundedMPMCQueue.
        struct FRI_API PendingAnimEvents
        {
            fr::EntityHandle entity;
            std::vector<fra::FiredAnimationEvent> events;
            std::string stateFrom;
            std::string stateTo;
            std::string endedOneShot;
            std::string endedClip;

            PendingAnimEvents() noexcept = default;

            PendingAnimEvents(PendingAnimEvents &&other) noexcept = default;
            PendingAnimEvents &operator=(PendingAnimEvents &&other) noexcept = default;

            PendingAnimEvents(const PendingAnimEvents &)            = delete;
            PendingAnimEvents &operator=(const PendingAnimEvents &) = delete;

            [[nodiscard]] bool Empty() const
            {
                return events.empty() && stateTo.empty() && endedOneShot.empty() &&
                       endedClip.empty();
            }
        };

        [[nodiscard]] const fra::AnimationClip *resolveClip(const ModelAsset &model,
                                                            const std::string &clipName) const;

        [[nodiscard]] fra::Vec3 cameraPosition() const;

        /// Returns true when a pose/clip tick is due; writes wall-clock advance
        /// amount (LOD interval or frame delta) into @p outAdvanceDt.
        [[nodiscard]] bool consumeAnimationTick(float deltaTime, AnimatorComponent &animator,
                                                const fra::Vec3 &actorPosition,
                                                const fra::Vec3 &cameraPos, bool ticking,
                                                float &outAdvanceDt);

        /// Serial pass before the async evaluation: gives every skinned animator a palette range
        /// it owns and frees the ranges of animators that no longer exist.
        void assignBonePalettes();

        /// Prepares every newly loaded model: preloads its clips and pins its skeleton.
        void prepareLoadedModels(fra::GpuAnimationSystem &gpu);
        /// Uploads one model's clips into free cache space only. Clips stay unpinned: a cache
        /// full of pinned clips could never place another model's clips.
        void preloadModelClips(fra::GpuAnimationSystem &gpu, const ModelAsset &model);
        /// Skeletons are pinned because evicting one stalls on the whole device, while the
        /// atlas (WindowOptions::gpuAnimSkeletonCapacity) has room for every loaded rig.
        [[nodiscard]] bool pinModelSkeleton(fra::GpuAnimationSystem &gpu,
                                            const ModelAsset &model);
        /// Places up to a few queued cache misses, with eviction allowed.
        void streamQueuedGpuClips(fra::GpuAnimationSystem &gpu);
        /// Captures GpuAnimDebugSnapshot at most once per second and logs pressure.
        void reportGpuCache(fra::GpuAnimationSystem &gpu);

        void enqueueEvents(fr::Entity entity, PendingAnimEvents &&pending);
        void drainEvents();

        skr::Arc<fra::Renderer> mRenderer;
        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<Scene> mScene;
        skr::Arc<SceneSimulationState> mSimulation;
        skr::Arc<fra::WindowOptions> mOptions;
        skr::Arc<AnimationController> mController;
        skr::Arc<AnimationEventRouter> mEventRouter;
        skr::Arc<AnimationEvents> mEvents;

        skr::Arc<skr::Logger<AnimationSystem>> mLogger;

        BonePalette mBonePalette;
        /// Logged once until the palette has room again.
        bool mBonePaletteFullReported = false;
        /// Models already preloaded, with their skeleton pinned.
        std::unordered_set<std::string> mGpuPinnedModels;
        /// Incomplete models, with the earliest time the next pin attempt may run.
        std::unordered_map<std::string, std::chrono::steady_clock::time_point> mGpuPinRetryAt;
        /// Clips already reported as larger than the sample pool (main thread only).
        std::unordered_set<std::string> mGpuOversizeReported;
        /// Cache misses from workers, drained between frames by ServiceGpuStreaming.
        GpuClipStreamQueue mGpuMisses;
        std::chrono::steady_clock::time_point mNextCacheReport {};
        fra::GpuAnimCacheCounters mPrevCacheCounters {};
        std::atomic<bool> mAnyGpuInstance {false};

        /// Exact clip-name index per model (mutable: resolveClip is const and runs
        /// on worker threads). Rebuilt when the model's clip count changes.
        mutable std::mutex mClipIndexMutex;
        mutable std::unordered_map<const ModelAsset *,
                                   std::unordered_map<std::string, const fra::AnimationClip *>>
            mClipIndex;

        rigtorp::UnboundedMPMCQueue<PendingAnimEvents> mPendingEvents;
    };

} // namespace FRIGGA_NAMESPACE
