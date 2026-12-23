#include <Frigga/Animation/GpuAnimBudget.hpp>
#include <Frigga/Animation/GpuClipStreamQueue.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
    std::vector<std::string> ClipsOf(const std::vector<fg::GpuClipStreamQueue::Request> &requests)
    {
        std::vector<std::string> out;
        for(const auto &request: requests)
        {
            out.push_back(request.model + "/" + request.clip);
        }
        return out;
    }
} // namespace

TEST(GpuClipStreamQueue, DeduplicatesAndKeepsFifoOrder)
{
    fg::GpuClipStreamQueue queue(8);
    queue.Push("Fox.glb", "Walk");
    queue.Push("Fox.glb", "Run");
    queue.Push("Fox.glb", "Walk");
    queue.Push("Human.glb", "Walk");

    EXPECT_EQ(queue.Size(), 3u);
    EXPECT_EQ(ClipsOf(queue.Take(8)),
              (std::vector<std::string> {"Fox.glb/Walk", "Fox.glb/Run", "Human.glb/Walk"}));
    EXPECT_EQ(queue.Size(), 0u);
}

TEST(GpuClipStreamQueue, SeparatorPreventsAmbiguousKeys)
{
    fg::GpuClipStreamQueue queue(8);
    queue.Push("a", "bc");
    queue.Push("ab", "c");
    EXPECT_EQ(queue.Size(), 2u);
}

TEST(GpuClipStreamQueue, TakeHonoursMaxCount)
{
    fg::GpuClipStreamQueue queue(8);
    for(const char *clip: {"A", "B", "C"})
    {
        queue.Push("M", clip);
    }

    EXPECT_EQ(ClipsOf(queue.Take(2)), (std::vector<std::string> {"M/A", "M/B"}));
    EXPECT_EQ(ClipsOf(queue.Take(2)), (std::vector<std::string> {"M/C"}));
    EXPECT_TRUE(queue.Take(2).empty());
}

TEST(GpuClipStreamQueue, FullQueueDropsOldestRequest)
{
    fg::GpuClipStreamQueue queue(2);
    queue.Push("M", "A");
    queue.Push("M", "B");
    queue.Push("M", "C");

    EXPECT_EQ(queue.Size(), 2u);
    EXPECT_EQ(ClipsOf(queue.Take(8)), (std::vector<std::string> {"M/B", "M/C"}));
}

TEST(GpuClipStreamQueue, RequeueRestoresUnplacedRequestsWithoutDuplicates)
{
    fg::GpuClipStreamQueue queue(8);
    queue.Push("M", "A");
    queue.Push("M", "B");

    auto taken = queue.Take(8);
    queue.Push("M", "A"); // re-requested while the frame was running
    queue.Requeue(std::move(taken));

    EXPECT_EQ(queue.Size(), 2u);
    EXPECT_EQ(ClipsOf(queue.Take(8)), (std::vector<std::string> {"M/A", "M/B"}));
}

TEST(GpuAnimBudget, DefaultsCoverTheDocumentedSizing)
{
    // Doc example: 64 clips of 60 frames x 64 joints fit the default float pool.
    const std::uint64_t floatBytes = 64ull * 60ull * 64ull * 48ull;
    EXPECT_LE(floatBytes, fg::kDefaultGpuAnimBakeBytes);
    EXPECT_GE(fg::kDefaultGpuAnimClipCapacity, 32u);
}

TEST(GpuAnimBudget, HoldsAFullCastOfCharacters)
{
    // Five characters of 16-24 clips overflowed the former 64 headers.
    EXPECT_GE(fg::kDefaultGpuAnimClipCapacity, 16u + 17u + 17u + 19u + 24u);
}

TEST(GpuAnimBudget, PreloadNeverNeedsAnEviction)
{
    EXPECT_TRUE(fg::CanPreloadGpuClip(100, 63, 64, 100));
    EXPECT_FALSE(fg::CanPreloadGpuClip(100, 64, 64, 1000)); // no free header
    EXPECT_FALSE(fg::CanPreloadGpuClip(101, 0, 64, 100));   // no contiguous run
}
