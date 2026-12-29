#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace FRIGGA_NAMESPACE
{

    /// Coefficients of a trapezoidal state variable filter (A. Simper). Unlike a direct-form
    /// biquad it stays stable while the cutoff moves, so they can be interpolated per sample.
    struct SvfCoeffs
    {
        float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
        float m0 = 1.0f, m1 = 0.0f, m2 = 0.0f; ///< Output mix of input, band and low.

        [[nodiscard]] static SvfCoeffs Make(float g, float k, float m0, float m1, float m2)
        {
            const float a1 = 1.0f / (1.0f + g * (g + k));
            return {a1, g * a1, g * g * a1, m0, m1, m2};
        }

        /// Prewarped cutoff, kept below Nyquist where the tangent diverges.
        [[nodiscard]] static float Warp(float hz, float sampleRate)
        {
            return std::tan(std::numbers::pi_v<float> *
                            std::clamp(hz / sampleRate, 1.0e-5f, 0.49f));
        }

        [[nodiscard]] static SvfCoeffs LowPass(float hz, float q, float sampleRate)
        {
            return Make(Warp(hz, sampleRate), 1.0f / q, 0.0f, 0.0f, 1.0f);
        }

        [[nodiscard]] static SvfCoeffs HighPass(float hz, float q, float sampleRate)
        {
            return Make(Warp(hz, sampleRate), 1.0f / q, 1.0f, -1.0f / q, -1.0f);
        }

        /// Per-sample increment that takes @p from to @p to in @p frames.
        [[nodiscard]] static SvfCoeffs Step(const SvfCoeffs &from, const SvfCoeffs &to, int frames)
        {
            const float n = 1.0f / static_cast<float>(frames);
            return {(to.a1 - from.a1) * n, (to.a2 - from.a2) * n, (to.a3 - from.a3) * n,
                    (to.m0 - from.m0) * n, (to.m1 - from.m1) * n, (to.m2 - from.m2) * n};
        }

        void Advance(const SvfCoeffs &step)
        {
            a1 += step.a1;
            a2 += step.a2;
            a3 += step.a3;
            m0 += step.m0;
            m1 += step.m1;
            m2 += step.m2;
        }
    };

    struct SvfState
    {
        float ic1[2] = {};
        float ic2[2] = {};

        [[nodiscard]] float Tick(const SvfCoeffs &c, int channel, float v0)
        {
            const float v3 = v0 - ic2[channel];
            const float v1 = c.a1 * ic1[channel] + c.a2 * v3;
            const float v2 = ic2[channel] + c.a2 * ic1[channel] + c.a3 * v3;
            ic1[channel]   = 2.0f * v1 - ic1[channel];
            ic2[channel]   = 2.0f * v2 - ic2[channel];
            return c.m0 * v0 + c.m1 * v1 + c.m2 * v2;
        }
    };

} // namespace FRIGGA_NAMESPACE
