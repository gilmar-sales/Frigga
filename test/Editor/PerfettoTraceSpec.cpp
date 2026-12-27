#include "Editor/Diagnostics/PerfettoTrace.hpp"
#include "Editor/Diagnostics/TraceReport.hpp"
#include "Editor/Diagnostics/TraceSlot.hpp"

#include <gtest/gtest.h>
#include <simdjson.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

namespace
{
    constexpr std::uint64_t kBegin   = 1;
    constexpr std::uint64_t kEnd     = 2;
    constexpr std::uint64_t kInstant = 3;

    /// Minimal protobuf writer.
    class Message
    {
      public:
        Message &Int(std::uint32_t field, std::uint64_t value)
        {
            varint(field << 3);
            varint(value);
            return *this;
        }

        Message &Bytes(std::uint32_t field, std::string_view value)
        {
            varint((field << 3) | 2);
            varint(value.size());
            mData += value;
            return *this;
        }

        [[nodiscard]] const std::string &Data() const
        {
            return mData;
        }

      private:
        void varint(std::uint64_t value)
        {
            for(; value >= 0x80; value >>= 7)
            {
                mData += static_cast<char>((value & 0x7F) | 0x80);
            }
            mData += static_cast<char>(value);
        }

        std::string mData;
    };

    /// Writes traces like the Perfetto SDK: one sequence per thread, interned categories and an
    /// incremental clock.
    class TraceWriter
    {
      public:
        /// Starts (or resets) a sequence whose clock begins at `bootNs`.
        void Start(std::uint64_t sequence, std::uint64_t bootNs, std::uint64_t defaultTrack,
                   bool dropped = true)
        {
            Message snapshot;
            snapshot.Bytes(1, Message().Int(1, 6).Int(2, bootNs).Data());
            snapshot.Bytes(1, Message().Int(1, 64).Int(2, bootNs).Int(3, 1).Data());
            const auto defaults =
                Message().Int(58, 64).Bytes(11, Message().Int(11, defaultTrack).Data()).Data();
            const auto interned = Message()
                                      .Bytes(1, Message().Int(1, 1).Bytes(2, "FREYR").Data())
                                      .Bytes(2, Message().Int(1, 7).Bytes(2, "Interned").Data())
                                      .Data();
            packet(Message()
                       .Int(8, 0)
                       .Int(13, 1)
                       .Bytes(59, defaults)
                       .Bytes(6, snapshot.Data())
                       .Bytes(12, interned)
                       .Int(10, sequence)
                       .Int(42, dropped ? 1 : 0));
        }

        /// An empty track name uses the default track of the sequence.
        void Event(std::uint64_t sequence, std::uint64_t deltaNs, std::uint64_t type,
                   std::string_view name = {}, std::uint64_t track = 0)
        {
            Message event;
            event.Int(9, type).Int(3, 1);
            if(!name.empty())
            {
                event.Bytes(23, name);
            }
            if(track != 0)
            {
                event.Int(11, track);
            }
            packet(Message().Int(8, deltaNs).Int(13, 2).Bytes(11, event.Data()).Int(10, sequence));
        }

        void packet(const Message &message)
        {
            data += Message().Bytes(1, message.Data()).Data();
        }

        std::string data;
    };

    /// Two frames of 10 ms and 30 ms. The second runs a slow "Physics", plus work on a worker.
    std::string TwoFrames()
    {
        constexpr std::uint64_t ms = 1'000'000;
        TraceWriter writer;
        // The worker flushes first, although its events are later than the main thread's.
        writer.Start(5, 1000 * ms, 200);
        writer.Event(5, 0, kBegin, "Thread: 01");
        writer.Event(5, 0, kEnd);
        writer.Event(5, 12 * ms, kBegin, "Skinning");
        writer.Event(5, 20 * ms, kEnd);

        writer.Start(2, 1000 * ms, 100);
        writer.Event(2, 0, kBegin, "MainThread");
        writer.Event(2, 0, kBegin, "Frame");
        writer.Event(2, 1 * ms, kBegin, "Physics");
        writer.Event(2, 2 * ms, kEnd);
        writer.Event(2, 1 * ms, kBegin, "Physics");
        writer.Event(2, 1 * ms, kEnd);
        writer.Event(2, 1 * ms, kInstant, "Marker");
        writer.Event(2, 0, kEnd); // Frame 0: 0..6
        writer.Event(2, 4 * ms, kBegin, "Frame");
        writer.Event(2, 1 * ms, kBegin, "Physics");
        writer.Event(2, 20 * ms, kEnd);
        writer.Event(2, 9 * ms, kEnd); // Frame 1: 10..40
        writer.Event(2, 0, kEnd);
        return writer.data;
    }

