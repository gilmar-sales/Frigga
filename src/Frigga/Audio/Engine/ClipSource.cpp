#include "ClipSource.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

namespace FRIGGA_NAMESPACE::mix
{

    const ma_data_source_vtable ClipSource::kVTable = {
        &ClipSource::onRead, &ClipSource::onSeek, &ClipSource::onGetDataFormat,
        &ClipSource::onGetCursor, nullptr, nullptr, 0};

    ClipSource::~ClipSource()
    {
        if(mStreaming)
        {
            ma_resource_manager_data_source_uninit(&mStream);
        }
        if(mInitialized)
        {
            ma_data_source_uninit(&mHook.base);
        }
    }

    bool ClipSource::Init(ma_engine *engine, Setup setup)
    {
        mEngine  = engine;
        mSamples = std::move(setup.samples);
        mBegin   = setup.begin;
        mLength  = setup.length;
        mCursor  = setup.position;
        mCatchUp = setup.catchUp;
        mStartFrame.store(setup.startFrame, std::memory_order_relaxed);
        mLooping.store(setup.loop, std::memory_order_relaxed);
        mPitch.store(setup.pitch, std::memory_order_relaxed);
        mPosition.store(setup.position, std::memory_order_relaxed);

        if(mSamples)
        {
            mChannels = mSamples->channels;
        }
        else
        {
            const std::string path = PathForMiniaudio(setup.path);
            // Waits for the first pages only; the job thread decodes the rest.
            if(ma_resource_manager_data_source_init(
                   ma_engine_get_resource_manager(engine), path.c_str(),
                   MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_STREAM |
                       MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_WAIT_INIT,
                   nullptr, &mStream) != MA_SUCCESS)
            {
                return false;
            }
            mStreaming = true;
            ma_data_source_set_range_in_pcm_frames(&mStream, mBegin, mBegin + mLength);
            ma_data_source_set_looping(&mStream, setup.loop ? MA_TRUE : MA_FALSE);
            // A catching-up stream cannot seek from the audio thread without a gap: it seeks
            // here and is late by the time it takes to attach.
            mCatchUp = false;
            if(mCursor > 0)
            {
                ma_data_source_seek_to_pcm_frame(&mStream, mCursor);
            }
            // Trimming and seeking leave the pages to the job thread again. Wait for them,
            // briefly, or the voice would start late.
            ma_uint64 ready = 0;
            for(int i = 0; i < 50 && (mBegin > 0 || mCursor > 0); ++i)
            {
                if(ma_resource_manager_data_source_get_available_frames(&mStream, &ready) !=
                       MA_BUSY &&
                   ready > 0)
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if(ma_data_source_get_data_format(&mStream, nullptr, &mChannels, nullptr, nullptr, 0) !=
               MA_SUCCESS)
            {
                return false;
            }
        }
        if(mChannels == 0 || mLength == 0)
        {
            return false;
        }

        ma_data_source_config config = ma_data_source_config_init();
        config.vtable                = &kVTable;
        mHook.self                   = this;
        mInitialized = ma_data_source_init(&config, &mHook.base) == MA_SUCCESS;
        return mInitialized;
    }

    void ClipSource::SetLooping(bool loop)
    {
        mLooping.store(loop, std::memory_order_relaxed);
        if(mStreaming)
        {
            ma_data_source_set_looping(&mStream, loop ? MA_TRUE : MA_FALSE);
        }
    }

    ma_uint64 ClipSource::wrap(std::uint64_t position)
    {
        if(position < mLength)
        {
            return position;
        }
        return mLooping.load(std::memory_order_relaxed) ? position % mLength : mLength;
    }

    void ClipSource::copy(float *out, std::uint64_t frames, std::uint64_t &produced)
    {
        const bool loop = mLooping.load(std::memory_order_relaxed);
        if(mStreaming)
        {
            ma_uint64       got    = 0;
            const ma_result result = ma_data_source_read_pcm_frames(&mStream, out, frames, &got);
            mCursor                = wrap(mCursor + got);
            produced += got;
            if(result == MA_AT_END && !loop)
            {
                mDone.store(true, std::memory_order_release);
            }
            else if(got < frames)
            {
                // The next page is not decoded yet: wait for it in silence.
                std::memset(out + got * mChannels, 0, (frames - got) * mChannels * sizeof(float));
                produced += frames - got;
            }
            return;
        }

        std::uint64_t done = 0;
        while(done < frames)
        {
            if(mCursor >= mLength)
            {
                if(!loop)
                {
                    break;
                }
                mCursor = 0;
            }
            const std::uint64_t count = std::min(frames - done, mLength - mCursor);
            std::memcpy(out + done * mChannels,
                        mSamples->data.data() + (mBegin + mCursor) * mChannels,
                        count * mChannels * sizeof(float));
            mCursor += count;
            done += count;
        }
        produced += done;
        if(!loop && mCursor >= mLength)
        {
            mDone.store(true, std::memory_order_release);
        }
    }

    void ClipSource::read(float *out, std::uint64_t frames, std::uint64_t &produced)
    {
        const std::uint64_t block = ma_engine_get_time_in_pcm_frames(mEngine);
        if(block != mBlock)
        {
            mBlock    = block;
            mConsumed = 0;
        }
        const double pitch = std::max(0.01f, mPitch.load(std::memory_order_relaxed));
        const auto   time  = [&] {
            return static_cast<double>(block) + static_cast<double>(mConsumed + produced) / pitch;
        };
        const auto silence = [&](std::uint64_t count) {
            std::memset(out + produced * mChannels, 0, count * mChannels * sizeof(float));
            produced += count;
        };

        if(!mStarted)
        {
            const auto start = static_cast<double>(mStartFrame.load(std::memory_order_relaxed));
            if(start > time())
            {
                const auto lead = static_cast<std::uint64_t>(std::llround((start - time()) * pitch));
                silence(std::min(frames, lead));
                if(produced == frames)
                {
                    return;
                }
            }
            else if(mCatchUp)
            {
                const auto late = static_cast<std::uint64_t>(std::llround((time() - start) * pitch));
                mCursor         = wrap(mCursor + late);
            }
            mStarted = true;
        }

        std::uint64_t       wanted = frames - produced;
        const std::uint64_t hold   = mHoldFrame.load(std::memory_order_relaxed);
        if(hold != kNever)
        {
            const double until = (static_cast<double>(hold) - time()) * pitch;
            wanted             = std::min(
                wanted, static_cast<std::uint64_t>(std::llround(std::max(0.0, until))));
        }
        if(wanted > 0)
        {
            copy(out + produced * mChannels, wanted, produced);
        }
        if(hold != kNever && !mDone.load(std::memory_order_relaxed))
        {
            silence(frames - produced);
        }
        mPosition.store(mCursor, std::memory_order_relaxed);
    }

    ma_result ClipSource::onRead(ma_data_source *source, void *out, ma_uint64 frames,
                                 ma_uint64 *read)
    {
        ClipSource   &self     = Hook<ma_data_source_base, ClipSource>::From(source);
        std::uint64_t produced = 0;
        self.read(static_cast<float *>(out), frames, produced);
        self.mConsumed += produced;
        *read = produced;
        return produced == 0 ? MA_AT_END : MA_SUCCESS;
    }

    ma_result ClipSource::onSeek(ma_data_source * /*source*/, ma_uint64 /*frame*/)
    {
        // The position is set up front; miniaudio only seeks to restart a finished sound.
        return MA_NOT_IMPLEMENTED;
    }

    ma_result ClipSource::onGetDataFormat(ma_data_source *source, ma_format *format,
                                          ma_uint32 *channels, ma_uint32 *sampleRate,
                                          ma_channel *channelMap, size_t channelMapCapacity)
    {
        const ClipSource &self = Hook<ma_data_source_base, ClipSource>::From(source);
        if(format != nullptr)
        {
            *format = ma_format_f32;
        }
        if(channels != nullptr)
        {
            *channels = self.mChannels;
        }
        if(sampleRate != nullptr)
        {
            *sampleRate = ma_engine_get_sample_rate(self.mEngine);
        }
        if(channelMap != nullptr)
        {
            ma_channel_map_init_standard(ma_standard_channel_map_default, channelMap,
                                         channelMapCapacity, self.mChannels);
        }
        return MA_SUCCESS;
    }

    ma_result ClipSource::onGetCursor(ma_data_source *source, ma_uint64 *cursor)
    {
        *cursor = Hook<ma_data_source_base, ClipSource>::From(source).Position();
        return MA_SUCCESS;
    }

} // namespace FRIGGA_NAMESPACE::mix
