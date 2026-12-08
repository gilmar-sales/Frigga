#include <Frigga/ECS/Systems/AnimationSystem.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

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
#include <Freya/FreyaOptions.hpp>

#include <algorithm>
#include <atomic>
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

        /// Freya 0.56+: Find then Ensure*Resident on miss (thread-safe; free-slot
        /// fill only while instance staging is open). Never UploadSkeleton while
        /// staging — it overwrites atlas slot 0.
        [[nodiscard]] std::uint32_t ResolveClipSlot(fra::GpuAnimationSystem &gpu,
                                                    const ModelAsset &model,
                                                    const fra::AnimationClip &clip)
        {
            const auto key      = ClipGpuKey(model.relativePath, clip.name);
            const auto existing = gpu.FindClipSlot(key);
            if(existing != kInvalidGpuSlot)
            {
                return existing;
            }

            const auto *bake = model.BakedClipFor(clip);
            if(bake == nullptr || bake->Empty())
            {
                return kInvalidGpuSlot;
            }
            return gpu.EnsureClipResident(key, *bake);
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

        [[nodiscard]] bool TryPackClipGpu(fra::GpuAnimInstance &instance, const ModelAsset &model,
                                          const fra::AnimationClip &clip, float timeSec, bool loop,
                                          std::uint32_t boneOffset,
                                          std::uint32_t jointCount,
                                          std::uint32_t skeletonSlot, const glm::mat4 &modelWorld,
                                          fra::GpuAnimationSystem &gpu)
        {
            const auto slot = ResolveClipSlot(gpu, model, clip);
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

        [[nodiscard]] bool TryPackGraphGpu(
            fra::GpuAnimInstance &instance, fra::AnimGraph &graph, const ModelAsset &model,
            std::uint32_t boneOffset, std::uint32_t jointCount, std::uint32_t skeletonSlot,
            const glm::mat4 &modelWorld, bool loop,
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

            const auto slotB = loco.clipB ? clipSlot(loco.clipB) : kInvalidGpuSlot;
            const auto slotC = loco.clipC ? clipSlot(loco.clipC) : kInvalidGpuSlot;

            instance              = {};
            instance.boneOffset   = boneOffset;
            instance.jointCount   = jointCount;
            instance.skeletonSlot = skeletonSlot;
            instance.clipA        = slotA;
            instance.clipB        = slotB == kInvalidGpuSlot ? 0u : slotB;
            instance.clipC        = slotC == kInvalidGpuSlot ? 0u : slotC;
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
                if(layers.masked.active && layers.masked.clip != nullptr)
                {
                    const auto maskSlot = clipSlot(layers.masked.clip);
                    if(maskSlot != kInvalidGpuSlot)
                    {
                        instance.clipMask   = maskSlot;
                        instance.timeMask   = layers.masked.time;
                        instance.weightMask = layers.masked.weight;
                        instance.flags |= fra::GpuAnimFlags::MaskedOverlay;
                    }
                }
                if(layers.additive.active && layers.additive.clip != nullptr)
                {
                    const auto addSlot = clipSlot(layers.additive.clip);
                    if(addSlot != kInvalidGpuSlot)
                    {
                        instance.clipAdd   = addSlot;
                        instance.timeAdd   = layers.additive.time;
                        instance.weightAdd = layers.additive.weight;
                        instance.flags |= fra::GpuAnimFlags::Additive;
                    }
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
                                     const skr::Arc<fra::FreyaOptions> &options,
                                     const skr::Arc<AnimationController> &controller,
                                     const skr::Arc<AnimationEventRouter> &eventRouter)
        : System(registry), mRenderer(renderer), mAssets(assets), mScene(scene),
          mSimulation(simulation), mOptions(options), mController(controller),
          mEventRouter(eventRouter)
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

    glm::vec3 AnimationSystem::cameraPosition() const
    {
        if(mScene->IsUsingEditorCamera())
        {
            return mScene->GetEditorCamera().transform.position;
        }
        if(mScene->IsUsingPreviewCamera())
        {
            return mScene->GetPreviewCamera().transform.position;
        }

        glm::vec3 position = mScene->GetEditorCamera().transform.position;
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
                                               position = glm::vec3(world.matrix[3]);
                                           }))
        {
            position = glm::vec3(TransformUtil::GetWorldMatrix(*mRegistry, chosen)[3]);
        }

        return position;
    }

    bool AnimationSystem::consumeAnimationTick(float deltaTime, AnimatorComponent &animator,
                                               const glm::vec3 &actorPosition,
                                               const glm::vec3 &cameraPos, bool ticking,
                                               float &outAdvanceDt)
    {
        outAdvanceDt = 0.0f;
        if(!ticking)
        {
            return false;
        }
        if(!mOptions || !fra::HasFlag(mOptions->animFlags, fra::AnimFlags::Lod))
        {
            outAdvanceDt = deltaTime;
            return true;
        }

        const float dist = glm::length(actorPosition - cameraPos);
        fra::UpdateAnimLodTier(*mOptions, animator.lodTier, dist);
        const float hz = fra::AnimLodHz(*mOptions, animator.lodTier);
        if(!fra::ConsumeAnimLodTick(animator.lodAccum, deltaTime, hz))
        {
            return false;
        }

        outAdvanceDt = hz >= 1.0e5f ? deltaTime : (1.0f / std::max(hz, 1.0f));
        return true;
    }

    void AnimationSystem::ensureStableBoneOffset(AnimatorComponent &animator,
                                                 const ModelAsset &model)
    {
        const auto jointCount = model.skeleton.JointCount();
        if(jointCount == 0)
        {
            animator.boneOffset = fra::kNoSkin;
            animator.boneCount  = 0;
            animator.bonePaletteSource.clear();
            return;
        }

        if(animator.boneOffset != fra::kNoSkin && animator.boneCount == jointCount &&
           animator.bonePaletteSource == model.relativePath)
        {
            return;
        }

        animator.bonePaletteSource = model.relativePath;
        animator.boneCount         = jointCount;
        animator.boneOffset = mNextBoneOffset.fetch_add(jointCount, std::memory_order_relaxed);
    }

    void AnimationSystem::pinGpuClipsForLoadedModels(fra::GpuAnimationSystem &gpu)
    {
        const auto skinned = mAssets->GetSkinnedModelsWithClips();
        if(skinned.empty())
        {
            mGpuPinnedModels.clear();
            return;
        }

        std::unordered_set<std::string> live;
        live.reserve(skinned.size());
        for(const auto *model: skinned)
        {
            if(model == nullptr || model->bakedClips.empty())
            {
                continue;
            }
            live.insert(model->relativePath);

            if(mGpuPinnedModels.insert(model->relativePath).second)
            {
                for(std::size_t i = 0; i < model->clips.size() && i < model->bakedClips.size(); ++i)
                {
                    const auto slot = gpu.EnsureClipResident(
                        ClipGpuKey(model->relativePath, model->clips[i].name),
                        model->bakedClips[i]);
                    if(slot != kInvalidGpuSlot)
                    {
                        gpu.PinClipSlot(slot, true);
                    }
                }

                const auto skelSlot = ResolveSkeletonSlot(gpu, *model);
                if(skelSlot != kInvalidGpuSlot)
                {
                    gpu.PinSkeletonSlot(skelSlot, true);
                }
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
    }

    void AnimationSystem::enqueueEvents(fr::Entity entity,
                                        std::vector<fra::FiredAnimationEvent> &&events)
    {
        if(events.empty())
        {
            return;
        }
        mPendingEvents.emplace(mRegistry->HandleOf(entity), std::move(events));
    }

    void AnimationSystem::drainEvents()
    {
        if(!mEventRouter)
        {
            PendingAnimEvents discarded;
            while(mPendingEvents.try_pop(discarded))
            {
            }
            return;
        }

        PendingAnimEvents entry;
        while(mPendingEvents.try_pop(entry))
        {
            if(entry.events.empty() || !mRegistry->IsAlive(entry.entity))
            {
                continue;
            }
            mRegistry->TryGetComponents<AnimatorComponent>(
                entry.entity.entity, [&](AnimatorComponent &animator) {
                    mEventRouter->Dispatch(entry.entity.entity, animator, entry.events);
                });
        }
    }

    void AnimationSystem::Update(float deltaTime)
    {
        const bool animLod     = mOptions && fra::HasFlag(mOptions->animFlags, fra::AnimFlags::Lod);
        const glm::vec3 camPos = animLod ? cameraPosition() : glm::vec3(0.0f);

        auto &gpu                        = fra::Advanced(*mRenderer).GpuAnimation();
        gpu.SetEnabled(false);

        if(mController)
        {
            mController->PruneMissingAnimators();
        }

        pinGpuClipsForLoadedModels(gpu);

        mRegistry->CreateMutation()->EachAsync([this, deltaTime, camPos,
                                                animLod](fr::Entity entity, TransformComponent &,
                                                         AnimatorComponent &animator) {
            auto &gpu                        = fra::Advanced(*mRenderer).GpuAnimation();
            const std::uint32_t gpuMaxJoints = gpu.GetJointsPerClipSlot();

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
            glm::vec3 actorPos(0.0f);
            if(animLod && !mRegistry->TryGetComponents<WorldTransformComponent>(
                              entity, [&](const WorldTransformComponent &world) {
                                  actorPos = glm::vec3(world.matrix[3]);
                              }))
            {
                actorPos = glm::vec3(TransformUtil::GetWorldMatrix(*mRegistry, entity)[3]);
            }
            float advanceDt            = 0.0f;
            const bool mustEval =
                consumeAnimationTick(deltaTime, animator, actorPos, camPos, ticking, advanceDt);

            ensureStableBoneOffset(animator, *model);
            const auto boneOffset = animator.boneOffset;
            const auto jointCount = animator.boneCount;
            if(boneOffset == fra::kNoSkin || jointCount == 0)
            {
                return;
            }

            auto *runtime          = mController ? mController->TryGetRuntime(entity) : nullptr;
            const bool crossFading = runtime != nullptr && runtime->crossFading;

            const auto clipSlotFn = [&gpu, model](const fra::AnimationClip *clip) -> std::uint32_t {
                if(clip == nullptr)
                {
                    return kInvalidGpuSlot;
                }
                return ResolveClipSlot(gpu, *model, *clip);
            };

            const std::uint32_t skeletonSlot =
                (animator.useGpu && !crossFading && jointCount <= gpuMaxJoints)
                    ? ResolveSkeletonSlot(gpu, *model)
                    : kInvalidGpuSlot;
            const bool canGpu = skeletonSlot != kInvalidGpuSlot;

            auto uploadCpuSkin = [&](std::span<const glm::mat4> skin) {
                if(skin.empty())
                {
                    return;
                }
                mRenderer->UploadBoneMatrixUploads(boneOffset, skin);
            };

            if(graph != nullptr)
            {
                std::vector<fra::FiredAnimationEvent> firedEvents;
                if(mustEval && ticking)
                {
                    if(runtime != nullptr)
                    {
                        for(const auto &[name, value]: runtime->floats)
                        {
                            graph->SetFloat(name, value);
                        }
                        for(const auto &[name, value]: runtime->bools)
                        {
                            graph->SetBool(name, value);
                        }
                        for(auto &[name, raised]: runtime->triggers)
                        {
                            if(raised)
                            {
                                graph->SetTrigger(name);
                                raised = false;
                            }
                        }
                    }
                    graph->Advance(advanceDt * animator.speed, &firedEvents);
                    // string_view compare first: same-state frames skip the allocation.
                    const std::string_view stateName = graph->CurrentStateName();
                    if(animator.clipName != stateName)
                    {
                        animator.clipName.assign(stateName);
                    }
                }

                enqueueEvents(entity, std::move(firedEvents));

                if(canGpu)
                {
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
                const float tPrev = animator.clipTimePrev;
                AdvanceClipTime(animator.timeSec, clip->duration, advanceDt * animator.speed,
                                animator.loop);
                std::vector<fra::FiredAnimationEvent> firedEvents;
                fra::CollectFiredClipEvents(*clip, tPrev, animator.timeSec, animator.loop,
                                            firedEvents);
                enqueueEvents(entity, std::move(firedEvents));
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

            if(canGpu)
            {
                return;
            }

            std::vector<glm::mat4> skin;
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
                    const auto blended = fra::BlendLocalPoses(fromPose, toPose, t);
                    skin               = fra::PoseToSkinMatrices(model->skeleton, blended);
                }
                else
                {
                    skin = fra::EvaluateSkeletonPose(model->skeleton, *clip, animator.timeSec);
                    runtime->crossFading = false;
                }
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
        auto *gpuService        = &fra::Advanced(*mRenderer).GpuAnimation();
        const auto gpuMaxJoints = gpuService->GetJointsPerClipSlot();
        mRegistry->CreateQuery()->ForEachChunkAsync<AnimatorComponent, TransformComponent>(
            [this, gpuService, gpuMaxJoints](const fr::ChunkView &chunk) {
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

                    if(!animator.useGpu || animator.boneOffset == fra::kNoSkin ||
                       animator.boneCount == 0 || animator.boneCount > gpuMaxJoints)
                    {
                        continue;
                    }

                    const auto *model = mAssets->FindModel(animator.modelSource);
                    if(model == nullptr || !model->skinned || model->skeleton.JointCount() == 0)
                    {
                        continue;
                    }

                    const auto *runtime =
                        mController ? mController->TryGetRuntime(entity) : nullptr;
                    if(runtime != nullptr && runtime->crossFading)
                    {
                        continue;
                    }

                    const std::uint32_t skeletonSlot = ResolveSkeletonSlot(gpu, *model);
                    if(skeletonSlot == kInvalidGpuSlot)
                    {
                        continue;
                    }

                    const glm::mat4 modelWorld = TransformUtil::GetWorldMatrix(*mRegistry, entity);
                    const auto clipSlotFn =
                        [&gpu, model](const fra::AnimationClip *clip) -> std::uint32_t {
                        if(clip == nullptr)
                        {
                            return kInvalidGpuSlot;
                        }
                        return ResolveClipSlot(gpu, *model, *clip);
                    };

                    fra::GpuAnimInstance gpuInst{};
                    bool packed = false;

                    auto *graph = mController ? mController->TryGetAnimGraph(entity) : nullptr;
                    if(graph != nullptr)
                    {
                        packed = TryPackGraphGpu(gpuInst, *graph, *model, animator.boneOffset,
                                                 animator.boneCount, skeletonSlot, modelWorld,
                                                 animator.loop, clipSlotFn);
                    }
                    else
                    {
                        const auto *clip = resolveClip(*model, animator.clipName);
                        if(clip != nullptr)
                        {
                            packed =
                                TryPackClipGpu(gpuInst, *model, *clip, animator.timeSec,
                                               animator.loop, animator.boneOffset,
                                               animator.boneCount, skeletonSlot, modelWorld, gpu);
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
