#include <Frigga/Animation/AnimGraphDefinition.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <format>
#include <stdexcept>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        const fra::AnimationClip *FindClip(const ModelAsset &model, std::string_view name)
        {
            if(name.empty())
            {
                return model.clips.empty() ? nullptr : &model.clips.front();
            }
            const auto it = std::ranges::find(model.clips, name, &fra::AnimationClip::name);
            return it == model.clips.end() ? nullptr : &*it;
        }

        const AnimGraphParamDef *FindParam(const AnimGraphDefinition &graph, std::string_view name,
                                           std::string_view kind)
        {
            for(const auto &param : graph.params)
            {
                // Any kind other than Bool and Trigger compiles to a float.
                const bool isFloat = param.kind != "Bool" && param.kind != "Trigger";
                if(!name.empty() && param.name == name &&
                   (kind == "Float" ? isFloat : param.kind == kind))
                {
                    return &param;
                }
            }
            return nullptr;
        }
    } // namespace

    std::string AnimGraphFingerprint(const AnimGraphDefinition &graph,
                                     std::string_view modelSource)
    {
        std::string out;
        // Single upfront reserve: this runs per entity until the controller's
        // content-hash cache settles, so avoid repeated small growths.
        std::size_t estimate = modelSource.size() + graph.entry.size() + 32;
        estimate += graph.params.size() * 64;
        for(const auto &state : graph.states)
        {
            estimate += 96 + state.blendSamples.size() * 64;
        }
        for(const auto &transition : graph.transitions)
        {
            estimate += 64 + transition.conditions.size() * 48;
        }
        out.reserve(estimate);

        const auto text = [&](std::string_view value) {
            out += value;
            out += '|';
        };
        const auto number = [&](float value) { text(std::to_string(value)); };
        const auto flag   = [&](bool value) { out += value ? '1' : '0'; };

        text(modelSource);
        text(graph.entry);
        for(const auto &param : graph.params)
        {
            text(param.name);
            text(param.kind);
            number(param.defaultFloat);
            flag(param.defaultBool);
            flag(param.hasRange);
            number(param.minValue);
            number(param.maxValue);
        }
        for(const auto &state : graph.states)
        {
            text(state.name);
            text(state.kind);
            text(state.clip);
            text(state.blendParam);
            text(state.blendParamY);
            flag(state.loop);
            flag(state.syncPhase);
            number(state.playbackSpeed);
            for(const auto &sample : state.blendSamples)
            {
                text(sample.clip);
                number(sample.value);
                number(sample.x);
                number(sample.y);
                flag(sample.loop);
                number(sample.playbackSpeed);
            }
        }
        for(const auto &transition : graph.transitions)
        {
            text(transition.from);
            text(transition.to);
            for(const auto &condition : transition.conditions)
            {
                text(condition.kind);
                text(condition.param);
                number(condition.threshold);
            }
            flag(transition.hasExitTime);
            number(transition.exitTime);
            number(transition.blendDuration);
        }
        return out;
    }

    std::vector<AnimGraphIssue> ValidateAnimGraph(const AnimGraphDefinition &graph,
                                                  const ModelAsset *model)
    {
        using Severity = AnimGraphIssueSeverity;
        std::vector<AnimGraphIssue> issues;
        const auto add = [&](Severity severity, std::string message, int state = -1,
                             int transition = -1, int param = -1) {
            issues.push_back({severity, std::move(message), state, transition, param});
        };

        const int stateCount = static_cast<int>(graph.states.size());
        if(std::ranges::all_of(graph.states, [](const auto &state) { return state.name.empty(); }))
        {
            add(Severity::Error, "The graph has no states.");
        }
        if(model != nullptr && (!model->skinned || model->skeleton.JointCount() == 0))
        {
            add(Severity::Error, "The model has no skeleton.");
        }

        for(int i = 0; i < static_cast<int>(graph.params.size()); ++i)
        {
            const auto &name = graph.params[static_cast<std::size_t>(i)].name;
            if(name.empty())
            {
                add(Severity::Warning, "A parameter has no name and is ignored.", -1, -1, i);
                continue;
            }
            const auto first = std::ranges::find(graph.params, name, &AnimGraphParamDef::name);
            if(first - graph.params.begin() != i)
            {
                add(Severity::Warning,
                    std::format("The parameter name \"{}\" is used more than once.", name), -1, -1,
                    i);
            }
        }

        for(int i = 0; i < stateCount; ++i)
        {
            const auto &state = graph.states[static_cast<std::size_t>(i)];
            if(state.name.empty())
            {
                add(Severity::Warning, "A state has no name and is ignored.", i);
                continue;
            }
            if(state.name == kAnimGraphAnyState)
            {
                add(Severity::Warning, "\"*\" is reserved for Any State; rename this state.", i);
            }
            if(FindAnimGraphStateIndex(graph, state.name) != i)
            {
                add(Severity::Warning,
                    std::format("The state name \"{}\" is used more than once.", state.name), i);
            }

            const bool blend1D = state.kind == "Blend1D";
            const bool blend2D = state.kind == "Blend2D";
            if(!blend1D && !blend2D)
            {
                if(model != nullptr && FindClip(*model, state.clip) == nullptr)
                {
                    add(Severity::Error,
                        state.clip.empty()
                            ? std::format("\"{}\" has no clip and the model has none.", state.name)
                            : std::format("\"{}\" uses the clip \"{}\", which the model does "
                                          "not have.",
                                          state.name, state.clip),
                        i);
                }
                continue;
            }

            std::size_t       usable = 0;
            const std::size_t needed = blend1D ? 2 : 3;
            for(const auto &sample : state.blendSamples)
            {
                if(model == nullptr || FindClip(*model, sample.clip) != nullptr)
                {
                    ++usable;
                }
                else
                {
                    add(Severity::Warning,
                        std::format("\"{}\" has a sample with the missing clip \"{}\".",
                                    state.name, sample.clip),
                        i);
                }
            }
            if(usable < needed)
            {
                add(Severity::Error,
                    std::format("\"{}\" needs at least {} samples with clips.", state.name, needed),
                    i);
            }
            if(FindParam(graph, state.blendParam, "Float") == nullptr ||
               (blend2D && FindParam(graph, state.blendParamY, "Float") == nullptr))
            {
                add(Severity::Warning,
                    std::format("\"{}\" needs {} to drive the blend.", state.name,
                                blend2D ? "two Float parameters" : "a Float parameter"),
                    i);
            }
        }

        if(graph.entry.empty())
        {
            if(stateCount > 0)
            {
                add(Severity::Warning, "No entry state is set; the first state is used.");
            }
        }
        else if(FindAnimGraphStateIndex(graph, graph.entry) < 0)
        {
            add(Severity::Error, std::format("The entry state \"{}\" does not exist.", graph.entry));
        }

        for(int i = 0; i < static_cast<int>(graph.transitions.size()); ++i)
        {
            const auto &transition = graph.transitions[static_cast<std::size_t>(i)];
            if(transition.from.empty() || transition.to.empty())
            {
                add(Severity::Warning, "A transition is not connected and is ignored.", -1, i);
                continue;
            }
            if(transition.from != kAnimGraphAnyState &&
               FindAnimGraphStateIndex(graph, transition.from) < 0)
            {
                add(Severity::Error,
                    std::format("A transition starts at the unknown state \"{}\".", transition.from),
                    -1, i);
            }
            if(FindAnimGraphStateIndex(graph, transition.to) < 0)
            {
                add(Severity::Error,
                    std::format("A transition goes to the unknown state \"{}\".", transition.to), -1,
                    i);
            }
            if(transition.conditions.empty() && !transition.hasExitTime)
            {
                add(Severity::Warning,
                    "This transition never fires: add a condition or an exit time.", -1, i);
            }
            for(const auto &condition : transition.conditions)
            {
                std::string_view kind;
                if(condition.kind == "FloatGreater" || condition.kind == "FloatLessEqual")
                {
                    kind = "Float";
                }
                else if(condition.kind == "BoolTrue" || condition.kind == "BoolFalse")
                {
                    kind = "Bool";
                }
                else if(condition.kind == "Trigger")
                {
                    kind = "Trigger";
                }
                else
                {
                    add(Severity::Error,
                        std::format("Unknown condition type \"{}\".", condition.kind), -1, i);
                    continue;
                }
                if(condition.param.empty())
                {
                    add(Severity::Error, "A condition has no parameter.", -1, i);
                }
                else if(FindParam(graph, condition.param, kind) == nullptr)
                {
                    add(Severity::Error,
                        std::format("A condition needs a {} parameter named \"{}\".", kind,
                                    condition.param),
                        -1, i);
                }
            }
        }

        const int entry = graph.entry.empty() ? 0 : FindAnimGraphStateIndex(graph, graph.entry);
        if(entry >= 0 && entry < stateCount)
        {
            std::vector<bool> reached(graph.states.size(), false);
            std::vector<int>  open {entry};
            reached[static_cast<std::size_t>(entry)] = true;
            const auto visit = [&](std::string_view name) {
                const int next = FindAnimGraphStateIndex(graph, name);
                if(next >= 0 && !reached[static_cast<std::size_t>(next)])
                {
                    reached[static_cast<std::size_t>(next)] = true;
                    open.push_back(next);
                }
            };
            while(!open.empty())
            {
                const auto &name = graph.states[static_cast<std::size_t>(open.back())].name;
                open.pop_back();
                for(const auto &transition : graph.transitions)
                {
                    const bool fires = !transition.conditions.empty() || transition.hasExitTime;
                    if(fires && (transition.from == name || transition.from == kAnimGraphAnyState))
                    {
                        visit(transition.to);
                    }
                }
            }
            for(int i = 0; i < stateCount; ++i)
            {
                const auto &name = graph.states[static_cast<std::size_t>(i)].name;
                if(!reached[static_cast<std::size_t>(i)] && !name.empty() &&
                   FindAnimGraphStateIndex(graph, name) == i)
                {
                    add(Severity::Warning,
                        std::format("No transition leads to \"{}\".", name), i);
                }
            }
        }
        return issues;
    }

    std::string UniqueAnimGraphParamName(const AnimGraphDefinition &graph, std::string_view base)
    {
        const std::string name {base.empty() ? "Param" : base};
        const auto taken = [&](std::string_view candidate) {
            return std::ranges::find(graph.params, candidate, &AnimGraphParamDef::name) !=
                   graph.params.end();
        };
        if(!taken(name))
        {
            return name;
        }
        for(std::size_t i = 2;; ++i)
        {
            auto candidate = std::format("{} {}", name, i);
            if(!taken(candidate))
            {
                return candidate;
            }
        }
    }

    void RenameAnimGraphParam(AnimGraphDefinition &graph, std::string_view from, std::string to)
    {
        if(from.empty() || to.empty() || from == to ||
           std::ranges::find(graph.params, to, &AnimGraphParamDef::name) != graph.params.end())
        {
            return;
        }
        // @p from may view one of the strings rewritten below.
        const std::string old {from};
        const auto rename = [&](std::string &value) {
            if(value == old)
            {
                value = to;
            }
        };
        for(auto &param : graph.params)
        {
            rename(param.name);
        }
        for(auto &transition : graph.transitions)
        {
            for(auto &condition : transition.conditions)
            {
                rename(condition.param);
            }
        }
        for(auto &state : graph.states)
        {
            rename(state.blendParam);
            rename(state.blendParamY);
        }
    }

    std::string UniqueAnimGraphStateName(const AnimGraphDefinition &graph, std::string_view base)
    {
        std::string name {base.empty() ? "State" : base};
        if(FindAnimGraphStateIndex(graph, name) < 0)
        {
            return name;
        }
        for(int i = 2; i < 1000; ++i)
        {
            auto candidate = std::format("{} {}", name, i);
            if(FindAnimGraphStateIndex(graph, candidate) < 0)
            {
                return candidate;
            }
        }
        return std::format("{}_{}", name, graph.states.size());
    }

    int FindAnimGraphStateIndex(const AnimGraphDefinition &graph, std::string_view name)
    {
        for(int i = 0; i < static_cast<int>(graph.states.size()); ++i)
        {
            if(graph.states[static_cast<std::size_t>(i)].name == name)
            {
                return i;
            }
        }
        return -1;
    }

    void RenameAnimGraphState(AnimGraphDefinition &graph, std::string_view from, std::string to)
    {
        if(from.empty() || to.empty() || from == to)
        {
            return;
        }
        if(FindAnimGraphStateIndex(graph, to) >= 0)
        {
            return;
        }
        for(auto &state : graph.states)
        {
            if(state.name == from)
            {
                state.name = to;
            }
        }
        if(graph.entry == from)
        {
            graph.entry = to;
        }
        for(auto &transition : graph.transitions)
        {
            if(transition.from == from)
            {
                transition.from = to;
            }
            if(transition.to == from)
            {
                transition.to = to;
            }
        }
    }

    void LayoutAnimGraphIfNeeded(AnimGraphDefinition &graph)
    {
        if(graph.states.empty())
        {
            return;
        }
        const bool needsLayout = std::ranges::all_of(
            graph.states, [](const AnimGraphStateDef &state) {
                return state.editorX == 0.0f && state.editorY == 0.0f;
            });
        if(!needsLayout)
        {
            return;
        }

        constexpr float kOriginX = 80.0f;
        constexpr float kOriginY = 80.0f;
        constexpr float kStepX   = 240.0f;
        constexpr float kStepY   = 140.0f;
        constexpr int   kColumns = 3;
        for(std::size_t i = 0; i < graph.states.size(); ++i)
        {
            graph.states[i].editorX =
                kOriginX + static_cast<float>(i % kColumns) * kStepX;
            graph.states[i].editorY =
                kOriginY + static_cast<float>(i / kColumns) * kStepY;
        }
    }

    void PopulateAnimGraphFromClips(AnimGraphDefinition &graph, const ModelAsset &model)
    {
        graph.states.clear();
        graph.transitions.clear();
        graph.states.reserve(model.clips.size());
        for(const auto &clip : model.clips)
        {
            AnimGraphStateDef state {};
            state.name = UniqueAnimGraphStateName(graph, clip.name);
            state.kind = "Clip";
            state.clip = clip.name;
            graph.states.push_back(std::move(state));
        }
        graph.entry = graph.states.empty() ? std::string {} : graph.states.front().name;
        for(auto &state : graph.states)
        {
            state.editorX = 0.0f;
            state.editorY = 0.0f;
        }
        LayoutAnimGraphIfNeeded(graph);
    }

    bool HasAnimGraphTransition(const AnimGraphDefinition &graph, std::string_view from,
                                std::string_view to)
    {
        return std::ranges::any_of(graph.transitions, [&](const AnimGraphTransitionDef &tr) {
            return tr.from == from && tr.to == to;
        });
    }

} // namespace FRIGGA_NAMESPACE
