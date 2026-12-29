#include <Frigga/ECS/Systems/AnimationSystem.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include "AnimationTick.hpp"
#include "Frigga/Animation/GpuAnimBudget.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/Components/WorldTransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Asset/AnimGraph.hpp>
#include <Freya/Asset/AnimationClip.hpp>
#include <Freya/Asset/Pose.hpp>
#include <Freya/Asset/Rig.hpp>
#include <Freya/Core/Limits.hpp>
#include <Freya/WindowOptions.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr std::uint32_t kInvalidGpuSlot = 0xffffffffu;
        /// Cache misses placed per frame between frames. Each may upload a whole clip.
        constexpr std::size_t kMaxGpuStreamsPerFrame = 4;
        constexpr auto kGpuPinRetryInterval          = std::chrono::seconds(1);
        // Counters are deltas, so a longer window loses no events; it only cuts log volume.
        constexpr auto kGpuCacheReportInterval       = std::chrono::seconds(10);
        constexpr auto kCacheWindowSeconds           = kGpuCacheReportInterval.count();

        [[nodiscard]] std::uint64_t ClipGpuKey(const std::string &modelSource,
                                               std::string_view clipName)
        {
            return fra::GpuClipKey(modelSource + "/" + std::string(clipName));
        }

        [[nodiscard]] std::uint64_t SkeletonGpuKey(const std::string &modelSource)
        {
            return fra::GpuSkeletonKey(modelSource);
        }

        void AdvanceClipTime(float &timeSec, float duration, float delta, bool loop)
        {
            if(duration <= 0.0f)
            {
                timeSec = 0.0f;
                return;
            }

            timeSec += delta;
            if(loop)
            {
                timeSec = std::fmod(timeSec, duration);
                if(timeSec < 0.0f)
                {
                    timeSec += duration;
                }
            }
            else
            {
                timeSec = std::clamp(timeSec, 0.0f, duration);
            }
        }

        /// A clip needs frameCount * jointCount pool samples. Larger than the pool
        /// means it can never become resident, so it is never requested.
        [[nodiscard]] bool ClipFitsPool(const fra::BakedClip &bake, std::uint32_t sampleCapacity)
        {
            const auto samples = static_cast<std::uint64_t>(bake.frameCount) * bake.jointCount;
            return samples <= sampleCapacity;
        }

        /// Worker-side lookup. A hit is touched so that the LRU order follows use. A miss is
        /// only queued: ServiceGpuStreaming places it between frames, where it may evict.
        /// Workers must not try to place it themselves, because Freya packs the whole clip
        /// before it finds out that the cache is full, once per actor and frame.
        [[nodiscard]] std::uint32_t ResolveClipSlot(fra::GpuAnimationSystem &gpu,
                                                    GpuClipStreamQueue &misses,
                                                    const ModelAsset &model,
                                                    const fra::AnimationClip &clip)
        {
            const auto *bake = model.BakedClipFor(clip);
            if(bake == nullptr || bake->Empty() ||
               !ClipFitsPool(*bake, gpu.GetBakeSampleCapacity()))
            {
                return kInvalidGpuSlot;
            }

            const auto key = ClipGpuKey(model.relativePath, clip.name);
            if(gpu.FindClipSlot(key) == kInvalidGpuSlot)
            {
                misses.Push(model.relativePath, clip.name);
                return kInvalidGpuSlot;
            }
            // Resident: Ensure only touches the LRU entry and returns the slot.
            return gpu.EnsureClipResident(key, *bake);
        }

        /// Clip-slot resolver for graph packing. Captures pointers: the returned
        /// function must not outlive the objects it refers to.
        [[nodiscard]] std::function<std::uint32_t(const fra::AnimationClip *)>
        ClipSlotResolver(fra::GpuAnimationSystem &gpu, GpuClipStreamQueue &misses,
                         const ModelAsset &model)
        {
            return [g = &gpu, q = &misses, m = &model](const fra::AnimationClip *clip) -> std::uint32_t {
                if(clip == nullptr)
                {
                    return kInvalidGpuSlot;
                }
                return ResolveClipSlot(*g, *q, *m, *clip);
            };
        }

        [[nodiscard]] std::uint32_t ResolveSkeletonSlot(fra::GpuAnimationSystem &gpu,
                                                        const ModelAsset &model)
        {
            const auto key      = SkeletonGpuKey(model.relativePath);
            const auto existing = gpu.FindSkeletonSlot(key);
            if(existing != kInvalidGpuSlot)
            {
                return existing;
            }

            const auto root = fra::FindRootJoint(model.skeleton);
            return gpu.EnsureSkeletonResident(key, fra::PackSkeleton(model.skeleton),
                                              root >= 0 ? static_cast<std::uint32_t>(root) : 0u);
        }

        /// Packs a single clip. Returns false when the clip is not resident; the caller
        /// then keeps the CPU skin for this frame. `instance` is only valid on true.
        [[nodiscard]] bool TryPackClipGpu(fra::GpuAnimInstance &instance, const ModelAsset &model,
                                          const fra::AnimationClip &clip, float timeSec, bool loop,
                                          std::uint32_t boneOffset,
                                          std::uint32_t jointCount,
                                          std::uint32_t skeletonSlot, const fra::Mat4 &modelWorld,
                                          fra::GpuAnimationSystem &gpu, GpuClipStreamQueue &misses)
        {
            const auto slot = ResolveClipSlot(gpu, misses, model, clip);
            if(slot == kInvalidGpuSlot)
            {
                return false;
            }

            instance              = {};
            instance.boneOffset   = boneOffset;
            instance.jointCount   = jointCount;
            instance.skeletonSlot = skeletonSlot;
            instance.clipA        = slot;
            instance.timeA        = timeSec;
            instance.wA           = 1.0f;
            instance.flags        = loop ? fra::GpuAnimFlags::Loop : fra::GpuAnimFlags::None;
            instance.modelWorld   = modelWorld;
            return true;
        }

        /// Packs the loco blend and the GPU-visible layers. A pose is all or nothing:
        /// if an active clip is not resident, a partial blend would sample the null
        /// header, so this returns false and the caller takes the CPU path instead.
        [[nodiscard]] bool TryPackGraphGpu(
            fra::GpuAnimInstance &instance, fra::AnimGraph &graph, const ModelAsset &model,
            std::uint32_t boneOffset, std::uint32_t jointCount, std::uint32_t skeletonSlot,
            const fra::Mat4 &modelWorld, bool loop,
            const std::function<std::uint32_t(const fra::AnimationClip *)> &clipSlot)
        {
            fra::AnimLocoGpuSample loco{};
            if(!graph.TryGetLocoGpuSample(loco))
            {
                return false;
            }

            const auto slotA = clipSlot(loco.clipA);
            if(slotA == kInvalidGpuSlot)
            {
                return false;
            }
            // Inactive channels (weight 0, or no clip) index header 0; the shader ignores them.
            const bool needB = loco.clipB != nullptr && loco.wB > 0.0f;
            const bool needC = loco.clipC != nullptr && loco.wC > 0.0f;
            const auto slotB = needB ? clipSlot(loco.clipB) : 0u;
            const auto slotC = needC ? clipSlot(loco.clipC) : 0u;
            if((needB && slotB == kInvalidGpuSlot) || (needC && slotC == kInvalidGpuSlot))
            {
                return false;
            }

            instance              = {};
            instance.boneOffset   = boneOffset;
            instance.jointCount   = jointCount;
            instance.skeletonSlot = skeletonSlot;
            instance.clipA        = slotA;
            instance.clipB        = slotB;
            instance.clipC        = slotC;
            instance.timeA        = loco.timeA;
            instance.timeB        = loco.timeB;
            instance.timeC        = loco.timeC;
            instance.wA           = loco.wA;
            instance.wB           = loco.wB;
            instance.wC           = loco.wC;
            instance.flags        = loop ? fra::GpuAnimFlags::Loop : fra::GpuAnimFlags::None;
            instance.modelWorld   = modelWorld;

            fra::AnimLayerGpuSlots layers{};
            if(graph.TryGetLayerGpuSlots(layers))
            {
                // Layers reported active have weight > 0, so their clip must be resident.
                if(layers.masked.active && layers.masked.clip != nullptr)
                {
                    const auto maskSlot = clipSlot(layers.masked.clip);
                    if(maskSlot == kInvalidGpuSlot)
                    {
                        return false;
                    }
                    instance.clipMask   = maskSlot;
                    instance.timeMask   = layers.masked.time;
                    instance.weightMask = layers.masked.weight;
                    instance.flags |= fra::GpuAnimFlags::MaskedOverlay;
                }
                if(layers.additive.active && layers.additive.clip != nullptr)
                {
                    const auto addSlot = clipSlot(layers.additive.clip);
                    if(addSlot == kInvalidGpuSlot)
                    {
                        return false;
                    }
                    instance.clipAdd   = addSlot;
                    instance.timeAdd   = layers.additive.time;
                    instance.weightAdd = layers.additive.weight;
                    instance.flags |= fra::GpuAnimFlags::Additive;
                }
            }

            return true;
        }
    } // namespace

    AnimationSystem::AnimationSystem(const skr::Arc<fr::Registry> &registry,
                                     const skr::Arc<fra::Renderer> &renderer,
                                     const skr::Arc<AssetRegistry> &assets,
                                     const skr::Arc<Scene> &scene,
                                     const skr::Arc<SceneSimulationState> &simulation,
                                     const skr::Arc<fra::WindowOptions> &options,
                                     const skr::Arc<AnimationController> &controller,
                                     const skr::Arc<AnimationEventRouter> &eventRouter,
                                     const skr::Arc<AnimationEvents> &events,
                                     const skr::Arc<skr::Logger<AnimationSystem>> &logger)
        : System(registry), mRenderer(renderer), mAssets(assets), mScene(scene),
          mSimulation(simulation), mOptions(options), mController(controller),
          mEventRouter(eventRouter), mEvents(events), mLogger(logger)
    {
    }

    const fra::AnimationClip *AnimationSystem::resolveClip(const ModelAsset &model,
                                                           const std::string &clipName) const
    {
        if(model.clips.empty())
        {
            return nullptr;
        }

        if(clipName.empty())
        {
            return &model.clips.front();
        }

        // Exact match via a per-model index first (O(1)); substring scan stays as
        // compat fallback. Every hit is self-validating (pointed clip name must
        // match) so a model reload reusing the same address can never return a
        // stale clip — at worst the index rebuilds below.
        {
            std::lock_guard lock(mClipIndexMutex);
            auto &index = mClipIndex[&model];
            const auto *begin = model.clips.data();
            const auto *end   = begin + model.clips.size();
            const bool rangeValid =
                !index.empty() && index.size() == model.clips.size() &&
                index.begin()->second >= begin && index.begin()->second < end &&
                index.begin()->second->name == index.begin()->first;
            if(!rangeValid)
            {
                index.clear();
                index.reserve(model.clips.size());
                for(const auto &clip : model.clips)
                {
                    index.emplace(clip.name, &clip);
                }
            }
            if(const auto it = index.find(clipName);
               it != index.end() && it->second >= begin && it->second < end &&
               it->second->name == clipName)
            {
                return it->second;
            }
        }

        for(const auto &clip : model.clips)
        {
            if(clip.name.find(clipName) != std::string::npos)
            {
                return &clip;
            }
        }

        return &model.clips.front();
    }

    fra::Vec3 AnimationSystem::cameraPosition() const
    {
        if(mScene->IsUsingEditorCamera())
        {
            return mScene->GetEditorCamera().transform.position;
        }
        if(mScene->IsUsingPreviewCamera())
        {
            return mScene->GetPreviewCamera().transform.position;
        }

        fra::Vec3 position = mScene->GetEditorCamera().transform.position;
        fr::Entity primary = fr::NullEntity;
        fr::Entity first   = fr::NullEntity;

        mRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, CameraComponent &camera) {
                if(first == fr::NullEntity)
                {
                    first = entity;
                }
                if(camera.primary)
                {
                    primary = entity;
                }
            });

        const fr::Entity chosen = primary != fr::NullEntity ? primary : first;
        if(chosen != fr::NullEntity && !mRegistry->TryGetComponents<WorldTransformComponent>(
                                           chosen, [&](const WorldTransformComponent &world) {
                                               position = fra::Vec3(world.matrix[3]);
                                           }))
        {
            position = fra::Vec3(TransformUtil::GetWorldMatrix(*mRegistry, chosen)[3]);
        }

        return position;
    }

    bool AnimationSystem::consumeAnimationTick(float deltaTime, AnimatorComponent &animator,
                                               const fra::Vec3 &actorPosition,
                                               const fra::Vec3 &cameraPos, bool ticking,
                                               float &outAdvanceDt)
    {
        outAdvanceDt = 0.0f;
        if(!ticking)
        {
            return false;
        }
        if(!mOptions || !fra::HasFlag(mOptions->animFlags, fra::AnimFlags::Lod))
        {
            outAdvanceDt = animator.lodAccum + deltaTime;
            animator.lodAccum = 0.0f;
            return true;
        }

        const float dist = fra::Length(actorPosition - cameraPos);
        fra::UpdateAnimLodTier(*mOptions, animator.lodTier, dist);
        const float hz = fra::AnimLodHz(*mOptions, animator.lodTier);
        return detail::ConsumeAnimationTick(animator.lodAccum, deltaTime, hz, outAdvanceDt);
    }

    void AnimationSystem::assignBonePalettes()
    {
        struct Pending
        {
            fr::Entity entity;
            std::uint32_t jointCount;
            const ModelAsset *model;
        };
        std::vector<Pending> pending;

        const auto clearPalette = [](AnimatorComponent &animator) {
            animator.boneOffset = fra::kNoSkin;
            animator.boneCount  = 0;
            animator.bonePaletteSource.clear();
        };

        // Pass 1: keep the ranges live animators still own; collect the ones needing a range.
        mBonePalette.BeginFrame();
        mRegistry->CreateMutation()->Each([&](fr::Entity entity, AnimatorComponent &animator) {
            const ModelAsset *model =
                animator.modelSource.empty() ? nullptr : mAssets->FindModel(animator.modelSource);
            const std::uint32_t jointCount =
                model != nullptr && model->skinned ? model->skeleton.JointCount() : 0;
            if(jointCount == 0)
            {
                clearPalette(animator);
                return;
            }
            if(animator.boneOffset != fra::kNoSkin &&
               animator.bonePaletteSource == model->relativePath &&
               mBonePalette.Retain(animator.boneOffset, jointCount, entity))
            {
                animator.boneCount = jointCount;
                return;
            }
            // New animator, model switch, or a range it does not own (cloned component, or the
            // entity id was recycled after Stop restored the edit scene).
            clearPalette(animator);
            pending.push_back(Pending {entity, jointCount, model});
        });

        // Free ranges of destroyed entities / removed animators before allocating, so a Stop
        // restore (every animator re-created at once) reuses the ranges it just released.
        mBonePalette.EndFrame();

        // Pass 2: allocate.
        std::vector<fra::Mat4> bindPose;
        std::size_t failed = 0;
        for(const auto &request : pending)
        {
            const auto offset = mBonePalette.Acquire(request.jointCount, request.entity);
            if(!offset)
            {
                ++failed;
                continue;
            }
            mRegistry->TryGetComponents<AnimatorComponent>(
                request.entity, [&](AnimatorComponent &animator) {
                    animator.boneOffset        = *offset;
                    animator.boneCount         = request.jointCount;
                    animator.bonePaletteSource = request.model->relativePath;
                });
            // A reused range still holds its previous owner's pose: start from the identity
            // palette, like a never-used range, until this animator uploads its own pose.
            bindPose.assign(request.jointCount, fra::Mat4(1.0f));
            mRenderer->UploadBoneMatrixUploads(*offset, bindPose);
        }

        if(failed > 0)
        {
            if(!mBonePaletteFullReported)
            {
                mLogger->LogWarning(
                    "Bone palette full ({} / {} matrices in use): {} skinned animator(s) render "
                    "in bind pose until ranges are freed",
                    mBonePalette.UsedCount(), mBonePalette.Capacity(), failed);
                mBonePaletteFullReported = true;
            }
        }
        else
        {
            mBonePaletteFullReported = false;
        }
    }

    void AnimationSystem::preloadModelClips(fra::GpuAnimationSystem &gpu, const ModelAsset &model)
    {
        const auto sampleCapacity = gpu.GetBakeSampleCapacity();
        const std::size_t count   = std::min(model.clips.size(), model.bakedClips.size());

        for(std::size_t i = 0; i < count; ++i)
        {
            const auto &clip = model.clips[i];
            const auto &bake = model.bakedClips[i];
            if(bake.Empty())
            {
                continue;
            }

            const auto samples = static_cast<std::uint64_t>(bake.frameCount) * bake.jointCount;
            if(!ClipFitsPool(bake, sampleCapacity))
            {
                // Configuration error: a retry cannot succeed. Report it once and move on.
                const auto reportKey = model.relativePath + "/" + clip.name;
                if(mGpuOversizeReported.insert(reportKey).second)
                {
                    mLogger->LogError("GPU anim: clip '{}' needs {} samples, the pool holds {}. "
                                      "Raise gpuAnimBakeBytes or shorten the bake.",
                                      reportKey, samples, sampleCapacity);
                }
                continue;
            }

            const auto key = ClipGpuKey(model.relativePath, clip.name);
            if(gpu.FindClipSlot(key) != kInvalidGpuSlot)
            {
                continue;
            }

            // Ensure would evict here (staging is closed). A clip nobody plays yet must not
            // push out another one, so whatever does not fit is streamed on first use.
            fra::GpuAnimDebugSnapshot snap;
            gpu.CaptureDebugSnapshot(snap);
            if(snap.residentClips >= snap.maxClips)
            {
                break;
            }
            if(CanPreloadGpuClip(samples, snap.residentClips, snap.maxClips, snap.largestFreeRun))
            {
                (void)gpu.EnsureClipResident(key, bake);
            }
        }
    }

    bool AnimationSystem::pinModelSkeleton(fra::GpuAnimationSystem &gpu, const ModelAsset &model)
    {
        const auto slot = ResolveSkeletonSlot(gpu, model);
        if(slot == kInvalidGpuSlot)
        {
            return false;
        }
        gpu.PinSkeletonSlot(slot, true);
        return true;
    }

    void AnimationSystem::prepareLoadedModels(fra::GpuAnimationSystem &gpu)
    {
        const auto skinned = mAssets->GetSkinnedModelsWithClips();
        const auto now     = std::chrono::steady_clock::now();

        std::unordered_set<std::string> live;
        live.reserve(skinned.size());
        for(const auto *model: skinned)
        {
            if(model == nullptr || model->bakedClips.empty())
            {
                continue;
            }
            live.insert(model->relativePath);
            if(mGpuPinnedModels.contains(model->relativePath))
            {
                continue;
            }

            // A new model has no entry and is attempted at once. Models that failed
            // (skeleton atlas full) are retried once per interval, not every frame.
            const auto [it, isNew] = mGpuPinRetryAt.try_emplace(model->relativePath, now);
            if(!isNew && now < it->second)
            {
                continue;
            }

            if(isNew)
            {
                preloadModelClips(gpu, *model);
            }
            if(pinModelSkeleton(gpu, *model))
            {
                mGpuPinnedModels.insert(model->relativePath);
                mGpuPinRetryAt.erase(it);
            }
            else
            {
                if(isNew)
                {
                    mLogger->LogWarning("GPU anim: no skeleton slot for '{}' ({} resident). Its "
                                        "actors skin on the CPU; raise gpuAnimSkeletonCapacity.",
                                        model->relativePath, gpu.GetResidentSkeletonCount());
                }
                it->second = now + kGpuPinRetryInterval;
            }
        }

        for(auto it = mGpuPinnedModels.begin(); it != mGpuPinnedModels.end();)
        {
            if(!live.contains(*it))
            {
                it = mGpuPinnedModels.erase(it);
            }
            else
            {
                ++it;
            }
        }
        std::erase_if(mGpuPinRetryAt,
                      [&live](const auto &entry) { return !live.contains(entry.first); });
    }

    void AnimationSystem::streamQueuedGpuClips(fra::GpuAnimationSystem &gpu)
    {
        auto requests = mGpuMisses.Take(kMaxGpuStreamsPerFrame);
        if(requests.empty())
        {
            return;
        }

        std::vector<GpuClipStreamQueue::Request> retry;
        for(auto &request: requests)
        {
            const auto *model = mAssets->FindModel(request.model);
            if(model == nullptr)
            {
                continue; // Model unloaded since the miss: drop the request.
            }
            const auto clipIt =
                std::find_if(model->clips.begin(), model->clips.end(),
                             [&request](const fra::AnimationClip &clip) {
                                 return clip.name == request.clip;
                             });
            if(clipIt == model->clips.end())
            {
                continue;
            }
            const auto *bake = model->BakedClipFor(*clipIt);
            if(bake == nullptr || bake->Empty())
            {
                continue;
            }

            const auto key = ClipGpuKey(model->relativePath, clipIt->name);
            if(gpu.FindClipSlot(key) != kInvalidGpuSlot)
            {
                continue; // Already placed by an earlier request or by preloading.
            }
            // Eviction is allowed here (staging is closed). A refusal, such as a
            // leased victim, is retried on a later frame.
            if(gpu.EnsureClipResident(key, *bake) == kInvalidGpuSlot)
            {
                retry.push_back(std::move(request));
            }
        }
        mGpuMisses.Requeue(std::move(retry));
    }

    void AnimationSystem::reportGpuCache(fra::GpuAnimationSystem &gpu)
    {
        const auto now = std::chrono::steady_clock::now();
        if(now < mNextCacheReport)
        {
            return;
        }
        mNextCacheReport = now + kGpuCacheReportInterval;

        fra::GpuAnimDebugSnapshot snap;
        gpu.CaptureDebugSnapshot(snap);
        const auto &c = snap.cache;
        const auto &p = mPrevCacheCounters;

        // Counters are session-wide and a pass rebuild resets them: never let a
        // delta wrap around.
        const auto delta = [](std::uint64_t now64, std::uint64_t prev) {
            return now64 >= prev ? now64 - prev : now64;
        };
        const auto evicted   = delta(c.evictions, p.evictions);
        const auto noHeader  = delta(c.rejectedNoHeader, p.rejectedNoHeader);
        const auto pinned    = delta(c.rejectedPinned, p.rejectedPinned);
        const auto noSpace   = delta(c.rejectedNoSpace, p.rejectedNoSpace);
        const auto fragment  = delta(c.rejectedFragmented, p.rejectedFragmented);
        const auto tooLarge  = delta(c.rejectedTooLarge, p.rejectedTooLarge);
        const auto invalid   = delta(c.rejectedInvalid, p.rejectedInvalid);

        // Busy (every candidate is leased by a frame in flight) is routine unless clips are
        // still waiting: then the clips on screen exceed the cache and their actors skin on the
        // CPU. noHeader means that every header is pinned, so nothing can ever be evicted.
        const auto waiting    = mGpuMisses.Size();
        const auto busy       = waiting != 0 ? delta(c.rejectedBusy, p.rejectedBusy) : 0;
        const auto actionable =
            evicted + noHeader + busy + pinned + noSpace + fragment + tooLarge + invalid;
        mPrevCacheCounters = c;

        if(actionable != 0)
        {
            mLogger->LogWarning("GPU anim cache (last {} s): evicted {}, rejected pinned {} "
                                "noSpace {} fragmented {} tooLarge {} invalid {} noHeader {} busy {}; "
                                "resident {}/{} clips, pool free {}/{} samples, largest run {}, "
                                "queued misses {}",
                                kCacheWindowSeconds, evicted, pinned, noSpace, fragment, tooLarge,
                                invalid, noHeader, busy, snap.residentClips, snap.maxClips,
                                snap.sampleFree, snap.sampleCapacity, snap.largestFreeRun,
                                waiting);
        }
    }

    void AnimationSystem::ServiceGpuStreaming()
    {
        auto &gpu = fra::Advanced(*mRenderer).GpuAnimation();
        prepareLoadedModels(gpu);
        streamQueuedGpuClips(gpu);
        reportGpuCache(gpu);
    }

    void AnimationSystem::enqueueEvents(fr::Entity entity, PendingAnimEvents &&pending)
    {
        if(pending.Empty())
        {
            return;
        }
        pending.entity = mRegistry->HandleOf(entity);
        mPendingEvents.push(std::move(pending));
    }

    void AnimationSystem::drainEvents()
    {
        // Gameplay interrupted these before the frame's evaluation, so they go first.
        if(mController)
        {
            for(const auto &ended: mController->TakeEndedOneShots())
            {
                if(mEvents)
                {
                    mEvents->QueueOneShotEnd(ended.entity, ended.clip, ended.interrupted);
                }
            }
        }

        PendingAnimEvents entry;
        while(mPendingEvents.try_pop(entry))
        {
            if(!mRegistry->IsAlive(entry.entity))
            {
                continue;
            }
            if(mEvents)
            {
                if(!entry.stateTo.empty())
                {
                    mEvents->QueueStateChange(entry.entity, entry.stateFrom, entry.stateTo);
                }
                for(const auto &event: entry.events)
                {
                    mEvents->QueueEvent(entry.entity, event.name, event.timeSec,
                                        event.clip != nullptr ? std::string_view{event.clip->name}
                                                              : std::string_view{});
                }
                if(!entry.endedOneShot.empty())
                {
                    mEvents->QueueOneShotEnd(entry.entity, entry.endedOneShot, false);
                }
                if(!entry.endedClip.empty())
                {
                    mEvents->QueueClipEnd(entry.entity, entry.endedClip);
                }
            }
            if(!mEventRouter || entry.events.empty())
            {
                continue;
            }
            mRegistry->TryGetComponents<AnimatorComponent>(
                entry.entity.entity, [&](AnimatorComponent &animator) {
                    mEventRouter->Dispatch(entry.entity.entity, animator, entry.events);
                });
        }

        if(mEvents)
        {
            // Edit mode previews clips too. A game pause still delivers what gameplay caused.
            mEvents->Publish(mSimulation->IsPlaying());
        }
    }

    void AnimationSystem::Update(float deltaTime)
    {
        const bool animLod     = mOptions && fra::HasFlag(mOptions->animFlags, fra::AnimFlags::Lod);
        const fra::Vec3 camPos = animLod ? cameraPosition() : fra::Vec3(0.0f);

        auto &gpu = fra::Advanced(*mRenderer).GpuAnimation();
        gpu.SetEnabled(false);

        if(mController)
        {
            mController->PruneMissingAnimators();
        }

        assignBonePalettes();

        mRegistry->CreateMutation()->EachAsync([this, deltaTime, camPos,
                                                animLod](fr::Entity entity, TransformComponent &,
                                                         AnimatorComponent &animator) {
            auto &gpu           = fra::Advanced(*mRenderer).GpuAnimation();
            animator.gpuSkinned = false;

            if(animator.modelSource.empty())
            {
                animator.boneOffset = fra::kNoSkin;
                animator.boneCount  = 0;
                return;
            }

            const auto *model = mAssets->FindModel(animator.modelSource);
            if(model == nullptr || !model->skinned || model->skeleton.JointCount() == 0)
            {
                animator.boneOffset = fra::kNoSkin;
                animator.boneCount  = 0;
                return;
            }

            if(mController)
            {
                mController->SyncAnimGraph(entity, animator, *model);
            }
            auto *graph = mController ? mController->TryGetAnimGraph(entity) : nullptr;

            const bool allowPreview = !mSimulation->IsPlaying() && animator.previewInEdit;
            const bool ticking = animator.playing && (allowPreview || mSimulation->IsRunning());

            // LOD uses the committed world transform. The render inputs use the
            // current world transform after physics writeback and propagation.
            fra::Vec3 actorPos(0.0f);
            if(animLod && !mRegistry->TryGetComponents<WorldTransformComponent>(
                              entity, [&](const WorldTransformComponent &world) {
                                  actorPos = fra::Vec3(world.matrix[3]);
                              }))
            {
                actorPos = fra::Vec3(TransformUtil::GetWorldMatrix(*mRegistry, entity)[3]);
            }
            float advanceDt            = 0.0f;
            const bool mustEval =
                consumeAnimationTick(deltaTime, animator, actorPos, camPos, ticking, advanceDt);

            const auto boneOffset = animator.boneOffset;
            const auto jointCount = animator.boneCount;
            if(boneOffset == fra::kNoSkin || jointCount == 0)
            {
                return;
            }

            auto *runtime          = mController ? mController->TryGetRuntime(entity) : nullptr;
            const bool crossFading = runtime != nullptr && runtime->crossFading;

            // The layer has its own clock: the base speed (stride sync) must not affect it.
            if(runtime != nullptr && runtime->layer && mustEval && ticking)
            {
                PendingAnimEvents layerEvents;
                if(!AdvanceAnimationLayer(*runtime->layer, *model, advanceDt, &layerEvents.events))
                {
                    if(runtime->layer->oneShot)
                    {
                        layerEvents.endedOneShot = runtime->layer->clip;
                    }
                    runtime->layer.reset();
                }
                enqueueEvents(entity, std::move(layerEvents));
            }
            const auto *layer =
                runtime != nullptr && runtime->layer ? &*runtime->layer : nullptr;

            // GPU residency is decided here, on the tick. A clip that is not resident
            // yet falls back to the CPU skin this frame instead of freezing the actor.
            // PostUpdate packs the instance only for entities marked gpuSkinned.
            const bool gpuCandidate =
                animator.useGpu && !crossFading && layer == nullptr && jointCount <= fra::kGpuAnimMaxJoints;
            const auto canPlayOnGpu = [&](fra::AnimGraph *g, const fra::AnimationClip *c) {
                if(!gpuCandidate)
                {
                    return false;
                }
                const auto skeletonSlot = ResolveSkeletonSlot(gpu, *model);
                if(skeletonSlot == kInvalidGpuSlot)
                {
                    return false;
                }
                fra::GpuAnimInstance probe{};
                if(g != nullptr)
                {
                    return TryPackGraphGpu(probe, *g, *model, boneOffset, jointCount,
                                           skeletonSlot, fra::Mat4(1.0f), animator.loop,
                                           ClipSlotResolver(gpu, mGpuMisses, *model));
                }
                return c != nullptr &&
                       TryPackClipGpu(probe, *model, *c, animator.timeSec, animator.loop,
                                      boneOffset, jointCount, skeletonSlot, fra::Mat4(1.0f),
                                      gpu, mGpuMisses);
            };

            auto uploadCpuSkin = [&](std::span<const fra::Mat4> skin) {
                if(skin.empty())
                {
                    return;
                }
                mRenderer->UploadBoneMatrixUploads(boneOffset, skin);
            };

            if(graph != nullptr)
            {
                PendingAnimEvents fired;
                if(mustEval && ticking && runtime != nullptr)
                {
                    const AnimGraphInputs inputs {runtime->floats, runtime->bools,
                                                  runtime->triggers};
                    const auto step = runtime->evaluator.Tick(
                        *graph, inputs, advanceDt * animator.speed, &fired.events);
                    if(step.changed)
                    {
                        fired.stateFrom = step.from;
                        fired.stateTo   = step.to;
                    }
                    // string_view compare first: same-state frames skip the allocation.
                    const std::string_view stateName = graph->CurrentStateName();
                    if(animator.clipName != stateName)
                    {
                        animator.clipName.assign(stateName);
                    }
                }

                enqueueEvents(entity, std::move(fired));

                if(canPlayOnGpu(graph, nullptr))
                {
                    animator.gpuSkinned = true;
                    return;
                }

                if(layer != nullptr)
                {
                    uploadCpuSkin(fra::PoseToSkinMatrices(
                        model->skeleton,
                        ApplyAnimationLayer(*layer, *model, graph->SampleCurrent())));
                    return;
                }
                uploadCpuSkin(fra::PoseToSkinMatrices(model->skeleton, graph->SampleCurrent()));
                return;
            }

            const auto *clip = resolveClip(*model, animator.clipName);
            if(clip == nullptr)
            {
                return;
            }

            if(mustEval && ticking)
            {
                const float tPrev      = animator.clipTimePrev;
                const float timeBefore = animator.timeSec;
                AdvanceClipTime(animator.timeSec, clip->duration, advanceDt * animator.speed,
                                animator.loop);
                PendingAnimEvents fired;
                fra::CollectFiredClipEvents(*clip, tPrev, animator.timeSec, animator.loop,
                                            fired.events);
                if(!animator.loop && clip->duration > 0.0f && timeBefore < clip->duration &&
                   animator.timeSec >= clip->duration)
                {
                    fired.endedClip = clip->name;
                }
                enqueueEvents(entity, std::move(fired));
                animator.clipTimePrev = animator.timeSec;

                if(crossFading)
                {
                    const auto *fromClip = resolveClip(*model, runtime->fromClip);
                    if(fromClip != nullptr)
                    {
                        AdvanceClipTime(runtime->fromTimeSec, fromClip->duration,
                                        advanceDt * animator.speed, animator.loop);
                    }
                    runtime->crossFadeElapsed += advanceDt;
                    if(runtime->crossFadeElapsed >= runtime->crossFadeDuration)
                    {
                        runtime->crossFading = false;
                    }
                }
            }

            if(canPlayOnGpu(nullptr, clip))
            {
                animator.gpuSkinned = true;
                return;
            }

            std::vector<fra::Mat4> skin;
            if(crossFading)
            {
                const auto *fromClip = resolveClip(*model, runtime->fromClip);
                if(fromClip != nullptr && runtime->crossFadeDuration > 0.0f)
                {
                    const float t = std::clamp(
                        runtime->crossFadeElapsed / runtime->crossFadeDuration, 0.0f, 1.0f);
                    const auto fromPose =
                        fra::SampleClip(model->skeleton, *fromClip, runtime->fromTimeSec);
                    const auto toPose  = fra::SampleClip(model->skeleton, *clip, animator.timeSec);
                    auto blended       = fra::BlendLocalPoses(fromPose, toPose, t);
                    if(layer != nullptr)
                    {
                        blended = ApplyAnimationLayer(*layer, *model, std::move(blended));
                    }
                    skin = fra::PoseToSkinMatrices(model->skeleton, blended);
                }
                else
                {
                    skin = fra::EvaluateSkeletonPose(model->skeleton, *clip, animator.timeSec);
                    runtime->crossFading = false;
                }
            }
            else if(layer != nullptr)
            {
                skin = fra::PoseToSkinMatrices(
                    model->skeleton,
                    ApplyAnimationLayer(*layer, *model,
                                        fra::SampleClip(model->skeleton, *clip, animator.timeSec)));
            }
            else
            {
                skin = fra::EvaluateSkeletonPose(model->skeleton, *clip, animator.timeSec);
            }

            uploadCpuSkin(std::move(skin));
        });
    }

    void AnimationSystem::PostUpdate(float)
    {
        auto *gpuService = &fra::Advanced(*mRenderer).GpuAnimation();
        mRegistry->CreateQuery()->ForEachChunkAsync<AnimatorComponent, TransformComponent>(
            [this, gpuService](const fr::ChunkView &chunk) {
                auto &gpu               = *gpuService;
                const auto animatorSpan = chunk.Column<AnimatorComponent>();
                const auto entities     = chunk.Entities();

                // Reused per worker thread; capacity survives across frames.
                thread_local std::vector<fra::GpuAnimInstance> batch;
                batch.clear();
                if(batch.capacity() < chunk.size())
                {
                    batch.reserve(chunk.size());
                }

                for(std::size_t i = 0; i < chunk.size(); ++i)
                {
                    const fr::Entity entity           = entities[i];
                    const AnimatorComponent &animator = animatorSpan[i];

                    // Update already checked residency for this frame and kept the CPU
                    // skin for everything else.
                    if(!animator.gpuSkinned || animator.boneOffset == fra::kNoSkin ||
                       animator.boneCount == 0)
                    {
                        continue;
                    }

                    const auto *model = mAssets->FindModel(animator.modelSource);
                    if(model == nullptr || !model->skinned || model->skeleton.JointCount() == 0)
                    {
                        continue;
                    }

                    const std::uint32_t skeletonSlot = ResolveSkeletonSlot(gpu, *model);
                    if(skeletonSlot == kInvalidGpuSlot)
                    {
                        continue;
                    }

                    const fra::Mat4 modelWorld = TransformUtil::GetWorldMatrix(*mRegistry, entity);

                    fra::GpuAnimInstance gpuInst{};
                    bool packed = false;

                    auto *graph = mController ? mController->TryGetAnimGraph(entity) : nullptr;
                    if(graph != nullptr)
                    {
                        packed = TryPackGraphGpu(gpuInst, *graph, *model, animator.boneOffset,
                                                 animator.boneCount, skeletonSlot, modelWorld,
                                                 animator.loop,
                                                 ClipSlotResolver(gpu, mGpuMisses, *model));
                    }
                    else
                    {
                        const auto *clip = resolveClip(*model, animator.clipName);
                        if(clip != nullptr)
                        {
                            packed =
                                TryPackClipGpu(gpuInst, *model, *clip, animator.timeSec,
                                               animator.loop, animator.boneOffset,
                                               animator.boneCount, skeletonSlot, modelWorld, gpu,
                                               mGpuMisses);
                        }
                    }

                    if(packed)
                    {
                        batch.push_back(gpuInst);
                    }
                }

                if(!batch.empty())
                {
                    gpu.UploadGpuAnimInstanceUploads(batch);
                    mAnyGpuInstance.store(true, std::memory_order_relaxed);
                }
            });
    }

    void AnimationSystem::CommitGpuAnimationFrame()
    {
        auto &gpu = fra::Advanced(*mRenderer).GpuAnimation();
        gpu.SetEnabled(mAnyGpuInstance.exchange(false, std::memory_order_relaxed));
        gpu.SetCopyPrevBones(true);
        drainEvents();
    }
} // namespace FRIGGA_NAMESPACE
