#include "Editor/Diagnostics/FrameStatsHistory.hpp"
#include "Editor/Diagnostics/ImageFile.hpp"
#include "Editor/Diagnostics/JsonText.hpp"
#include "Editor/Diagnostics/LogHistory.hpp"
#include "Editor/Diagnostics/RenderStatsHistory.hpp"

#include <gtest/gtest.h>
#include <simdjson.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
    skr::LogRecord Record(skr::LogLevel level, std::string message)
    {
        skr::LogRecord record;
        record.level    = level;
        record.category = "Test";
        record.message  = std::move(message);
        return record;
    }

    fra::VsmStats Stats(std::uint32_t freePages, std::uint32_t failed, float bias)
    {
        fra::VsmStats stats;
        stats.valid             = true;
        stats.physicalPages     = 4096;
        stats.freePages         = freePages;
        stats.failedAllocations = failed;
        stats.lodBias           = bias;
        return stats;
    }
} // namespace

TEST(DiagnosticsSpec, PrettyPrintedJsonBecomesOneLine)
{
    const auto line = diagnostics::ToSingleLine("{\n  \"a\": \"x\\ny\"\r\n}");
    EXPECT_EQ(line.find_first_of("\r\n"), std::string::npos);

    simdjson::dom::parser parser;
    std::string_view value;
    ASSERT_EQ(parser.parse(line)["a"].get(value), simdjson::SUCCESS);
    EXPECT_EQ(value, "x\ny");
}

TEST(DiagnosticsSpec, EscapesControlCharacters)
{
    EXPECT_EQ(diagnostics::JsonEscape("a\x1b\"\\\n"), "a\\u001b\\\"\\\\\\n");
}

TEST(DiagnosticsSpec, LogHistoryFiltersMergesAndKeepsNewest)
{
    diagnostics::LogHistory history(3);
    history.Write(Record(skr::LogLevel::Error, "dropped"));
    history.Write(Record(skr::LogLevel::Trace, "noise"));
    history.Write(Record(skr::LogLevel::Warning, "shadow \"one\""));
    history.Write(Record(skr::LogLevel::Error, "shadow two"));
    history.Write(Record(skr::LogLevel::Error, "shadow two"));

    simdjson::dom::parser parser;
    simdjson::dom::array entries;
    const auto json = history.ToJson({.lines = 10, .contains = "shadow"});
    ASSERT_EQ(parser.parse(json).get(entries), simdjson::SUCCESS) << json;
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(std::string_view(entries.at(0)["message"]), "shadow \"one\"");
    EXPECT_EQ(std::uint64_t(entries.at(1)["count"]), 2u);

    ASSERT_EQ(parser.parse(history.ToJson({.lines = 1})).get(entries), simdjson::SUCCESS);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(std::string_view(entries.at(0)["message"]), "shadow two");

    // Skirnir's enum orders Debug below Trace; the filter must not.
    ASSERT_EQ(parser.parse(history.ToJson({.minLevel = skr::LogLevel::Debug})).get(entries),
              simdjson::SUCCESS);
    EXPECT_EQ(entries.size(), 2u);
}

TEST(DiagnosticsSpec, RenderStatsSummarizeTheRequestedWindow)
{
    diagnostics::RenderStatsHistory history;
    history.Record(0.016f, Stats(1, 99, 4.0f));
    history.Record(0.016f, fra::VsmStats {});
    history.Record(0.016f, Stats(500, 0, 0.25f));
    history.Record(0.016f, Stats(0, 7, 0.5f));

    simdjson::dom::parser parser;
    simdjson::dom::element root;
    const auto json = history.ToJson(3, true);
    ASSERT_EQ(parser.parse(json).get(root), simdjson::SUCCESS) << json;
    EXPECT_EQ(std::uint64_t(root["frames"]), 3u);
    EXPECT_EQ(std::uint64_t(root["valid_frames"]), 2u);
    EXPECT_EQ(std::uint64_t(root["min_free_pages"]), 0u);
    EXPECT_EQ(std::uint64_t(root["frames_with_failed_allocations"]), 1u);
    EXPECT_EQ(std::uint64_t(root["max_failed_allocations"]), 7u);
    EXPECT_DOUBLE_EQ(double(root["lod_bias_max"]), 0.5);
    EXPECT_EQ(simdjson::dom::array(root["samples"]).size(), 3u);
    EXPECT_EQ(simdjson::dom::array(root["samples"].at(0)).size(),
              simdjson::dom::array(root["sample_columns"]).size());
}

TEST(DiagnosticsSpec, RenderStatsHistoryIsValidWhenEmptyAndBounded)
{
    diagnostics::RenderStatsHistory history;
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    ASSERT_EQ(parser.parse(history.ToJson(300, true)).get(root), simdjson::SUCCESS);
    EXPECT_EQ(std::uint64_t(root["frames"]), 0u);

    for(std::size_t i = 0; i < diagnostics::RenderStatsHistory::kCapacity + 5; ++i)
    {
        history.Record(0.016f, Stats(1, 0, 0.0f));
    }
    ASSERT_EQ(parser.parse(history.ToJson(100000, false)).get(root), simdjson::SUCCESS);
    EXPECT_EQ(std::uint64_t(root["frames"]), diagnostics::RenderStatsHistory::kCapacity);
}

