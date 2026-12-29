#include "../../../src/Frigga/Audio/Dsp/AudioEffect.hpp"
#include "../../../src/Frigga/Audio/Dsp/VoiceFilter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace fg;

namespace
{
    using Signal = std::vector<float>; // interleaved stereo

    constexpr std::uint32_t kRate = 48000;
    constexpr std::uint32_t kRates[]{44100, 48000, 96000};
    constexpr AudioEffectKind kKinds[]{
        AudioEffectKind::LowPass,    AudioEffectKind::HighPass,  AudioEffectKind::BandPass,
        AudioEffectKind::PeakEq,     AudioEffectKind::LowShelf,  AudioEffectKind::HighShelf,
        AudioEffectKind::Compressor, AudioEffectKind::Limiter,   AudioEffectKind::Delay,
        AudioEffectKind::Reverb,     AudioEffectKind::Distortion};

    using Params = std::initializer_list<std::pair<const char *, float>>;

    AudioEffectDef Def(AudioEffectKind kind, Params params = {}, float wet = 1.0f)
    {
        AudioEffectDef def{.kind = kind, .id = "fx", .wet = wet};
        for(const auto &[key, value]: params) def.params[key] = value;
        return def;
    }

    std::size_t ParamIndex(AudioEffectKind kind, std::string_view key)
    {
        const auto table = AudioEffectParams(kind);
        for(std::size_t i = 0; i < table.size(); ++i)
            if(table[i].key == key) return i;
        ADD_FAILURE() << "no parameter " << key;
        return 0;
    }

    Signal Sine(float hz, float amplitude, std::size_t frames, std::uint32_t rate = kRate)
    {
        Signal signal(2 * frames);
        for(std::size_t i = 0; i < frames; ++i)
            signal[2 * i] = signal[2 * i + 1] = static_cast<float>(
                amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate));
        return signal;
    }

    Signal Noise(float amplitude, std::size_t frames)
    {
        std::mt19937 random(7);
        std::uniform_real_distribution<float> value(-amplitude, amplitude);
        Signal signal(2 * frames);
        for(float &sample: signal) sample = value(random);
        return signal;
    }

    /// Runs in device-sized blocks, deliberately not a multiple of the control block.
    template<typename Processor>
    void Feed(Processor &processor, Signal &signal, std::size_t block = 441)
    {
        const std::size_t frames = signal.size() / 2;
        for(std::size_t done = 0; done < frames; done += block)
            processor.Process(signal.data() + 2 * done,
                              static_cast<std::uint32_t>(std::min(block, frames - done)));
    }

    float Peak(const Signal &signal, std::size_t from = 0, std::size_t to = SIZE_MAX)
    {
        float peak = 0.0f;
        for(std::size_t i = 2 * from; i < std::min(signal.size(), to == SIZE_MAX ? to : 2 * to);
            ++i)
            peak = std::max(peak, std::abs(signal[i]));
        return peak;
    }

    double Rms(const Signal &signal, std::size_t from, std::size_t to)
    {
        double sum = 0.0;
        for(std::size_t i = 2 * from; i < 2 * to; ++i)
            sum += static_cast<double>(signal[i]) * signal[i];
        return std::sqrt(sum / static_cast<double>(2 * (to - from)));
    }

    float Db(double ratio)
    {
        return static_cast<float>(20.0 * std::log10(ratio));
    }

    /// Steady-state gain of a sine: the second half of one second.
    template<typename Processor>
    float GainDb(Processor &processor, float hz, std::uint32_t rate = kRate,
                 float amplitude = 0.25f)
    {
        const Signal input = Sine(hz, amplitude, rate, rate);
        Signal output      = input;
        Feed(processor, output);
        return Db(Rms(output, rate / 2, rate) / Rms(input, rate / 2, rate));
    }

    float EffectGainDb(AudioEffectKind kind, Params params, float hz, std::uint32_t rate = kRate)
    {
        const auto effect = CreateAudioEffect(Def(kind, params), rate);
        return GainDb(*effect, hz, rate);
    }

    float LargestStep(const Signal &signal, std::size_t from = 0)
    {
        float step = 0.0f;
        for(std::size_t i = 2 * from + 2; i < signal.size(); ++i)
            step = std::max(step, std::abs(signal[i] - signal[i - 2]));
        return step;
    }

    bool AllFinite(const Signal &signal)
    {
        return std::ranges::all_of(signal, [](float v) { return std::isfinite(v); });
    }
} // namespace

