#pragma once

#include "AudioEffect.hpp"

#include <array>
#include <atomic>
#include <string_view>

namespace FRIGGA_NAMESPACE
{

    /// Parameter storage and smoothing, wet/dry mix and bypass shared by every effect. An effect
    /// only renders its fully wet signal, one control block at a time.
    class EffectBase: public AudioEffect
    {
      public:
        void SetParam(std::size_t index, float value) final;
        void SetWet(float wet) final;
        void SetBypass(bool bypass) final;
        void Process(float *stereo, std::uint32_t frames) final;
        void Reset() final;
        [[nodiscard]] float GainReductionDb() const final;

        static constexpr std::uint32_t kBlock = 32;

      protected:
        EffectBase(const AudioEffectDef &def, std::uint32_t sampleRate);

        /// Position of @p key in the parameter table, for Value().
        [[nodiscard]] std::size_t Index(std::string_view key) const;
        /// Largest value the table allows, to size buffers.
        [[nodiscard]] float Maximum(std::size_t index) const;
        /// Smoothed value of the current block.
        [[nodiscard]] float Value(std::size_t index) const
        {
            return index < mCurrent.size() ? mCurrent[index] : 0.0f;
        }
        /// @p index mapped to 0..1 over its range.
        [[nodiscard]] float Normalized(std::size_t index) const;
        void ReportGainReduction(float db);

        /// Replaces at most kBlock frames with the wet signal. @p snap asks to jump to the current
        /// values instead of interpolating (first block after construction or Reset).
        virtual void Render(float *stereo, std::uint32_t frames, bool snap) = 0;
        virtual void Clear()                                                = 0;
        /// Effects with latency delay the dry signal to match while it is mixed in.
        virtual void AlignDry(float * /*dry*/, std::uint32_t /*frames*/, bool /*audible*/,
                              bool /*snap*/)
        {
        }
        /// True to be fed while bypassed, so that coming back has no gap.
        [[nodiscard]] virtual bool RunsWhenBypassed() const
        {
            return false;
        }

        float mSampleRate;

      private:
        void smooth(std::uint32_t frames);

        std::span<const AudioEffectParam> mTable;
        std::array<std::atomic<float>, kMaxAudioEffectParams> mTargets{};
        std::array<float, kMaxAudioEffectParams> mCurrent{};
        std::atomic<float> mWet{1.0f};
        std::atomic<float> mGainReductionDb{0.0f};
        std::atomic<bool> mBypass{false};
        float mMix            = 0.0f;
        std::uint32_t mFadeIn = 0;
        bool mSnap            = true;
        bool mSuspended       = false;
    };

    [[nodiscard]] std::unique_ptr<AudioEffect> MakeFilterEffect(const AudioEffectDef &def,
                                                                std::uint32_t sampleRate);
    [[nodiscard]] std::unique_ptr<AudioEffect> MakeDynamicsEffect(const AudioEffectDef &def,
                                                                  std::uint32_t sampleRate);
    [[nodiscard]] std::unique_ptr<AudioEffect> MakeTimeEffect(const AudioEffectDef &def,
                                                              std::uint32_t sampleRate);
    [[nodiscard]] std::unique_ptr<AudioEffect> MakeDistortionEffect(const AudioEffectDef &def,
                                                                    std::uint32_t sampleRate);

} // namespace FRIGGA_NAMESPACE
