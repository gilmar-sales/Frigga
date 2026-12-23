#include "TraceReport.hpp"

#include "JsonText.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <functional>
#include <iterator>
#include <numeric>
#include <ranges>
#include <span>
#include <utility>

namespace diagnostics
{
    namespace
    {
        /// Bounds the frame report: MCP responses are limited to 1 MiB.
        constexpr std::size_t kMaxTreeNodes    = 600;
        constexpr std::size_t kMaxScopeMatches = 20;

        double Ms(std::int64_t ns)
        {
            return static_cast<double>(ns) / 1e6;
        }

        std::string Number(double value)
        {
            return std::format("{:.4f}", value);
        }

        std::string NameJson(const PerfettoTrace &trace, std::uint32_t name)
        {
            const auto &text = trace.Names()[name];
            return text.empty() ? "\"(unnamed)\"" : "\"" + JsonEscape(text) + "\"";
        }

        template<typename Range, typename Function>
        std::string ArrayJson(const Range &range, Function &&item)
        {
            std::string json = "[";
            for(const auto &value: range)
            {
                json += json.size() > 1 ? "," : "";
                json += item(value);
            }
            return json + "]";
        }

        /// Nearest-rank percentile of ascending values.
        std::int64_t Percentile(std::span<const std::int64_t> sorted, double fraction)
        {
            const auto rank =
                static_cast<std::size_t>(std::ceil(fraction * static_cast<double>(sorted.size())));
            return sorted[std::clamp<std::size_t>(rank, 1, sorted.size()) - 1];
        }

        /// Sorts the values.
        std::string DistributionJson(std::vector<std::int64_t> &values)
        {
            if(values.empty())
            {
                return "null";
            }
            std::ranges::sort(values);
            const auto total = std::accumulate(values.begin(), values.end(), std::int64_t{0});
            return std::format(
                "{{\"avg\":{},\"p50\":{},\"p95\":{},\"p99\":{},\"min\":{},\"max\":{}}}",
                Number(Ms(total) / static_cast<double>(values.size())),
                Number(Ms(Percentile(values, 0.50))), Number(Ms(Percentile(values, 0.95))),
                Number(Ms(Percentile(values, 0.99))), Number(Ms(values.front())),
                Number(Ms(values.back())));
        }

        std::string FrameFields(const TraceFrame &frame, std::size_t index)
        {
            return std::format("\"frame\":{},\"start_ms\":{},\"duration_ms\":{},"
                               "\"ecs_update_ms\":{},\"outside_ecs_ms\":{}",
                               index, Number(Ms(frame.startNs)), Number(Ms(frame.intervalNs)),
                               Number(Ms(frame.updateNs)),
                               Number(Ms(frame.intervalNs - frame.updateNs)));
        }

        /// Frame indices, slowest first.
        std::vector<std::size_t> SlowestFrames(const PerfettoTrace &trace)
        {
            std::vector<std::size_t> order(trace.Frames().size());
            std::iota(order.begin(), order.end(), std::size_t{0});
            std::ranges::stable_sort(order, std::greater{}, [&](std::size_t index) {
                return trace.Frames()[index].intervalNs;
            });
            return order;
        }

        /// Frame that contains a time; null outside of the recorded frames.
        std::string FrameIndexJson(const PerfettoTrace &trace, std::int64_t timeNs)
        {
            const auto &frames = trace.Frames();
            const auto next    = std::ranges::upper_bound(frames, timeNs, {}, &TraceFrame::startNs);
            if(next == frames.begin())
            {
                return "null";
            }
            const auto &frame = *std::prev(next);
            return timeNs <= frame.startNs + frame.intervalNs
                       ? std::to_string(next - frames.begin() - 1)
                       : "null";
        }

        std::int64_t BusyNs(const TraceTrack &track, std::int64_t startNs, std::int64_t endNs)
        {
            std::int64_t busy = 0;
            if(!track.rows.empty())
            {
                const auto &row = track.rows.front();
                for(auto i = FirstSliceEndingAfter(row, startNs);
                    i < row.size() && row[i].startNs < endNs; ++i)
                {
                    busy += std::min(row[i].EndNs(), endNs) - std::max(row[i].startNs, startNs);
                }
            }
            return busy;
        }