TEST(AudioDsp, LowAndHighPassAttenuateBeyondTheCutoff)
{
    for(const std::uint32_t rate: kRates)
    {
        const Params params{
            {"cutoffHz", 1000.0f    },
            {"q",        0.70710678f}
        };
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::LowPass, params, 100.0f, rate), 0.0f, 0.2f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::LowPass, params, 1000.0f, rate), -3.0f, 0.2f);
        EXPECT_LT(EffectGainDb(AudioEffectKind::LowPass, params, 8000.0f, rate), -34.0f);
        EXPECT_LT(EffectGainDb(AudioEffectKind::HighPass, params, 125.0f, rate), -34.0f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::HighPass, params, 1000.0f, rate), -3.0f, 0.2f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::HighPass, params, 10000.0f, rate), 0.0f, 0.2f);
    }
}

TEST(AudioDsp, BandPassPeaksAtUnityOnTheCentre)
{
    const Params params{
        {"centerHz", 1000.0f},
        {"q",        2.0f   }
    };
    EXPECT_NEAR(EffectGainDb(AudioEffectKind::BandPass, params, 1000.0f), 0.0f, 0.2f);
    EXPECT_LT(EffectGainDb(AudioEffectKind::BandPass, params, 100.0f), -20.0f);
    EXPECT_LT(EffectGainDb(AudioEffectKind::BandPass, params, 10000.0f), -20.0f);
}

TEST(AudioDsp, PeakAndShelvesReachTheirGain)
{
    for(const float gain: {12.0f, -12.0f})
    {
        const Params peak{
            {"frequencyHz", 1000.0f},
            {"gainDb",      gain   },
            {"q",           1.0f   }
        };
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::PeakEq, peak, 1000.0f), gain, 0.2f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::PeakEq, peak, 50.0f), 0.0f, 0.5f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::PeakEq, peak, 15000.0f), 0.0f, 0.5f);

        const Params shelf{
            {"frequencyHz", 1000.0f},
            {"gainDb",      gain   }
        };
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::LowShelf, shelf, 60.0f), gain, 0.3f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::LowShelf, shelf, 1000.0f), gain / 2.0f, 0.3f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::LowShelf, shelf, 15000.0f), 0.0f, 0.3f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::HighShelf, shelf, 60.0f), 0.0f, 0.3f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::HighShelf, shelf, 1000.0f), gain / 2.0f, 0.3f);
        EXPECT_NEAR(EffectGainDb(AudioEffectKind::HighShelf, shelf, 15000.0f), gain, 0.3f);
    }
}

TEST(AudioDsp, CompressorHoldsItsRatioAndReportsTheReduction)
{
    // A square wave has a constant peak level, so the steady state is exact.
    const auto level = [](float db) {
        Signal signal = Sine(500.0f, 1.0f, kRate);
        for(float &v: signal) v = (v >= 0.0f ? 1.0f : -1.0f) * std::pow(10.0f, db / 20.0f);
        return signal;
    };
    const Params params{
        {"thresholdDb", -20.0f},
        {"ratio",       4.0f  },
        {"attackMs",    1.0f  },
        {"releaseMs",   100.0f},
        {"kneeDb",      0.0f  },
        {"makeupDb",    0.0f  }
    };
    for(const float input: {-12.0f, -4.0f, -32.0f})
    {
        const auto effect = CreateAudioEffect(Def(AudioEffectKind::Compressor, params), kRate);
        Signal signal     = level(input);
        Feed(*effect, signal);
        const float expected = input > -20.0f ? -20.0f + (input + 20.0f) / 4.0f : input;
        EXPECT_NEAR(Db(Peak(signal, kRate / 2)), expected, 0.1f) << input;
        EXPECT_NEAR(effect->GainReductionDb(), expected - input, 0.1f) << input;
    }

    // Soft knee: at the threshold the reduction is slope * knee / 8.
    const auto knee = CreateAudioEffect(
        Def(AudioEffectKind::Compressor,
            {
                {"thresholdDb", -20.0f},
                {"ratio",       4.0f  },
                {"attackMs",    1.0f  },
                {"kneeDb",      12.0f }
    }),
        kRate);
    Signal signal = level(-20.0f);
    Feed(*knee, signal);
    EXPECT_NEAR(Db(Peak(signal, kRate / 2)), -20.0f - 0.75f * 12.0f / 8.0f, 0.1f);
}

