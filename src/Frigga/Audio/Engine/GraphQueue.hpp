#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace FRIGGA_NAMESPACE::mix
{

    /// Every change to the reachable node graph runs on the audio thread, between two blocks.
    /// miniaudio tolerates concurrent attach and detach, but a detach can silence the other
    /// inputs of a bus for a block, and a rebuild would be heard half done.
    ///
    /// Push, Retire and Reclaim belong to the main thread; Run to whoever mixes. Run neither
    /// allocates nor frees: commands and retired objects are destroyed by Reclaim.
    class GraphQueue
    {
      public:
        using Ops = std::vector<std::function<void()>>;

        GraphQueue() : mHead(new Command), mTail(mHead), mRun(mHead)
        {
        }

        ~GraphQueue()
        {
            mRetired.clear();
            while(mHead != nullptr)
            {
                delete std::exchange(mHead, mHead->next.load(std::memory_order_relaxed));
            }
        }

        GraphQueue(const GraphQueue &)            = delete;
        GraphQueue &operator=(const GraphQueue &) = delete;

        /// The ops all take effect in the same block.
        void Push(Ops ops)
        {
            auto *command = new Command;
            command->ops  = std::move(ops);
            command->seq  = mTail->seq + 1;
            mTail->next.store(command, std::memory_order_release);
            mTail = command;
        }

        /// Destroys @p object once everything pushed so far has run.
        void Retire(std::shared_ptr<void> object)
        {
            mRetired.emplace_back(mTail->seq, std::move(object));
        }

        void Run()
        {
            while(Command *next = mRun->next.load(std::memory_order_acquire))
            {
                for(const auto &op : next->ops)
                {
                    op();
                }
                mRun = next;
                mDone.store(next->seq, std::memory_order_release);
            }
        }

        void Reclaim()
        {
            const std::uint64_t done = mDone.load(std::memory_order_acquire);
            while(!mRetired.empty() && mRetired.front().first <= done)
            {
                mRetired.pop_front();
            }
            // The command at `done` is still the audio thread's place in the list.
            while(mHead->seq < done)
            {
                delete std::exchange(mHead, mHead->next.load(std::memory_order_relaxed));
            }
        }

      private:
        struct Command
        {
            Ops                    ops;
            std::uint64_t          seq = 0;
            std::atomic<Command *> next {nullptr};
        };

        Command                   *mHead;
        Command                   *mTail;
        Command                   *mRun;
        std::atomic<std::uint64_t> mDone {0};
        std::deque<std::pair<std::uint64_t, std::shared_ptr<void>>> mRetired;
    };

} // namespace FRIGGA_NAMESPACE::mix
