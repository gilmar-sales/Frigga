#pragma once

#include "DeviceLink.hpp"
#include "GraphQueue.hpp"
#include "Miniaudio.hpp"

#include <atomic>
#include <cstdint>
#include <memory>

namespace FRIGGA_NAMESPACE::mix
{

    /// The ma_engine, always deviceless: it mixes into whatever Mix is given, by the device's
    /// callback, by the caller, or by Advance while no device is listening.
    class Backend
    {
      public:
        Backend() = default;
        ~Backend();

        Backend(const Backend &)            = delete;
        Backend &operator=(const Backend &) = delete;

        [[nodiscard]] ma_result Start(std::uint32_t sampleRate);
        /// Starts opening a device; returns at once.
        void Connect(DeviceLink::Setup setup);
        /// Lets go of the device; afterwards the graph is this thread's.
        void Disconnect();

        /// Mixes interleaved stereo. One caller at a time.
        void Mix(float *stereo, std::uint32_t frames);

        /// Watches the device and, with none consuming, lets @p seconds pass.
        DeviceLink::Change Advance(float seconds);

        [[nodiscard]] const DeviceLink *Device() const
        {
            return mDevice.get();
        }

        [[nodiscard]] ma_engine *Engine()
        {
            return &mEngine;
        }

        [[nodiscard]] GraphQueue &Queue()
        {
            return mQueue;
        }

        [[nodiscard]] std::uint64_t Now() const
        {
            return ma_engine_get_time_in_pcm_frames(&mEngine);
        }

        [[nodiscard]] std::uint32_t SampleRate() const
        {
            return ma_engine_get_sample_rate(&mEngine);
        }

        [[nodiscard]] std::uint64_t Frames(float seconds) const
        {
            return seconds > 0.0f
                       ? static_cast<std::uint64_t>(static_cast<double>(seconds) * SampleRate() + 0.5)
                       : 0;
        }

        /// How far ahead an exact time has to be for the audio thread not to have passed it.
        [[nodiscard]] std::uint64_t Margin() const
        {
            return mDevice && mDevice->Consuming() ? 2 * std::uint64_t {mDevice->PeriodFrames()}
                                                   : 0;
        }

        [[nodiscard]] float DspLoad() const
        {
            return mDspLoad.load(std::memory_order_relaxed);
        }

      private:
        mutable ma_engine           mEngine {};
        bool                        mStarted = false;
        GraphQueue                  mQueue;
        std::shared_ptr<MixGate>    mGate = std::make_shared<MixGate>();
        std::unique_ptr<DeviceLink> mDevice;
        double                      mCarry = 0.0; ///< Frames Advance still owes.
        std::atomic<float>          mDspLoad {0.0f};
    };

} // namespace FRIGGA_NAMESPACE::mix