    class ParsedJson
    {
      public:
        explicit ParsedJson(std::string json): mJson(std::move(json))
        {
            EXPECT_EQ(mParser.parse(mJson).get(root), simdjson::SUCCESS) << mJson;
        }

        simdjson::dom::element root;

      private:
        std::string mJson;
        simdjson::dom::parser mParser;
    };
} // namespace

TEST(PerfettoTraceSpec, BuildsNestedRowsPerThread)
{
    const auto trace = diagnostics::PerfettoTrace::Parse(TwoFrames());
    ASSERT_TRUE(trace) << trace.error();
    EXPECT_FALSE(trace->Incomplete());
    EXPECT_EQ(trace->DurationNs(), 40'000'000);
    EXPECT_EQ(trace->SliceCount(), 6u);

    // The scopes that only carry the thread name become the track names.
    ASSERT_EQ(trace->Tracks().size(), 2u);
    const auto &main = trace->Tracks()[0];
    EXPECT_EQ(main.name, "MainThread");
    EXPECT_EQ(trace->Tracks()[1].name, "Thread: 01");
    ASSERT_EQ(main.rows.size(), 2u);
    ASSERT_EQ(main.rows[0].size(), 2u);
    ASSERT_EQ(main.rows[1].size(), 3u);
    ASSERT_EQ(main.instants.size(), 1u);
    EXPECT_EQ(main.instants[0].timeNs, 6'000'000);

    const auto &frame = main.rows[0][0];
    EXPECT_EQ(trace->Names()[frame.name], "Frame");
    EXPECT_EQ(trace->Names()[frame.category], "FREYR");
    EXPECT_EQ(frame.durationNs, 6'000'000);
    EXPECT_EQ(frame.selfNs, 3'000'000);
    EXPECT_EQ(main.rows[1][2].parent, 1u);

    const auto &worker = trace->Tracks()[1].rows[0][0];
    EXPECT_EQ(worker.startNs, 12'000'000);
    EXPECT_EQ(worker.durationNs, 20'000'000);
}

TEST(PerfettoTraceSpec, FrameIntervalsReachTheNextFrame)
{
    const auto trace = diagnostics::PerfettoTrace::Parse(TwoFrames());
    ASSERT_TRUE(trace);
    ASSERT_EQ(trace->Frames().size(), 2u);
    EXPECT_EQ(trace->Frames()[0].intervalNs, 10'000'000);
    EXPECT_EQ(trace->Frames()[0].updateNs, 6'000'000);
    EXPECT_EQ(trace->Frames()[1].intervalNs, 30'000'000);
}

TEST(PerfettoTraceSpec, FramesAreCollectedAcrossNestingDepths)
{
    // The scopes around the ECS update are missing from the frame the recording starts in.
    constexpr std::uint64_t ms = 1'000'000;
    TraceWriter writer;
    writer.Start(2, 1000 * ms, 100);
    writer.Event(2, 0, kBegin, "MainThread");
    writer.Event(2, 0, kBegin, "Frame");
    writer.Event(2, 4 * ms, kEnd);
    writer.Event(2, 6 * ms, kBegin, "Frame: scene update (ECS)");
    writer.Event(2, 0, kBegin, "Frame");
    writer.Event(2, 5 * ms, kEnd);
    writer.Event(2, 0, kEnd);
    writer.Event(2, 0, kEnd);

    const auto trace = diagnostics::PerfettoTrace::Parse(writer.data);
    ASSERT_TRUE(trace) << trace.error();
    ASSERT_EQ(trace->Frames().size(), 2u);
    EXPECT_EQ(trace->Frames()[0].intervalNs, 10'000'000);
    EXPECT_EQ(trace->Frames()[1].updateNs, 5'000'000);
}

