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

    AnimationController::AnimationController(const skr::Arc<fr::Registry> &registry,
                                             const skr::Arc<AssetRegistry> &assets)
        : mRegistry(registry), mAssets(assets)
    {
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
        mRuntimes.erase(entity);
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
        std::string modelSource;
        mRegistry->TryGetComponents<AnimatorComponent>(
            entity, [&](AnimatorComponent &animator) { modelSource = animator.modelSource; });
        const auto *model = modelSource.empty() ? nullptr : mAssets->FindModel(modelSource);
        if(model == nullptr || !model->boneMasks.contains(maskName) ||
           std::ranges::find(model->clips, clipName, &fra::AnimationClip::name) ==
               model->clips.end())
        {
            return false;
        }

        AnimationLayer next;
        next.clip = std::string(clipName);
        next.mask = std::string(maskName);
        next.loop = loop;

        auto &current     = EnsureRuntime(entity).layer;
        const bool fade   = fadeSeconds > 0.0f;
        const float rate  = fade ? 1.0f / fadeSeconds : 0.0f;
        next.weight       = fade ? 0.0f : 1.0f;
        next.fadeRate     = rate;
        if(fade && current)
        {
            next.weight = current->weight;
            if(current->mask == next.mask)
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

    void AnimationController::StopLayer(fr::Entity entity, float fadeSeconds)
    {
        auto *runtime = TryGetRuntime(entity);
        if(runtime == nullptr || !runtime->layer)
        {
            return;
        }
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
        EnsureRuntime(entity).floats.insert_or_assign(std::string(name), value);
    }

    void AnimationController::SetBool(fr::Entity entity, std::string_view name, bool value)
    {
        EnsureRuntime(entity).bools.insert_or_assign(std::string(name), value);
    }

    void AnimationController::SetTrigger(fr::Entity entity, std::string_view name)
    {
        EnsureRuntime(entity).triggers.insert_or_assign(std::string(name), true);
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
            return;
        }

        runtime.animGraph        = std::move(compiled->graph);
        runtime.evaluator        = std::move(compiled->evaluator);
        runtime.graphFingerprint = fingerprint;
        runtime.graphContentHash = contentHash;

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