        /// Slices of a frame merged by call path.
        struct Node
        {
            std::uint32_t name   = 0;
            std::size_t count    = 0;
            std::int64_t totalNs = 0;
            std::int64_t selfNs  = 0;
            std::vector<std::size_t> children;
        };

        /// Node 0 is the root.
        std::vector<Node> CallTree(const TraceTrack &track, std::int64_t startNs,
                                   std::int64_t endNs)
        {
            std::vector<Node> nodes(1);
            std::vector<std::size_t> parentNodes;
            std::size_t parentFirst = 0;
            for(const auto &row: track.rows)
            {
                const auto first = FirstSliceEndingAfter(row, startNs);
                std::vector<std::size_t> rowNodes;
                for(auto i = first; i < row.size() && row[i].startNs < endNs; ++i)
                {
                    const auto &slice  = row[i];
                    std::size_t parent = 0;
                    if(slice.parent != TraceSlice::kNoParent)
                    {
                        parent = parentNodes[slice.parent - parentFirst];
                    }
                    const auto &siblings = nodes[parent].children;
                    const auto known     = std::ranges::find(
                        siblings, slice.name, [&](std::size_t node) { return nodes[node].name; });
                    std::size_t node = nodes.size();
                    if(known != siblings.end())
                    {
                        node = *known;
                    }
                    else
                    {
                        nodes[parent].children.push_back(node);
                        nodes.emplace_back().name = slice.name;
                    }
                    const auto clipped =
                        std::min(slice.EndNs(), endNs) - std::max(slice.startNs, startNs);
                    ++nodes[node].count;
                    nodes[node].totalNs += clipped;
                    nodes[node].selfNs += clipped;
                    nodes[parent].selfNs -= clipped;
                    rowNodes.push_back(node);
                }
                parentNodes = std::move(rowNodes);
                parentFirst = first;
            }
            for(auto &node: nodes)
            {
                std::ranges::stable_sort(node.children, std::greater{},
                                         [&](std::size_t child) { return nodes[child].totalNs; });
            }
            return nodes;
        }

        struct TreeWriter
        {
            const PerfettoTrace &trace;
            const TraceFrameQuery &query;
            const std::vector<Node> &nodes;
            std::size_t &written;
            std::size_t &omitted;

            [[nodiscard]] std::string Children(std::size_t parent, std::size_t depth) const
            {
                std::string json = "[";
                for(const auto index: nodes[parent].children)
                {
                    const auto &node = nodes[index];
                    if(Ms(node.totalNs) < query.minMs || depth >= query.maxDepth ||
                       written >= kMaxTreeNodes)
                    {
                        ++omitted;
                        continue;
                    }
                    ++written;
                    json +=
                        std::format("{}{{\"name\":{},\"count\":{},\"total_ms\":{},"
                                    "\"self_ms\":{}",
                                    json.size() > 1 ? "," : "", NameJson(trace, node.name),
                                    node.count, Number(Ms(node.totalNs)), Number(Ms(node.selfNs)));
                    if(const auto children = Children(index, depth + 1); children != "[]")
                    {
                        json += ",\"children\":" + children;
                    }
                    json += "}";
                }
                return json + "]";
            }
        };

        std::string Lower(std::string_view text)
        {
            std::string result(text);
            std::ranges::transform(result, result.begin(), [](unsigned char character) {
                return static_cast<char>(std::tolower(character));
            });
            return result;
        }
    } // namespace

