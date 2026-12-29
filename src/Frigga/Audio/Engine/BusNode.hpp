#pragma once

#include "../Dsp/AudioEffect.hpp"
#include "VoiceNode.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace FRIGGA_NAMESPACE::mix
{

    /// Effects of a bus in order. Immutable once handed to the node.
    using EffectChain = std::vector<std::shared_ptr<AudioEffect>>;

    struct Duck
    {
        /// Block peak of the trigger bus. One block old when that bus is mixed after this one,
        /// which keeps the graph free of the cycle a real connection would make.
        const std::atomic<float> *trigger = nullptr;
        float threshold      = 0.0f; ///< Linear.
        float amountDb       = 0.0f;
        float attackSeconds  = 0.0f;
        float releaseSeconds = 0.0f;
        float currentDb      = 0.0f; ///< Audio thread.
    };

    /// Effects, fader, sends, ducking and meter of one bus.
    class BusNode
    {
      public:
        BusNode() = default;
        ~BusNode();

        BusNode(const BusNode &)            = delete;
        BusNode &operator=(const BusNode &) = delete;

        [[nodiscard]] bool Init(ma_engine *engine);

        [[nodiscard]] ma_node *Handle()
        {
            return &mHook.base;
        }

        void SetGain(float gain)
        {
            mGain.store(gain, std::memory_order_relaxed);
        }

        /// Closed, the bus still feeds its sends but not its parent (solo of a return).
        void SetMainOpen(bool open)
        {
            mMainOpen.store(open ? 1.0f : 0.0f, std::memory_order_relaxed);
        }

        void SetSendGain(std::size_t send, float gain)
        {
            mSendGains[send].store(gain, std::memory_order_relaxed);
        }

        /// Audio thread (through the graph queue), as is SetDucks. The caller owns both and
        /// keeps them alive until the node has been handed others.
        void SetChain(const EffectChain *chain)
        {
            mChain = chain;
        }

        void SetDucks(std::vector<Duck> *ducks)
        {
            mDucks = ducks;
        }

        [[nodiscard]] const std::atomic<float> *Level() const
        {
            return &mLevel;
        }

        [[nodiscard]] float PeakLeft() const
        {
            return mPeakLeft.load(std::memory_order_relaxed);
        }

        [[nodiscard]] float PeakRight() const
        {
            return mPeakRight.load(std::memory_order_relaxed);
        }

        [[nodiscard]] float Rms() const
        {
            return mRms.load(std::memory_order_relaxed);
        }

        [[nodiscard]] float DuckDb() const
        {
            return mDuckDb.load(std::memory_order_relaxed);
        }

      private:
        static void process(ma_node *node, const float **in, ma_uint32 *inFrames, float **out,
                            ma_uint32 *outFrames);
        void        render(const float *in, float **out, std::uint32_t frames);
        float       duck(std::uint32_t frames);

        static const ma_node_vtable kVTable;

        Hook<ma_node_base, BusNode> mHook;
        ma_engine                  *mEngine      = nullptr;
        bool                        mInitialized = false;

        std::atomic<float>                             mGain {1.0f};
        std::atomic<float>                             mMainOpen {1.0f};
        std::array<std::atomic<float>, kMaxAudioSends> mSendGains {};

        std::atomic<float> mLevel {0.0f};
        std::atomic<float> mPeakLeft {0.0f};
        std::atomic<float> mPeakRight {0.0f};
        std::atomic<float> mRms {0.0f};
        std::atomic<float> mDuckDb {0.0f};

        // Audio thread.
        const EffectChain                 *mChain = nullptr;
        std::vector<Duck>                 *mDucks = nullptr;
        std::array<float, kOutputs>        mCurrent {};
        float                              mOpen     = 1.0f;
        float                              mDuckGain = 1.0f;
        float                              mMeanSquare = 0.0f;
        bool                               mSnap       = true;
    };

} // namespace FRIGGA_NAMESPACE::mix
