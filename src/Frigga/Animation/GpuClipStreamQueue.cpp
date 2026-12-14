#include <Frigga/Animation/GpuClipStreamQueue.hpp>

#include <algorithm>
#include <utility>

namespace FRIGGA_NAMESPACE
{
    GpuClipStreamQueue::GpuClipStreamQueue(std::size_t capacity) noexcept
        : mCapacity(std::max<std::size_t>(capacity, 1))
    {
    }

    std::string GpuClipStreamQueue::keyOf(std::string_view model, std::string_view clip)
    {
        // NUL cannot appear in asset paths or clip names, so it separates the fields.
        std::string key;
        key.reserve(model.size() + 1 + clip.size());
        key.append(model);
        key.push_back('\0');
        key.append(clip);
        return key;
    }

    void GpuClipStreamQueue::pushBackLocked(Request &&request)
    {
        auto key = keyOf(request.model, request.clip);
        if(mKeys.contains(key))
        {
            return;
        }
        if(mQueue.size() >= mCapacity)
        {
            mKeys.erase(keyOf(mQueue.front().model, mQueue.front().clip));
            mQueue.pop_front();
        }
        mKeys.insert(std::move(key));
        mQueue.push_back(std::move(request));
    }

    void GpuClipStreamQueue::Push(std::string_view model, std::string_view clip)
    {
        std::lock_guard lock(mMutex);
        pushBackLocked(Request{std::string(model), std::string(clip)});
    }

    std::vector<GpuClipStreamQueue::Request> GpuClipStreamQueue::Take(std::size_t maxCount)
    {
        std::lock_guard lock(mMutex);
        const std::size_t count = std::min(maxCount, mQueue.size());
        std::vector<Request> out;
        out.reserve(count);
        for(std::size_t i = 0; i < count; ++i)
        {
            mKeys.erase(keyOf(mQueue.front().model, mQueue.front().clip));
            out.push_back(std::move(mQueue.front()));
            mQueue.pop_front();
        }
        return out;
    }

    void GpuClipStreamQueue::Requeue(std::vector<Request> &&requests)
    {
        std::lock_guard lock(mMutex);
        for(auto &request: requests)
        {
            pushBackLocked(std::move(request));
        }
    }

    std::size_t GpuClipStreamQueue::Size() const
    {
        std::lock_guard lock(mMutex);
        return mQueue.size();
    }
} // namespace FRIGGA_NAMESPACE
