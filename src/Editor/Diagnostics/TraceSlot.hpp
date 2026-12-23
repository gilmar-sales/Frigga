#pragma once

#include "PerfettoTrace.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>

namespace diagnostics
{
    /// Holds one trace and parses it on a worker thread: traces reach hundreds of MB. Everything
    /// is called from the same thread. The Profiler panel's slot is shared with the MCP service.
    class TraceSlot
    {
      public:
        /// Starts loading a file, or queues it when another one is still being parsed. The
        /// current trace stays available until the new one is ready.
        void Load(const std::filesystem::path &path);
        /// Publishes a finished load.
        void Poll();

        [[nodiscard]] bool Loading() const
        {
            return mResult.valid();
        }
        /// Null until a trace is loaded, and after a failed load.
        [[nodiscard]] const std::shared_ptr<const PerfettoTrace> &Trace() const
        {
            return mTrace;
        }
        [[nodiscard]] const std::string &Error() const
        {
            return mError;
        }
        /// Changes whenever Trace() or Error() does.
        [[nodiscard]] std::uint64_t Generation() const
        {
            return mGeneration;
        }
        /// File of the current trace or error; empty before the first load finishes.
        [[nodiscard]] const std::filesystem::path &Path() const
        {
            return mPath;
        }

      private:
        std::future<std::expected<PerfettoTrace, std::string>> mResult;
        std::filesystem::path mLoadingPath;
        std::optional<std::filesystem::path> mNextPath;
        std::shared_ptr<const PerfettoTrace> mTrace;
        std::filesystem::path mPath;
        std::string mError;
        std::uint64_t mGeneration = 0;
    };
} // namespace diagnostics
