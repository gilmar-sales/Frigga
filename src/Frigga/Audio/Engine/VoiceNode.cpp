#include "VoiceNode.hpp"

#include <algorithm>
#include <cstring>

namespace FRIGGA_NAMESPACE::mix
{

    const ma_node_vtable VoiceNode::kVTable = {&VoiceNode::process, nullptr, 1, kOutputs,
                                               MA_NODE_FLAG_CONTINUOUS_PROCESSING};

    VoiceNode::~VoiceNode()
    {
        if(mInitialized)
        {
            ma_node_uninit(&mHook.base, nullptr);
        }
    }

    bool VoiceNode::Init(ma_engine *engine)
    {
        mEngine    = engine;
        mHook.self = this;
        mFilter.Prepare(ma_engine_get_sample_rate(engine));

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

    void VoiceNode::Ramp(Line line, std::uint64_t start, std::uint64_t length, float target)
    {
        RampState          &ramp    = mRamps[static_cast<std::size_t>(line)];
        const std::uint32_t version = ramp.version.load();
        ramp.version.store(version + 1);
        ramp.start.store(start);
        ramp.length.store(length);
        ramp.target.store(target);
        ramp.version.store(version + 2);
    }

    void VoiceNode::RampState::Receive()
    {
        const std::uint32_t current = version.load();
        if(current == seen || (current & 1u) != 0)
        {
            return;
        }
        const Segment segment {.start = start.load(), .length = length.load(), .to = target.load()};
        if(version.load() != current)
        {
            return; // Being rewritten: take it next block.
        }
        seen       = current;
        pending    = segment;
        hasPending = true;
    }

    float VoiceNode::RampState::Advance(std::uint64_t time)
    {
        if(hasPending && time >= pending.start)
        {
            active      = pending;
            active.from = level;
            hasPending  = false;
        }
        if(time >= active.start)
        {
            level = time - active.start >= active.length
                        ? active.to
                        : active.from + (active.to - active.from) *
                                            (static_cast<float>(time - active.start) /
                                             static_cast<float>(active.length));
        }
        return level;
    }

    void VoiceNode::render(const float *in, float **out, std::uint32_t frames)
    {
        std::memcpy(out[0], in, frames * 2 * sizeof(float));
        mFilter.Process(out[0], frames);
        for(RampState &ramp : mRamps)
        {
            ramp.Receive();
        }

        std::array<float, kOutputs> target;
        std::array<float, kOutputs> step;
        for(std::size_t i = 0; i < kOutputs; ++i)
        {
            target[i] = mTargets[i].load(std::memory_order_relaxed);
            if(mSnap)
            {
                mCurrent[i] = target[i];
            }
            step[i] = (target[i] - mCurrent[i]) / static_cast<float>(frames);
        }
        mSnap = false;

        const std::uint64_t now        = ma_engine_get_time_in_pcm_frames(mEngine);
        const std::uint64_t fadeStart  = mFadeInStart.load(std::memory_order_relaxed);
        const std::uint64_t fadeLength = mFadeInLength.load(std::memory_order_relaxed);
        for(std::uint32_t frame = 0; frame < frames; ++frame)
        {
            const std::uint64_t time  = now + frame;
            float               level = mRamps[0].Advance(time) * mRamps[1].Advance(time);
            if(fadeLength > 0 && time < fadeStart + fadeLength)
            {
                level *= time <= fadeStart ? 0.0f
                                           : static_cast<float>(time - fadeStart) /
                                                 static_cast<float>(fadeLength);
            }

            const float left  = out[0][2 * frame] * level;
            const float right = out[0][2 * frame + 1] * level;
            for(std::size_t i = kOutputs; i-- > 0;)
            {
                mCurrent[i] += step[i];
                out[i][2 * frame]     = left * mCurrent[i];
                out[i][2 * frame + 1] = right * mCurrent[i];
            }
        }
        mCurrent = target;
    }

    void VoiceNode::process(ma_node *node, const float **in, ma_uint32 * /*inFrames*/, float **out,
                            ma_uint32 *outFrames)
    {
        Hook<ma_node_base, VoiceNode>::From(node).render(in[0], out, *outFrames);
    }

} // namespace FRIGGA_NAMESPACE::mix
