#include "Backend.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <thread>

namespace FRIGGA_NAMESPACE::mix
{

    namespace
    {
        /// Block of the graph; also how often a parameter ramp is retargeted.
        constexpr std::uint32_t kBlock = 256;
    } // namespace

    Backend::~Backend()
    {
        if(mStarted)
        {
            Disconnect();
            // Retired nodes belong to this engine's graph.
            mQueue.Run();
            mQueue.Reclaim();
            ma_engine_uninit(&mEngine);
        }
    }

    ma_result Backend::Start(std::uint32_t sampleRate)
    {
        ma_engine_config config = ma_engine_config_init();
        // Voices, filters and effects are all stereo.
        config.channels           = 2;
        config.noDevice           = MA_TRUE;
        config.sampleRate         = sampleRate;
        config.periodSizeInFrames = kBlock;
        const ma_result result    = ma_engine_init(&config, &mEngine);
        mStarted                  = result == MA_SUCCESS;
        return result;
    }

    void Backend::Connect(DeviceLink::Setup setup)
    {
        mGate->mix = [this](float *stereo, std::uint32_t frames) { Mix(stereo, frames); };
        mDevice    = std::make_unique<DeviceLink>(mGate, std::move(setup));
    }

    void Backend::Disconnect()
    {
        // A device that cannot be closed keeps calling: cut it off from the graph first.
        while(mGate->busy.exchange(true, std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        mGate->mix = nullptr;
        mGate->busy.store(false, std::memory_order_release);
        mDevice.reset();
    }

    void Backend::Mix(float *stereo, std::uint32_t frames)
    {
        const auto begin = std::chrono::steady_clock::now();
        mQueue.Run();
        ma_engine_read_pcm_frames(&mEngine, stereo, frames, nullptr);
        if(frames == 0)
        {
            return;
        }
        const std::chrono::duration<float> spent = std::chrono::steady_clock::now() - begin;
        const float load = spent.count() * static_cast<float>(SampleRate()) / frames;
        const float last = mDspLoad.load(std::memory_order_relaxed);
        mDspLoad.store(last + 0.05f * (load - last), std::memory_order_relaxed);
    }

    DeviceLink::Change Backend::Advance(float seconds)
    {
        if(!mDevice)
        {
            return DeviceLink::Change::None;
        }
        const DeviceLink::Change change = mDevice->Poll();
        // Until a device is known to be missing, sounds wait for it rather than play unheard.
        if(!mDevice->Silent())
        {
            mCarry = 0.0;
            return change;
        }
        if(seconds > 0.0f)
        {
            mCarry += std::min(seconds, 0.25f) * static_cast<double>(SampleRate());
            std::array<float, 2 * kBlock> scratch;
            while(mCarry >= kBlock && mGate->TryMix(scratch.data(), kBlock))
            {
                mCarry -= kBlock;
            }
        }
        return change;
    }

} // namespace FRIGGA_NAMESPACE::mix
