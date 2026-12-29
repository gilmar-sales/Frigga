#include "EffectBase.hpp"

#include "Svf.hpp"

#include <cmath>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        /// tanh shaper with first-order antiderivative antialiasing: each output is the average
        /// of the curve between two input samples, which folds far less than sampling it.
        class Distortion final: public EffectBase
        {
          public:
            Distortion(const AudioEffectDef &def, std::uint32_t sampleRate)
                : EffectBase(def, sampleRate), mDrive(Index("drive")), mTone(Index("toneHz"))
            {
            }

          private:
            /// ln(cosh(x)), the integral of tanh, without overflowing.
            [[nodiscard]] static double integral(double x)
            {
                const double a = std::abs(x);
                return a + std::log1p(std::exp(-2.0 * a)) - 0.6931471805599453;
            }

            void Render(float *stereo, std::uint32_t frames, bool snap) override
            {
                // Up to 36 dB into the curve; the level compensation keeps a -6 dBFS peak there.
                const float gain  = std::pow(10.0f, 1.8f * Normalized(mDrive));
                const float level = 0.5f / std::tanh(0.5f * gain);
                const float hz    = Value(mTone);
                SvfCoeffs next    = mCoeffs;
                if(snap || hz != mHz)
                {
                    next = SvfCoeffs::LowPass(hz, 0.70710678f, mSampleRate);
                    mHz  = hz;
                }
                if(snap)
                {
                    mCoeffs = next;
                    mGain   = gain;
                    mLevel  = level;
                }
                const float n            = 1.0f / static_cast<float>(frames);
                const float gainStep     = (gain - mGain) * n;
                const float levelStep    = (level - mLevel) * n;
                const SvfCoeffs toneStep = SvfCoeffs::Step(mCoeffs, next, static_cast<int>(frames));

                SvfCoeffs c = mCoeffs;
                for(std::uint32_t i = 0; i < frames; ++i)
                {
                    mGain += gainStep;
                    mLevel += levelStep;
                    c.Advance(toneStep);
                    for(int channel = 0; channel < 2; ++channel)
                    {
                        float &sample      = stereo[2 * i + static_cast<std::uint32_t>(channel)];
                        const double x     = static_cast<double>(sample) * mGain;
                        const double area  = integral(x);
                        const double dx    = x - mLastX[channel];
                        const double y     = std::abs(dx) > 1.0e-5
                                                 ? (area - mLastArea[channel]) / dx
                                                 : std::tanh(0.5 * (x + mLastX[channel]));
                        mLastX[channel]    = x;
                        mLastArea[channel] = area;
                        sample = mState.Tick(c, channel, static_cast<float>(y) * mLevel);
                    }
                }
                mCoeffs = next;
                mGain   = gain;
                mLevel  = level;
            }

            void Clear() override
            {
                mState    = {};
                mLastX[0] = mLastX[1] = 0.0;
                mLastArea[0] = mLastArea[1] = 0.0;
            }

            std::size_t mDrive, mTone;
            SvfCoeffs mCoeffs;
            SvfState mState;
            double mLastX[2]    = {};
            double mLastArea[2] = {};
            float mHz           = 0.0f;
            float mGain         = 1.0f;
            float mLevel        = 1.0f;
        };
    } // namespace

    std::unique_ptr<AudioEffect> MakeDistortionEffect(const AudioEffectDef &def,
                                                      std::uint32_t sampleRate)
    {
        return std::make_unique<Distortion>(def, sampleRate);
    }

} // namespace FRIGGA_NAMESPACE
