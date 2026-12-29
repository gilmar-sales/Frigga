#include "EffectBase.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        [[nodiscard]] float FromDb(float db)
        {
            return std::exp(db * 0.11512925f); // ln(10) / 20
        }

        /// One-pole coefficient reaching 63% of a step in @p ms.
        [[nodiscard]] float TimeCoeff(float ms, float sampleRate)
        {
            return 1.0f - std::exp(-1000.0f / (std::max(ms, 0.01f) * sampleRate));
        }

        /// Stereo-linked peak compressor with a soft knee; the gain reduction itself is smoothed,
        /// in dB.
        class Compressor final: public EffectBase
        {
          public:
            Compressor(const AudioEffectDef &def, std::uint32_t sampleRate)
                : EffectBase(def, sampleRate), mThreshold(Index("thresholdDb")),
                  mRatio(Index("ratio")), mAttack(Index("attackMs")), mRelease(Index("releaseMs")),
                  mKnee(Index("kneeDb")), mMakeup(Index("makeupDb"))
            {
            }

          private:
            void Render(float *stereo, std::uint32_t frames, bool snap) override
            {
                const float threshold = Value(mThreshold);
                const float slope     = 1.0f / std::max(Value(mRatio), 1.0f) - 1.0f;
                const float knee      = std::max(Value(mKnee), 0.0f);
                const float attack    = TimeCoeff(Value(mAttack), mSampleRate);
                const float release   = TimeCoeff(Value(mRelease), mSampleRate);
                const float makeup    = Value(mMakeup);
                if(snap) mMakeupDb = makeup;
                const float makeupStep = (makeup - mMakeupDb) / static_cast<float>(frames);

                for(std::uint32_t i = 0; i < frames; ++i)
                {
                    float &left      = stereo[2 * i];
                    float &right     = stereo[2 * i + 1];
                    const float peak = std::max({std::abs(left), std::abs(right), 1.0e-6f});
                    const float over = 20.0f * std::log10(peak) - threshold;

                    float wanted = 0.0f;
                    if(2.0f * std::abs(over) < knee)
                        wanted =
                            slope * (over + 0.5f * knee) * (over + 0.5f * knee) / (2.0f * knee);
                    else if(over > 0.0f)
                        wanted = slope * over;

                    mEnvelopeDb +=
                        (wanted - mEnvelopeDb) * (wanted < mEnvelopeDb ? attack : release);
                    mMakeupDb += makeupStep;
                    const float gain = FromDb(mEnvelopeDb + mMakeupDb);
                    left *= gain;
                    right *= gain;
                }
                mMakeupDb = makeup;
                ReportGainReduction(std::min(mEnvelopeDb, 0.0f));
            }

            void Clear() override
            {
                mEnvelopeDb = 0.0f;
            }

            std::size_t mThreshold, mRatio, mAttack, mRelease, mKnee, mMakeup;
            float mEnvelopeDb = 0.0f;
            float mMakeupDb   = 0.0f;
        };

        /// Brickwall limiter. The gain needed by each input sample is held over the look-ahead
        /// (sliding minimum), released, then averaged over the same span: by the time the sample
        /// leaves the delay line the average is at or below what it needs, without steps.
        class Limiter final: public EffectBase
        {
          public:
            Limiter(const AudioEffectDef &def, std::uint32_t sampleRate)
                : EffectBase(def, sampleRate), mCeiling(Index("ceilingDb")),
                  mRelease(Index("releaseMs")),
                  mLength(
                      std::max<std::size_t>(1, static_cast<std::size_t>(0.0015f * mSampleRate))),
                  mWet(2 * mLength), mDry(2 * mLength), mAverage(mLength), mWindow(mLength + 2)
            {
                clear();
            }

          private:
            struct Held
            {
                float gain;
                std::uint64_t at;
            };

            void Render(float *stereo, std::uint32_t frames, bool) override
            {
                const float ceiling = FromDb(Value(mCeiling));
                const float release = TimeCoeff(Value(mRelease), mSampleRate);
                float lowest        = 1.0f;

                for(std::uint32_t i = 0; i < frames; ++i, ++mTime)
                {
                    const float left  = stereo[2 * i];
                    const float right = stereo[2 * i + 1];
                    const float peak  = std::max(std::abs(left), std::abs(right));
                    const float need  = peak > ceiling ? ceiling / peak : 1.0f;

                    // Monotonic queue: its front is the minimum of the last mLength + 1 samples.
                    while(mCount > 0 && at(mCount - 1).gain >= need) --mCount;
                    at(mCount++) = {need, mTime};
                    if(at(0).at + mLength < mTime)
                    {
                        mHead = (mHead + 1) % mWindow.size();
                        --mCount;
                    }
                    const float held = at(0).gain;
                    mHeld            = held < mHeld ? held : mHeld + (held - mHeld) * release;

                    mSum += static_cast<double>(mHeld) - static_cast<double>(mAverage[mPos]);
                    mAverage[mPos] = mHeld;
                    const float gain =
                        std::min(1.0f, static_cast<float>(mSum / static_cast<double>(mLength)));
                    lowest = std::min(lowest, gain);

                    // The clamp only catches rounding and a ceiling lowered under queued audio.
                    stereo[2 * i]      = std::clamp(mWet[2 * mPos] * gain, -ceiling, ceiling);
                    stereo[2 * i + 1]  = std::clamp(mWet[2 * mPos + 1] * gain, -ceiling, ceiling);
                    mWet[2 * mPos]     = left;
                    mWet[2 * mPos + 1] = right;
                    mPos               = (mPos + 1) % mLength;
                }
                ReportGainReduction(20.0f * std::log10(std::max(lowest, 1.0e-6f)));
            }

            void AlignDry(float *dry, std::uint32_t frames, bool audible, bool snap) override
            {
                if(snap) mAligned = audible ? 1.0f : 0.0f;
                const float step = 1.0f / (0.01f * mSampleRate);
                for(std::uint32_t i = 0; i < frames; ++i)
                {
                    mAligned += std::clamp((audible ? 1.0f : 0.0f) - mAligned, -step, step);
                    for(std::size_t channel = 0; channel < 2; ++channel)
                    {
                        float &sample       = dry[2 * i + channel];
                        float &stored       = mDry[2 * mDryPos + channel];
                        const float delayed = stored;
                        stored              = sample;
                        sample += mAligned * (delayed - sample);
                    }
                    mDryPos = (mDryPos + 1) % mLength;
                }
            }

            [[nodiscard]] bool RunsWhenBypassed() const override
            {
                return true;
            }

            void Clear() override
            {
                clear();
            }

            void clear()
            {
                std::ranges::fill(mWet, 0.0f);
                std::ranges::fill(mDry, 0.0f);
                std::ranges::fill(mAverage, 1.0f);
                mSum  = static_cast<double>(mLength);
                mHeld = 1.0f;
                mHead = mCount = mPos = mDryPos = 0;
                mTime                           = 0;
            }

            [[nodiscard]] Held &at(std::size_t index)
            {
                return mWindow[(mHead + index) % mWindow.size()];
            }

            std::size_t mCeiling, mRelease;
            std::size_t mLength; ///< Look-ahead in samples.
            std::vector<float> mWet, mDry, mAverage;
            std::vector<Held> mWindow;
            std::size_t mHead = 0, mCount = 0, mPos = 0, mDryPos = 0;
            std::uint64_t mTime = 0;
            double mSum         = 0.0;
            float mHeld         = 1.0f;
            float mAligned      = 0.0f;
        };
    } // namespace

    std::unique_ptr<AudioEffect> MakeDynamicsEffect(const AudioEffectDef &def,
                                                    std::uint32_t sampleRate)
    {
        if(def.kind == AudioEffectKind::Limiter) return std::make_unique<Limiter>(def, sampleRate);
        return std::make_unique<Compressor>(def, sampleRate);
    }

} // namespace FRIGGA_NAMESPACE