TEST(AudioDsp, CompressorLinksTheChannels)
{
    const auto effect = CreateAudioEffect(Def(AudioEffectKind::Compressor,
                                              {
                                                  {"thresholdDb", -30.0f},
                                                  {"ratio",       10.0f }
    }),
                                          kRate);
    Signal signal     = Sine(500.0f, 0.9f, kRate);
    for(std::size_t i = 0; i < kRate; ++i) signal[2 * i + 1] *= 0.1f;
    Feed(*effect, signal);
    for(std::size_t i = kRate / 2; i < kRate; ++i)
        ASSERT_NEAR(signal[2 * i + 1], 0.1f * signal[2 * i], 1.0e-6f);
}

TEST(AudioDsp, LimiterNeverExceedsTheCeiling)
{
    for(const std::uint32_t rate: kRates)
    {
        const auto effect = CreateAudioEffect(Def(AudioEffectKind::Limiter,
                                                  {
                                                      {"ceilingDb", -6.0f},
                                                      {"releaseMs", 5.0f }
        }),
                                              rate);
        Signal signal     = Noise(0.3f, rate);
        for(std::size_t i = 997; i < rate; i += 997)
            signal[2 * i + (i % 2)] = i % 3 == 0 ? -8.0f : 4.0f;
        Feed(*effect, signal);
        EXPECT_LE(Peak(signal), std::pow(10.0f, -6.0f / 20.0f) + 1.0e-6f);
    }
}

TEST(AudioDsp, LimiterLooksAheadInsteadOfClipping)
{
    const auto effect = CreateAudioEffect(Def(AudioEffectKind::Limiter,
                                              {
                                                  {"ceilingDb", -6.0f },
                                                  {"releaseMs", 200.0f}
    }),
                                          kRate);
    Signal signal     = Sine(200.0f, 1.0f, kRate);
    Feed(*effect, signal);
    // Turned down, not flattened: still a sine of the ceiling's amplitude.
    const double peak = Peak(signal, kRate / 2);
    EXPECT_NEAR(peak, std::pow(10.0, -6.0 / 20.0), 0.01);
    EXPECT_NEAR(Rms(signal, kRate / 2, kRate), peak / std::sqrt(2.0), 0.005);
    EXPECT_NEAR(effect->GainReductionDb(), -6.0f, 0.2f);
}

TEST(AudioDsp, LimiterOnlyDelaysQuietSignals)
{
    const auto effect  = CreateAudioEffect(Def(AudioEffectKind::Limiter), kRate);
    const Signal input = Noise(0.2f, 4000);
    Signal output      = input;
    Feed(*effect, output);
    constexpr std::size_t kLookAhead = 72; // 1.5 ms
    for(std::size_t i = 2 * kLookAhead; i < output.size(); ++i)
        ASSERT_EQ(output[i], input[i - 2 * kLookAhead]);
}

TEST(AudioDsp, DelayEchoesAfterTheSetTimeAndFeedsBack)
{
    for(const std::uint32_t rate: kRates)
    {
        const auto effect = CreateAudioEffect(
            Def(AudioEffectKind::Delay,
                {
                    {"timeMs",    10.0f   },
                    {"feedback",  0.5f    },
                    {"dampingHz", 20000.0f}
        }),
            rate);
        const std::size_t delay = rate / 100;
        Signal signal(2 * 4 * delay, 0.0f);
        signal[0] = signal[1] = 1.0f;
        Feed(*effect, signal);
        EXPECT_EQ(Peak(signal, 0, delay), 0.0f) << rate;
        EXPECT_NEAR(signal[2 * delay], 1.0f, 1.0e-4f) << rate;
        // The damped repeat is quieter and smeared over a few samples.
        const float repeat = Peak(signal, 2 * delay, 3 * delay);
        EXPECT_GT(repeat, 0.2f);
        EXPECT_LE(repeat, 0.5f);
        EXPECT_LT(Peak(signal, delay + 1, 2 * delay), 1.0e-3f);
    }
}