TEST(PerfettoTraceSpec, StatsAreClippedToTheRange)
{
    const auto trace = diagnostics::PerfettoTrace::Parse(TwoFrames());
    ASSERT_TRUE(trace);
    const auto stats = trace->Stats(20'000'000, 40'000'000);
    ASSERT_EQ(stats.size(), 3u);
    EXPECT_EQ(trace->Names()[stats[0].name], "Skinning");
    EXPECT_EQ(stats[0].selfNs, 12'000'000);
    EXPECT_EQ(trace->Names()[stats[1].name], "Physics");
    EXPECT_EQ(stats[1].selfNs, 11'000'000);
    EXPECT_EQ(stats[1].maxNs, 20'000'000);
    EXPECT_EQ(trace->Names()[stats[2].name], "Frame");
    EXPECT_EQ(stats[2].selfNs, 9'000'000);
}

TEST(PerfettoTraceSpec, UnmatchedScopesAreClosedOrIgnored)
{
    TraceWriter writer;
    writer.Start(1, 100, 9);
    writer.Event(1, 0, kEnd); // Opened before the recording.
    writer.Event(1, 10, kBegin, "Open");
    writer.Event(1, 5, kInstant);
    const auto trace = diagnostics::PerfettoTrace::Parse(writer.data);
    ASSERT_TRUE(trace);
    ASSERT_EQ(trace->SliceCount(), 1u);
    const auto &slice = trace->Tracks()[0].rows[0][0];
    EXPECT_TRUE(slice.unfinished);
    EXPECT_EQ(slice.startNs, 10);
    EXPECT_EQ(slice.durationNs, 5);
}

TEST(PerfettoTraceSpec, DroppedPacketsInvalidateTheSequenceUntilItsNextReset)
{
    TraceWriter writer;
    writer.Start(1, 0, 9);
    writer.Event(1, 10, kBegin, "A");
    writer.Event(1, 10, kEnd);
    writer.packet(Message().Int(10, 1).Int(42, 1));
    writer.Event(1, 10, kBegin, "Lost");
    writer.Event(1, 10, kEnd);
    writer.Start(1, 1000, 9, false);
    writer.Event(1, 0, kBegin, "B");
    writer.Event(1, 10, kEnd);
    const auto trace = diagnostics::PerfettoTrace::Parse(writer.data);
    ASSERT_TRUE(trace);
    EXPECT_TRUE(trace->Incomplete());
    ASSERT_EQ(trace->SliceCount(), 2u);
    EXPECT_EQ(trace->Tracks()[0].rows[0][1].startNs, 990);
}

TEST(PerfettoTraceSpec, SurvivesTruncatedAndInvalidData)
{
    const auto data = TwoFrames();
    for(std::size_t size = 0; size < data.size(); ++size)
    {
        const auto trace =
            diagnostics::PerfettoTrace::Parse(std::string_view(data).substr(0, size));
        if(trace)
        {
            EXPECT_LE(trace->SliceCount(), 6u);
        }
    }
    EXPECT_TRUE(diagnostics::PerfettoTrace::Parse(std::string_view(data).substr(0, data.size() - 1))
                    ->Incomplete());
    EXPECT_FALSE(diagnostics::PerfettoTrace::Parse(""));
    EXPECT_FALSE(diagnostics::PerfettoTrace::Parse("not a trace"));
    EXPECT_FALSE(diagnostics::PerfettoTrace::Load("does-not-exist.pftrace"));
}

TEST(PerfettoTraceSpec, SummaryReportsFrameTimesAndThreads)
{
    const auto trace = diagnostics::PerfettoTrace::Parse(TwoFrames());
    ASSERT_TRUE(trace);
    const ParsedJson summary(diagnostics::TraceSummaryJson(*trace, 2, 1));
    const auto root = summary.root;
    EXPECT_EQ(std::uint64_t(root["frames"]["count"]), 2u);
    EXPECT_DOUBLE_EQ(double(root["frames"]["duration_ms"]["avg"]), 20.0);
    EXPECT_DOUBLE_EQ(double(root["frames"]["duration_ms"]["max"]), 30.0);
    ASSERT_EQ(simdjson::dom::array(root["slowest_frames"]).size(), 1u);
    EXPECT_EQ(std::uint64_t(root["slowest_frames"].at(0)["frame"]), 1u);
    EXPECT_DOUBLE_EQ(double(root["threads"].at(1)["busy_ms"]), 20.0);
    ASSERT_EQ(simdjson::dom::array(root["top_scopes_by_self_time"]).size(), 2u);
    EXPECT_EQ(std::string_view(root["top_scopes_by_self_time"].at(0)["name"]), "Physics");
}

