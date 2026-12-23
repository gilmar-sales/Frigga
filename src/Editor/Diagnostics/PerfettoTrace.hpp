#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace diagnostics
{
    /// A timed scope. Times are nanoseconds relative to the start of the trace.
    struct TraceSlice
    {
        static constexpr std::uint32_t kNoParent = std::numeric_limits<std::uint32_t>::max();

        std::int64_t startNs    = 0;
        std::int64_t durationNs = 0;
        std::int64_t selfNs     = 0;         ///< Duration without the direct children.
        std::uint32_t name      = 0;         ///< Index into PerfettoTrace::Names().
        std::uint32_t category  = 0;         ///< Index into PerfettoTrace::Names().
        std::uint32_t parent    = kNoParent; ///< Index into the row above.
        bool unfinished         = false;     ///< Still open when the trace ended.

        [[nodiscard]] std::int64_t EndNs() const
        {
            return startNs + durationNs;
        }
    };

    struct TraceInstant
    {
        std::int64_t timeNs = 0;
        std::uint32_t name  = 0;
    };

    /// One timeline (usually a thread). Row N holds the slices nested N levels deep, sorted by
    /// start; slices of a row never overlap, so both their starts and ends are ascending.
    struct TraceTrack
    {
        std::uint64_t uuid = 0;
        std::string name;
        std::vector<std::vector<TraceSlice>> rows;
        std::vector<TraceInstant> instants;
    };

    /// Location of a slice inside a PerfettoTrace.
    struct TraceSliceRef
    {
        std::size_t track = 0;
        std::size_t row   = 0;
        std::size_t index = 0;

        bool operator==(const TraceSliceRef &) const = default;
    };

    /// Freyr's "Frame" scopes. The scope covers only the ECS update; the interval reaches the next
    /// frame, so it also includes rendering, UI and waiting.
    struct TraceFrame
    {
        std::int64_t startNs    = 0;
        std::int64_t intervalNs = 0;
        std::int64_t updateNs   = 0;
    };

    struct TraceSliceStats
    {
        std::uint32_t name   = 0;
        std::size_t count    = 0;
        std::int64_t totalNs = 0; ///< Clipped to the queried range.
        std::int64_t selfNs  = 0; ///< Clipped to the queried range.
        std::int64_t maxNs   = 0; ///< Full duration of the longest slice.
        TraceSliceRef longest;
    };

    /// Reader for the track events (scopes and instants) of a Perfetto protobuf trace. Counters,
    /// kernel events and compressed packets are not supported.
    class PerfettoTrace
    {
      public:
        [[nodiscard]] static std::expected<PerfettoTrace, std::string> Parse(std::string_view data);
        [[nodiscard]] static std::expected<PerfettoTrace, std::string> Load(
            const std::filesystem::path &path);

        [[nodiscard]] const std::vector<TraceTrack> &Tracks() const
        {
            return mTracks;
        }
        [[nodiscard]] const std::vector<std::string> &Names() const
        {
            return mNames;
        }
        [[nodiscard]] const std::vector<TraceFrame> &Frames() const
        {
            return mFrames;
        }
        [[nodiscard]] std::int64_t DurationNs() const
        {
            return mDurationNs;
        }
        [[nodiscard]] std::size_t SliceCount() const
        {
            return mSliceCount;
        }
        /// The recording lost data, or the file is cut short: some slices may be wrong.
        [[nodiscard]] bool Incomplete() const
        {
            return mIncomplete;
        }
        [[nodiscard]] const TraceSlice &Slice(const TraceSliceRef &ref) const
        {
            return mTracks[ref.track].rows[ref.row][ref.index];
        }

        /// Per-name totals over [startNs, endNs), sorted by self time, largest first.
        [[nodiscard]] std::vector<TraceSliceStats> Stats(std::int64_t startNs,
                                                         std::int64_t endNs) const;

      private:
        friend class PerfettoTraceBuilder;

        std::vector<TraceTrack> mTracks;
        std::vector<std::string> mNames;
        std::vector<TraceFrame> mFrames;
        std::int64_t mDurationNs = 0;
        std::size_t mSliceCount  = 0;
        bool mIncomplete         = false;
    };

    /// Index of the first slice of a row that ends after timeNs (row size if there is none).
    [[nodiscard]] std::size_t FirstSliceEndingAfter(std::span<const TraceSlice> row,
                                                    std::int64_t timeNs);

    /// Traces written by Freyr into a directory (freyr_trace_*.pftrace), newest first.
    [[nodiscard]] std::vector<std::filesystem::path> FindRecordedTraces(
        const std::filesystem::path &directory);
} // namespace diagnostics