TEST(AudioDsp, DelayTimeGlidesWithoutClicks)
{
    const auto effect = CreateAudioEffect(Def(AudioEffectKind::Delay,
                                              {
                                                  {"timeMs",   100.0f},
                                                  {"feedback", 0.0f  }
    }),
                                          kRate);
    Signal signal     = Sine(220.0f, 0.5f, 2 * kRate);
    Signal first(signal.begin(), signal.begin() + kRate);
    Signal second(signal.begin() + kRate, signal.end());
    Feed(*effect, first);
    effect->SetParam(ParamIndex(AudioEffectKind::Delay, "timeMs"), 140.0f);
    Feed(*effect, second);
    // The read head moves at most 0.8 samples per sample, so the echo's pitch bends, no jump.
    EXPECT_LT(LargestStep(second), 0.5f * 2.0f * 3.14159f * 220.0f / kRate * 2.0f);
}

TEST(AudioDsp, ReverbTailGrowsWithTheRoomAndDiesAway)
{
    for(const std::uint32_t rate: kRates)
    {
        const auto tail = [rate](float room) {
            const auto effect =
                CreateAudioEffect(Def(AudioEffectKind::Reverb,
                                      {
                                          {"roomSize",   room},
                                          {"preDelayMs", 0.0f}
            }),
                                  rate);
            Signal signal(2 * 10 * rate, 0.0f);
            const Signal burst = Noise(0.5f, rate / 10);
            std::ranges::copy(burst, signal.begin());
            Feed(*effect, signal);
            EXPECT_TRUE(AllFinite(signal));
            EXPECT_LT(Peak(signal), 1.5f);
            // No DC left behind, and silence in the end.
            double sum = 0.0;
            for(std::size_t i = 2 * rate / 2; i < 2 * rate; ++i) sum += signal[i];
            EXPECT_LT(std::abs(sum / rate), 1.0e-3);
            EXPECT_LT(Rms(signal, 9 * rate, 10 * rate), 1.0e-4);
            return Rms(signal, rate / 2, rate);
        };
        const double small = tail(0.1f);
        const double large = tail(0.9f);
        EXPECT_GT(small, 0.0);
        EXPECT_GT(large, 4.0 * small) << rate;
    }
}

TEST(AudioDsp, ReverbHonoursPreDelayAndWidth)
{
    const auto run = [](float width) {
        const auto effect = CreateAudioEffect(Def(AudioEffectKind::Reverb,
                                                  {
                                                      {"preDelayMs", 50.0f},
                                                      {"width",      width}
        }),
                                              kRate);
        Signal signal(2 * kRate, 0.0f);
        signal[0] = signal[1] = 1.0f;
        Feed(*effect, signal);
        return signal;
    };
    const Signal wide = run(1.0f);
    EXPECT_EQ(Peak(wide, 0, kRate / 20), 0.0f);
    EXPECT_GT(Peak(wide, kRate / 20, kRate / 5), 0.0f);

    const auto side = [](const Signal &signal) {
        float difference = 0.0f;
        for(std::size_t i = 0; i < signal.size(); i += 2)
            difference = std::max(difference, std::abs(signal[i] - signal[i + 1]));
        return difference;
    };
    EXPECT_GT(side(wide), 0.001f);
    EXPECT_LT(side(run(0.0f)), 1.0e-6f);
}

TEST(AudioDsp, DistortionAddsHarmonicsAtACompensatedLevel)
{
    for(const float drive: {0.0f, 0.5f, 1.0f})
    {
        const auto effect = CreateAudioEffect(Def(AudioEffectKind::Distortion,
                                                  {
                                                      {"drive",  drive   },
                                                      {"toneHz", 20000.0f}
        }),
                                              kRate);
        Signal signal     = Sine(200.0f, 0.5f, kRate);
        Feed(*effect, signal);
        EXPECT_NEAR(Peak(signal, kRate / 2), 0.5f, 0.06f) << drive;
        // A sine has a crest factor of 1.41; driven hard it approaches a square.
        const double crest = Peak(signal, kRate / 2) / Rms(signal, kRate / 2, kRate);
        if(drive == 0.0f)
        {
            EXPECT_NEAR(crest, 1.41, 0.05);
        }
        if(drive == 1.0f)
        {
            EXPECT_LT(crest, 1.1);
        }
    }

    const float dull  = EffectGainDb(AudioEffectKind::Distortion,
                                     {
                                         {"drive",  0.0f  },
                                         {"toneHz", 500.0f}
    },
                                     5000.0f);
    const float clear = EffectGainDb(AudioEffectKind::Distortion,
                                     {
                                         {"drive",  0.0f    },
                                         {"toneHz", 20000.0f}
    },
                                     5000.0f);
    EXPECT_LT(dull, clear - 25.0f);
}

