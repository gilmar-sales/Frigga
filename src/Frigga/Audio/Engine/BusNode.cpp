#include "BusNode.hpp"

#include <Frigga/Audio/AudioMath.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace FRIGGA_NAMESPACE::mix
{

    namespace
    {
        constexpr float kMeterDecaySeconds = 0.3f;
    }

    // Continuous, so reverb tails ring out and meters fall with nothing playing.
    const ma_node_vtable BusNode::kVTable = {&BusNode::process, nullptr, 1, kOutputs,
                                             MA_NODE_FLAG_CONTINUOUS_PROCESSING};

    BusNode::~BusNode()
    {
        if(mInitialized)
        {
            ma_node_uninit(&mHook.base, nullptr);
        }
    }

    bool BusNode::Init(ma_engine *engine)
    {
        mEngine    = engine;
        mHook.self = this;

        const ma_uint32 inputs[] = {2};
        ma_uint32       outputs[kOutputs];
        std::fill_n(outputs, kOutputs, 2u);
        ma_node_config config  = ma_node_config_init();
        config.vtable          = &kVTable;
        config.pInputChannels  = inputs;
        config.pOutputChannels = outputs;
        mInitialized = ma_node_init(ma_engine_get_node_graph(engine), &config, nullptr,
                                    &mHook.base) == MA_SUCCESS;
        return mInitialized;
    }

    float BusNode::duck(std::uint32_t frames)
    {
        float total = 0.0f;
        if(mDucks != nullptr)
        {
            const float seconds =
                static_cast<float>(frames) / static_cast<float>(ma_engine_get_sample_rate(mEngine));
            for(Duck &duck : *mDucks)
            {
                const bool  loud = duck.trigger->load(std::memory_order_relaxed) > duck.threshold;
                const float goal = loud ? duck.amountDb : 0.0f;
                const float tau =
                    goal < duck.currentDb ? duck.attackSeconds : duck.releaseSeconds;
                duck.currentDb +=
                    (goal - duck.currentDb) * (tau > 0.0f ? 1.0f - std::exp(-seconds / tau) : 1.0f);
                total += duck.currentDb;
            }
        }
        mDuckDb.store(total, std::memory_order_relaxed);
        return total;
    }

    void BusNode::render(const float *in, float **out, std::uint32_t frames)
    {
        float *main = out[0];
        std::memcpy(main, in, frames * 2 * sizeof(float));
        if(mChain != nullptr)
        {
            for(const auto &effect : *mChain)
            {
                effect->Process(main, frames);
            }
        }

        std::array<float, kOutputs> target;
        target[0] = mGain.load(std::memory_order_relaxed);
        for(std::size_t i = 0; i < kMaxAudioSends; ++i)
        {
            // Sends are post-fader.
            target[i + 1] = mSendGains[i].load(std::memory_order_relaxed);
        }
        const float duckGain = std::pow(10.0f, duck(frames) / 20.0f);
        const float open = mMainOpen.load(std::memory_order_relaxed);
        if(mSnap)
        {
            mOpen     = open;
            mCurrent  = target;
            mDuckGain = duckGain;
            mSnap     = false;
        }

        const float inverse = 1.0f / static_cast<float>(frames);
        std::array<float, kOutputs> step;
        for(std::size_t i = 0; i < kOutputs; ++i)
        {
            step[i] = (target[i] - mCurrent[i]) * inverse;
        }
        const float duckStep = (duckGain - mDuckGain) * inverse;

        const float openStep = (open - mOpen) * inverse;

        float peakLeft = 0.0f, peakRight = 0.0f, squares = 0.0f;
        for(std::uint32_t frame = 0; frame < frames; ++frame)
        {
            for(std::size_t i = 0; i < kOutputs; ++i)
            {
                mCurrent[i] += step[i];
            }
            mDuckGain += duckStep;
            const float fader = mCurrent[0] * mDuckGain;
            const float left  = main[2 * frame] * fader;
            const float right = main[2 * frame + 1] * fader;
            mOpen += openStep;
            main[2 * frame]     = left * mOpen;
            main[2 * frame + 1] = right * mOpen;
            for(std::size_t i = 1; i < kOutputs; ++i)
            {
                out[i][2 * frame]     = left * mCurrent[i];
                out[i][2 * frame + 1] = right * mCurrent[i];
            }
            peakLeft  = std::max(peakLeft, std::abs(left));
            peakRight = std::max(peakRight, std::abs(right));
            squares += left * left + right * right;
        }
        mCurrent  = target;
        mOpen     = open;
        mDuckGain = duckGain;

        const float decay = std::exp(-static_cast<float>(frames) /
                                     (kMeterDecaySeconds * ma_engine_get_sample_rate(mEngine)));
        mLevel.store(std::max(peakLeft, peakRight), std::memory_order_relaxed);
        mPeakLeft.store(std::max(peakLeft, PeakLeft() * decay), std::memory_order_relaxed);
        mPeakRight.store(std::max(peakRight, PeakRight() * decay), std::memory_order_relaxed);
        mMeanSquare = std::max(squares * inverse * 0.5f, mMeanSquare * decay * decay);
        if(mMeanSquare < 1.0e-12f)
        {
            mMeanSquare = 0.0f;
        }
        mRms.store(std::sqrt(mMeanSquare), std::memory_order_relaxed);
    }

    void BusNode::process(ma_node *node, const float **in, ma_uint32 * /*inFrames*/, float **out,
                          ma_uint32 *outFrames)
    {
        Hook<ma_node_base, BusNode>::From(node).render(in[0], out, *outFrames);
    }

} // namespace FRIGGA_NAMESPACE::mix