    std::string TraceSummaryJson(const PerfettoTrace &trace, std::size_t top,
                                 std::size_t worstFrames)
    {
        const auto &frames = trace.Frames();
        std::vector<std::int64_t> intervals, updates;
        for(const auto &frame: frames)
        {
            intervals.push_back(frame.intervalNs);
            updates.push_back(frame.updateNs);
        }
        const auto average =
            frames.empty()
                ? 0.0
                : Ms(std::accumulate(intervals.begin(), intervals.end(), std::int64_t{0})) /
                      static_cast<double>(frames.size());

        auto json =
            std::format("{{\"duration_ms\":{},\"scopes\":{},\"incomplete\":{},"
                        "\"frames\":{{\"count\":{},\"avg_fps\":{:.1f},\"duration_ms\":{},"
                        "\"ecs_update_ms\":{}}}",
                        Number(Ms(trace.DurationNs())), trace.SliceCount(), trace.Incomplete(),
                        frames.size(), average > 0.0 ? 1000.0 / average : 0.0,
                        DistributionJson(intervals), DistributionJson(updates));

        json +=
            ",\"slowest_frames\":" +
            ArrayJson(SlowestFrames(trace) | std::views::take(worstFrames), [&](std::size_t index) {
                return "{" + FrameFields(frames[index], index) + "}";
            });

        json += ",\"threads\":" + ArrayJson(trace.Tracks(), [&](const TraceTrack &track) {
                    const auto busy = BusyNs(track, 0, trace.DurationNs());
                    return std::format(
                        "{{\"name\":\"{}\",\"busy_ms\":{},\"busy_percent\":{:.1f}}}",
                        JsonEscape(track.name), Number(Ms(busy)),
                        trace.DurationNs() > 0 ? 100.0 * Ms(busy) / Ms(trace.DurationNs()) : 0.0);
                });

        const auto stats = trace.Stats(0, trace.DurationNs());
        json += std::format(",\"scope_names\":{},\"top_scopes_by_self_time\":", stats.size());
        json += ArrayJson(stats | std::views::take(top), [&](const TraceSliceStats &entry) {
            auto item = std::format(
                "{{\"name\":{},\"count\":{},\"self_ms\":{},\"total_ms\":{},\"avg_ms\":{},"
                "\"max_ms\":{}",
                NameJson(trace, entry.name), entry.count, Number(Ms(entry.selfNs)),
                Number(Ms(entry.totalNs)),
                Number(Ms(entry.totalNs) / static_cast<double>(entry.count)),
                Number(Ms(entry.maxNs)));
            if(!frames.empty())
            {
                item += ",\"self_ms_per_frame\":" +
                        Number(Ms(entry.selfNs) / static_cast<double>(frames.size()));
            }
            return item + "}";
        });
        return json + "}";
    }

    std::optional<std::string> TraceFrameJson(const PerfettoTrace &trace,
                                              const TraceFrameQuery &query)
    {
        const auto &frames = trace.Frames();
        const auto order   = SlowestFrames(trace);
        if(query.frame ? *query.frame >= frames.size()
                       : query.rank == 0 || query.rank > order.size())
        {
            return std::nullopt;
        }
        const auto index  = query.frame ? *query.frame : order[query.rank - 1];
        const auto &frame = frames[index];
        const auto endNs  = frame.startNs + frame.intervalNs;
        const auto rank   = std::ranges::find(order, index) - order.begin() + 1;

        auto json = std::format("{{{},\"slowness_rank\":{},\"frame_count\":{},"
                                "\"median_duration_ms\":{}",
                                FrameFields(frame, index), rank, frames.size(),
                                Number(Ms(frames[order[order.size() / 2]].intervalNs)));

        const auto stats = trace.Stats(frame.startNs, endNs);
        const auto baseline =
            trace.Stats(frames.front().startNs, frames.back().startNs + frames.back().intervalNs);
        std::vector<double> averages(trace.Names().size());
        for(const auto &entry: baseline)
        {
            averages[entry.name] = Ms(entry.selfNs) / static_cast<double>(frames.size());
        }
        const auto scope = [&](const TraceSliceStats &entry) {
            return std::format("{{\"name\":{},\"count\":{},\"self_ms\":{},\"total_ms\":{},"
                               "\"avg_frame_self_ms\":{}}}",
                               NameJson(trace, entry.name), entry.count, Number(Ms(entry.selfNs)),
                               Number(Ms(entry.totalNs)), Number(averages[entry.name]));
        };
        json +=
            ",\"top_scopes_by_self_time\":" + ArrayJson(stats | std::views::take(query.top), scope);

        auto slower       = stats;
        const auto excess = [&](const TraceSliceStats &entry) {
            return Ms(entry.selfNs) - averages[entry.name];
        };
        std::erase_if(slower, [&](const auto &entry) { return excess(entry) < query.minMs; });
        std::ranges::stable_sort(slower, std::greater{}, excess);
        json +=
            ",\"slower_than_average\":" + ArrayJson(slower | std::views::take(query.top), scope);

        std::size_t written = 0;
        std::size_t omitted = 0;
        json += ",\"threads\":" + ArrayJson(trace.Tracks(), [&](const TraceTrack &track) {
                    const auto nodes = CallTree(track, frame.startNs, endNs);
                    return std::format(
                        "{{\"name\":\"{}\",\"busy_ms\":{},\"scopes\":{}}}", JsonEscape(track.name),
                        Number(Ms(BusyNs(track, frame.startNs, endNs))),
                        TreeWriter{trace, query, nodes, written, omitted}.Children(0, 0));
                });
        return json + std::format(",\"omitted_scopes\":{}}}", omitted);
    }

