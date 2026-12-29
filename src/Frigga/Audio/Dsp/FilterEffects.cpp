#include "EffectBase.hpp"

#include "Svf.hpp"

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        class FilterEffect final: public EffectBase
        {
          public:
            FilterEffect(const AudioEffectDef &def, std::uint32_t sampleRate)
                : EffectBase(def, sampleRate), mKind(def.kind),
                  mFrequency(Index(def.kind == AudioEffectKind::LowPass ||
                                           def.kind == AudioEffectKind::HighPass
                                       ? "cutoffHz"
                                   : def.kind == AudioEffectKind::BandPass ? "centerHz"
                                                                           : "frequencyHz")),
                  mQ(Index("q")), mGain(Index("gainDb"))
            {
            }

          private:
            [[nodiscard]] SvfCoeffs design(float hz, float q, float gainDb) const
            {
                const float g = SvfCoeffs::Warp(hz, mSampleRate);
                const float a = std::pow(10.0f, gainDb / 40.0f);
                switch(mKind)
                {
                case AudioEffectKind::HighPass:
                    return SvfCoeffs::HighPass(hz, q, mSampleRate);
                case AudioEffectKind::BandPass: // 0 dB at the centre
                    return SvfCoeffs::Make(g, 1.0f / q, 0.0f, 1.0f / q, 0.0f);
                case AudioEffectKind::PeakEq: {
                    const float k = 1.0f / (q * a);
                    return SvfCoeffs::Make(g, k, 1.0f, k * (a * a - 1.0f), 0.0f);
                }
                case AudioEffectKind::LowShelf:
                    return SvfCoeffs::Make(g / std::sqrt(a), kShelfK, 1.0f, kShelfK * (a - 1.0f),
                                           a * a - 1.0f);
                case AudioEffectKind::HighShelf:
                    return SvfCoeffs::Make(g * std::sqrt(a), kShelfK, a * a,
                                           kShelfK * (1.0f - a) * a, 1.0f - a * a);
                default:
                    return SvfCoeffs::LowPass(hz, q, mSampleRate);
                }
            }

            void Render(float *stereo, std::uint32_t frames, bool snap) override
            {
                const float hz     = Value(mFrequency);
                const float q      = std::max(Value(mQ), 0.05f);
                const float gainDb = Value(mGain);

                SvfCoeffs next = mCoeffs;
                if(snap || hz != mHz || q != mLastQ || gainDb != mGainDb)
                {
                    next    = design(hz, q, gainDb);
                    mHz     = hz;
                    mLastQ  = q;
                    mGainDb = gainDb;
                }
                if(snap) mCoeffs = next;
                const SvfCoeffs step = SvfCoeffs::Step(mCoeffs, next, static_cast<int>(frames));

                SvfCoeffs c = mCoeffs;
                for(std::uint32_t i = 0; i < frames; ++i)
                {
                    c.Advance(step);
                    stereo[2 * i]     = mState.Tick(c, 0, stereo[2 * i]);
                    stereo[2 * i + 1] = mState.Tick(c, 1, stereo[2 * i + 1]);
                }
                mCoeffs = next;
            }

            void Clear() override
            {
                mState = {};
            }

            static constexpr float kShelfK = 1.41421356f; // Butterworth slope, no overshoot

            AudioEffectKind mKind;
            std::size_t mFrequency, mQ, mGain;
            SvfCoeffs mCoeffs;
            SvfState mState;
            float mHz = 0.0f, mLastQ = 0.0f, mGainDb = 0.0f;
        };
    } // namespace

    std::unique_ptr<AudioEffect> MakeFilterEffect(const AudioEffectDef &def,
                                                  std::uint32_t sampleRate)
    {
        return std::make_unique<FilterEffect>(def, sampleRate);
    }

} // namespace FRIGGA_NAMESPACE
