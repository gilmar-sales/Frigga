#pragma once

#include <Frigga/Audio/MiniaudioEngine.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace FRIGGA_NAMESPACE::mix
{

    /// What every output renders into. Shared with the output threads, which may outlive the
    /// engine: a device stuck in its sound server cannot be joined.
    struct MixGate
    {
        /// Whoever holds it mixes. Only ever tried, never waited for, by the audio thread.
        std::atomic<bool>          busy {false};
        std::function<void(float *, std::uint32_t)> mix; ///< Guarded by busy.
        std::atomic<std::uint64_t> calls {0};           ///< Blocks a device has asked for.

        [[nodiscard]] bool TryMix(float *stereo, std::uint32_t frames)
        {
            if(busy.exchange(true, std::memory_order_acquire))
            {
                return false;
            }
            if(mix)
            {
                mix(stereo, frames);
            }
            busy.store(false, std::memory_order_release);
            return true;
        }
    };

    /// Keeps a device feeding from the gate without ever letting it block the main thread.
    ///
    /// Sound servers can leave a connect or a disconnect unanswered forever, and a device can
    /// open and then never ask for audio. So each attempt opens and closes on a thread of its
    /// own, and only the callbacks arriving say that it works. Main thread.
    class DeviceLink
    {
      public:
        struct Setup
        {
            std::function<std::shared_ptr<IAudioOutput>()> make;
            std::uint32_t sampleRate = 48000;
            float         graceSec   = 0.5f;
            float         retrySec   = 3.0f;
        };

        enum class Change : std::uint8_t
        {
            None,
            Consuming, ///< The device is asking for audio (again).
            Silent,    ///< Nobody is: the caller has to mix.
        };

        DeviceLink(std::shared_ptr<MixGate> gate, Setup setup);
        /// Waits a moment for the device to close, and leaves it behind when it does not.
        ~DeviceLink();

        DeviceLink(const DeviceLink &)            = delete;
        DeviceLink &operator=(const DeviceLink &) = delete;

        /// Looks at the callbacks since the last call, and retries a dead device.
        [[nodiscard]] Change Poll();

        [[nodiscard]] bool Consuming() const
        {
            return mState == Change::Consuming;
        }

        [[nodiscard]] bool Silent() const
        {
            return mState == Change::Silent;
        }

        /// Frames per callback; 0 until a device is open.
        [[nodiscard]] std::uint32_t PeriodFrames() const;
        /// What was opened; empty until then, or when it failed.
        [[nodiscard]] std::string Description() const;

      private:
        struct Attempt
        {
            std::mutex                 mutex;
            std::condition_variable    changed;
            std::atomic<bool>          abandoned {false};
            std::atomic<std::uint32_t> period {0};
            std::string                description; ///< Guarded by mutex.
            bool                       failed = false;
            bool                       over   = false; ///< Its thread is done with the device.
        };

        using Clock = std::chrono::steady_clock;

        void open();
        void abandon();
        /// Opens the device again, unless too many earlier attempts never returned.
        void retry();

        std::shared_ptr<MixGate>              mGate;
        Setup                                 mSetup;
        std::shared_ptr<Attempt>              mAttempt;
        std::vector<std::shared_ptr<Attempt>> mAbandoned;
        Change                                mState = Change::None;
        std::uint64_t                         mCalls = 0;
        Clock::time_point                     mOpened;
        Clock::time_point                     mProgress;
        Clock::time_point                     mSince; ///< Consuming without a gap since then.
        float                                 mDelay; ///< Before the next retry; backs off.
    };

    /// The system's default playback device.
    [[nodiscard]] std::shared_ptr<IAudioOutput> MakeSystemOutput();

} // namespace FRIGGA_NAMESPACE::mix
