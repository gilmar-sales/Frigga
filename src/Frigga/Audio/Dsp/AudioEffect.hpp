#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioMixerDefinition.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace FRIGGA_NAMESPACE
{

    /// Real-time audio effect on interleaved stereo float frames.
    ///
    /// Threading: SetParam, SetWet, SetBypass may be called from any thread while Process runs on
    /// the audio thread; they only store atomics. Process never allocates, locks or logs, picks
    /// up new values at block start and smooths them, so changes do not click.
    class FRI_API AudioEffect
    {
      public:
        virtual ~AudioEffect() = default;

        /// @p index into AudioEffectParams(kind). Clamped to the parameter's range.
        virtual void SetParam(std::size_t index, float value)        = 0;
        virtual void SetWet(float wet)                               = 0;
        virtual void SetBypass(bool bypass)                          = 0;
        virtual void Process(float *stereo, std::uint32_t frames)    = 0;
        /// Clears delay lines and envelopes. Not while Process runs.
        virtual void Reset() = 0;
        /// Current gain reduction, 0 or negative; 0 for effects without one. Any thread.
        [[nodiscard]] virtual float GainReductionDb() const
        {
            return 0.0f;
        }
    };

    /// Builds @p def ready to run (every allocation happens here).
    [[nodiscard]] FRI_API std::unique_ptr<AudioEffect> CreateAudioEffect(const AudioEffectDef &def,
                                                                         std::uint32_t sampleRate);

} // namespace FRIGGA_NAMESPACE
