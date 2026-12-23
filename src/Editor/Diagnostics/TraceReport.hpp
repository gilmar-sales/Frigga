#pragma once

#include "PerfettoTrace.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

/// JSON reports about a trace for the Editor MCP tools. Times are milliseconds. Scope times add up
/// every thread, so they can exceed the duration of the frame.
namespace diagnostics
{
    struct TraceFrameQuery
    {
        /// Index in PerfettoTrace::Frames(); when empty, `rank` picks among the slowest frames.
        std::optional<std::size_t> frame;
        std::size_t rank     = 1;   ///< 1 is the slowest frame.
        double minMs         = 0.1; ///< Tree nodes shorter than this are left out.
        std::size_t maxDepth = 8;
        std::size_t top      = 15;
    };

    /// Whole-trace overview: frame time distribution, slowest frames, load of each thread and the
    /// scopes with the most self time.
    [[nodiscard]] std::string TraceSummaryJson(const PerfettoTrace &trace, std::size_t top,
                                               std::size_t worstFrames);

    /// One frame: its scopes as a call tree per thread, the most expensive ones, and those that
    /// took longer than in the average frame. Empty when the frame does not exist.
    [[nodiscard]] std::optional<std::string> TraceFrameJson(const PerfettoTrace &trace,
                                                            const TraceFrameQuery &query);

    /// Duration distribution and slowest occurrences of the scopes called `name`, or, when there
    /// is no exact match, of those containing it (case-insensitive).
    [[nodiscard]] std::string TraceScopeJson(const PerfettoTrace &trace, std::string_view name,
                                             std::size_t top);
} // namespace diagnostics