TEST(PerfettoTraceSpec, FrameReportMergesScopesAndFindsTheSlowOnes)
{
    const auto trace = diagnostics::PerfettoTrace::Parse(TwoFrames());
    ASSERT_TRUE(trace);

    const ParsedJson first(*diagnostics::TraceFrameJson(*trace, {.frame = 0}));
    const auto frameScope = first.root["threads"].at(0)["scopes"].at(0);
    EXPECT_EQ(std::string_view(frameScope["name"]), "Frame");
    ASSERT_EQ(simdjson::dom::array(frameScope["children"]).size(), 1u);
    EXPECT_EQ(std::uint64_t(frameScope["children"].at(0)["count"]), 2u);
    EXPECT_DOUBLE_EQ(double(frameScope["children"].at(0)["total_ms"]), 3.0);
    EXPECT_EQ(std::uint64_t(first.root["slowness_rank"]), 2u);

    const ParsedJson slowest(*diagnostics::TraceFrameJson(*trace, {}));
    EXPECT_EQ(std::uint64_t(slowest.root["frame"]), 1u);
    const auto slower = slowest.root["slower_than_average"].at(0);
    EXPECT_EQ(std::string_view(slower["name"]), "Skinning");
    EXPECT_DOUBLE_EQ(double(slower["self_ms"]), 20.0);
    EXPECT_DOUBLE_EQ(double(slower["avg_frame_self_ms"]), 10.0);

    const ParsedJson shallow(*diagnostics::TraceFrameJson(*trace, {.frame = 0, .maxDepth = 1}));
    EXPECT_EQ(std::uint64_t(shallow.root["omitted_scopes"]), 1u);

    EXPECT_FALSE(diagnostics::TraceFrameJson(*trace, {.frame = 2}));
    EXPECT_FALSE(diagnostics::TraceFrameJson(*trace, {.rank = 3}));
    EXPECT_FALSE(diagnostics::TraceFrameJson(*trace, {.rank = 0}));
}

TEST(PerfettoTraceSpec, ScopeReportFindsTheSlowestOccurrences)
{
    const auto trace = diagnostics::PerfettoTrace::Parse(TwoFrames());
    ASSERT_TRUE(trace);
    const ParsedJson partial(diagnostics::TraceScopeJson(*trace, "phys", 1));
    EXPECT_FALSE(bool(partial.root["exact_match"]));
    const auto match = partial.root["matches"].at(0);
    EXPECT_EQ(std::uint64_t(match["count"]), 3u);
    EXPECT_DOUBLE_EQ(double(match["duration_ms"]["p50"]), 2.0);
    ASSERT_EQ(simdjson::dom::array(match["slowest"]).size(), 1u);
    EXPECT_EQ(std::uint64_t(match["slowest"].at(0)["frame"]), 1u);
    EXPECT_EQ(std::string_view(match["slowest"].at(0)["parent"]), "Frame");

    const ParsedJson none(diagnostics::TraceScopeJson(*trace, "missing", 1));
    EXPECT_EQ(std::uint64_t(none.root["match_count"]), 0u);
}

TEST(PerfettoTraceSpec, SlotLoadsInTheBackgroundAndKeepsTheLastRequest)
{
    const auto directory = std::filesystem::temp_directory_path() / "frigga-trace-spec";
    std::filesystem::create_directories(directory);
    const auto good = directory / "freyr_trace_1.pftrace";
    const auto bad  = directory / "freyr_trace_2.pftrace";
    std::ofstream(good, std::ios::binary) << TwoFrames();
    std::ofstream(bad, std::ios::binary) << "garbage";
    std::ofstream(directory / "other.txt") << "x";
    std::filesystem::last_write_time(good,
                                     std::filesystem::last_write_time(bad) + std::chrono::hours(1));
    EXPECT_EQ(diagnostics::FindRecordedTraces(directory),
              (std::vector<std::filesystem::path>{good, bad}));

    diagnostics::TraceSlot slot;
    slot.Load(bad);
    slot.Load(good);
    for(int i = 0; i < 1000 && slot.Loading(); ++i)
    {
        slot.Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(slot.Path(), good);
    EXPECT_TRUE(slot.Error().empty());
    ASSERT_TRUE(slot.Trace());
    EXPECT_EQ(slot.Trace()->SliceCount(), 6u);
    std::filesystem::remove_all(directory);
}
