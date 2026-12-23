#pragma once

#include <Skirnir/Logging/Logger.hpp>

#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace diagnostics
{
    [[nodiscard]] std::string_view LogLevelName(skr::LogLevel level);
    /// Accepts the names returned by LogLevelName; empty when unknown.
    [[nodiscard]] std::optional<skr::LogLevel> ParseLogLevel(std::string_view name);

    /// Bounded in-memory log. Thread-safe: any thread may log while the Editor reads.
    class LogHistory final: public skr::ILogSink
    {
      public:
        struct Query
        {
            std::size_t   lines    = 100;
            skr::LogLevel minLevel = skr::LogLevel::Information;
            /// Case-sensitive text searched in category and message.
            std::string contains;
        };

        explicit LogHistory(std::size_t capacity = 4000): mCapacity(capacity) {}

        void Write(const skr::LogRecord &record) override;

        /// JSON array with the newest matching entries, oldest first. Consecutive duplicates
        /// are merged into one entry with a "count".
        [[nodiscard]] std::string ToJson(const Query &query) const;

      private:
        struct Entry
        {
            skr::LogLevel level;
            std::string   time;
            std::string   category;
            std::string   message;
            std::size_t   count = 1;
        };

        std::size_t        mCapacity;
        mutable std::mutex mMutex;
        std::deque<Entry>  mEntries;
    };
} // namespace diagnostics
