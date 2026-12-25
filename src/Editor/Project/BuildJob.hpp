#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>

/// Phase of a background job as the Editor shows it. Shared by module builds and publishing.
enum class ModuleBuildPhase : std::uint8_t
{
    Idle = 0,
    Configuring,
    Building,
    Reloading,
    Succeeded,
    Failed,
};

/// What the job runs. Set by the caller before it starts a job; it keeps the value after the job
/// ends, so the UI can still label the last result.
enum class BuildJobKind : std::uint8_t
{
    ModuleBuild = 0,
    Publish,
};

/// Log tail and the number of its first line, read under one lock so they always match.
struct BuildLogSnapshot
{
    std::string tail;
    std::uint64_t firstLine = 0;
};

/**
 * One background worker thread plus the state it shares with the main thread: phase, progress,
 * log tail, publish stage/error and the finished flag with its exit code.
 *
 * Threading contract:
 * - Start, TakeFinished, Join, Stop, IsRunning and SetKind are main-thread only.
 * - The worker calls SetPhase, SetProgress, SetProgressDeterminate, AppendLog, SetPublishStage
 *   and SetPublishError. Those are safe from any thread.
 * - Phase and progress are atomics (release stores, acquire loads). The finished flag is
 *   published by a release store after the exit code is written, and TakeFinished takes it
 *   with acq_rel. The log and publish strings are guarded by mMutex.
 * - Lock order: a caller may hold its own mutex and then take this one. This class never calls
 *   back into its owner while holding mMutex, so no cycle can form.
 * - The thread is stopped and joined by Stop() or the destructor, before any member
 *   declared after this object is destroyed. The worker must not capture state that dies
 *   before the job does; the owner joins first in its own destructor.
 */
class BuildJob
{
  public:
    /// Work runs on the job thread and returns the exit code (0 = success).
    using Work = std::function<int(std::stop_token)>;

    BuildJob() = default;
    ~BuildJob();

    BuildJob(const BuildJob &)            = delete;
    BuildJob &operator=(const BuildJob &) = delete;
    BuildJob(BuildJob &&)                 = delete;
    BuildJob &operator=(BuildJob &&)      = delete;

    /// Starts @p work on a new thread. Rejected (returns false, @p error set) while a previous
    /// job is still running or not yet joined. A thread that cannot be created sets the phase to
    /// Failed and returns false with the system error text.
    bool Start(Work work, std::string *error = nullptr);
    /// True from Start until Join.
    [[nodiscard]] bool IsRunning() const;
    /// Takes the finished flag once. Returns the exit code of the finished job, or nullopt when
    /// the job has not finished (or the result was already taken). Does not join.
    [[nodiscard]] std::optional<int> TakeFinished();
    /// Joins the thread if it is joinable. Call after TakeFinished.
    void Join();
    /// Requests stop and joins, if a thread is running. Also called by the destructor.
    void Stop();

    /// Kind of the current or most recent job. Main thread only.
    void SetKind(BuildJobKind kind)
    {
        mKind = kind;
    }
    [[nodiscard]] BuildJobKind Kind() const
    {
        return mKind;
    }

    void SetPhase(ModuleBuildPhase phase)
    {
        mPhase.store(phase, std::memory_order_release);
    }
    [[nodiscard]] ModuleBuildPhase Phase() const
    {
        return mPhase.load(std::memory_order_acquire);
    }

    /// Progress as stored (0..1 expected; not clamped and not pulsed).
    void SetProgress(float progress)
    {
        mProgress.store(progress, std::memory_order_release);
    }
    [[nodiscard]] float Progress() const
    {
        return mProgress.load(std::memory_order_acquire);
    }
    void SetProgressDeterminate(bool determinate)
    {
        mProgressDeterminate.store(determinate, std::memory_order_release);
    }
    [[nodiscard]] bool ProgressDeterminate() const
    {
        return mProgressDeterminate.load(std::memory_order_acquire);
    }

    /// Appends a line (or fragment) to the log tail, trimming old lines past the size limit.
    void AppendLog(std::string_view text);
    /// Moves the first line number past the current tail and empties it.
    void ClearLog();
    [[nodiscard]] BuildLogSnapshot LogSnapshot() const;

    void SetPublishStage(std::string label);
    [[nodiscard]] std::string PublishStage() const;
    void SetPublishError(std::string error);
    void ClearPublishError();
    [[nodiscard]] std::string PublishError() const;

  private:
    mutable std::mutex mMutex;
    std::string mLogTail;            ///< guarded by mMutex
    std::uint64_t mLogFirstLine = 0; ///< guarded by mMutex
    std::string mPublishStage;       ///< guarded by mMutex
    std::string mPublishError;       ///< guarded by mMutex

    std::atomic<ModuleBuildPhase> mPhase{ModuleBuildPhase::Idle};
    std::atomic<float> mProgress{0.0f};
    std::atomic<bool> mProgressDeterminate{false};
    std::atomic<bool> mFinished{false};
    int mExitCode      = 0;                         ///< written before mFinished's release store
    BuildJobKind mKind = BuildJobKind::ModuleBuild; ///< main thread only

    // Declared last: destroyed first, after the destructor has already joined it.
    std::jthread mThread;
};
