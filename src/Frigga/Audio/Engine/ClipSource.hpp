#pragma once

#include "ClipStore.hpp"
#include "Miniaudio.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>

namespace FRIGGA_NAMESPACE::mix
{

    /// What one voice reads: a trimmed, optionally looping clip that starts and halts on exact
    /// engine frames. miniaudio's own node start and stop times round to whole blocks, so the
    /// silence before the start and after a halt is produced here.
    ///
    /// Positions are frames of the trimmed range, at the engine's rate. Initialised and
    /// destroyed on the main thread; read on the audio thread.
    class ClipSource
    {
      public:
        struct Setup
        {
            std::shared_ptr<const Samples> samples; ///< Null to stream `path`.
            std::filesystem::path          path;
            std::uint64_t                  begin    = 0; ///< Trim, in frames of the clip.
            std::uint64_t                  length   = 0;
            std::uint64_t                  position = 0;
            /// Engine frame `position` belongs to.
            std::uint64_t startFrame = 0;
            /// A first read after `startFrame` skips what should already have played.
            bool  catchUp = false;
            bool  loop    = false;
            float pitch   = 1.0f;
        };

        ClipSource() = default;
        ~ClipSource();

        ClipSource(const ClipSource &)            = delete;
        ClipSource &operator=(const ClipSource &) = delete;

        [[nodiscard]] bool Init(ma_engine *engine, Setup setup);

        [[nodiscard]] ma_data_source *Handle()
        {
            return &mHook.base;
        }

        void SetStartFrame(std::uint64_t frame)
        {
            mStartFrame.store(frame, std::memory_order_relaxed);
        }

        /// From this engine frame on it is silent and keeps its position. kNever releases it.
        void SetHoldFrame(std::uint64_t frame)
        {
            mHoldFrame.store(frame, std::memory_order_relaxed);
        }

        void SetLooping(bool loop);

        /// Used to turn engine frames into clip frames; the resampling itself is the sound's.
        void SetPitch(float pitch)
        {
            mPitch.store(pitch, std::memory_order_relaxed);
        }

        [[nodiscard]] std::uint64_t Position() const
        {
            return mPosition.load(std::memory_order_relaxed);
        }

        /// The end of a clip that does not loop was reached.
        [[nodiscard]] bool Done() const
        {
            return mDone.load(std::memory_order_acquire);
        }

      private:
        static ma_result onRead(ma_data_source *source, void *out, ma_uint64 frames,
                                ma_uint64 *read);
        static ma_result onSeek(ma_data_source *source, ma_uint64 frame);
        static ma_result onGetDataFormat(ma_data_source *source, ma_format *format,
                                         ma_uint32 *channels, ma_uint32 *sampleRate,
                                         ma_channel *channelMap, size_t channelMapCapacity);
        static ma_result onGetCursor(ma_data_source *source, ma_uint64 *cursor);

        void      read(float *out, std::uint64_t frames, std::uint64_t &produced);
        void      copy(float *out, std::uint64_t frames, std::uint64_t &produced);
        ma_uint64 wrap(std::uint64_t position);

        static const ma_data_source_vtable kVTable;

        Hook<ma_data_source_base, ClipSource> mHook;
        ma_engine                            *mEngine = nullptr;
        std::shared_ptr<const Samples>        mSamples;
        ma_resource_manager_data_source       mStream {};
        bool                                  mStreaming   = false;
        bool                                  mInitialized = false;
        std::uint32_t                         mChannels    = 0;
        std::uint64_t                         mBegin       = 0;
        std::uint64_t                         mLength      = 0;

        std::atomic<std::uint64_t> mStartFrame {0};
        std::atomic<std::uint64_t> mHoldFrame {kNever};
        std::atomic<bool>          mLooping {false};
        std::atomic<float>         mPitch {1.0f};
        std::atomic<std::uint64_t> mPosition {0};
        std::atomic<bool>          mDone {false};

        // Audio thread.
        std::uint64_t mCursor    = 0;
        std::uint64_t mBlock     = kNever; ///< Engine time of the block being read.
        std::uint64_t mConsumed  = 0;      ///< Clip frames already read in that block.
        bool          mCatchUp   = false;
        bool          mStarted   = false;
    };

} // namespace FRIGGA_NAMESPACE::mix
