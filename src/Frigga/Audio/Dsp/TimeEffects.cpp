#include "EffectBase.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        /// Mono ring read with linear interpolation, so the delay time can glide.
        class DelayLine
        {
          public:
            void Resize(std::size_t maxDelay)
            {
                mData.assign(maxDelay + 2, 0.0f);
                mWrite = 0;
            }

            void Clear()
            {
                std::ranges::fill(mData, 0.0f);
            }

            /// @p delay in samples, 1 or more: what Push stored that many calls ago.
            [[nodiscard]] float Read(float delay) const
            {
                const auto whole       = static_cast<std::size_t>(delay);
                const float part       = delay - static_cast<float>(whole);
                const std::size_t size = mData.size();
                const std::size_t a    = (mWrite + size - whole) % size;
                const std::size_t b    = (a + size - 1) % size;
                return mData[a] + part * (mData[b] - mData[a]);
            }

            void Push(float value)
            {
                mData[mWrite] = value;
                if(++mWrite == mData.size()) mWrite = 0;
            }

          private:
            std::vector<float> mData;
            std::size_t mWrite = 0;
        };

        [[nodiscard]] float LowPassCoeff(float hz, float sampleRate)
        {
            return 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> *
                                   std::min(hz, 0.49f * sampleRate) / sampleRate);
        }

        /// Sample-wise glide of a delay length, snapping once it is close enough to be exact.
        struct Glide
        {
            float value = 1.0f;

            void Toward(float target, float coeff)
            {
                // At most one sample per sample: the pitch stays within 0x to 2x, however far
                // the time jumps.
                value += std::clamp((target - value) * coeff, -1.0f, 1.0f);
                if(std::abs(target - value) < 0.01f) value = target;
            }
        };

        class Delay final: public EffectBase
        {
          public:
            Delay(const AudioEffectDef &def, std::uint32_t sampleRate)
                : EffectBase(def, sampleRate), mTime(Index("timeMs")), mFeedback(Index("feedback")),
                  mDamping(Index("dampingHz")),
                  mGlide(1.0f - std::exp(-1.0f / (0.05f * mSampleRate)))
            {
                const auto longest =
                    static_cast<std::size_t>(std::ceil(Maximum(mTime) * 0.001f * mSampleRate));
                for(DelayLine &line: mLines) line.Resize(std::max<std::size_t>(longest, 1));
                mLongest = static_cast<float>(std::max<std::size_t>(longest, 1));
            }

          private:
            void Render(float *stereo, std::uint32_t frames, bool snap) override
            {
                const float time = std::clamp(Value(mTime) * 0.001f * mSampleRate, 1.0f, mLongest);
                // Never reaches 1, where the loop would build up for ever.
                const float limited = std::min(Value(mFeedback), 0.98f);
                const float damping = LowPassCoeff(Value(mDamping), mSampleRate);
                if(snap)
                {
                    mDelay.value = time;
                    mGain        = limited;
                }
                const float gainStep = (limited - mGain) / static_cast<float>(frames);

                for(std::uint32_t i = 0; i < frames; ++i)
                {
                    mDelay.Toward(time, mGlide);
                    mGain += gainStep;
                    for(std::size_t channel = 0; channel < 2; ++channel)
                    {
                        float &sample    = stereo[2 * i + channel];
                        const float echo = mLines[channel].Read(mDelay.value);
                        mLow[channel] += (echo - mLow[channel]) * damping;
                        mLines[channel].Push(sample + mGain * mLow[channel]);
                        sample = echo;
                    }
                }
                mGain = limited;
            }

            void Clear() override
            {
                for(DelayLine &line: mLines) line.Clear();
                mLow = {};
            }

            std::size_t mTime, mFeedback, mDamping;
            std::array<DelayLine, 2> mLines;
            std::array<float, 2> mLow{};
            Glide mDelay;
            float mGlide;
            float mLongest = 1.0f;
            float mGain    = 0.0f;
        };

        /// Freeverb (Jezar): eight damped combs in parallel then four allpasses per channel, the
        /// right one slightly longer for width. Tunings are samples at 44.1 kHz.
        class Reverb final: public EffectBase
        {
          public:
            Reverb(const AudioEffectDef &def, std::uint32_t sampleRate)
                : EffectBase(def, sampleRate), mRoom(Index("roomSize")),
                  mDampingParam(Index("damping")), mWidth(Index("width")),
                  mPreDelayParam(Index("preDelayMs")),
                  mGlide(1.0f - std::exp(-1.0f / (0.05f * mSampleRate)))
            {
                const float scale = mSampleRate / 44100.0f;
                const auto size   = [scale](int samples) {
                    return static_cast<std::size_t>(
                        std::lround(static_cast<float>(samples) * scale));
                };
                for(std::size_t channel = 0; channel < 2; ++channel)
                {
                    const int spread = channel == 0 ? 0 : 23;
                    for(std::size_t i = 0; i < kCombs.size(); ++i)
                        mCombs[channel][i].data.assign(size(kCombs[i] + spread), 0.0f);
                    for(std::size_t i = 0; i < kAllpasses.size(); ++i)
                        mAllpasses[channel][i].data.assign(size(kAllpasses[i] + spread), 0.0f);
                }
                mLongest =
                    std::max(1.0f, std::ceil(Maximum(mPreDelayParam) * 0.001f * mSampleRate));
                mPreDelay.Resize(static_cast<std::size_t>(mLongest));
                mDcCoeff = LowPassCoeff(30.0f, mSampleRate);
            }

          private:
            struct Ring
            {
                std::vector<float> data;
                std::size_t pos = 0;
                float store     = 0.0f; ///< Damping filter of a comb.

                void Advance()
                {
                    if(++pos == data.size()) pos = 0;
                }
            };

            void Render(float *stereo, std::uint32_t frames, bool snap) override
            {
                const float feedback = 0.7f + 0.28f * Normalized(mRoom);
                const float damping  = 0.4f * Normalized(mDampingParam);
                const float width    = Normalized(mWidth);
                const float preDelay =
                    std::clamp(Value(mPreDelayParam) * 0.001f * mSampleRate, 0.0f, mLongest);
                if(snap)
                {
                    mPre.value = preDelay;
                    mFeedback  = feedback;
                }
                const float feedbackStep = (feedback - mFeedback) / static_cast<float>(frames);
                // Half of Freeverb's full wet level, which clips on a hot return.
                const float same  = 1.5f * (0.5f + 0.5f * width);
                const float cross = 1.5f * (0.5f - 0.5f * width);

                for(std::uint32_t i = 0; i < frames; ++i)
                {
                    mFeedback += feedbackStep;
                    mPre.Toward(preDelay, mGlide);

                    // The combs have up to 34 dB of gain at DC: block it on the way in.
                    const float mono = stereo[2 * i] + stereo[2 * i + 1];
                    mDc += (mono - mDc) * mDcCoeff;
                    mPreDelay.Push((mono - mDc) * 0.015f);
                    const float input = mPreDelay.Read(mPre.value + 1.0f);

                    float out[2] = {};
                    for(std::size_t channel = 0; channel < 2; ++channel)
                    {
                        for(Ring &comb: mCombs[channel])
                        {
                            const float y       = comb.data[comb.pos];
                            comb.store          = y * (1.0f - damping) + comb.store * damping;
                            comb.data[comb.pos] = input + comb.store * mFeedback;
                            comb.Advance();
                            out[channel] += y;
                        }
                        for(Ring &allpass: mAllpasses[channel])
                        {
                            const float delayed       = allpass.data[allpass.pos];
                            allpass.data[allpass.pos] = out[channel] + delayed * 0.5f;
                            allpass.Advance();
                            out[channel] = delayed - out[channel];
                        }
                    }
                    stereo[2 * i]     = out[0] * same + out[1] * cross;
                    stereo[2 * i + 1] = out[1] * same + out[0] * cross;
                }
                mFeedback = feedback;
            }

            void Clear() override
            {
                const auto clear = [](auto &channels) {
                    for(auto &rings: channels)
                        for(Ring &ring: rings)
                        {
                            std::ranges::fill(ring.data, 0.0f);
                            ring.store = 0.0f;
                        }
                };
                clear(mCombs);
                clear(mAllpasses);
                mPreDelay.Clear();
                mDc = 0.0f;
            }

            static constexpr std::array<int, 8> kCombs{1116, 1188, 1277, 1356,
                                                       1422, 1491, 1557, 1617};
            static constexpr std::array<int, 4> kAllpasses{556, 441, 341, 225};

            std::size_t mRoom, mDampingParam, mWidth, mPreDelayParam;
            std::array<std::array<Ring, 8>, 2> mCombs;
            std::array<std::array<Ring, 4>, 2> mAllpasses;
            DelayLine mPreDelay;
            Glide mPre;
            float mGlide;
            float mLongest  = 1.0f;
            float mFeedback = 0.0f;
            float mDc       = 0.0f;
            float mDcCoeff  = 0.0f;
        };
    } // namespace

    std::unique_ptr<AudioEffect> MakeTimeEffect(const AudioEffectDef &def, std::uint32_t sampleRate)
    {
        if(def.kind == AudioEffectKind::Reverb) return std::make_unique<Reverb>(def, sampleRate);
        return std::make_unique<Delay>(def, sampleRate);
    }

} // namespace FRIGGA_NAMESPACE
