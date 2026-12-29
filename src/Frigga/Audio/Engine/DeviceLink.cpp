#include "DeviceLink.hpp"

#include "Miniaudio.hpp"


namespace FRIGGA_NAMESPACE::mix
{

    namespace
    {
        constexpr std::size_t kMaxStuck   = 3; ///< Threads left inside the sound server.
        constexpr float       kMaxBackoff = 10.0f; ///< Times the first retry delay.
        /// A device has to keep asking this long to count as working: one that only prefills
        /// its buffer and stalls must not be reopened at full rate.
        constexpr float kProvenSec = 2.0f;
        constexpr auto  kCloseWait = std::chrono::seconds(1);

        class SystemOutput final: public IAudioOutput
        {
          public:
            ~SystemOutput() override
            {
                Close();
            }

            bool Open(std::uint32_t sampleRate, Render render) override
            {
                mRender = std::move(render);
                // The engine mixes stereo at its own rate; miniaudio converts for the device.
                ma_device_config config  = ma_device_config_init(ma_device_type_playback);
                config.playback.format   = ma_format_f32;
                config.playback.channels = 2;
                config.sampleRate        = sampleRate;
                config.dataCallback      = &SystemOutput::callback;
                config.pUserData         = this;
                if(ma_device_init(nullptr, &config, &mDevice) != MA_SUCCESS)
                {
                    return false;
                }
                mOpen = true;
                return ma_device_start(&mDevice) == MA_SUCCESS;
            }

            void Close() override
            {
                if(mOpen)
                {
                    ma_device_uninit(&mDevice);
                    mOpen = false;
                }
            }

            std::uint32_t PeriodFrames() const override
            {
                return mOpen ? mDevice.playback.internalPeriodSizeInFrames : 0;
            }

            std::string Description() const override
            {
                return mOpen ? std::string(ma_get_backend_name(mDevice.pContext->backend)) +
                                   " - " + mDevice.playback.name
                             : std::string {};
            }

          private:
            static void callback(ma_device *device, void *output, const void * /*input*/,
                                 ma_uint32 frames)
            {
                static_cast<SystemOutput *>(device->pUserData)
                    ->mRender(static_cast<float *>(output), frames);
            }

            ma_device mDevice {};
            bool      mOpen = false;
            Render    mRender;
        };
    } // namespace

    std::shared_ptr<IAudioOutput> MakeSystemOutput()
    {
        return std::make_shared<SystemOutput>();
    }

    DeviceLink::DeviceLink(std::shared_ptr<MixGate> gate, Setup setup)
        : mGate(std::move(gate)), mSetup(std::move(setup)), mDelay(mSetup.retrySec)
    {
        open();
    }

    DeviceLink::~DeviceLink()
    {
        abandon();
        const auto until = Clock::now() + kCloseWait;
        for(const auto &attempt : mAbandoned)
        {
            std::unique_lock lock(attempt->mutex);
            attempt->changed.wait_until(lock, until, [&] { return attempt->over; });
        }
    }

    void DeviceLink::open()
    {
        mAttempt  = std::make_shared<Attempt>();
        mOpened   = Clock::now();
        if(mState == Change::None)
        {
            mProgress = mOpened;
        }

        std::thread([attempt = mAttempt, gate = mGate, make = mSetup.make,
                     rate = mSetup.sampleRate] {
            const std::shared_ptr<IAudioOutput> output = make();
            const bool                          opened =
                output &&
                output->Open(rate, [attempt, gate](float *stereo, std::uint32_t frames) {
                    // A late device that was given up on must not advance the engine.
                    if(attempt->abandoned.load(std::memory_order_relaxed))
                    {
                        return;
                    }
                    gate->calls.fetch_add(1, std::memory_order_relaxed);
                    (void)gate->TryMix(stereo, frames);
                });
            {
                std::unique_lock lock(attempt->mutex);
                attempt->failed = !opened;
                if(opened)
                {
                    attempt->description = output->Description();
                    attempt->period.store(output->PeriodFrames(), std::memory_order_relaxed);
                    attempt->changed.wait(lock, [&] { return attempt->abandoned.load(); });
                }
            }
            if(output)
            {
                output->Close();
            }
            const std::lock_guard lock(attempt->mutex);
            attempt->over = true;
            attempt->changed.notify_all();
        }).detach();
    }

    void DeviceLink::abandon()
    {
        {
            // Under the lock, so the wake is not missed; an attempt stuck in Open holds none.
            const std::lock_guard lock(mAttempt->mutex);
            mAttempt->abandoned.store(true);
        }
        mAttempt->changed.notify_all();
        mAbandoned.push_back(mAttempt);
    }

    DeviceLink::Change DeviceLink::Poll()
    {
        const auto          now   = Clock::now();
        const std::uint64_t calls = mGate->calls.load(std::memory_order_relaxed);
        const Change        was   = mState;
        const auto since = [&](Clock::time_point from) {
            return std::chrono::duration<float>(now - from).count();
        };

        if(calls != mCalls)
        {
            mCalls    = calls;
            mProgress = now;
            if(mState != Change::Consuming)
            {
                mState = Change::Consuming;
                mSince = now;
            }
            else if(since(mSince) > kProvenSec)
            {
                mDelay = mSetup.retrySec;
            }
        }
        else
        {
            bool failed = false;
            {
                const std::unique_lock lock(mAttempt->mutex, std::try_to_lock);
                failed = lock.owns_lock() && mAttempt->failed;
            }
            if(failed || since(mProgress) > mSetup.graceSec)
            {
                mState = Change::Silent;
            }
            if(mState == Change::Silent && since(mOpened) > mDelay && since(mProgress) > mDelay)
            {
                retry();
            }
        }
        return mState != was ? mState : Change::None;
    }

    void DeviceLink::retry()
    {
        std::erase_if(mAbandoned, [](const std::shared_ptr<Attempt> &attempt) {
            const std::unique_lock lock(attempt->mutex, std::try_to_lock);
            return lock.owns_lock() && attempt->over;
        });
        if(mAbandoned.size() >= kMaxStuck)
        {
            return;
        }
        abandon();
        open();
        mDelay = std::min(2.0f * mDelay, kMaxBackoff * mSetup.retrySec);
    }

    std::uint32_t DeviceLink::PeriodFrames() const
    {
        return mAttempt->period.load(std::memory_order_relaxed);
    }

    std::string DeviceLink::Description() const
    {
        // The attempt's lock is free once it is open, and an opening one holds none.
        const std::lock_guard lock(mAttempt->mutex);
        return mAttempt->description;
    }

} // namespace FRIGGA_NAMESPACE::mix
