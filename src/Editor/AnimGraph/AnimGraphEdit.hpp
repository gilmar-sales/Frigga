#pragma once

#include "Frigga/Animation/AnimGraphDefinition.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

/// Edits of an authored anim graph made by the graph editor. Headless: no ImGui.
namespace animgraph
{
    /// A transition by content, so a selection survives edits and undo, which move indexes.
    struct TransitionKey
    {
        std::string from;
        std::string to;
        /// Position among the transitions with the same ends.
        int ordinal = 0;

        bool operator==(const TransitionKey &) const = default;
    };

    /// Empty from and to when @p index is out of range.
    [[nodiscard]] TransitionKey KeyOf(const fg::AnimGraphDefinition &graph, int index);
    /// -1 when the transition is gone.
    [[nodiscard]] int IndexOf(const fg::AnimGraphDefinition &graph, const TransitionKey &key);

    /// What is selected in the editor. The Any State node is the state kAnimGraphAnyState.
    struct Selection
    {
        std::vector<std::string> states;
        std::vector<TransitionKey> transitions;

        [[nodiscard]] bool Empty() const
        {
            return states.empty() && transitions.empty();
        }
        [[nodiscard]] std::size_t Count() const
        {
            return states.size() + transitions.size();
        }
        [[nodiscard]] bool Has(std::string_view state) const;
        [[nodiscard]] bool Has(const TransitionKey &transition) const;
        void Clear();
        void Set(std::string_view state);
        void Set(TransitionKey transition);
        void Toggle(std::string_view state);
        void Toggle(const TransitionKey &transition);
        /// Drops what the graph no longer has.
        void Prune(const fg::AnimGraphDefinition &graph);
    };

    // --- States ---------------------------------------------------------------------------------

    /// Adds a "Clip", "Blend1D" or "Blend2D" state and returns its name. A blend state gets the
    /// Float parameters it needs. The first state becomes the entry.
    std::string AddState(fg::AnimGraphDefinition &graph, std::string_view kind, float x, float y);
    /// A clip state named after @p clip.
    std::string AddClipState(fg::AnimGraphDefinition &graph, std::string_view clip, float x,
                             float y);
    /// One clip state for every clip no state or sample uses, at (x, y) and to the right.
    std::vector<std::string> AddMissingClips(fg::AnimGraphDefinition &graph,
                                             std::span<const std::string> clips, float x, float y,
                                             float stepX, float stepY);

    /// Removes the states, the transitions listed and those touching a removed state. The entry
    /// moves to the first remaining state when it was removed.
    void Delete(fg::AnimGraphDefinition &graph, const Selection &selection);

    /// Copies the states, offset, with the transitions among them. Returns the new names.
    std::vector<std::string> Duplicate(fg::AnimGraphDefinition &graph,
                                       std::span<const std::string> states, float dx, float dy);

    enum class NameError
    {
        None,
        Empty,
        Duplicate,
        Reserved
    };

    [[nodiscard]] const char *Message(NameError error);
    [[nodiscard]] NameError CheckStateName(const fg::AnimGraphDefinition &graph,
                                           std::string_view from, std::string_view to);
    NameError RenameState(fg::AnimGraphDefinition &graph, std::string_view from,
                          std::string_view to);

    void SetEntry(fg::AnimGraphDefinition &graph, std::string_view state);

    /// Changes the kind, carrying the clip and the sample positions over where the new kind has
    /// nothing authored yet.
    void ConvertState(fg::AnimGraphDefinition &graph, int state, std::string_view kind);

    /// A sample of @p clip past the existing ones.
    void AddBlendSample(fg::AnimGraphStateDef &state, std::string_view clip);

    // --- Transitions ----------------------------------------------------------------------------

    enum class LinkError
    {
        None,
        Self,
        IntoAnyState,
        Unknown
    };

    [[nodiscard]] const char *Message(LinkError error);
    [[nodiscard]] LinkError CheckTransition(const fg::AnimGraphDefinition &graph,
                                            std::string_view from, std::string_view to);
    /// Returns the index, or -1 when CheckTransition refuses. A transition from a state waits for
    /// its exit; one from Any State starts without conditions.
    int AddTransition(fg::AnimGraphDefinition &graph, std::string_view from, std::string_view to);

    /// The transitions competing when @p state is current, in priority order: its own and those
    /// of Any State. For kAnimGraphAnyState, the Any State ones.
    [[nodiscard]] std::vector<int> OutgoingTransitions(const fg::AnimGraphDefinition &graph,
                                                       std::string_view state);
    /// Moves the transition at @p position of OutgoingTransitions(graph, state) one step
    /// (-1 up, +1 down). Returns its new definition index, or -1 when it cannot move.
    int MoveTransition(fg::AnimGraphDefinition &graph, std::string_view state, int position,
                       int direction);

    // --- Conditions -----------------------------------------------------------------------------

    /// The parameter kind a condition kind reads: "Float", "Bool" or "Trigger".
    [[nodiscard]] std::string_view ParamKindFor(std::string_view conditionKind);
    [[nodiscard]] std::span<const char *const> ConditionKindsFor(std::string_view paramKind);
    /// "greater than", "is false", ...
    [[nodiscard]] const char *OperatorLabel(std::string_view conditionKind);

    /// Adds a condition on the first parameter the transition does not read yet. False without
    /// parameters.
    bool AddCondition(fg::AnimGraphDefinition &graph, int transition);
    void RemoveCondition(fg::AnimGraphDefinition &graph, int transition, int condition);
    /// Points the condition at @p param, keeping the operator when the kind is the same.
    void SetConditionParam(const fg::AnimGraphDefinition &graph,
                           fg::AnimGraphConditionDef &condition, std::string_view param);

    /// "Speed > 0.10", "Speed <= 0.10", "Attack", "Grounded", "not Grounded".
    [[nodiscard]] std::string ConditionText(const fg::AnimGraphConditionDef &condition);
    /// "exit 90%".
    [[nodiscard]] std::string ExitTimeText(float exitTime);
    /// The first condition (or the exit time) followed by "+N" for the rest.
    [[nodiscard]] std::string TransitionSummary(const fg::AnimGraphTransitionDef &transition);
    [[nodiscard]] bool NeverFires(const fg::AnimGraphTransitionDef &transition);

    /// Whether the condition holds for the value of its parameter: the number of a Float, or
    /// non-zero for a set Bool or a raised Trigger.
    [[nodiscard]] bool Holds(const fg::AnimGraphConditionDef &condition, float value);

    // --- Parameters -----------------------------------------------------------------------------

    [[nodiscard]] const fg::AnimGraphParamDef *FindParam(const fg::AnimGraphDefinition &graph,
                                                         std::string_view name);
    /// Adds a "Float", "Bool" or "Trigger" with a unique name and returns it.
    std::string AddParam(fg::AnimGraphDefinition &graph, std::string_view kind);
    /// RenameAnimGraphParam with the reason when it is refused.
    NameError RenameParam(fg::AnimGraphDefinition &graph, std::string_view from,
                          std::string_view to);
    /// Conditions and blend axes that read the parameter.
    [[nodiscard]] int ParamUseCount(const fg::AnimGraphDefinition &graph, std::string_view name);
    /// Also removes the conditions and blend axes that read it.
    void DeleteParam(fg::AnimGraphDefinition &graph, int index);
} // namespace animgraph
