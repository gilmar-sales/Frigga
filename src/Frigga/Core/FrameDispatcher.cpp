#include <Frigga/Core/FrameDispatcher.hpp>

#include <utility>

namespace FRIGGA_NAMESPACE
{
    void FrameDispatcher::Post(std::function<void()> task)
    {
        if(!task)
        {
            return;
        }
        std::lock_guard lock(mMutex);
        mTasks.push_back(std::move(task));
    }

    void FrameDispatcher::Drain()
    {
        std::unique_lock lock(mMutex);
        const auto generation = mGeneration;
        for(auto count = mTasks.size(); count > 0 && generation == mGeneration; --count)
        {
            // One at a time: a task may unload the modules that own the ones after it.
            {
                const auto task = std::move(mTasks.front());
                mTasks.pop_front();
                lock.unlock();
                task();
            }
            lock.lock();
        }
    }

    void FrameDispatcher::Discard()
    {
        std::deque<std::function<void()>> dropped;
        std::lock_guard lock(mMutex);
        dropped.swap(mTasks);
        ++mGeneration;
    }
} // namespace FRIGGA_NAMESPACE
