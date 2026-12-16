#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /**
     * @brief Bounded, de-duplicated FIFO of clips that missed the GPU clip cache.
     *
     * Workers push misses while the GPU upload staging is open, where Freya can
     * only fill free headers. The main thread drains the queue between frames,
     * when it may evict unpinned, unleased clips to make room.
     *
     * Thread-safe. When full, the oldest request is dropped: it is the most
     * likely to be stale, and the actor that needs it will push it again.
     */
    class FRI_API GpuClipStreamQueue
    {
      public:
        struct FRI_API Request
        {
            std::string model;
            std::string clip;
        };

        explicit GpuClipStreamQueue(std::size_t capacity = 256) noexcept;

        /// Adds a request unless the same model/clip is already queued.
        void Push(std::string_view model, std::string_view clip);

        /// Removes up to @p maxCount requests in FIFO order.
        [[nodiscard]] std::vector<Request> Take(std::size_t maxCount);

        /// Puts back requests that could not be placed this frame.
        void Requeue(std::vector<Request> &&requests);

        [[nodiscard]] std::size_t Size() const;

      private:
        [[nodiscard]] static std::string keyOf(std::string_view model, std::string_view clip);
        void pushBackLocked(Request &&request);

        mutable std::mutex mMutex;
        std::size_t mCapacity;
        std::deque<Request> mQueue;
        std::unordered_set<std::string> mKeys;
    };
} // namespace FRIGGA_NAMESPACE
