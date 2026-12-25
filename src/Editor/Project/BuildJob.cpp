#include "BuildJob.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <system_error>
#include <utility>

BuildJob::~BuildJob()
{
    Stop();
}

bool BuildJob::Start(Work work, std::string *error)
{
    if(IsRunning())
    {
        if(error)
        {
            *error = "A build job is already running";
        }
        return false;
    }

    mFinished.store(false, std::memory_order_relaxed);
    try
    {
        mThread = std::jthread([this, work = std::move(work)](std::stop_token stop) {
            try
            {
                mExitCode = work(stop);
            }
            catch(const std::exception &failure)
            {
                mExitCode = 1;
                AppendLog(failure.what());
            }
            catch(...)
            {
                mExitCode = 1;
                AppendLog("Build job failed with an unknown exception\n");
            }
            mFinished.store(true, std::memory_order_release);
        });
        return true;
    }
    catch(const std::system_error &failure)
    {
        SetPhase(ModuleBuildPhase::Failed);
        if(error)
        {
            *error = failure.what();
        }
        return false;
    }
}

bool BuildJob::IsRunning() const
{
    return mThread.joinable();
}

std::optional<int> BuildJob::TakeFinished()
{
    if(!mFinished.exchange(false, std::memory_order_acq_rel))
    {
        return std::nullopt;
    }
    return mExitCode;
}

void BuildJob::Join()
{
    if(mThread.joinable())
    {
        mThread.join();
    }
}

void BuildJob::Stop()
{
    if(mThread.joinable())
    {
        mThread.request_stop();
        mThread.join();
    }
}

void BuildJob::AppendLog(std::string_view text)
{
    std::lock_guard lock(mMutex);
    mLogTail.append(text);
    constexpr std::size_t kMaxTail = 4000;
    if(mLogTail.size() > kMaxTail)
    {
        // Drop whole lines when possible, so the remaining ones keep their text and number.
        auto drop          = mLogTail.size() - kMaxTail;
        const auto newline = mLogTail.find('\n', drop - 1);
        if(newline != std::string::npos && newline + 1 < mLogTail.size())
        {
            drop = newline + 1;
        }
        mLogFirstLine += static_cast<std::uint64_t>(std::count(
            mLogTail.begin(), mLogTail.begin() + static_cast<std::ptrdiff_t>(drop), '\n'));
        mLogTail.erase(0, drop);
    }
}

void BuildJob::ClearLog()
{
    std::lock_guard lock(mMutex);
    mLogFirstLine += static_cast<std::uint64_t>(std::ranges::count(mLogTail, '\n')) + 1;
    mLogTail.clear();
}

BuildLogSnapshot BuildJob::LogSnapshot() const
{
    std::lock_guard lock(mMutex);
    return {.tail = mLogTail, .firstLine = mLogFirstLine};
}

void BuildJob::SetPublishStage(std::string label)
{
    std::lock_guard lock(mMutex);
    mPublishStage = std::move(label);
}

std::string BuildJob::PublishStage() const
{
    std::lock_guard lock(mMutex);
    return mPublishStage;
}

void BuildJob::SetPublishError(std::string error)
{
    std::lock_guard lock(mMutex);
    mPublishError = std::move(error);
}

void BuildJob::ClearPublishError()
{
    std::lock_guard lock(mMutex);
    mPublishError.clear();
}

std::string BuildJob::PublishError() const
{
    std::lock_guard lock(mMutex);
    return mPublishError;
}