TEST(DiagnosticsSpec, PpmIsShrunkByAveragingAndRejectsBadSizes)
{
    const auto path = std::filesystem::temp_directory_path() / "frigga-diagnostics-spec.ppm";
    // 4 x 2, left half 100 / 200 columns, right half solid.
    std::vector<std::uint8_t> rgba;
    for(int y = 0; y < 2; ++y)
    {
        for(const std::uint8_t red : {100, 200, 50, 50})
        {
            rgba.insert(rgba.end(), {red, 7, 9, 255});
        }
    }

    const auto size = diagnostics::WritePpm(path, rgba, {4, 2}, 2);
    EXPECT_EQ(size.width, 2u);
    EXPECT_EQ(size.height, 1u);
    std::ifstream file(path, std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(file)), {});
    const std::string expected = "P6\n2 1\n255\n" + std::string {char(150), 7, 9, 50, 7, 9};
    EXPECT_EQ(content, expected);
    file.close();
    std::filesystem::remove(path);

    EXPECT_EQ(diagnostics::WritePpm(path, rgba, {5, 2}, 64).width, 0u);
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(DiagnosticsSpec, DebugViewNamesRoundTrip)
{
    EXPECT_EQ(diagnostics::ParseDebugView("Shadows"), fra::DeferredDebugView::Shadows);
    EXPECT_EQ(diagnostics::DebugViewName(fra::DeferredDebugView::SsrRaw), "SsrRaw");
    EXPECT_FALSE(diagnostics::ParseDebugView("shadowz").has_value());
}

TEST(DiagnosticsSpec, FrameStatsSeparateCpuWorkFromWaiting)
{
    diagnostics::FrameStatsHistory history;
    EXPECT_EQ(history.Summarize().frames, 0u);

    history.Record({.frameMs = 0.0f});
    for(int i = 0; i < 10; ++i)
    {
        history.Record({.frameMs = 20.0f, .waitMs = 15.0f, .systemsMs = 2.0f, .gpuMs = 19.0f});
    }
    const auto summary = history.Summarize();
    EXPECT_EQ(summary.frames, 10u);
    EXPECT_FLOAT_EQ(summary.fps, 50.0f);
    EXPECT_FLOAT_EQ(summary.average.CpuMs(), 5.0f);
    EXPECT_FLOAT_EQ(summary.average.systemsMs, 2.0f);
    ASSERT_TRUE(summary.average.gpuMs.has_value());
    EXPECT_FLOAT_EQ(*summary.average.gpuMs, 19.0f);
    EXPECT_EQ(summary.limiter, diagnostics::FrameLimiter::Gpu);

    history.Clear();
    EXPECT_TRUE(history.FrameTimes().empty());
}

TEST(DiagnosticsSpec, FrameStatsKeepHitchesAfterTheyLeaveTheAverage)
{
    diagnostics::FrameStatsHistory history;
    for(std::size_t i = 0; i < diagnostics::FrameStatsHistory::kCapacity; ++i)
    {
        history.Record({.frameMs = i == 100 ? 100.0f : 10.0f});
    }
    const auto summary = history.Summarize();
    EXPECT_FLOAT_EQ(summary.average.frameMs, 10.0f);
    EXPECT_FALSE(summary.average.gpuMs.has_value());
    EXPECT_FLOAT_EQ(summary.maxMs, 100.0f);
    // Slowest 1% = 6 frames: one of 100 ms and five of 10 ms.
    EXPECT_FLOAT_EQ(summary.onePctLow, 40.0f);

    for(int i = 0; i < 101; ++i)
    {
        history.Record({.frameMs = 10.0f});
    }
    EXPECT_EQ(history.FrameTimes().size(), diagnostics::FrameStatsHistory::kCapacity);
    EXPECT_FLOAT_EQ(history.Summarize().maxMs, 10.0f);
}

TEST(DiagnosticsSpec, FrameLimiterNeedsGpuTimesToBlameTheDisplay)
{
    using diagnostics::ClassifyFrameLimiter;
    using diagnostics::FrameLimiter;
    EXPECT_EQ(ClassifyFrameLimiter({}), FrameLimiter::Unknown);
    EXPECT_EQ(ClassifyFrameLimiter({.frameMs = 16.0f, .waitMs = 1.0f, .gpuMs = 5.0f}),
              FrameLimiter::Cpu);
    EXPECT_EQ(ClassifyFrameLimiter({.frameMs = 16.0f, .waitMs = 12.0f, .gpuMs = 5.0f}),
              FrameLimiter::Presentation);
    EXPECT_EQ(ClassifyFrameLimiter({.frameMs = 16.0f, .waitMs = 12.0f}), FrameLimiter::Unknown);
}