TEST(AudioDsp, BypassAndDryAreBitExact)
{
    const Signal input = Noise(0.9f, 4000);
    for(const AudioEffectKind kind: kKinds)
    {
        auto bypassed   = Def(kind);
        bypassed.bypass = true;
        for(const AudioEffectDef &def: {bypassed, Def(kind, {}, 0.0f)})
        {
            const auto effect = CreateAudioEffect(def, kRate);
            Signal output     = input;
            Feed(*effect, output);
            EXPECT_EQ(output, input) << ToString(kind);
            EXPECT_EQ(effect->GainReductionDb(), 0.0f);
        }
    }
}

TEST(AudioDsp, BypassAndWetChangesCrossfade)
{
    for(const AudioEffectKind kind: kKinds)
    {
        const auto effect = CreateAudioEffect(Def(kind), kRate);
        Signal output;
        // A 100 Hz sine at 0.25 moves 0.0033 per sample.
        const Signal input = Sine(100.0f, 0.25f, kRate);
        for(int part = 0; part < 4; ++part)
        {
            effect->SetBypass(part == 1);
            effect->SetWet(part == 3 ? 0.3f : 1.0f);
            Signal slice(input.begin() + part * kRate / 2, input.begin() + (part + 1) * kRate / 2);
            Feed(*effect, slice);
            output.insert(output.end(), slice.begin(), slice.end());
        }
        // Distortion multiplies the slope by its drive.
        const float limit = kind == AudioEffectKind::Distortion ? 0.03f : 0.01f;
        // The first 0.1 s holds the onsets of the limiter and the echoes.
        const std::size_t from = kind == AudioEffectKind::Delay ? kRate / 2 : kRate / 10;
        EXPECT_LT(LargestStep(output, from), limit) << ToString(kind);
    }
}

TEST(AudioDsp, ParameterJumpsDoNotClick)
{
    for(const AudioEffectKind kind: kKinds)
    {
        const auto table   = AudioEffectParams(kind);
        const auto effect  = CreateAudioEffect(Def(kind), kRate);
        const Signal input = Sine(100.0f, 0.1f, kRate / 4);
        Signal output      = input;
        Feed(*effect, output);
        for(const bool high: {true, false, true})
        {
            for(std::size_t i = 0; i < table.size(); ++i)
                effect->SetParam(i, high ? table[i].max : table[i].min);
            Signal slice = input;
            Feed(*effect, slice);
            output.insert(output.end(), slice.begin(), slice.end());
        }
        // A click is a step far beyond the slope of the loudest output (+24 dB at 100 Hz).
        const float slope = std::max(Peak(output), 0.1f) * 2.0f * 3.14159f * 100.0f / kRate;
        // The delay's read head and the driven curve are steeper by design.
        const float steep = kind == AudioEffectKind::Delay        ? 4.0f
                            : kind == AudioEffectKind::Distortion ? 40.0f
                                                                  : 2.5f;
        EXPECT_LT(LargestStep(output, kRate / 10), steep * slope) << ToString(kind);
    }
}

TEST(AudioDsp, RecoversFromNaNAndInfinity)
{
    for(const AudioEffectKind kind: kKinds)
    {
        const auto effect = CreateAudioEffect(Def(kind), kRate);
        Signal bad(2000, std::numeric_limits<float>::quiet_NaN());
        bad[100] = std::numeric_limits<float>::infinity();
        bad[101] = -std::numeric_limits<float>::max();
        Feed(*effect, bad);
        EXPECT_TRUE(AllFinite(bad)) << ToString(kind);

        Signal good = Sine(440.0f, 0.5f, kRate);
        Feed(*effect, good);
        EXPECT_TRUE(AllFinite(good)) << ToString(kind);
        EXPECT_GT(Peak(good, kRate / 2), 0.01f) << ToString(kind);
        for(std::size_t i = 0; i < AudioEffectParams(kind).size(); ++i)
            effect->SetParam(i, std::numeric_limits<float>::quiet_NaN());
        effect->SetWet(std::numeric_limits<float>::quiet_NaN());
        Feed(*effect, good);
        EXPECT_TRUE(AllFinite(good)) << ToString(kind);
    }
}

