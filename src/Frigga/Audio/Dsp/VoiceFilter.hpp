#pragma once

#include <Frigga/Export.hpp>

#include "Svf.hpp"

#include <atomic>
#include <cstdint>

namespace FRIGGA_NAMESPACE
{

    /// Low-pass and high-pass of one voice (occlusion, distance, events), 12 dB/octave each, on
    /// interleaved stereo float frames. A filter that is fully open (low-pass at 20 kHz or above,
    /// high-pass at 20 Hz or below) is skipped, leaving the audio bit exact.
    ///
    /// Threading: SetLowPassHz and SetHighPassHz from any thread; Process on the audio thread.
    class FRI_API VoiceFilter
    {
      public:
        /// Before the first Process.
        void Prepare(std::uint32_t sampleRate);
        void SetLowPassHz(float hz);
        void SetHighPassHz(float hz);
        void Process(float *stereo, std::uint32_t frames);
        /// Forgets the signal; the next block starts at the set cutoffs without gliding. Not
        /// while Process runs.
        void Reset();

      private:
        struct Section
        {
            SvfState state;
            SvfCoeffs coeffs;
            float cutoffHz = 0.0f;
            float mix      = 0.0f; ///< Unfiltered to filtered, so engaging does not click.
            bool fresh     = true;
        };

        void run(Section &section, bool highPass, float targetHz, float *stereo,
                 std::uint32_t frames) const;

        std::atomic<float> mLowPassHz{20000.0f};
        std::atomic<float> mHighPassHz{20.0f};
        Section mLow;
        Section mHigh;
        float mSampleRate = 48000.0f;
    };

} // namespace FRIGGA_NAMESPACE
