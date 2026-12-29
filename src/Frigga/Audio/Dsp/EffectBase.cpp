#include "EffectBase.hpp"

#include "RealTime.hpp"

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        constexpr float kParamSmoothSec = 0.02f;
        constexpr float kMixSec         = 0.01f;
        constexpr float kResumeSec      = 0.005f;
    } // namespace

    EffectBase::EffectBase(const AudioEffectDef &def, std::uint32_t sampleRate)
        : mSampleRate(static_cast<float>(std::max(sampleRate, 8000u))),
          mTable(AudioEffectParams(def.kind))
    {
        mTable = mTable.first(std::min(mTable.size(), mTargets.size()));
        for(std::size_t i = 0; i < mTable.size(); ++i)
        {
            const auto it = def.params.find(mTable[i].key);
            mTargets[i].store(mTable[i].defaultValue, std::memory_order_relaxed);
            if(it != def.params.end()) SetParam(i, it->second);
            mCurrent[i] = mTargets[i].load(std::memory_order_relaxed);
        }
        SetWet(def.wet);
        SetBypass(def.bypass);
    }

    void EffectBase::SetParam(std::size_t index, float value)
    {
        if(index >= mTable.size() || std::isnan(value)) return;
        mTargets[index].store(std::clamp(value, mTable[index].min, mTable[index].max),
                              std::memory_order_relaxed);
    }

    void EffectBase::SetWet(float wet)
    {
        if(!std::isnan(wet)) mWet.store(std::clamp(wet, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void EffectBase::SetBypass(bool bypass)
    {
        mBypass.store(bypass, std::memory_order_relaxed);
    }

    float EffectBase::GainReductionDb() const
    {
        return mGainReductionDb.load(std::memory_order_relaxed);
    }

    void EffectBase::ReportGainReduction(float db)
    {
        mGainReductionDb.store(db, std::memory_order_relaxed);
    }

    std::size_t EffectBase::Index(std::string_view key) const
    {
        const auto it = std::ranges::find(mTable, key, &AudioEffectParam::key);
        return static_cast<std::size_t>(it - mTable.begin());
    }

    float EffectBase::Maximum(std::size_t index) const
    {
        return index < mTable.size() ? mTable[index].max : 0.0f;
    }

    float EffectBase::Normalized(std::size_t index) const
    {
        if(index >= mTable.size() || mTable[index].max <= mTable[index].min) return 0.0f;
        return (mCurrent[index] - mTable[index].min) / (mTable[index].max - mTable[index].min);
    }

    void EffectBase::Reset()
    {
        Clear();
        mSnap      = true;
        mSuspended = false;
        mFadeIn    = 0;
        ReportGainReduction(0.0f);
    }

    void EffectBase::smooth(std::uint32_t frames)
    {
        const float a =
            1.0f - std::exp(-static_cast<float>(frames) / (kParamSmoothSec * mSampleRate));
        for(std::size_t i = 0; i < mTable.size(); ++i)
        {
            const float target = mTargets[i].load(std::memory_order_relaxed);
            float &value       = mCurrent[i];
            if(mSnap || value == target)
                value = target;
            else if(mTable[i].logarithmic && mTable[i].min > 0.0f)
                value *= std::pow(target / value, a);
            else
                value += (target - value) * a;
            if(std::abs(target - value) <= 1.0e-4f * (mTable[i].max - mTable[i].min))
                value = target;
        }
    }

    void EffectBase::Process(float *stereo, std::uint32_t frames)
    {
        const ScopedNoDenormals noDenormals;
        const float mixStep = 1.0f / (kMixSec * mSampleRate);
        const float resume  = kResumeSec * mSampleRate;

        for(std::uint32_t done = 0; done < frames; done += kBlock)
        {
            const std::uint32_t count = std::min(kBlock, frames - done);
            float *io                 = stereo + 2 * static_cast<std::size_t>(done);

            const float target = mBypass.load(std::memory_order_relaxed)
                                     ? 0.0f
                                     : mWet.load(std::memory_order_relaxed);
            if(mSnap) mMix = target;
            const bool silent = mMix == 0.0f && target == 0.0f;
            if(silent && !RunsWhenBypassed())
            {
                // Dropped once, so that a stale tail does not play when the effect comes back.
                if(!mSuspended)
                {
                    Clear();
                    ReportGainReduction(0.0f);
                    mSuspended = true;
                }
                mSnap = true;
                mMix  = 0.0f;
                continue;
            }

            float wet[2 * kBlock];
            float dry[2 * kBlock];
            for(std::uint32_t i = 0; i < 2 * count; ++i) wet[i] = dry[i] = SanitizeSample(io[i]);

            if(mSuspended)
            {
                // Coming back: ramp the input, and the mix from dry, rather than jumping.
                mSuspended = false;
                mFadeIn    = static_cast<std::uint32_t>(resume);
                mMix       = 0.0f;
            }
            if(mFadeIn > 0)
            {
                for(std::uint32_t i = 0; i < count && mFadeIn > 0; ++i, --mFadeIn)
                {
                    const float gain = 1.0f - static_cast<float>(mFadeIn) / resume;
                    wet[2 * i] *= gain;
                    wet[2 * i + 1] *= gain;
                }
            }

            smooth(count);
            Render(wet, count, mSnap);
            AlignDry(dry, count, target > 0.0f, mSnap);
            mSnap = false;

            // Extreme settings must never leave the effect poisoned.
            float sum = 0.0f;
            for(std::uint32_t i = 0; i < 2 * count; ++i) sum += std::abs(wet[i]);
            if(!std::isfinite(sum))
            {
                Clear();
                continue;
            }

            if(silent)
            {
                ReportGainReduction(0.0f);
                continue;
            }
            if(mMix == 1.0f && target == 1.0f)
            {
                std::copy_n(wet, 2 * count, io);
                continue;
            }
            for(std::uint32_t i = 0; i < count; ++i)
            {
                mMix += std::clamp(target - mMix, -mixStep, mixStep);
                io[2 * i]     = dry[2 * i] + mMix * (wet[2 * i] - dry[2 * i]);
                io[2 * i + 1] = dry[2 * i + 1] + mMix * (wet[2 * i + 1] - dry[2 * i + 1]);
            }
        }
    }

    std::unique_ptr<AudioEffect> CreateAudioEffect(const AudioEffectDef &def,
                                                   std::uint32_t sampleRate)
    {
        switch(def.kind)
        {
        case AudioEffectKind::LowPass:
        case AudioEffectKind::HighPass:
        case AudioEffectKind::BandPass:
        case AudioEffectKind::PeakEq:
        case AudioEffectKind::LowShelf:
        case AudioEffectKind::HighShelf:
            return MakeFilterEffect(def, sampleRate);
        case AudioEffectKind::Compressor:
        case AudioEffectKind::Limiter:
            return MakeDynamicsEffect(def, sampleRate);
        case AudioEffectKind::Delay:
        case AudioEffectKind::Reverb:
            return MakeTimeEffect(def, sampleRate);
        case AudioEffectKind::Distortion:
            return MakeDistortionEffect(def, sampleRate);
        }
        return nullptr;
    }

} // namespace FRIGGA_NAMESPACE
