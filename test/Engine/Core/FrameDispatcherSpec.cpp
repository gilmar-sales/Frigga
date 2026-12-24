#include <Frigga/Core/FrameDispatcher.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

TEST(FrameDispatcher, RunsTasksInOrderAndOnce)
{
    fg::FrameDispatcher dispatcher;
    std::vector<int> order;
    for(int i = 0; i < 3; ++i)
    {
        dispatcher.Post([&order, i] { order.push_back(i); });
    }
    EXPECT_TRUE(order.empty());
    dispatcher.Drain();
    dispatcher.Drain();
    EXPECT_EQ(order, (std::vector {0, 1, 2}));
}

TEST(FrameDispatcher, TaskPostedByATaskWaitsForTheNextFrame)
{
    fg::FrameDispatcher dispatcher;
    int runs = 0;
    dispatcher.Post([&] { dispatcher.Post([&] { ++runs; }); });
    dispatcher.Drain();
    EXPECT_EQ(runs, 0);
    dispatcher.Drain();
    EXPECT_EQ(runs, 1);
}

TEST(FrameDispatcher, DiscardDropsQueuedTasksEvenWhileDraining)
{
    fg::FrameDispatcher dispatcher;
    int runs   = 0;
    auto owned = std::make_shared<int>(0);
    dispatcher.Post([&] { dispatcher.Discard(); });
    dispatcher.Post([&runs, owned] { ++runs; });
    dispatcher.Drain();
    dispatcher.Drain();
    EXPECT_EQ(runs, 0);
    // The captures are gone too: their destructors may live in the unloaded module.
    EXPECT_EQ(owned.use_count(), 1);
}
