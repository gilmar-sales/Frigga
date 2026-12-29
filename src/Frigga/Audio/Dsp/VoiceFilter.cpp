#include "VoiceFilter.hpp"

#include "RealTime.hpp"

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        constexpr std::uint32_t kChunk = 32;
        constexpr float kGlideSec      = 0.01f;
        constexpr float kFadeSec       = 0.005f;
        constexpr float kQ             = 0.70710678f;
    } // namespace

    void VoiceFilter::Prepare(std::uint32_t sampleRate)
    {
        mSampleRate = static_cast<float>(std::max(sampleRate, 8000u));
        Reset();
    }

    void VoiceFilter::SetLowPassHz(float hz)
    {
        if(!std::isnan(hz)) mLowPassHz.store(hz, std::memory_order_relaxed);
    }

    void VoiceFilter::SetHighPassHz(float hz)
    {
        if(!std::isnan(hz)) mHighPassHz.store(hz, std::memory_order_relaxed);
    }

    void VoiceFilter::Reset()
    {
        mLow  = {};
        mHigh = {};
    }

    void VoiceFilter::Process(float *stereo, std::uint32_t frames)
    {
        const ScopedNoDenormals noDenormals;
        run(mHigh, true, mHighPassHz.load(std::memory_order_relaxed), stereo, frames);
        run(mLow, false, mLowPassHz.load(std::memory_order_relaxed), stereo, frames);
    }

    void VoiceFilter::run(Section &section, bool highPass, float targetHz, float *stereo,
                          std::uint32_t frames) const
    {
        const float openHz = highPass ? 20.0f : std::min(20000.0f, 0.45f * mSampleRate);
        const bool open    = highPass ? targetHz <= openHz : targetHz >= openHz;
        const float goal   = open ? openHz : std::clamp(targetHz, 10.0f, 0.45f * mSampleRate);
        const auto make    = [&](float hz) {
            return highPass ? SvfCoeffs::HighPass(hz, kQ, mSampleRate)
                            : SvfCoeffs::LowPass(hz, kQ, mSampleRate);
        };

        const bool fresh = section.fresh;
        section.fresh    = false;
        if(open && (fresh || section.mix <= 0.0f))
        {
            section.mix = 0.0f;
            return;
        }
        if(fresh || section.mix <= 0.0f)
        {
            // A new voice starts filtered; a playing one sweeps in from the open end.
            section.state    = {};
            section.cutoffHz = fresh ? goal : openHz;
            section.mix      = fresh ? 1.0f : 0.0f;
            section.coeffs   = make(section.cutoffHz);
        }

        const float fadeStep = 1.0f / (kFadeSec * mSampleRate);
        for(std::uint32_t done = 0; done < frames; done += kChunk)
        {
            const int count = static_cast<int>(std::min(kChunk, frames - done));
            SvfCoeffs step{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
            SvfCoeffs next = section.coeffs;
            if(section.cutoffHz != goal)
            {
                const float a =
                    1.0f - std::exp(-static_cast<float>(count) / (kGlideSec * mSampleRate));
                section.cutoffHz *= std::pow(goal / section.cutoffHz, a);
                if(std::abs(section.cutoffHz - goal) < 0.005f * goal) section.cutoffHz = goal;
                next = make(section.cutoffHz);
                step = SvfCoeffs::Step(section.coeffs, next, count);
            }
            const float mixTarget = open && section.cutoffHz == goal ? 0.0f : 1.0f;

            SvfCoeffs c  = section.coeffs;
            float *frame = stereo + 2 * static_cast<std::size_t>(done);
            for(int i = 0; i < count; ++i, frame += 2)
            {
                c.Advance(step);
                section.mix += std::clamp(mixTarget - section.mix, -fadeStep, fadeStep);
                for(int channel = 0; channel < 2; ++channel)
                {
                    const float in  = SanitizeSample(frame[channel]);
                    const float out = section.state.Tick(c, channel, in);
                    frame[channel]  = in + section.mix * (out - in);
                }
            }
            section.coeffs = next;
            if(open && section.mix <= 0.0f) return;
        }
    }

} // namespace FRIGGA_NAMESPACE
