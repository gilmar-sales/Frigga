#include "LogHistory.hpp"

#include "JsonText.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <utility>

namespace diagnostics
{
    namespace
    {
        constexpr std::array<std::pair<skr::LogLevel, std::string_view>, 6> kLevels {{
            {skr::LogLevel::Trace, "trace"},
            {skr::LogLevel::Debug, "debug"},
            {skr::LogLevel::Information, "information"},
            {skr::LogLevel::Warning, "warning"},
            {skr::LogLevel::Error, "error"},
            {skr::LogLevel::Fatal, "fatal"},
        }};

        /// Position in kLevels: Skirnir's enum orders Debug below Trace.
        std::size_t Severity(skr::LogLevel level)
        {
            for(std::size_t i = 0; i < kLevels.size(); ++i)
            {
                if(kLevels[i].first == level)
                {
                    return i;
                }
            }
            return kLevels.size();
        }
    } // namespace

    std::string_view LogLevelName(skr::LogLevel level)
    {
        const auto index = Severity(level);
        return index < kLevels.size() ? kLevels[index].second : "none";
    }

    std::optional<skr::LogLevel> ParseLogLevel(std::string_view name)
    {
        for(const auto &[level, label] : kLevels)
        {
            if(label == name)
            {
                return level;
            }
        }
        return std::nullopt;
    }

    void LogHistory::Write(const skr::LogRecord &record)
    {
        const auto time = std::format(
            "{:%FT%TZ}", std::chrono::floor<std::chrono::milliseconds>(record.timestamp));

        std::lock_guard lock(mMutex);
        if(!mEntries.empty())
        {
            auto &last = mEntries.back();
            if(last.level == record.level && last.category == record.category &&
               last.message == record.message)
            {
                ++last.count;
                last.time = time;
                return;
            }
        }
        mEntries.push_back(Entry {record.level, time, record.category, record.message});
        if(mEntries.size() > mCapacity)
        {
            mEntries.pop_front();
        }
    }

    std::string LogHistory::ToJson(const Query &query) const
    {
        std::vector<Entry> matches;
        {
            std::lock_guard lock(mMutex);
            for(auto it = mEntries.rbegin(); it != mEntries.rend() && matches.size() < query.lines;
                ++it)
            {
                if(Severity(it->level) < Severity(query.minLevel))
                {
                    continue;
                }
                if(!query.contains.empty() && !it->message.contains(query.contains) &&
                   !it->category.contains(query.contains))
                {
                    continue;
                }
                matches.push_back(*it);
            }
        }
        std::ranges::reverse(matches);

        std::string json = "[";
        for(const auto &entry : matches)
        {
            if(json.size() > 1)
            {
                json += ',';
            }
            json += std::format(
                R"({{"time":"{}","level":"{}","category":"{}","message":"{}","count":{}}})",
                entry.time, LogLevelName(entry.level), JsonEscape(entry.category),
                JsonEscape(entry.message), entry.count);
        }
        return json + "]";
    }
} // namespace diagnostics
