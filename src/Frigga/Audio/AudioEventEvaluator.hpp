#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioBankDefinition.hpp"

#include <cstdint>
#include <functional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    /// One clip to start, resolved from an event tree.
    struct FRI_API AudioVoicePlan
    {
        std::string clip;
        float       startSec       = 0.0f;
        float       endSec         = 0.0f;
        float       delaySec       = 0.0f;
        float       volumeDb       = 0.0f;
        float       pitchSemitones = 0.0f;

        /// Blend ancestors: the gain follows these live, through EvaluateBlend.
        struct FRI_API Blend
        {
            std::string parameter;
            float       min = 0.0f, fadeIn = 0.0f, fadeOut = 1.0f, max = 1.0f;
        };
        std::vector<Blend> blends;
    };

    /// Picks what an event plays. Pure logic (no engine, no files), so it is deterministic for a
    /// given seed. Remembers shuffles, sequences and recent picks per node of each event.
    class FRI_API AudioEventEvaluator
    {
      public:
        using ParameterLookup = std::function<float(std::string_view)>;

        explicit AudioEventEvaluator(std::uint32_t seed = std::random_device {}());

        /// Clips for one trigger of @p event. Empty when nothing is selected.
        [[nodiscard]] std::vector<AudioVoicePlan> Evaluate(const AudioBankEventDef &event,
                                                           const ParameterLookup   &parameter);

        /// Uniform value of @p range from the same generator.
        [[nodiscard]] float Sample(const AudioRange &range);

        /// Forget the history of one event (bank reloaded) or of all of them.
        void Reset(std::string_view eventPath);
        void Reset();

      private:
        struct NodeState
        {
            std::vector<std::uint32_t> bag;    ///< Shuffle: still to play.
            std::vector<std::uint32_t> recent; ///< Random and Shuffle: last picks.
            std::uint32_t              next = 0;
        };

        void visit(const AudioNodeDef &node, const std::string &key, AudioVoicePlan plan,
                   const ParameterLookup &parameter, std::vector<AudioVoicePlan> &out);

        std::mt19937                               mRandom;
        std::unordered_map<std::string, NodeState> mStates; ///< "eventPath#0.2.1"
    };

    /// Piecewise linear, clamped at both ends. 0 when @p curve is empty.
    [[nodiscard]] FRI_API float EvaluateAudioCurve(std::span<const AudioCurvePoint> curve, float x);

    /// Equal-power gain of a Blend child at @p value.
    [[nodiscard]] FRI_API float EvaluateBlend(const AudioVoicePlan::Blend &blend, float value);

} // namespace FRIGGA_NAMESPACE
