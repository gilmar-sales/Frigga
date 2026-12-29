#include "AnimGraphEdit.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace animgraph
{
    namespace
    {
        constexpr const char *kFloatKinds[]   = {"FloatGreater", "FloatLessEqual"};
        constexpr const char *kBoolKinds[]    = {"BoolTrue", "BoolFalse"};
        constexpr const char *kTriggerKinds[] = {"Trigger"};

        bool Contains(std::span<const std::string> names, std::string_view name)
        {
            return std::ranges::find(names, name) != names.end();
        }

        /// Any kind other than Bool and Trigger compiles to a float.
        std::string_view KindOf(const fg::AnimGraphParamDef &param)
        {
            return param.kind == "Bool" || param.kind == "Trigger" ? std::string_view{param.kind}
                                                                   : std::string_view{"Float"};
        }

        std::string FloatParamFor(fg::AnimGraphDefinition &graph, std::string_view preferred,
                                  std::string_view avoid)
        {
            const fg::AnimGraphParamDef *fallback = nullptr;
            for(const auto &param: graph.params)
            {
                if(param.name.empty() || KindOf(param) != "Float" || param.name == avoid)
                {
                    continue;
                }
                if(param.name == preferred)
                {
                    return param.name;
                }
                if(fallback == nullptr)
                {
                    fallback = &param;
                }
            }
            if(fallback != nullptr)
            {
                return fallback->name;
            }
            auto name = fg::UniqueAnimGraphParamName(graph, preferred);
            graph.params.push_back({.name = name, .maxValue = 1.0f, .hasRange = true});
            return name;
        }

        void EnsureBlendParams(fg::AnimGraphDefinition &graph, int index)
        {
            const auto isFloat = [&](std::string_view name) {
                const auto *param = FindParam(graph, name);
                return param != nullptr && KindOf(*param) == "Float";
            };
            auto &state = graph.states[static_cast<std::size_t>(index)];
            if(state.kind != "Blend1D" && state.kind != "Blend2D")
            {
                return;
            }
            if(!isFloat(state.blendParam))
            {
                state.blendParam = FloatParamFor(graph, "Speed", state.blendParamY);
            }
            if(state.kind == "Blend2D" &&
               (!isFloat(state.blendParamY) || state.blendParamY == state.blendParam))
            {
                state.blendParamY = FloatParamFor(graph, "Direction", state.blendParam);
            }
        }

        std::string PushState(fg::AnimGraphDefinition &graph, fg::AnimGraphStateDef state)
        {
            graph.states.push_back(std::move(state));
            if(graph.entry.empty() || fg::FindAnimGraphStateIndex(graph, graph.entry) < 0)
            {
                graph.entry = graph.states.front().name;
            }
            return graph.states.back().name;
        }
    } // namespace

    TransitionKey KeyOf(const fg::AnimGraphDefinition &graph, int index)
    {
        if(index < 0 || index >= static_cast<int>(graph.transitions.size()))
        {
            return {};
        }
        const auto &transition = graph.transitions[static_cast<std::size_t>(index)];
        TransitionKey key{transition.from, transition.to, 0};
        for(int i = 0; i < index; ++i)
        {
            const auto &other = graph.transitions[static_cast<std::size_t>(i)];
            key.ordinal += other.from == key.from && other.to == key.to ? 1 : 0;
        }
        return key;
    }

    int IndexOf(const fg::AnimGraphDefinition &graph, const TransitionKey &key)
    {
        int ordinal = 0;
        for(int i = 0; i < static_cast<int>(graph.transitions.size()); ++i)
        {
            const auto &transition = graph.transitions[static_cast<std::size_t>(i)];
            if(transition.from == key.from && transition.to == key.to && ordinal++ == key.ordinal)
            {
                return i;
            }
        }
        return -1;
    }

    bool Selection::Has(std::string_view state) const
    {
        return Contains(states, state);
    }

    bool Selection::Has(const TransitionKey &transition) const
    {
        return std::ranges::find(transitions, transition) != transitions.end();
    }

    void Selection::Clear()
    {
        states.clear();
        transitions.clear();
    }

    void Selection::Set(std::string_view state)
    {
        std::string name{state};
        Clear();
        states.push_back(std::move(name));
    }

    void Selection::Set(TransitionKey transition)
    {
        Clear();
        transitions.push_back(std::move(transition));
    }

    void Selection::Toggle(std::string_view state)
    {
        if(std::erase(states, state) == 0)
        {
            states.emplace_back(state);
        }
    }

    void Selection::Toggle(const TransitionKey &transition)
    {
        if(std::erase(transitions, transition) == 0)
        {
            transitions.push_back(transition);
        }
    }

    void Selection::Prune(const fg::AnimGraphDefinition &graph)
    {
        std::erase_if(states, [&](const std::string &name) {
            return name != fg::kAnimGraphAnyState && fg::FindAnimGraphStateIndex(graph, name) < 0;
        });
        std::erase_if(transitions,
                      [&](const TransitionKey &key) { return IndexOf(graph, key) < 0; });
    }

    std::string AddState(fg::AnimGraphDefinition &graph, std::string_view kind, float x, float y)
    {
        fg::AnimGraphStateDef state;
        state.name      = fg::UniqueAnimGraphStateName(graph, kind == "Clip" ? "State" : "Blend");
        state.kind      = kind;
        state.editorX   = x;
        state.editorY   = y;
        const auto name = PushState(graph, std::move(state));
        EnsureBlendParams(graph, static_cast<int>(graph.states.size()) - 1);
        return name;
    }

    std::string AddClipState(fg::AnimGraphDefinition &graph, std::string_view clip, float x,
                             float y)
    {
        fg::AnimGraphStateDef state;
        state.name = fg::UniqueAnimGraphStateName(
            graph, clip == fg::kAnimGraphAnyState ? std::string_view{"State"} : clip);
        state.clip    = clip;
        state.editorX = x;
        state.editorY = y;
        return PushState(graph, std::move(state));
    }

    std::vector<std::string> AddMissingClips(fg::AnimGraphDefinition &graph,
                                             std::span<const std::string> clips, float x, float y,
                                             float stepX, float stepY)
    {
        constexpr int kColumns = 4;
        std::vector<std::string> added;
        for(const auto &clip: clips)
        {
            const bool used = std::ranges::any_of(graph.states, [&](const auto &state) {
                return (state.kind == "Clip" && state.clip == clip) ||
                       (state.kind != "Clip" &&
                        std::ranges::find(state.blendSamples, clip,
                                          &fg::AnimGraphBlendSampleDef::clip) !=
                            state.blendSamples.end());
            });
            if(used)
            {
                continue;
            }
            const auto count = static_cast<int>(added.size());
            added.push_back(AddClipState(graph, clip,
                                         x + static_cast<float>(count % kColumns) * stepX,
                                         y + static_cast<float>(count / kColumns) * stepY));
        }
        return added;
    }

    void Delete(fg::AnimGraphDefinition &graph, const Selection &selection)
    {
        std::vector<int> doomed;
        for(const auto &key: selection.transitions)
        {
            if(const int index = IndexOf(graph, key); index >= 0)
            {
                doomed.push_back(index);
            }
        }
        int index = 0;
        std::erase_if(graph.transitions, [&](const fg::AnimGraphTransitionDef &transition) {
            const bool listed = std::ranges::find(doomed, index++) != doomed.end();
            const bool from   = transition.from != fg::kAnimGraphAnyState &&
                                Contains(selection.states, transition.from);
            return listed || from || Contains(selection.states, transition.to);
        });
        std::erase_if(graph.states, [&](const fg::AnimGraphStateDef &state) {
            return Contains(selection.states, state.name);
        });
        if(Contains(selection.states, graph.entry))
        {
            graph.entry = graph.states.empty() ? std::string{} : graph.states.front().name;
        }
    }

    std::vector<std::string> Duplicate(fg::AnimGraphDefinition &graph,
                                       std::span<const std::string> states, float dx, float dy)
    {
        std::vector<std::string> from;
        std::vector<std::string> to;
        for(const auto &name: states)
        {
            const int index = fg::FindAnimGraphStateIndex(graph, name);
            if(index < 0)
            {
                continue;
            }
            auto copy = graph.states[static_cast<std::size_t>(index)];
            copy.name = fg::UniqueAnimGraphStateName(graph, copy.name);
            copy.editorX += dx;
            copy.editorY += dy;
            from.push_back(name);
            to.push_back(copy.name);
            graph.states.push_back(std::move(copy));
        }
        const auto count = graph.transitions.size();
        for(std::size_t i = 0; i < count; ++i)
        {
            auto copy        = graph.transitions[i];
            const auto start = std::ranges::find(from, copy.from);
            const auto end   = std::ranges::find(from, copy.to);
            if(start == from.end() || end == from.end())
            {
                continue;
            }
            copy.from = to[static_cast<std::size_t>(start - from.begin())];
            copy.to   = to[static_cast<std::size_t>(end - from.begin())];
            graph.transitions.push_back(std::move(copy));
        }
        return to;
    }

    const char *Message(NameError error)
    {
        switch(error)
        {
        case NameError::Empty:
            return "The name cannot be empty.";
        case NameError::Duplicate:
            return "This name is already used.";
        case NameError::Reserved:
            return "\"*\" is reserved for Any State.";
        case NameError::None:
            break;
        }
        return "";
    }

    NameError CheckStateName(const fg::AnimGraphDefinition &graph, std::string_view from,
                             std::string_view to)
    {
        if(to.empty())
        {
            return NameError::Empty;
        }
        if(to == fg::kAnimGraphAnyState)
        {
            return NameError::Reserved;
        }
        return to != from && fg::FindAnimGraphStateIndex(graph, to) >= 0 ? NameError::Duplicate
                                                                         : NameError::None;
    }

    NameError RenameState(fg::AnimGraphDefinition &graph, std::string_view from,
                          std::string_view to)
    {
        const auto error = CheckStateName(graph, from, to);
        if(error == NameError::None)
        {
            // Both may view strings of the graph that the rename rewrites.
            const std::string old{from};
            fg::RenameAnimGraphState(graph, old, std::string{to});
        }
        return error;
    }

    void SetEntry(fg::AnimGraphDefinition &graph, std::string_view state)
    {
        if(fg::FindAnimGraphStateIndex(graph, state) >= 0)
        {
            graph.entry = state;
        }
    }

    void ConvertState(fg::AnimGraphDefinition &graph, int index, std::string_view kind)
    {
        if(index < 0 || index >= static_cast<int>(graph.states.size()))
        {
            return;
        }
        auto &state = graph.states[static_cast<std::size_t>(index)];
        if(state.kind == kind)
        {
            return;
        }
        const std::string old = state.kind;
        state.kind            = kind;
        auto &samples         = state.blendSamples;
        if(kind == "Clip")
        {
            if(state.clip.empty() && !samples.empty())
            {
                state.clip = samples.front().clip;
                state.loop = samples.front().loop;
            }
            return;
        }
        if(old == "Clip")
        {
            if(samples.empty())
            {
                samples.push_back(
                    {.clip = state.clip, .loop = state.loop, .playbackSpeed = state.playbackSpeed});
            }
        }
        else if(kind == "Blend2D")
        {
            if(std::ranges::all_of(samples,
                                   [](const auto &s) { return s.x == 0.0f && s.y == 0.0f; }))
            {
                for(auto &sample: samples)
                {
                    sample.x = sample.value;
                }
            }
        }
        else if(std::ranges::all_of(samples, [](const auto &s) { return s.value == 0.0f; }))
        {
            for(auto &sample: samples)
            {
                sample.value = sample.x;
            }
        }
        EnsureBlendParams(graph, index);
    }

    void AddBlendSample(fg::AnimGraphStateDef &state, std::string_view clip)
    {
        fg::AnimGraphBlendSampleDef sample;
        sample.clip = clip;
        if(!state.blendSamples.empty())
        {
            if(state.kind == "Blend2D")
            {
                // Walk a ring of the eight directions so new points do not stack.
                constexpr float kRing[][2] = {
                    {1,  0 },
                    {0,  1 },
                    {-1, 0 },
                    {0,  -1},
                    {1,  1 },
                    {-1, 1 },
                    {-1, -1},
                    {1,  -1}
                };
                const auto taken = [&](float x, float y) {
                    return std::ranges::any_of(state.blendSamples,
                                               [&](const auto &s) { return s.x == x && s.y == y; });
                };
                sample.x = static_cast<float>(state.blendSamples.size());
                for(const auto &point: kRing)
                {
                    if(!taken(point[0], point[1]))
                    {
                        sample.x = point[0];
                        sample.y = point[1];
                        break;
                    }
                }
            }
            else
            {
                sample.value =
                    std::ranges::max(state.blendSamples, {}, &fg::AnimGraphBlendSampleDef::value)
                        .value +
                    1.0f;
            }
        }
        state.blendSamples.push_back(std::move(sample));
    }

    const char *Message(LinkError error)
    {
        switch(error)
        {
        case LinkError::Self:
            return "A state cannot transition to itself.";
        case LinkError::IntoAnyState:
            return "Any State can only be the source of a transition.";
        case LinkError::Unknown:
            return "That state does not exist.";
        case LinkError::None:
            break;
        }
        return "";
    }

    LinkError CheckTransition(const fg::AnimGraphDefinition &graph, std::string_view from,
                              std::string_view to)
    {
        if(to == fg::kAnimGraphAnyState)
        {
            return LinkError::IntoAnyState;
        }
        if(from == to)
        {
            return LinkError::Self;
        }
        if((from != fg::kAnimGraphAnyState && fg::FindAnimGraphStateIndex(graph, from) < 0) ||
           fg::FindAnimGraphStateIndex(graph, to) < 0)
        {
            return LinkError::Unknown;
        }
        return LinkError::None;
    }

    int AddTransition(fg::AnimGraphDefinition &graph, std::string_view from, std::string_view to)
    {
        if(CheckTransition(graph, from, to) != LinkError::None)
        {
            return -1;
        }
        graph.transitions.push_back({.from        = std::string{from},
                                     .to          = std::string{to},
                                     .conditions  = {},
                                     .hasExitTime = from != fg::kAnimGraphAnyState});
        return static_cast<int>(graph.transitions.size()) - 1;
    }

    std::vector<int> OutgoingTransitions(const fg::AnimGraphDefinition &graph,
                                         std::string_view state)
    {
        std::vector<int> result;
        for(int i = 0; i < static_cast<int>(graph.transitions.size()); ++i)
        {
            const auto &transition = graph.transitions[static_cast<std::size_t>(i)];
            if(transition.from == state ||
               (transition.from == fg::kAnimGraphAnyState && transition.to != state))
            {
                result.push_back(i);
            }
        }
        return result;
    }

    int MoveTransition(fg::AnimGraphDefinition &graph, std::string_view state, int position,
                       int direction)
    {
        const auto list = OutgoingTransitions(graph, state);
        const int other = position + (direction < 0 ? -1 : 1);
        if(position < 0 || position >= static_cast<int>(list.size()) || other < 0 ||
           other >= static_cast<int>(list.size()))
        {
            return -1;
        }
        const auto from  = list[static_cast<std::size_t>(position)];
        const auto to    = list[static_cast<std::size_t>(other)];
        const auto begin = graph.transitions.begin();
        // Rotating keeps the relative order of everything but the moved transition.
        if(to < from)
        {
            std::rotate(begin + to, begin + from, begin + from + 1);
        }
        else
        {
            std::rotate(begin + from, begin + from + 1, begin + to + 1);
        }
        return to;
    }

    std::string_view ParamKindFor(std::string_view conditionKind)
    {
        if(conditionKind.starts_with("Bool"))
        {
            return "Bool";
        }
        return conditionKind == "Trigger" ? "Trigger" : "Float";
    }

    std::span<const char *const> ConditionKindsFor(std::string_view paramKind)
    {
        if(paramKind == "Bool")
        {
            return kBoolKinds;
        }
        if(paramKind == "Trigger")
        {
            return kTriggerKinds;
        }
        return kFloatKinds;
    }

    const char *OperatorLabel(std::string_view conditionKind)
    {
        if(conditionKind == "FloatGreater")
        {
            return ">";
        }
        if(conditionKind == "FloatLessEqual")
        {
            return "<=";
        }
        if(conditionKind == "BoolTrue")
        {
            return "is true";
        }
        if(conditionKind == "BoolFalse")
        {
            return "is false";
        }
        return conditionKind == "Trigger" ? "is fired" : "?";
    }

    void SetConditionParam(const fg::AnimGraphDefinition &graph,
                           fg::AnimGraphConditionDef &condition, std::string_view name)
    {
        const auto *param = FindParam(graph, name);
        condition.param   = name;
        if(param == nullptr)
        {
            return;
        }
        const auto kind = KindOf(*param);
        if(ParamKindFor(condition.kind) == kind && !condition.kind.empty())
        {
            return;
        }
        condition.kind      = ConditionKindsFor(kind).front();
        condition.threshold = 0.0f;
        if(kind == "Float" && param->hasRange)
        {
            condition.threshold = (param->minValue + param->maxValue) * 0.5f;
        }
    }

    bool AddCondition(fg::AnimGraphDefinition &graph, int transition)
    {
        if(transition < 0 || transition >= static_cast<int>(graph.transitions.size()))
        {
            return false;
        }
        auto &conditions = graph.transitions[static_cast<std::size_t>(transition)].conditions;
        const fg::AnimGraphParamDef *chosen = nullptr;
        for(const auto &param: graph.params)
        {
            if(param.name.empty())
            {
                continue;
            }
            if(chosen == nullptr)
            {
                chosen = &param;
            }
            if(std::ranges::find(conditions, param.name, &fg::AnimGraphConditionDef::param) ==
               conditions.end())
            {
                chosen = &param;
                break;
            }
        }
        if(chosen == nullptr)
        {
            return false;
        }
        fg::AnimGraphConditionDef condition;
        condition.kind.clear();
        SetConditionParam(graph, condition, chosen->name);
        conditions.push_back(std::move(condition));
        return true;
    }

    void RemoveCondition(fg::AnimGraphDefinition &graph, int transition, int condition)
    {
        if(transition < 0 || transition >= static_cast<int>(graph.transitions.size()))
        {
            return;
        }
        auto &conditions = graph.transitions[static_cast<std::size_t>(transition)].conditions;
        if(condition >= 0 && condition < static_cast<int>(conditions.size()))
        {
            conditions.erase(conditions.begin() + condition);
        }
    }

    std::string ConditionText(const fg::AnimGraphConditionDef &condition)
    {
        const std::string_view name =
            condition.param.empty() ? std::string_view{"(no parameter)"} : condition.param;
        if(condition.kind == "FloatGreater" || condition.kind == "FloatLessEqual")
        {
            return std::format("{} {} {:.2f}", name, OperatorLabel(condition.kind),
                               condition.threshold);
        }
        if(condition.kind == "BoolFalse")
        {
            return std::format("not {}", name);
        }
        return std::string{name};
    }

    std::string ExitTimeText(float exitTime)
    {
        return std::format("exit {}%", std::lround(exitTime * 100.0f));
    }

    std::string TransitionSummary(const fg::AnimGraphTransitionDef &transition)
    {
        const auto &conditions = transition.conditions;
        const auto total = static_cast<int>(conditions.size()) + (transition.hasExitTime ? 1 : 0);
        if(total == 0)
        {
            return "never";
        }
        auto text = conditions.empty() ? ExitTimeText(transition.exitTime)
                                       : ConditionText(conditions.front());
        if(total > 1)
        {
            text += std::format(" +{}", total - 1);
        }
        return text;
    }

    bool NeverFires(const fg::AnimGraphTransitionDef &transition)
    {
        return transition.conditions.empty() && !transition.hasExitTime;
    }

    bool Holds(const fg::AnimGraphConditionDef &condition, float value)
    {
        if(condition.kind == "FloatGreater")
        {
            return value > condition.threshold;
        }
        if(condition.kind == "FloatLessEqual")
        {
            return value <= condition.threshold;
        }
        if(condition.kind == "BoolFalse")
        {
            return value == 0.0f;
        }
        return value != 0.0f;
    }

    const fg::AnimGraphParamDef *FindParam(const fg::AnimGraphDefinition &graph,
                                           std::string_view name)
    {
        const auto it = std::ranges::find(graph.params, name, &fg::AnimGraphParamDef::name);
        return name.empty() || it == graph.params.end() ? nullptr : &*it;
    }

    std::string AddParam(fg::AnimGraphDefinition &graph, std::string_view kind)
    {
        fg::AnimGraphParamDef param;
        param.kind = kind;
        param.name = fg::UniqueAnimGraphParamName(graph, kind);
        if(kind == "Float")
        {
            param.hasRange = true;
        }
        graph.params.push_back(param);
        return param.name;
    }

    NameError RenameParam(fg::AnimGraphDefinition &graph, std::string_view from,
                          std::string_view to)
    {
        if(to.empty())
        {
            return NameError::Empty;
        }
        if(from == to)
        {
            return NameError::None;
        }
        if(FindParam(graph, to) != nullptr)
        {
            return NameError::Duplicate;
        }
        // RenameAnimGraphParam ignores an empty source name.
        if(from.empty())
        {
            if(const auto it = std::ranges::find(graph.params, from, &fg::AnimGraphParamDef::name);
               it != graph.params.end())
            {
                it->name = to;
            }
            return NameError::None;
        }
        fg::RenameAnimGraphParam(graph, from, std::string{to});
        return NameError::None;
    }

    int ParamUseCount(const fg::AnimGraphDefinition &graph, std::string_view name)
    {
        if(name.empty())
        {
            return 0;
        }
        int count = 0;
        for(const auto &transition: graph.transitions)
        {
            count += static_cast<int>(
                std::ranges::count(transition.conditions, name, &fg::AnimGraphConditionDef::param));
        }
        for(const auto &state: graph.states)
        {
            if(state.kind == "Blend1D" || state.kind == "Blend2D")
            {
                count += state.blendParam == name ? 1 : 0;
            }
            if(state.kind == "Blend2D")
            {
                count += state.blendParamY == name ? 1 : 0;
            }
        }
        return count;
    }

    void DeleteParam(fg::AnimGraphDefinition &graph, int index)
    {
        if(index < 0 || index >= static_cast<int>(graph.params.size()))
        {
            return;
        }
        const auto name = graph.params[static_cast<std::size_t>(index)].name;
        graph.params.erase(graph.params.begin() + index);
        // A duplicate name still resolves to the remaining parameter.
        if(name.empty() || FindParam(graph, name) != nullptr)
        {
            return;
        }
        for(auto &transition: graph.transitions)
        {
            std::erase_if(transition.conditions,
                          [&](const auto &condition) { return condition.param == name; });
        }
        for(auto &state: graph.states)
        {
            if(state.blendParam == name)
            {
                state.blendParam.clear();
            }
            if(state.blendParamY == name)
            {
                state.blendParamY.clear();
            }
        }
    }
} // namespace animgraph
