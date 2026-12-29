#include <Frigga/Animation/AnimationController.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Frigga/Animation/AnimGraphDefinition.hpp"

#include <algorithm>
#include <bit>
#include <mutex>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
        constexpr std::uint64_t kFnvPrime  = 1099511628211ull;

        void HashBytes(std::uint64_t &hash, const void *data, std::size_t size)
        {
            const auto *bytes = static_cast<const unsigned char *>(data);
            for(std::size_t i = 0; i < size; ++i)
            {
                hash ^= bytes[i];
                hash *= kFnvPrime;
            }
        }

        void HashString(std::uint64_t &hash, std::string_view text)
        {
            HashBytes(hash, text.data(), text.size());
            HashBytes(hash, "|", 1);
        }

        void HashFloat(std::uint64_t &hash, float value)
        {
            const auto bits = std::bit_cast<std::uint32_t>(value);
            HashBytes(hash, &bits, sizeof(bits));
        }

        /// Allocation-free content hash mirroring AnimGraphFingerprint inputs.
        [[nodiscard]] std::uint64_t HashAnimGraph(const AnimGraphDefinition &graph,
                                                 std::string_view modelSource)
        {
            std::uint64_t hash = kFnvOffset;
            HashString(hash, modelSource);
            HashString(hash, graph.entry);
            for(const auto &param : graph.params)
            {
                HashString(hash, param.name);
                HashString(hash, param.kind);
                HashFloat(hash, param.defaultFloat);
                HashBytes(hash, &param.defaultBool, sizeof(param.defaultBool));
                HashFloat(hash, param.minValue);
                HashFloat(hash, param.maxValue);
                HashBytes(hash, &param.hasRange, sizeof(param.hasRange));
            }
            for(const auto &state : graph.states)
            {
                HashString(hash, state.name);
                HashString(hash, state.kind);
                HashString(hash, state.clip);
                HashString(hash, state.blendParam);
                HashString(hash, state.blendParamY);
                HashBytes(hash, &state.loop, sizeof(state.loop));
                HashBytes(hash, &state.syncPhase, sizeof(state.syncPhase));
                HashFloat(hash, state.playbackSpeed);
                for(const auto &sample : state.blendSamples)
                {
                    HashString(hash, sample.clip);
                    HashFloat(hash, sample.value);
                    HashFloat(hash, sample.x);
                    HashFloat(hash, sample.y);
                    HashBytes(hash, &sample.loop, sizeof(sample.loop));
                    HashFloat(hash, sample.playbackSpeed);
                }
            }
            for(const auto &transition : graph.transitions)
            {
                HashString(hash, transition.from);
                HashString(hash, transition.to);
                for(const auto &condition : transition.conditions)
                {
                    HashString(hash, condition.kind);
                    HashString(hash, condition.param);
                    HashFloat(hash, condition.threshold);
                }
                // Keeps a condition from sliding into the next transition.
                const auto conditionCount = transition.conditions.size();
                HashBytes(hash, &conditionCount, sizeof(conditionCount));
                HashBytes(hash, &transition.hasExitTime, sizeof(transition.hasExitTime));
                HashFloat(hash, transition.exitTime);
                HashFloat(hash, transition.blendDuration);
            }
            return hash;
        }

        /// Allocates only the first time a parameter is set.
        template<typename T>
        void SetParam(ParamMap<T> &params, std::string_view name, T value)
        {
            if(const auto it = params.find(name); it != params.end())
            {
                it->second = value;
                return;
            }
            params.emplace(std::string(name), value);
        }
    } // namespace

    namespace
    {
        /// Returns the runtime of @p entity, replacing one left behind by a destroyed entity
        /// that had the same (recycled) id.
        template <typename RuntimeMap>
        AnimationController::EntityRuntime &EnsureRuntimeLocked(RuntimeMap &runtimes,
                                                                fr::Entity entity,
                                                                fr::Generation generation)
        {
            auto &slot = runtimes[entity];
            if(!slot.runtime || slot.generation != generation)
            {
                slot.runtime    = std::make_unique<AnimationController::EntityRuntime>();
                slot.generation = generation;
            }
            return *slot.runtime;
        }

        template <typename RuntimeMap>
        auto *FindRuntimeLocked(RuntimeMap &runtimes, fr::Entity entity, fr::Generation generation)
        {
            const auto it = runtimes.find(entity);
            return it == runtimes.end() || it->second.generation != generation
                       ? nullptr
                       : it->second.runtime.get();
        }
    } // namespace

    AnimationController::AnimationController(
        const skr::Arc<fr::Registry> &registry, const skr::Arc<AssetRegistry> &assets,
        const skr::Arc<skr::Logger<AnimationController>> &logger)
        : mRegistry(registry), mAssets(assets), mLogger(logger)
    {
    }

    AnimatorRef AnimationController::For(fr::Entity entity)
    {
        return {*this,
                mRegistry->IsAlive(entity) ? mRegistry->HandleOf(entity) : fr::EntityHandle{}};
    }

    namespace
    {
        /// False once the graph failed to compile: the clip then drives the entity.
        [[nodiscard]] bool GraphDrives(const AnimatorComponent &animator,
                                       const AnimationController::EntityRuntime *runtime)
        {
            return animator.useAnimGraph && !animator.animGraph.states.empty() &&
                   (runtime == nullptr || runtime->animGraph || runtime->graphContentHash == 0);
        }
    } // namespace

    bool AnimationController::GoToState(fr::Entity entity, std::string_view state)
    {
        bool ok = false;
        mRegistry->TryGetComponents<AnimatorComponent>(entity, [&](AnimatorComponent &animator) {
            if(!GraphDrives(animator, TryGetRuntime(entity)) || state.empty() ||
               std::ranges::find(animator.animGraph.states, state, &AnimGraphStateDef::name) ==
                   animator.animGraph.states.end())
            {
                return;
            }
            auto &runtime = EnsureRuntime(entity);
            if(runtime.animGraph && runtime.evaluator.RequestState(state))
            {
                runtime.pendingState.clear();
            }
            else
            {
                runtime.pendingState = state;
            }
            ok = true;
        });
        return ok;
    }

    AnimatorStateInfo AnimationController::GetStateInfo(fr::Entity entity) const
    {
        AnimatorStateInfo info;
        mRegistry->TryGetComponents<AnimatorComponent>(entity, [&](AnimatorComponent &animator) {
            info.playing        = animator.playing;
            const auto *runtime = TryGetRuntime(entity);
            if(runtime != nullptr && runtime->animGraph)
            {
                info.state          = runtime->evaluator.State();
                info.previousState  = runtime->evaluator.PreviousState();
                info.normalizedTime = runtime->evaluator.NormalizedTime();
                info.elapsed        = runtime->evaluator.ElapsedSeconds();
                info.duration       = runtime->evaluator.DurationSeconds();
                info.inTransition   = runtime->evaluator.InTransition();
                return;
            }
            if(GraphDrives(animator, runtime))
            {
                info.state = animator.animGraph.entry.empty()
                                 ? animator.animGraph.states.front().name
                                 : animator.animGraph.entry;
                return;
            }

            info.state   = animator.clipName;
            info.elapsed = animator.timeSec;
            if(runtime != nullptr)
            {
                info.previousState = runtime->fromClip;
                info.inTransition  = runtime->crossFading;
            }
            const auto *model =
                animator.modelSource.empty() ? nullptr : mAssets->FindModel(animator.modelSource);
            if(model == nullptr || model->clips.empty())
            {
                return;
            }
            // Same lookup as AnimationSystem: exact name, then substring, then the first clip.
            auto clip =
                std::ranges::find(model->clips, animator.clipName, &fra::AnimationClip::name);
            if(clip == model->clips.end() && !animator.clipName.empty())
            {
                clip = std::ranges::find_if(model->clips, [&](const fra::AnimationClip &c) {
                    return c.name.find(animator.clipName) != std::string::npos;
                });
            }
            if(clip == model->clips.end())
            {
                clip = model->clips.begin();
            }
            info.state    = clip->name;
            info.duration = clip->duration;
            if(clip->duration > 0.0f)
            {
                info.normalizedTime = animator.timeSec / clip->duration;
            }
        });
        return info;
    }

    bool AnimationController::IsInState(fr::Entity entity, std::string_view state) const
    {
        return !state.empty() && GetStateInfo(entity).state == state;
    }

    AnimationController::EntityRuntime &AnimationController::EnsureRuntime(fr::Entity entity)
    {
        std::lock_guard lock(mRuntimesMutex);
        return EnsureRuntimeLocked(mRuntimes, entity, mRegistry->GetGeneration(entity));
    }

    AnimationController::EntityRuntime *AnimationController::TryGetRuntime(fr::Entity entity)
    {
        std::lock_guard lock(mRuntimesMutex);
        return FindRuntimeLocked(mRuntimes, entity, mRegistry->GetGeneration(entity));
    }

    const AnimationController::EntityRuntime *AnimationController::TryGetRuntime(
        fr::Entity entity) const
    {
        std::lock_guard lock(mRuntimesMutex);
        return FindRuntimeLocked(mRuntimes, entity, mRegistry->GetGeneration(entity));
    }

    void AnimationController::ClearRuntime(fr::Entity entity)
    {
        std::lock_guard lock(mRuntimesMutex);
        if(const auto it = mRuntimes.find(entity); it != mRuntimes.end())
        {
            const auto &[generation, runtime] = it->second;
            if(runtime && runtime->layer && runtime->layer->oneShot)
            {
                mEndedOneShots.push_back({
                    {.entity = entity, .generation = generation},
                    runtime->layer->clip,
                    !runtime->layer->finished
                });
            }
            mRuntimes.erase(it);
        }
    }

    void AnimationController::PruneMissingAnimators()
    {
        std::lock_guard lock(mRuntimesMutex);
        for(auto it = mRuntimes.begin(); it != mRuntimes.end();)
        {
            if(!it->second.runtime ||
               it->second.generation != mRegistry->GetGeneration(it->first) ||
               !mRegistry->HasComponent<AnimatorComponent>(it->first))
            {
                // Only reaches handlers if the entity lives on without its Animator.
                if(const auto &runtime = it->second.runtime;
                   runtime && runtime->layer && runtime->layer->oneShot)
                {
                    mEndedOneShots.push_back({
                        {.entity = it->first, .generation = it->second.generation},
                        runtime->layer->clip,
                        !runtime->layer->finished
                    });
                }
                it = mRuntimes.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    bool AnimationController::resolveClipName(fr::Entity entity, std::string_view requested,
                                              std::string &outClipName) const
    {
        if(!mRegistry->HasComponent<AnimatorComponent>(entity))
        {
            return false;
        }

        std::string modelSource;
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [&](AnimatorComponent &animator) { modelSource = animator.modelSource; });

        if(modelSource.empty())
        {
            return false;
        }

        const auto *model = mAssets->Resolve(mAssets->AcquireModel(modelSource));
        if(model == nullptr || model->clips.empty())
        {
            return false;
        }

        if(requested.empty())
        {
            outClipName = model->clips.front().name;
            return true;
        }

        for(const auto &clip : model->clips)
        {
            if(clip.name == requested)
            {
                outClipName = clip.name;
                return true;
            }
        }
        for(const auto &clip : model->clips)
        {
            if(clip.name.find(requested) != std::string::npos)
            {
                outClipName = clip.name;
                return true;
            }
        }
        return false;
    }

    bool AnimationController::Play(fr::Entity entity, std::string_view clipName,
                                   float crossFadeSeconds)
    {
        if(!mRegistry->HasComponent<AnimatorComponent>(entity))
        {
            return false;
        }

        bool graphDriven = false;
        mRegistry->TryGetComponents<AnimatorComponent>(entity, [&](AnimatorComponent &animator) {
            graphDriven = GraphDrives(animator, TryGetRuntime(entity));
        });
        if(graphDriven)
        {
            if(GoToState(entity, clipName))
            {
                Resume(entity);
                return true;
            }
            auto &rejected = EnsureRuntime(entity).rejectedPlays;
            if(std::ranges::find(rejected, clipName) == rejected.end())
            {
                rejected.emplace_back(clipName);
                if(mLogger)
                {
                    mLogger->LogWarning("Play('{}') ignored on entity {}: an anim graph drives it "
                                        "and has no state of that name",
                                        clipName, entity);
                }
            }
            return false;
        }

        std::string resolved;
        if(!resolveClipName(entity, clipName, resolved))
        {
            return false;
        }

        bool ok = false;
        mRegistry->TryGetComponents<AnimatorComponent>(entity, [&](AnimatorComponent &animator) {
            auto &runtime = EnsureRuntime(entity);

            const bool sameClip = animator.clipName == resolved;
            if(crossFadeSeconds > 0.0f && !sameClip && !animator.clipName.empty())
            {
                runtime.fromClip          = animator.clipName;
                runtime.fromTimeSec       = animator.timeSec;
                runtime.crossFading       = true;
                runtime.crossFadeDuration = crossFadeSeconds;
                runtime.crossFadeElapsed  = 0.0f;
            }
            else
            {
                runtime.crossFading = false;
                if(!sameClip)
                {
                    runtime.fromClip = animator.clipName;
                }
            }

            animator.clipName = resolved;
            animator.timeSec  = 0.0f;
            animator.playing  = true;
            ok                = true;
        });
        return ok;
    }

    bool AnimationController::CrossFade(fr::Entity entity, std::string_view clipName,
                                        float durationSeconds)
    {
        return Play(entity, clipName, std::max(durationSeconds, 0.0f));
    }

    bool AnimationController::PlayLayer(fr::Entity entity, std::string_view clipName,
                                        std::string_view maskName, float fadeSeconds, bool loop)
    {
        return playLayer(entity, clipName, maskName, fadeSeconds, loop, nullptr);
    }

    bool AnimationController::PlayOneShot(fr::Entity entity, std::string_view clipName,
                                          const OneShotOptions &options)
    {
        return options.speed > 0.0f &&
               playLayer(entity, clipName, options.mask, options.fadeIn, false, &options);
    }

    bool AnimationController::playLayer(fr::Entity entity, std::string_view clipName,
                                        std::string_view maskName, float fadeSeconds, bool loop,
                                        const OneShotOptions *oneShot)
    {
        std::string modelSource;
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [&](AnimatorComponent &animator) { modelSource = animator.modelSource; });
        const auto *model = modelSource.empty() ? nullptr : mAssets->FindModel(modelSource);
        const bool fullBody = oneShot != nullptr && maskName.empty();
        if(model == nullptr || (!fullBody && !model->boneMasks.contains(maskName)) ||
           std::ranges::find(model->clips, clipName, &fra::AnimationClip::name) ==
               model->clips.end())
        {
            return false;
        }

        AnimationLayer next;
        next.clip     = std::string(clipName);
        next.mask     = std::string(maskName);
        next.loop     = loop;
        next.fullBody = fullBody;
        if(oneShot != nullptr)
        {
            next.oneShot = true;
            next.speed   = oneShot->speed;
            next.fadeOut = std::max(oneShot->fadeOut, 0.0f);
        }

        auto &current     = EnsureRuntime(entity).layer;
        const bool fade   = fadeSeconds > 0.0f;
        const float rate  = fade ? 1.0f / fadeSeconds : 0.0f;
        next.weight       = fade ? 0.0f : 1.0f;
        next.fadeRate     = rate;
        if(current)
        {
            releaseOneShot(mRegistry->HandleOf(entity), *current);
        }
        if(fade && current)
        {
            next.weight = current->weight;
            if(current->mask == next.mask && current->fullBody == next.fullBody)
            {
                next.fromClip    = current->clip;
                next.fromTimeSec = current->timeSec;
                next.fromLoop    = current->loop;
                next.blend       = 0.0f;
                next.blendRate   = rate;
            }
        }
        current = std::move(next);
        return true;
    }

    void AnimationController::releaseOneShot(fr::EntityHandle entity, AnimationLayer &layer)
    {
        if(!layer.oneShot)
        {
            return;
        }
        layer.oneShot = false;
        std::lock_guard lock(mRuntimesMutex);
        mEndedOneShots.push_back({entity, layer.clip, !layer.finished});
    }

    std::vector<AnimationController::EndedOneShot> AnimationController::TakeEndedOneShots()
    {
        std::lock_guard lock(mRuntimesMutex);
        return std::exchange(mEndedOneShots, {});
    }

    void AnimationController::StopLayer(fr::Entity entity, float fadeSeconds)
    {
        auto *runtime = TryGetRuntime(entity);
        if(runtime == nullptr || !runtime->layer)
        {
            return;
        }
        releaseOneShot(mRegistry->HandleOf(entity), *runtime->layer);
        if(fadeSeconds <= 0.0f)
        {
            runtime->layer.reset();
            return;
        }
        runtime->layer->targetWeight = 0.0f;
        runtime->layer->fadeRate     = 1.0f / fadeSeconds;
    }

    void AnimationController::SetLayerSpeed(fr::Entity entity, float speed)
    {
        if(auto *runtime = TryGetRuntime(entity); runtime != nullptr && runtime->layer)
        {
            runtime->layer->speed = speed;
        }
    }

    void AnimationController::SetLayerTime(fr::Entity entity, float timeSec)
    {
        if(auto *runtime = TryGetRuntime(entity); runtime != nullptr && runtime->layer)
        {
            runtime->layer->timeSec  = std::max(timeSec, 0.0f);
            runtime->layer->finished = false;
        }
    }

    const AnimationLayer *AnimationController::GetLayer(fr::Entity entity) const
    {
        const auto *runtime = TryGetRuntime(entity);
        return runtime != nullptr && runtime->layer ? &*runtime->layer : nullptr;
    }

    void AnimationController::Stop(fr::Entity entity)
    {
        mRegistry->TryGetComponents<AnimatorComponent>(entity, [&](AnimatorComponent &animator) {
            animator.playing = false;
            animator.timeSec = 0.0f;
            if(auto *runtime = TryGetRuntime(entity))
            {
                runtime->crossFading = false;
            }
        });
    }

    void AnimationController::Pause(fr::Entity entity)
    {
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [](AnimatorComponent &animator) { animator.playing = false; });
    }

    void AnimationController::Resume(fr::Entity entity)
    {
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [](AnimatorComponent &animator) { animator.playing = true; });
    }

    void AnimationController::SetSpeed(fr::Entity entity, float speed)
    {
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [speed](AnimatorComponent &animator) { animator.speed = speed; });
    }

    void AnimationController::SetLoop(fr::Entity entity, bool loop)
    {
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [loop](AnimatorComponent &animator) { animator.loop = loop; });
    }

    void AnimationController::SetTime(fr::Entity entity, float timeSec)
    {
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [timeSec](AnimatorComponent &animator) { animator.timeSec = timeSec; });
    }

    void AnimationController::SetFloat(fr::Entity entity, std::string_view name, float value)
    {
        SetParam(EnsureRuntime(entity).floats, name, value);
    }

    void AnimationController::SetBool(fr::Entity entity, std::string_view name, bool value)
    {
        SetParam(EnsureRuntime(entity).bools, name, value);
    }

    void AnimationController::SetTrigger(fr::Entity entity, std::string_view name)
    {
        SetParam(EnsureRuntime(entity).triggers, name, true);
    }

    void AnimationController::ResetTrigger(fr::Entity entity, std::string_view name)
    {
        if(auto *runtime = TryGetRuntime(entity))
        {
            if(const auto it = runtime->triggers.find(name); it != runtime->triggers.end())
            {
                it->second = false;
            }
        }
    }

    float AnimationController::GetFloat(fr::Entity entity, std::string_view name,
                                        float fallback) const
    {
        const auto *runtime = TryGetRuntime(entity);
        if(runtime == nullptr)
        {
            return fallback;
        }
        const auto it = runtime->floats.find(name);
        return it == runtime->floats.end() ? fallback : it->second;
    }

    bool AnimationController::GetBool(fr::Entity entity, std::string_view name, bool fallback) const
    {
        const auto *runtime = TryGetRuntime(entity);
        if(runtime == nullptr)
        {
            return fallback;
        }
        const auto it = runtime->bools.find(name);
        return it == runtime->bools.end() ? fallback : it->second;
    }

    bool AnimationController::ConsumeTrigger(fr::Entity entity, std::string_view name)
    {
        auto *runtime = TryGetRuntime(entity);
        if(runtime == nullptr)
        {
            return false;
        }
        const auto it = runtime->triggers.find(name);
        if(it == runtime->triggers.end() || !it->second)
        {
            return false;
        }
        it->second = false;
        return true;
    }

    std::string_view AnimationController::GetState(fr::Entity entity) const
    {
        if(const auto *runtime = TryGetRuntime(entity);
           runtime != nullptr && runtime->animGraph)
        {
            return runtime->animGraph->CurrentStateName();
        }

        std::string_view state {};
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [&](AnimatorComponent &animator) { state = animator.clipName; });
        return state;
    }

    bool AnimationController::IsPlaying(fr::Entity entity) const
    {
        bool playing = false;
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [&](AnimatorComponent &animator) { playing = animator.playing; });
        return playing;
    }

    bool AnimationController::IsCrossFading(fr::Entity entity) const
    {
        const auto *runtime = TryGetRuntime(entity);
        return runtime != nullptr && runtime->crossFading;
    }

    void AnimationController::SyncAnimGraph(fr::Entity entity, const AnimatorComponent &animator,
                                            const ModelAsset &model)
    {
        std::lock_guard lock(mRuntimesMutex);
        auto &runtime = EnsureRuntimeLocked(mRuntimes, entity, mRegistry->GetGeneration(entity));
        if(!animator.useAnimGraph || animator.animGraph.states.empty())
        {
            runtime.animGraph.reset();
            runtime.evaluator = {};
            runtime.graphFingerprint.clear();
            runtime.graphContentHash = 0;
            runtime.pendingState.clear();
            return;
        }

        // Content hash first (no allocation): the full fingerprint below builds
        // strings with std::to_string per state/transition every frame.
        const std::uint64_t contentHash = HashAnimGraph(animator.animGraph, model.relativePath);
        if(runtime.animGraph && runtime.graphContentHash == contentHash)
        {
            return;
        }

        const auto fingerprint = AnimGraphFingerprint(animator.animGraph, model.relativePath);
        if(runtime.animGraph && runtime.graphFingerprint == fingerprint)
        {
            runtime.graphContentHash = contentHash;
            return;
        }

        auto compiled = CompileAnimGraphProgram(animator.animGraph, model);
        if(!compiled)
        {
            runtime.animGraph.reset();
            runtime.evaluator = {};
            runtime.graphFingerprint.clear();
            runtime.graphContentHash = contentHash;
            runtime.pendingState.clear();
            return;
        }

        runtime.animGraph        = std::move(compiled->graph);
        runtime.evaluator        = std::move(compiled->evaluator);
        runtime.graphFingerprint = fingerprint;
        runtime.graphContentHash = contentHash;
        if(!runtime.pendingState.empty())
        {
            (void)runtime.evaluator.RequestState(runtime.pendingState);
            runtime.pendingState.clear();
        }

        for(const auto &[name, value] : runtime.floats)
        {
            runtime.animGraph->SetFloat(name, value);
        }
        for(const auto &[name, value] : runtime.bools)
        {
            runtime.animGraph->SetBool(name, value);
        }
        for(const auto &param : animator.animGraph.params)
        {
            if(param.kind == "Float" && !runtime.floats.contains(param.name))
            {
                runtime.floats[param.name] = param.defaultFloat;
                runtime.animGraph->SetFloat(param.name, param.defaultFloat);
            }
            else if(param.kind == "Bool" && !runtime.bools.contains(param.name))
            {
                runtime.bools[param.name] = param.defaultBool;
                runtime.animGraph->SetBool(param.name, param.defaultBool);
            }
        }
    }

    fra::AnimGraph *AnimationController::TryGetAnimGraph(fr::Entity entity)
    {
        auto *runtime = TryGetRuntime(entity);
        if(runtime == nullptr || !runtime->animGraph)
        {
            return nullptr;
        }
        return &*runtime->animGraph;
    }

} // namespace FRIGGA_NAMESPACE
