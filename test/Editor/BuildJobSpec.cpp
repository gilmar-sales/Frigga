#include "Editor/Project/BuildJob.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>

namespace
{
    using namespace std::chrono_literals;

    /// Polls @p pred until it holds or @p timeout passes. Returns whether it held.
    template<typename Predicate>
    bool WaitUntil(Predicate pred, std::chrono::milliseconds timeout = 10s)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while(!pred())
        {
            if(std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

    /// Takes the exit code once the job reports it, or nullopt on timeout.
    std::optional<int> WaitForExit(BuildJob &job)
    {
        std::optional<int> code;
        WaitUntil([&] {
            code = job.TakeFinished();
            return code.has_value();
        });
        return code;
    }
} // namespace

TEST(BuildJobSpec, SuccessReportsZeroAndJoinsOnce)
{
    BuildJob job;
    EXPECT_FALSE(job.IsRunning());
    ASSERT_TRUE(job.Start([](std::stop_token) { return 0; }));

    const auto code = WaitForExit(job);
    ASSERT_TRUE(code.has_value());
    EXPECT_EQ(*code, 0);
    // The finished result does not join the thread; the owner does that explicitly.
    EXPECT_TRUE(job.IsRunning());
    job.Join();
    EXPECT_FALSE(job.IsRunning());
    // The result is taken once.
    EXPECT_FALSE(job.TakeFinished().has_value());
}

TEST(BuildJobSpec, FailureExitCodeAndWorkerWritesAreVisibleAfterTake)
{
    BuildJob job;
    ASSERT_TRUE(job.Start([&job](std::stop_token) {
        job.SetPhase(ModuleBuildPhase::Building);
        job.SetProgress(0.5f);
        job.SetProgressDeterminate(true);
        job.SetPublishError("stage failed");
        job.AppendLog("compiling\n");
        return 2;
    }));

    const auto code = WaitForExit(job);
    ASSERT_TRUE(code.has_value());
    EXPECT_EQ(*code, 2);
    EXPECT_EQ(job.Phase(), ModuleBuildPhase::Building);
    EXPECT_FLOAT_EQ(job.Progress(), 0.5f);
    EXPECT_TRUE(job.ProgressDeterminate());
    EXPECT_EQ(job.PublishError(), "stage failed");
    EXPECT_EQ(job.LogSnapshot().tail, "compiling\n");
    job.Join();
}

TEST(BuildJobSpec, ExceptionsBecomeExitOneWithLogText)
{
    {
        BuildJob job;
        ASSERT_TRUE(job.Start(
            [](std::stop_token) -> int { throw std::runtime_error("configure exploded"); }));
        const auto code = WaitForExit(job);
        ASSERT_TRUE(code.has_value());
        EXPECT_EQ(*code, 1);
        // The message is logged as is, without a trailing newline.
        EXPECT_EQ(job.LogSnapshot().tail, "configure exploded");
        job.Join();
    }
    {
        BuildJob job;
        ASSERT_TRUE(job.Start([](std::stop_token) -> int { throw 42; }));
        const auto code = WaitForExit(job);
        ASSERT_TRUE(code.has_value());
        EXPECT_EQ(*code, 1);
        EXPECT_EQ(job.LogSnapshot().tail, "Build job failed with an unknown exception\n");
        job.Join();
    }
}

TEST(BuildJobSpec, LogTrimmingDropsWholeLinesAndCountsThem)
{
    BuildJob job;
    constexpr std::uint64_t kLines = 1000;
    for(std::uint64_t i = 0; i < kLines; ++i)
    {
        job.AppendLog("line " + std::to_string(i) + "\n");
    }

    const auto log = job.LogSnapshot();
    EXPECT_LE(log.tail.size(), 4000u);
    EXPECT_GT(log.firstLine, 0u);
    // Every line is either still held or was counted as dropped.
    const auto held = static_cast<std::uint64_t>(std::ranges::count(log.tail, '\n'));
    EXPECT_EQ(log.firstLine + held, kLines);
    // The tail starts on a line boundary, at the line whose number is firstLine.
    EXPECT_TRUE(log.tail.starts_with("line " + std::to_string(log.firstLine) + "\n"));
    EXPECT_TRUE(log.tail.ends_with("line 999\n"));
}

TEST(BuildJobSpec, ClearLogMovesFirstLinePastTheTail)
{
    BuildJob job;
    job.AppendLog("a\nb\n");
    job.ClearLog();

    auto log = job.LogSnapshot();
    EXPECT_TRUE(log.tail.empty());
    EXPECT_EQ(log.firstLine, 3u); // two lines plus one

    job.AppendLog("c\n");
    log = job.LogSnapshot();
    EXPECT_EQ(log.tail, "c\n");
    EXPECT_EQ(log.firstLine, 3u);
}

TEST(BuildJobSpec, DestructionRequestsStopAndJoins)
{
    std::atomic<bool> started{false};
    std::atomic<bool> sawStop{false};
    {
        BuildJob job;
        ASSERT_TRUE(job.Start([&](std::stop_token stop) {
            started = true;
            while(!stop.stop_requested())
            {
                std::this_thread::sleep_for(1ms);
            }
            sawStop = true;
            return 130;
        }));
        ASSERT_TRUE(WaitUntil([&] { return started.load(); }));
        EXPECT_TRUE(job.IsRunning());
    }
    // The destructor returned, so the worker has been joined and has seen the stop request.
    EXPECT_TRUE(sawStop.load());
}

TEST(BuildJobSpec, StartWhileRunningIsRejectedAndTheFirstJobCompletes)
{
    std::atomic<bool> release{false};
    BuildJob job;
    ASSERT_TRUE(job.Start([&](std::stop_token) {
        while(!release.load())
        {
            std::this_thread::sleep_for(1ms);
        }
        return 3;
    }));

    std::string error;
    EXPECT_FALSE(job.Start([](std::stop_token) { return 9; }, &error));
    EXPECT_EQ(error, "A build job is already running");
    EXPECT_TRUE(job.IsRunning());

    release         = true;
    const auto code = WaitForExit(job);
    ASSERT_TRUE(code.has_value());
    EXPECT_EQ(*code, 3); // the first job's result, not the rejected one
    job.Join();

    // Once joined, a new job can start.
    ASSERT_TRUE(job.Start([](std::stop_token) { return 0; }));
    const auto second = WaitForExit(job);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(*second, 0);
    job.Join();
}

TEST(BuildJobSpec, StateAccessorsRoundTrip)
{
    BuildJob job;
    EXPECT_EQ(job.Phase(), ModuleBuildPhase::Idle);
    EXPECT_EQ(job.Kind(), BuildJobKind::ModuleBuild);
    EXPECT_FALSE(job.ProgressDeterminate());

    job.SetKind(BuildJobKind::Publish);
    EXPECT_EQ(job.Kind(), BuildJobKind::Publish);

    job.SetPhase(ModuleBuildPhase::Reloading);
    EXPECT_EQ(job.Phase(), ModuleBuildPhase::Reloading);

    job.SetProgress(0.25f);
    job.SetProgressDeterminate(true);
    EXPECT_FLOAT_EQ(job.Progress(), 0.25f);
    EXPECT_TRUE(job.ProgressDeterminate());

    job.SetPublishStage("Compile");
    EXPECT_EQ(job.PublishStage(), "Compile");
    job.SetPublishError("boom");
    EXPECT_EQ(job.PublishError(), "boom");
    job.ClearPublishError();
    EXPECT_TRUE(job.PublishError().empty());
}