TEST(AudioDsp, StaysBoundedAtExtremeSettings)
{
    for(const std::uint32_t rate: kRates)
        for(const AudioEffectKind kind: kKinds)
        {
            const auto table  = AudioEffectParams(kind);
            const auto effect = CreateAudioEffect(Def(kind), rate);
            std::mt19937 random(3);
            const Signal noise = Noise(1.0f, 512);
            float peak         = 0.0f;
            bool finite        = true;
            for(int block = 0; block < 400; ++block)
            {
                // Out-of-range values on purpose: they must be clamped.
                for(std::size_t i = 0; i < table.size(); ++i)
                {
                    const unsigned pick = random() % 4;
                    effect->SetParam(i, pick == 0   ? table[i].min
                                        : pick == 1 ? table[i].max
                                        : pick == 2 ? -1.0e9f
                                                    : 1.0e9f);
                }
                Signal signal = noise;
                effect->Process(signal.data(), 512);
                finite &= AllFinite(signal);
                peak = std::max(peak, Peak(signal));
            }
            EXPECT_TRUE(finite) << ToString(kind) << " " << rate;
            // A +24 dB bell or shelf with q at 18 rings loud, but it does not run away.
            EXPECT_LT(peak, 400.0f) << ToString(kind) << " " << rate;
        }
}

TEST(AudioDsp, ResetForgetsTheTail)
{
    for(const AudioEffectKind kind: kKinds)
    {
        const auto effect = CreateAudioEffect(Def(kind), kRate);
        Signal signal     = Noise(0.8f, kRate);
        Feed(*effect, signal);
        effect->Reset();
        Signal silence(2 * kRate, 0.0f);
        Feed(*effect, silence);
        EXPECT_EQ(Peak(silence), 0.0f) << ToString(kind);
    }
}

TEST(AudioDspVoiceFilter, OpenIsBitExact)
{
    VoiceFilter filter;
    filter.Prepare(kRate);
    const Signal input = Noise(1.0f, 4000);
    Signal output      = input;
    Feed(filter, output);
    EXPECT_EQ(output, input);
}

TEST(AudioDspVoiceFilter, FiltersAtTheSetCutoffs)
{
    for(const std::uint32_t rate: kRates)
    {
        VoiceFilter filter;
        filter.Prepare(rate);
        filter.SetLowPassHz(1000.0f);
        EXPECT_NEAR(GainDb(filter, 1000.0f, rate), -3.0f, 0.2f);
        EXPECT_LT(GainDb(filter, 8000.0f, rate), -34.0f);
        filter.SetLowPassHz(20000.0f);
        filter.SetHighPassHz(1000.0f);
        EXPECT_LT(GainDb(filter, 125.0f, rate), -34.0f);
        EXPECT_NEAR(GainDb(filter, 8000.0f, rate), 0.0f, 0.2f);
    }
}

TEST(AudioDspVoiceFilter, ClosesAndReopensWithoutClicksThenPassesThrough)
{
    VoiceFilter filter;
    filter.Prepare(kRate);
    const Signal input = Sine(100.0f, 0.25f, kRate / 4);
    Signal output;
    const std::pair<float, float> steps[]{
        {20000.0f, 20.0f },
        {200.0f,   20.0f },
        {20000.0f, 400.0f},
        {20000.0f, 20.0f },
        {20000.0f, 20.0f }
    };
    for(const auto &[low, high]: steps)
    {
        filter.SetLowPassHz(low);
        filter.SetHighPassHz(high);
        Signal slice = input;
        Feed(filter, slice);
        output.insert(output.end(), slice.begin(), slice.end());
        if(&low == &steps[4].first)
        {
            EXPECT_EQ(slice, input);
        }
    }
    EXPECT_LT(LargestStep(output), 0.01f);
}

TEST(AudioDspVoiceFilter, RecoversFromNaN)
{
    VoiceFilter filter;
    filter.Prepare(kRate);
    filter.SetLowPassHz(500.0f);
    filter.SetHighPassHz(100.0f);
    filter.SetHighPassHz(std::numeric_limits<float>::quiet_NaN());
    Signal bad(512, std::numeric_limits<float>::quiet_NaN());
    Feed(filter, bad);
    EXPECT_TRUE(AllFinite(bad));
    EXPECT_NEAR(GainDb(filter, 250.0f), 0.0f, 1.0f);
}