    std::string TraceScopeJson(const PerfettoTrace &trace, std::string_view name, std::size_t top)
    {
        const auto &names = trace.Names();
        std::vector<bool> selected(names.size());
        bool exact = false;
        for(std::size_t i = 0; i < names.size(); ++i)
        {
            selected[i] = names[i] == name;
            exact |= selected[i];
        }
        if(!exact)
        {
            const auto needle = Lower(name);
            for(std::size_t i = 0; i < names.size(); ++i)
            {
                selected[i] = Lower(names[i]).contains(needle);
            }
        }

        auto stats = trace.Stats(0, trace.DurationNs());
        std::erase_if(stats, [&](const TraceSliceStats &entry) { return !selected[entry.name]; });
        auto json = std::format("{{\"exact_match\":{},\"match_count\":{},\"matches\":", exact,
                                stats.size());
        json += ArrayJson(
            stats | std::views::take(kMaxScopeMatches), [&](const TraceSliceStats &entry) {
                std::vector<std::int64_t> durations;
                std::vector<TraceSliceRef> slices;
                for(std::size_t t = 0; t < trace.Tracks().size(); ++t)
                {
                    const auto &rows = trace.Tracks()[t].rows;
                    for(std::size_t r = 0; r < rows.size(); ++r)
                    {
                        for(std::size_t i = 0; i < rows[r].size(); ++i)
                        {
                            if(rows[r][i].name == entry.name)
                            {
                                durations.push_back(rows[r][i].durationNs);
                                slices.push_back({t, r, i});
                            }
                        }
                    }
                }
                std::ranges::stable_sort(slices, std::greater{}, [&](const TraceSliceRef &ref) {
                    return trace.Slice(ref).durationNs;
                });
                const auto slowest =
                    ArrayJson(slices | std::views::take(top), [&](const TraceSliceRef &ref) {
                        const auto &slice = trace.Slice(ref);
                        const auto parent =
                            slice.parent == TraceSlice::kNoParent
                                ? std::string("null")
                                : NameJson(
                                      trace,
                                      trace.Slice({ref.track, ref.row - 1, slice.parent}).name);
                        return std::format(
                            "{{\"frame\":{},\"start_ms\":{},\"duration_ms\":{},\"self_ms\":{},"
                            "\"thread\":\"{}\",\"parent\":{}}}",
                            FrameIndexJson(trace, slice.startNs), Number(Ms(slice.startNs)),
                            Number(Ms(slice.durationNs)), Number(Ms(slice.selfNs)),
                            JsonEscape(trace.Tracks()[ref.track].name), parent);
                    });
                return std::format("{{\"name\":{},\"count\":{},\"total_ms\":{},\"self_ms\":{},"
                                   "\"duration_ms\":{},\"slowest\":{}}}",
                                   NameJson(trace, entry.name), entry.count,
                                   Number(Ms(entry.totalNs)), Number(Ms(entry.selfNs)),
                                   DistributionJson(durations), slowest);
            });
        return json + "}";
    }
} // namespace diagnostics
