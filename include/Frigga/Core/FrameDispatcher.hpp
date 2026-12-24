#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>

namespace FRIGGA_NAMESPACE
{
    /// Runs work on the main thread between two frames, when no frame is being recorded and no
    /// system is running. Use it from systems for changes that would pull resources from under
    /// the current frame, such as renderer settings that rebuild the swapchain.
    class FRI_API FrameDispatcher
    {
      public:
        /// Runs @p task before the next frame. Callable from any thread. A task posted by another
        /// task waits for the following frame. Tasks still queued when gameplay modules are
        /// unloaded are dropped.
        void Post(std::function<void()> task);

        /// Engine only: runs the queued tasks, in order.
        void Drain();
        /// Engine only: drops every queued task. Must run before a module library is closed.
        void Discard();

      private:
        std::mutex mMutex;
        std::deque<std::function<void()>> mTasks;
        /// Incremented by Discard, so a Drain in progress stops there.
        std::uint64_t mGeneration = 0;
    };
} // namespace FRIGGA_NAMESPACE
