#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Animation/AnimGraphDefinition.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    struct FRI_API AnimGraphStringHash
    {
        using is_transparent = void;

        [[nodiscard]] std::size_t operator()(std::string_view text) const noexcept
        {
            return std::hash<std::string_view> {}(text);
        }
    };

    /// Parameter values by name. Lookups by string_view do not allocate.
    template <typename T>
    using ParamMap = std::unordered_map<std::string, T, AnimGraphStringHash, std::equal_to<>>;

    /// A parameter missing from floats / bools has the default of its definition.
    struct FRI_API AnimGraphInputs
    {
        const ParamMap<float> &floats;
        const ParamMap<bool>  &bools;
        ParamMap<bool>        &triggers;
    };

    /// A transition that started during a Tick. The views live as long as the evaluator.
    struct FRI_API AnimGraphStep
    {
        bool             changed = false;
        std::string_view from;
        std::string_view to;
    };

    struct CompiledAnimGraph;

    /**
     * @brief Decides the transitions of a compiled graph; fra::AnimGraph only blends them.
     *
     * Only usable with the graph it was compiled with (CompileAnimGraphProgram).
     *
     * A transition fires when all its conditions hold and, with hasExitTime, NormalizedTime()
     * reached exitTime. Exit time is compared with the time reached by the previous Tick. On a
     * looping state it stays passed after the first time, it is not re-armed every loop.
     *
     * No transition starts during a blend. Triggers raised then wait for its end. A transition
     * consumes only the triggers it used; an evaluation that fires nothing lowers all of them.
     */
    class FRI_API AnimGraphEvaluator
    {
      public:
        AnimGraphStep Tick(fra::AnimGraph &graph, const AnimGraphInputs &inputs, float dt,
                           std::vector<fra::FiredAnimationEvent> *events);

        /// Blend to @p state, ignoring the authored transitions. Applied by the next Tick outside
        /// a blend. Requesting the current state restarts nothing. False for an unknown state.
        bool RequestState(std::string_view state);

        /// The target as soon as a transition starts.
        [[nodiscard]] std::string_view State() const;
        /// Empty until the first transition.
        [[nodiscard]] std::string_view PreviousState() const;
        /// Plays of the current state, counting past 1 on loops. A blend state is measured by its
        /// longest sample clip.
        [[nodiscard]] float NormalizedTime() const;
        [[nodiscard]] bool  InTransition() const;
        /// Time spent in the current state, in graph seconds.
        [[nodiscard]] float ElapsedSeconds() const;
        /// One play of the current state at its speed; 0 when unknown.
        [[nodiscard]] float DurationSeconds() const;

      private:
        friend std::optional<CompiledAnimGraph>
        CompileAnimGraphProgram(const AnimGraphDefinition &, const ModelAsset &);

        enum class ConditionKind : std::uint8_t
        {
            Never,
            FloatGreater,
            FloatLessEqual,
            BoolTrue,
            BoolFalse,
            Trigger
        };

        struct CompiledCondition
        {
            ConditionKind kind = ConditionKind::Never;
            std::string   param;
            float         threshold    = 0.0f;
            float         defaultFloat = 0.0f;
            bool          defaultBool  = false;
        };

        struct CompiledTransition
        {
            std::size_t                    to = 0;
            std::vector<CompiledCondition> conditions;
            bool                           hasExitTime = false;
            float                          exitTime    = 1.0f;
            std::string                    trigger;
        };

        struct CompiledState
        {
            std::string                     name;
            std::vector<CompiledTransition> transitions;
            std::string                     gotoTrigger;
            float                           duration = 0.0f;
            float                           speed    = 1.0f;
        };

        [[nodiscard]] int findState(std::string_view name) const;
        [[nodiscard]] bool passes(const CompiledTransition &transition,
                                  const AnimGraphInputs &inputs) const;
        AnimGraphStep enter(fra::AnimGraph &graph, std::size_t to, std::string_view trigger);

        std::vector<CompiledState> mStates;
        std::size_t                mCurrent      = 0;
        int                        mPrevious     = -1;
        int                        mRequested    = -1;
        float                      mElapsed      = 0.0f;
        bool                       mInTransition = false;
    };

    struct FRI_API CompiledAnimGraph
    {
        fra::AnimGraph     graph;
        AnimGraphEvaluator evaluator;
    };

    /// nullopt when the graph cannot be built; ValidateAnimGraph says why. The graph refers to
    /// the clips and skeleton of @p model.
    [[nodiscard]] FRI_API std::optional<CompiledAnimGraph>
    CompileAnimGraphProgram(const AnimGraphDefinition &graph, const ModelAsset &model);

} // namespace FRIGGA_NAMESPACE
