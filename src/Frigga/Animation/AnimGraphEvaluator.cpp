#include <Frigga/Animation/AnimGraphEvaluator.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <format>
#include <stdexcept>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr float kGotoBlendSeconds = 0.2f;
        /// Accumulated frame times land slightly short of the exit time.
        constexpr float kExitTimeEpsilon = 1e-4f;

        const fra::AnimationClip *FindClip(const ModelAsset &model, std::string_view name)
        {
            if(name.empty())
            {
                return model.clips.empty() ? nullptr : &model.clips.front();
            }
            const auto it = std::ranges::find(model.clips, name, &fra::AnimationClip::name);
            return it == model.clips.end() ? nullptr : &*it;
        }

        void AddParams(fra::AnimGraphBuilder &builder, const AnimGraphDefinition &graph)
        {
            for(const auto &param : graph.params)
            {
                if(param.name.empty())
                {
                    continue;
                }
                if(param.kind == "Bool")
                {
                    builder.ParamBool(param.name, param.defaultBool);
                }
                else if(param.kind == "Trigger")
                {
                    builder.ParamTrigger(param.name);
                }
                else if(param.hasRange)
                {
                    builder.ParamFloat(param.name, param.defaultFloat, param.minValue,
                                       param.maxValue);
                }
                else
                {
                    builder.ParamFloat(param.name, param.defaultFloat);
                }
            }
        }

        /// Returns the duration of the state (the longest clip of a blend), or nullopt when the
        /// clip of a clip state is missing.
        std::optional<float> AddState(fra::AnimGraphBuilder &builder,
                                      const AnimGraphStateDef &state, const ModelAsset &model)
        {
            float duration = 0.0f;
            if(state.kind != "Blend1D" && state.kind != "Blend2D")
            {
                const auto *clip = FindClip(model, state.clip);
                if(clip == nullptr)
                {
                    return std::nullopt;
                }
                builder.State(state.name, *clip, state.loop, state.playbackSpeed);
                return clip->duration;
            }

            const bool blend1D = state.kind == "Blend1D";
            auto       samples = state.blendSamples;
            if(blend1D)
            {
                builder.Blend1DState(state.name, state.blendParam, state.syncPhase);
                // The builder rejects samples that are not ascending.
                std::ranges::stable_sort(samples, {}, &AnimGraphBlendSampleDef::value);
            }
            else
            {
                builder.Blend2DState(state.name, state.blendParam, state.blendParamY,
                                     state.syncPhase);
            }
            for(const auto &sample : samples)
            {
                const auto *clip = FindClip(model, sample.clip);
                if(clip == nullptr)
                {
                    continue;
                }
                duration = std::max(duration, clip->duration);
                if(blend1D)
                {
                    builder.AddBlendSample(sample.value, *clip, sample.loop, sample.playbackSpeed);
                }
                else
                {
                    builder.AddBlend2DSample(sample.x, sample.y, *clip, sample.loop,
                                             sample.playbackSpeed);
                }
            }
            return duration;
        }
    } // namespace

    std::optional<CompiledAnimGraph> CompileAnimGraphProgram(const AnimGraphDefinition &graph,
                                                             const ModelAsset &model)
    {
        using Kind = AnimGraphEvaluator::ConditionKind;

        if(!model.skinned || model.skeleton.JointCount() == 0 || graph.states.empty())
        {
            return std::nullopt;
        }

        const auto compileCondition = [&](const AnimGraphConditionDef &def) {
            AnimGraphEvaluator::CompiledCondition condition;
            condition.param     = def.param;
            condition.threshold = def.threshold;

            std::string_view paramKind = "Float";
            Kind             kind      = Kind::Never;
            if(def.kind == "FloatGreater")
            {
                kind = Kind::FloatGreater;
            }
            else if(def.kind == "FloatLessEqual")
            {
                kind = Kind::FloatLessEqual;
            }
            else if(def.kind == "BoolTrue")
            {
                kind      = Kind::BoolTrue;
                paramKind = "Bool";
            }
            else if(def.kind == "BoolFalse")
            {
                kind      = Kind::BoolFalse;
                paramKind = "Bool";
            }
            else if(def.kind == "Trigger")
            {
                kind      = Kind::Trigger;
                paramKind = "Trigger";
            }

            for(const auto &param : graph.params)
            {
                const bool isFloat = param.kind != "Bool" && param.kind != "Trigger";
                if(!def.param.empty() && param.name == def.param &&
                   (paramKind == "Float" ? isFloat : param.kind == paramKind))
                {
                    condition.kind         = kind;
                    condition.defaultFloat = param.defaultFloat;
                    condition.defaultBool  = param.defaultBool;
                }
            }
            return condition;
        };

        try
        {
            fra::AnimGraphBuilder builder;
            builder.SetSkeleton(&model.skeleton);
            AddParams(builder, graph);

            AnimGraphEvaluator evaluator;
            auto              &states = evaluator.mStates;
            for(const auto &def : graph.states)
            {
                if(def.name.empty())
                {
                    continue;
                }
                const auto duration = AddState(builder, def, model);
                if(!duration)
                {
                    return std::nullopt;
                }
                const bool blend = def.kind == "Blend1D" || def.kind == "Blend2D";
                states.push_back({.name        = def.name,
                                  .transitions = {},
                                  .gotoTrigger = std::format("__goto{}", states.size()),
                                  .duration    = *duration,
                                  .speed = blend ? 1.0f : std::max(def.playbackSpeed, 0.0f)});
            }
            if(states.empty())
            {
                return std::nullopt;
            }

            if(!graph.entry.empty())
            {
                builder.Entry(graph.entry);
                const int entry = evaluator.findState(graph.entry);
                if(entry < 0)
                {
                    return std::nullopt;
                }
                evaluator.mCurrent = static_cast<std::size_t>(entry);
            }

            int privateCount = 0;
            for(const auto &def : graph.transitions)
            {
                if(def.from.empty() || def.to.empty())
                {
                    continue;
                }
                const bool anyState = def.from == kAnimGraphAnyState;
                const int  to       = evaluator.findState(def.to);
                const int  from     = anyState ? -1 : evaluator.findState(def.from);
                if(to < 0 || (!anyState && from < 0))
                {
                    return std::nullopt;
                }

                std::vector<AnimGraphEvaluator::CompiledCondition> conditions;
                for(const auto &condition : def.conditions)
                {
                    conditions.push_back(compileCondition(condition));
                }

                for(int i = 0; i < static_cast<int>(states.size()); ++i)
                {
                    auto &state = states[static_cast<std::size_t>(i)];
                    // A repeated state name is never entered, the first one wins.
                    if(anyState ? i == to || evaluator.findState(state.name) != i : i != from)
                    {
                        continue;
                    }
                    auto trigger = std::format("__t{}", privateCount++);
                    builder.ParamTrigger(trigger);
                    builder.Transition(state.name, def.to, fra::AnimCondition::OnTrigger(trigger),
                                       def.blendDuration);
                    state.transitions.push_back({.to          = static_cast<std::size_t>(to),
                                                 .conditions  = conditions,
                                                 .hasExitTime = def.hasExitTime,
                                                 .exitTime    = def.exitTime,
                                                 .trigger     = std::move(trigger)});
                }
            }

            for(std::size_t to = 0; to < states.size(); ++to)
            {
                const auto &target = states[to];
                builder.ParamTrigger(target.gotoTrigger);
                for(std::size_t from = 0; from < states.size(); ++from)
                {
                    if(from != to)
                    {
                        builder.Transition(states[from].name, target.name,
                                           fra::AnimCondition::OnTrigger(target.gotoTrigger),
                                           kGotoBlendSeconds);
                    }
                }
            }

            return CompiledAnimGraph {.graph = builder.Build(), .evaluator = std::move(evaluator)};
        }
        catch(const std::exception &)
        {
            return std::nullopt;
        }
    }

    std::optional<fra::AnimGraph> CompileAnimGraph(const AnimGraphDefinition &graph,
                                                   const ModelAsset &model)
    {
        auto program = CompileAnimGraphProgram(graph, model);
        if(!program)
        {
            return std::nullopt;
        }
        return std::move(program->graph);
    }

    int AnimGraphEvaluator::findState(std::string_view name) const
    {
        const auto it = std::ranges::find(mStates, name, &CompiledState::name);
        return it == mStates.end() ? -1 : static_cast<int>(it - mStates.begin());
    }

    bool AnimGraphEvaluator::passes(const CompiledTransition &transition,
                                    const AnimGraphInputs &inputs) const
    {
        if(transition.conditions.empty() && !transition.hasExitTime)
        {
            return false;
        }
        if(transition.hasExitTime && NormalizedTime() < transition.exitTime - kExitTimeEpsilon)
        {
            return false;
        }
        return std::ranges::all_of(transition.conditions, [&](const CompiledCondition &condition) {
            const std::string_view name = condition.param;
            const auto number = [&] {
                const auto it = inputs.floats.find(name);
                return it == inputs.floats.end() ? condition.defaultFloat : it->second;
            };
            const auto flag = [&] {
                const auto it = inputs.bools.find(name);
                return it == inputs.bools.end() ? condition.defaultBool : it->second;
            };
            switch(condition.kind)
            {
            case ConditionKind::FloatGreater:
                return number() > condition.threshold;
            case ConditionKind::FloatLessEqual:
                return number() <= condition.threshold;
            case ConditionKind::BoolTrue:
                return flag();
            case ConditionKind::BoolFalse:
                return !flag();
            case ConditionKind::Trigger:
            {
                const auto it = inputs.triggers.find(name);
                return it != inputs.triggers.end() && it->second;
            }
            case ConditionKind::Never:
                break;
            }
            return false;
        });
    }

    AnimGraphStep AnimGraphEvaluator::enter(fra::AnimGraph &graph, std::size_t to,
                                            std::string_view trigger)
    {
        graph.SetTrigger(trigger);
        const std::size_t from = mCurrent;
        mPrevious              = static_cast<int>(from);
        mCurrent               = to;
        mElapsed               = 0.0f;
        return {.changed = true, .from = mStates[from].name, .to = mStates[to].name};
    }

    AnimGraphStep AnimGraphEvaluator::Tick(fra::AnimGraph &graph, const AnimGraphInputs &inputs,
                                           float dt,
                                           std::vector<fra::FiredAnimationEvent> *events)
    {
        AnimGraphStep step;
        if(mStates.empty())
        {
            return step;
        }

        // Blend states sample the graph's own values.
        for(const auto &[name, value] : inputs.floats)
        {
            graph.SetFloat(name, value);
        }
        for(const auto &[name, value] : inputs.bools)
        {
            graph.SetBool(name, value);
        }

        if(!graph.IsBlending())
        {
            if(mRequested >= 0)
            {
                const auto to = static_cast<std::size_t>(mRequested);
                mRequested    = -1;
                step          = enter(graph, to, mStates[to].gotoTrigger);
            }
            else
            {
                for(const auto &transition : mStates[mCurrent].transitions)
                {
                    if(!passes(transition, inputs))
                    {
                        continue;
                    }
                    for(const auto &condition : transition.conditions)
                    {
                        if(condition.kind == ConditionKind::Trigger)
                        {
                            if(const auto it =
                                   inputs.triggers.find(std::string_view {condition.param});
                               it != inputs.triggers.end())
                            {
                                it->second = false;
                            }
                        }
                    }
                    step = enter(graph, transition.to, transition.trigger);
                    break;
                }
                if(!step.changed)
                {
                    for(auto &[name, raised] : inputs.triggers)
                    {
                        raised = false;
                    }
                }
            }
        }

        graph.Advance(dt, events);
        mElapsed += dt;
        mInTransition = graph.IsBlending();
        return step;
    }

    bool AnimGraphEvaluator::RequestState(std::string_view state)
    {
        const int index = findState(state);
        if(index < 0)
        {
            return false;
        }
        mRequested = static_cast<std::size_t>(index) == mCurrent ? -1 : index;
        return true;
    }

    std::string_view AnimGraphEvaluator::State() const
    {
        return mStates.empty() ? std::string_view {} : std::string_view {mStates[mCurrent].name};
    }

    std::string_view AnimGraphEvaluator::PreviousState() const
    {
        return mPrevious < 0
                   ? std::string_view {}
                   : std::string_view {mStates[static_cast<std::size_t>(mPrevious)].name};
    }

    float AnimGraphEvaluator::NormalizedTime() const
    {
        if(mStates.empty())
        {
            return 0.0f;
        }
        const auto &state = mStates[mCurrent];
        return state.duration > 0.0f ? mElapsed * state.speed / state.duration : 1.0f;
    }

    bool AnimGraphEvaluator::InTransition() const
    {
        return mInTransition;
    }

    float AnimGraphEvaluator::ElapsedSeconds() const
    {
        return mElapsed;
    }

    float AnimGraphEvaluator::DurationSeconds() const
    {
        if(mStates.empty())
        {
            return 0.0f;
        }
        const auto &state = mStates[mCurrent];
        return state.speed > 0.0f ? state.duration / state.speed : 0.0f;
    }

} // namespace FRIGGA_NAMESPACE
