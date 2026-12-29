#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/AssetFwd.hpp"

#include <Freya/Config.hpp>
#include <Freya/Asset/AnimationClip.hpp>
#include <Freya/Asset/AnimGraph.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    /// `from` of a transition that leaves every state except its target.
    inline constexpr std::string_view kAnimGraphAnyState = "*";

    struct FRI_API AnimGraphParamDef
    {
        std::string name;
        std::string kind {"Float"};
        float       defaultFloat = 0.0f;
        bool        defaultBool  = false;
        float       minValue     = 0.0f;
        float       maxValue     = 1.0f;
        bool        hasRange     = false;

        bool operator==(const AnimGraphParamDef &) const = default;
    };

    struct FRI_API AnimGraphBlendSampleDef
    {
        float       value = 0.0f;
        float       x     = 0.0f;
        float       y     = 0.0f;
        std::string clip;
        bool        loop          = true;
        float       playbackSpeed = 1.0f;

        bool operator==(const AnimGraphBlendSampleDef &) const = default;
    };

    struct FRI_API AnimGraphStateDef
    {
        std::string name;
        std::string kind {"Clip"};
        std::string clip;
        bool        loop          = true;
        float       playbackSpeed = 1.0f;
        std::string blendParam;
        std::string blendParamY;
        bool        syncPhase = true;
        std::vector<AnimGraphBlendSampleDef> blendSamples;
        float editorX = 0.0f;
        float editorY = 0.0f;

        bool operator==(const AnimGraphStateDef &) const = default;
    };

    struct FRI_API AnimGraphConditionDef
    {
        std::string kind {"Trigger"};
        std::string param;
        float       threshold = 0.0f;

        bool operator==(const AnimGraphConditionDef &) const = default;
    };

    /// The order of the transitions is their priority.
    struct FRI_API AnimGraphTransitionDef
    {
        std::string from;
        std::string to;
        /// All must hold. Without conditions and exit time the transition never fires.
        std::vector<AnimGraphConditionDef> conditions;
        bool  hasExitTime   = false;
        /// Normalized: 1 is one full play of the source state.
        float exitTime      = 1.0f;
        float blendDuration = 0.2f;

        bool operator==(const AnimGraphTransitionDef &) const = default;
    };

    struct FRI_API AnimGraphDefinition
    {
        std::string                          entry;
        std::vector<AnimGraphParamDef>       params;
        std::vector<AnimGraphStateDef>       states;
        std::vector<AnimGraphTransitionDef>  transitions;

        bool operator==(const AnimGraphDefinition &) const = default;
    };

    enum class AnimGraphIssueSeverity : std::uint8_t
    {
        Warning,
        Error
    };

    /// The indexes point at the offending item of the definition, or are -1.
    struct FRI_API AnimGraphIssue
    {
        AnimGraphIssueSeverity severity = AnimGraphIssueSeverity::Error;
        std::string            message;
        int                    state      = -1;
        int                    transition = -1;
        int                    param      = -1;
    };

    /// @p model may be null; clip and skeleton checks are skipped then.
    [[nodiscard]] FRI_API std::vector<AnimGraphIssue>
    ValidateAnimGraph(const AnimGraphDefinition &graph, const ModelAsset *model);

    [[nodiscard]] FRI_API std::string UniqueAnimGraphParamName(const AnimGraphDefinition &graph,
                                                               std::string_view base);

    /// Also updates the conditions and blend states that use the parameter. Does nothing when
    /// @p to is already taken.
    FRI_API void RenameAnimGraphParam(AnimGraphDefinition &graph, std::string_view from,
                                      std::string to);

    [[nodiscard]] FRI_API std::string AnimGraphFingerprint(const AnimGraphDefinition &graph,
                                                   std::string_view modelSource);

    /// The states and parameters only: transitions are driven by an AnimGraphEvaluator
    /// (CompileAnimGraphProgram), not by the graph on its own.
    [[nodiscard]] FRI_API std::optional<fra::AnimGraph>
    CompileAnimGraph(const AnimGraphDefinition &graph, const ModelAsset &model);

    [[nodiscard]] FRI_API std::string UniqueAnimGraphStateName(const AnimGraphDefinition &graph,
                                                       std::string_view base);

    [[nodiscard]] FRI_API int FindAnimGraphStateIndex(const AnimGraphDefinition &graph,
                                              std::string_view name);

    FRI_API void RenameAnimGraphState(AnimGraphDefinition &graph, std::string_view from,
                              std::string to);

    FRI_API void LayoutAnimGraphIfNeeded(AnimGraphDefinition &graph);

    FRI_API void PopulateAnimGraphFromClips(AnimGraphDefinition &graph, const ModelAsset &model);

    [[nodiscard]] FRI_API bool HasAnimGraphTransition(const AnimGraphDefinition &graph,
                                              std::string_view from, std::string_view to);

} // namespace FRIGGA_NAMESPACE
