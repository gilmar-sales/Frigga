#include "EmptyApp.hpp"

#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

TEST(ThreadPoolSpec, FreyrWorkerWakesWaitingConsumer)
{
    auto app  = skr::ApplicationBuilder()
                    .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithOptions(
                           [](fr::FreyrOptionsBuilder &options) { options.WithThreadCount(1); });
                    })
                    .Build<EmptyApp>();
    auto pool = app->GetRootServiceProvider()->GetService<fr::ThreadPool>();
    std::atomic<bool> completed{false};

    pool->StartWorkers();
    pool->AddTask([&completed] {
        // Give the consumer time to enter atomic::wait before freyr.dll signals it.
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        completed.store(true);
    });
    pool->WaitForAllTasks();
    pool->StopWorkers();
    EXPECT_TRUE(completed.load());
}
