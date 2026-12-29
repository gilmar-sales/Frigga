#pragma once

#include <Frigga/Audio/AudioMixerDefinition.hpp>

#include "../Dsp/VoiceFilter.hpp"
#include "Miniaudio.hpp"

#include <array>
#include <atomic>
#include <cstdint>

namespace FRIGGA_NAMESPACE::mix
{

    /// Outputs of a voice or bus node: the main one, then one per send.
    inline constexpr std::size_t kOutputs = 1 + kMaxAudioSends;

    /// Filters and gains of one voice, between its sound and the buses.
    ///
    /// Gains are targets the audio thread ramps to over one block. Fades are given in engine
    /// frames, so they land on the sample they were asked for.
    class VoiceNode
    {
      public:
        VoiceNode() = default;
        ~VoiceNode();

        VoiceNode(const VoiceNode &)            = delete;
        VoiceNode &operator=(const VoiceNode &) = delete;

        [[nodiscard]] bool Init(ma_engine *engine);

        [[nodiscard]] ma_node *Handle()
        {
            return &mHook.base;
        }

        void SetGain(std::size_t output, float gain)
        {
            mTargets[output].store(gain, std::memory_order_relaxed);
        }

        void SetFilter(float lowPassHz, float highPassHz)
        {
            mFilter.SetLowPassHz(lowPassHz);
            mFilter.SetHighPassHz(highPassHz);
        }

        /// Rises from silence over @p length frames from @p start.
        void SetFadeIn(std::uint64_t start, std::uint64_t length)
        {
            mFadeInStart.store(start, std::memory_order_relaxed);
            mFadeInLength.store(length, std::memory_order_relaxed);
        }

        /// Independent ramps, so pausing or stealing does not lose a scheduled release.
        enum class Line : std::uint8_t
        {
            Release,
            Gate,
        };

        /// From frame @p start, moves from wherever the line is to @p target over @p length
        /// frames. A later call on the same line replaces one that has not started yet.
        void Ramp(Line line, std::uint64_t start, std::uint64_t length, float target);

      private:
        static void process(ma_node *node, const float **in, ma_uint32 *inFrames, float **out,
                            ma_uint32 *outFrames);
        void        render(const float *in, float **out, std::uint32_t frames);

        static const ma_node_vtable kVTable;

        Hook<ma_node_base, VoiceNode> mHook;
        ma_engine                    *mEngine      = nullptr;
        bool                          mInitialized = false;
        VoiceFilter                   mFilter;

        std::array<std::atomic<float>, kOutputs> mTargets {};
        std::atomic<std::uint64_t>               mFadeInStart {0};
        std::atomic<std::uint64_t>               mFadeInLength {0};

        struct Segment
        {
            std::uint64_t start  = 0;
            std::uint64_t length = 0;
            float         from   = 1.0f;
            float         to     = 1.0f;
        };

        struct RampState
        {
            // A ramp is three values that must arrive together: odd while being written.
            std::atomic<std::uint32_t> version {0};
            std::atomic<std::uint64_t> start {0};
            std::atomic<std::uint64_t> length {0};
            std::atomic<float>         target {1.0f};

            // Audio thread.
            Segment       active;
            Segment       pending;
            bool          hasPending = false;
            std::uint32_t seen       = 0;
            float         level      = 1.0f;

            void  Receive();
            float Advance(std::uint64_t time);
        };

        std::array<RampState, 2> mRamps;

        // Audio thread.
        std::array<float, kOutputs> mCurrent {};
        bool                        mSnap = true;
    };

} // namespace FRIGGA_NAMESPACE::mix
