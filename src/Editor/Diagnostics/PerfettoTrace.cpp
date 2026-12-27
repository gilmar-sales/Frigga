#include "PerfettoTrace.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace diagnostics
{
    namespace
    {
        // Field numbers from perfetto/protos/perfetto/trace. Only what the reader needs.
        namespace trace
        {
            constexpr std::uint32_t kPacket = 1;
        }
        namespace packet
        {
            constexpr std::uint32_t kClockSnapshot         = 6;
            constexpr std::uint32_t kTimestamp             = 8;
            constexpr std::uint32_t kSequenceId            = 10;
            constexpr std::uint32_t kTrackEvent            = 11;
            constexpr std::uint32_t kInternedData          = 12;
            constexpr std::uint32_t kSequenceFlags         = 13;
            constexpr std::uint32_t kPreviousPacketDropped = 42;
            constexpr std::uint32_t kCompressedPackets     = 50;
            constexpr std::uint32_t kTimestampClockId      = 58;
            constexpr std::uint32_t kDefaults              = 59;
            constexpr std::uint32_t kTrackDescriptor       = 60;
        } // namespace packet

        constexpr std::uint64_t kStateCleared    = 1; // sequence_flags
        constexpr std::uint64_t kNeedsState      = 2;
        constexpr std::uint64_t kBootTimeClock   = 6;
        constexpr std::uint64_t kFirstLocalClock = 64;
        constexpr std::uint64_t kLastLocalClock  = 127;

        constexpr std::uint64_t kSliceBegin = 1; // TrackEvent.Type
        constexpr std::uint64_t kSliceEnd   = 2;
        constexpr std::uint64_t kInstant    = 3;

        struct Field
        {
            std::uint32_t number = 0;
            std::uint64_t value  = 0; ///< Varint and fixed-width fields.
            std::string_view bytes;   ///< Length-delimited fields.
        };

        /// Bounds-checked protobuf field iterator. Stops at the end or at the first bad byte.
        class FieldReader
        {
          public:
            explicit FieldReader(std::string_view data): mData(data) {}

            bool Next(Field &field)
            {
                if(mFailed || mPos == mData.size())
                {
                    return false;
                }
                const auto tag = varint();
                field          = {static_cast<std::uint32_t>(tag >> 3), 0, {}};
                switch(tag & 7)
                {
                case 0:
                    field.value = varint();
                    break;
                case 1:
                    field.value = fixed(8);
                    break;
                case 2:
                    field.bytes = take(varint());
                    break;
                case 5:
                    field.value = fixed(4);
                    break;
                default:
                    mFailed = true;
                    break;
                }
                return !mFailed;
            }

            [[nodiscard]] bool Failed() const
            {
                return mFailed;
            }

          private:
            std::uint64_t varint()
            {
                std::uint64_t value = 0;
                for(unsigned shift = 0; shift < 64 && mPos < mData.size(); shift += 7)
                {
                    const auto byte = static_cast<unsigned char>(mData[mPos++]);
                    value |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
                    if((byte & 0x80) == 0)
                    {
                        return value;
                    }
                }
                mFailed = true;
                return 0;
            }

            std::string_view take(std::uint64_t size)
            {
                if(mFailed || size > mData.size() - mPos)
                {
                    mFailed = true;
                    return {};
                }
                const auto bytes = mData.substr(mPos, static_cast<std::size_t>(size));
                mPos += bytes.size();
                return bytes;
            }

            std::uint64_t fixed(std::size_t size)
            {
                const auto bytes    = take(size);
                std::uint64_t value = 0;
                for(std::size_t i = 0; i < bytes.size(); ++i)
                {
                    value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[i]))
                             << (8 * i);
                }
                return value;
            }

            std::string_view mData;
            std::size_t mPos = 0;
            bool mFailed     = false;
        };

        /// Freyr has no track descriptors for its lanes: it opens a scope with the lane's name.
        bool IsLaneLabel(std::string_view name)
        {
            constexpr std::string_view kWorker = "Thread: ";
            return name == "MainThread" ||
                   (name.starts_with(kWorker) && name.size() > kWorker.size() &&
                    name.find_first_not_of("0123456789", kWorker.size()) == std::string_view::npos);
        }
    } // namespace

    class PerfettoTraceBuilder
    {
      public:
        std::expected<PerfettoTrace, std::string> Build(std::string_view data)
        {
            FieldReader reader(data);
            for(Field field; reader.Next(field);)
            {
                if(field.number == trace::kPacket)
                {
                    readPacket(field.bytes);
                }
            }
            mTrace.mIncomplete |= reader.Failed();

            std::optional<std::int64_t> first;
            std::int64_t last = 0;
            for(const auto &[uuid, track]: mTracks)
            {
                for(const auto &event: track.events)
                {
                    last  = first ? std::max(last, event.timeNs) : event.timeNs;
                    first = std::min(first.value_or(event.timeNs), event.timeNs);
                }
            }
            if(!first)
            {
                if(mCompressed)
                {
                    return std::unexpected("Compressed traces are not supported");
                }
                return std::unexpected(reader.Failed() ? "Not a Perfetto trace"
                                                       : "The trace has no track events");
            }
            mTrace.mDurationNs = last - *first;

            for(auto &[uuid, track]: mTracks)
            {
                if(!track.events.empty())
                {
                    buildTrack(uuid, track, *first);
                }
            }
            // The main thread first, then the workers by lane name.
            std::ranges::stable_sort(mTrace.mTracks, {}, [](const TraceTrack &track) {
                return std::pair(track.name != "MainThread", std::string_view(track.name));
            });
            collectFrames();
            return std::move(mTrace);
        }

      private:
        struct Event
        {
            std::int64_t timeNs    = 0;
            std::uint64_t type     = 0;
            std::uint32_t name     = 0;
            std::uint32_t category = 0;
        };

        struct TrackState
        {
            std::string name;
            std::vector<Event> events;
        };

        struct LocalClock
        {
            bool incremental          = false;
            std::int64_t multiplierNs = 1;
            std::int64_t lastNs       = 0;
            std::int64_t offsetNs     = 0; ///< Added to reach the boot-time clock.
        };

        struct Sequence
        {
            bool seen  = false;
            bool valid = false;
            std::unordered_map<std::uint64_t, std::uint32_t> names;
            std::unordered_map<std::uint64_t, std::uint32_t> categories;
            std::unordered_map<std::uint64_t, LocalClock> clocks;
            std::uint64_t defaultClock = kBootTimeClock;
            std::uint64_t defaultTrack = 0;

            void Reset()
            {
                names.clear();
                categories.clear();
                clocks.clear();
                defaultClock = kBootTimeClock;
                defaultTrack = 0;
            }
        };

        void readPacket(std::string_view data)
        {
            std::uint64_t sequenceId = 0;
            std::uint64_t flags      = 0;
            std::uint64_t timestamp  = 0;
            bool dropped             = false;
            std::optional<std::uint64_t> clock;
            std::string_view snapshot, event, interned, defaults, descriptor;

            FieldReader reader(data);
            for(Field field; reader.Next(field);)
            {
                switch(field.number)
                {
                case packet::kClockSnapshot:
                    snapshot = field.bytes;
                    break;
                case packet::kTimestamp:
                    timestamp = field.value;
                    break;
                case packet::kSequenceId:
                    sequenceId = field.value;
                    break;
                case packet::kTrackEvent:
                    event = field.bytes;
                    break;
                case packet::kInternedData:
                    interned = field.bytes;
                    break;
                case packet::kSequenceFlags:
                    flags = field.value;
                    break;
                case packet::kPreviousPacketDropped:
                    dropped = field.value != 0;
                    break;
                case packet::kCompressedPackets:
                    mCompressed        = true;
                    mTrace.mIncomplete = true;
                    break;
                case packet::kTimestampClockId:
                    clock = field.value;
                    break;
                case packet::kDefaults:
                    defaults = field.bytes;
                    break;
                case packet::kTrackDescriptor:
                    descriptor = field.bytes;
                    break;
                default:
                    break;
                }
            }
            if(reader.Failed())
            {
                mTrace.mIncomplete = true;
                return;
            }

            auto &sequence = mSequences[sequenceId];
            if(dropped)
            {
                // Every sequence starts with this flag set; later on it means lost data.
                mTrace.mIncomplete |= sequence.seen;
                sequence.valid = false;
            }
            sequence.seen = true;
            if((flags & kStateCleared) != 0)
            {
                sequence.Reset();
                sequence.valid = true;
            }
            if(!snapshot.empty())
            {
                readClockSnapshot(snapshot, sequence);
            }
            if(!defaults.empty())
            {
                readDefaults(defaults, sequence);
            }
            if(!interned.empty())
            {
                readInternedData(interned, sequence);
            }
            if(!descriptor.empty())
            {
                readTrackDescriptor(descriptor);
            }
            if((flags & kNeedsState) != 0 && !sequence.valid)
            {
                return;
            }
            // Incremental clocks advance with every packet, not only with the events.
            const auto timeNs =
                resolveTime(timestamp, clock.value_or(sequence.defaultClock), sequence);
            if(!event.empty())
            {
                readTrackEvent(event, timeNs, sequence);
            }
        }

        void readClockSnapshot(std::string_view data, Sequence &sequence)
        {
            struct Reading
            {
                std::uint64_t id        = 0;
                std::uint64_t timestamp = 0;
                LocalClock clock;
            };
            std::vector<Reading> readings;
            FieldReader reader(data);
            for(Field field; reader.Next(field);)
            {
                if(field.number != 1)
                {
                    continue;
                }
                Reading reading;
                FieldReader clock(field.bytes);
                for(Field item; clock.Next(item);)
                {
                    switch(item.number)
                    {
                    case 1:
                        reading.id = item.value;
                        break;
                    case 2:
                        reading.timestamp = item.value;
                        break;
                    case 3:
                        reading.clock.incremental = item.value != 0;
                        break;
                    case 4:
                        reading.clock.multiplierNs =
                            std::max<std::int64_t>(static_cast<std::int64_t>(item.value), 1);
                        break;
                    default:
                        break;
                    }
                }
                readings.push_back(reading);
            }

            const auto isLocal = [](std::uint64_t id) {
                return id >= kFirstLocalClock && id <= kLastLocalClock;
            };
            std::optional<std::int64_t> bootNs;
            for(const auto &reading: readings)
            {
                if(reading.id == kBootTimeClock)
                {
                    bootNs = static_cast<std::int64_t>(reading.timestamp);
                }
            }
            for(const auto &reading: readings)
            {
                const auto known = mClockOffsets.find(reading.id);
                if(!bootNs && !isLocal(reading.id) && known != mClockOffsets.end())
                {
                    bootNs = static_cast<std::int64_t>(reading.timestamp) + known->second;
                }
            }
            if(!bootNs)
            {
                return;
            }
            for(const auto &reading: readings)
            {
                const auto timestamp = static_cast<std::int64_t>(reading.timestamp);
                if(isLocal(reading.id))
                {
                    auto clock                  = reading.clock;
                    clock.lastNs                = timestamp * clock.multiplierNs;
                    clock.offsetNs              = *bootNs - clock.lastNs;
                    sequence.clocks[reading.id] = clock;
                }
                else
                {
                    // The first snapshot wins: later ones would make the time jump.
                    mClockOffsets.try_emplace(reading.id, *bootNs - timestamp);
                }
            }
        }

        std::int64_t resolveTime(std::uint64_t timestamp, std::uint64_t clockId, Sequence &sequence)
        {
            const auto value = static_cast<std::int64_t>(timestamp);
            if(const auto local = sequence.clocks.find(clockId); local != sequence.clocks.end())
            {
                auto &clock         = local->second;
                const auto scaledNs = value * clock.multiplierNs;
                clock.lastNs        = clock.incremental ? clock.lastNs + scaledNs : scaledNs;
                return clock.lastNs + clock.offsetNs;
            }
            const auto offset = mClockOffsets.find(clockId);
            return offset != mClockOffsets.end() ? value + offset->second : value;
        }

        static void readDefaults(std::string_view data, Sequence &sequence)
        {
            FieldReader reader(data);
            for(Field field; reader.Next(field);)
            {
                if(field.number == packet::kTimestampClockId)
                {
                    sequence.defaultClock = field.value;
                }
                else if(field.number == packet::kTrackEvent)
                {
                    FieldReader event(field.bytes);
                    for(Field item; event.Next(item);)
                    {
                        if(item.number == 11)
                        {
                            sequence.defaultTrack = item.value;
                        }
                    }
                }
            }
        }

        void readInternedData(std::string_view data, Sequence &sequence)
        {
            FieldReader reader(data);
            for(Field field; reader.Next(field);)
            {
                if(field.number != 1 && field.number != 2)
                {
                    continue;
                }
                std::uint64_t id = 0;
                std::string_view name;
                FieldReader entry(field.bytes);
                for(Field item; entry.Next(item);)
                {
                    if(item.number == 1)
                    {
                        id = item.value;
                    }
                    else if(item.number == 2)
                    {
                        name = item.bytes;
                    }
                }
                (field.number == 1 ? sequence.categories : sequence.names)[id] = intern(name);
            }
        }

        void readTrackDescriptor(std::string_view data)
        {
            std::uint64_t uuid = 0;
            std::string_view name, threadName;
            FieldReader reader(data);
            for(Field field; reader.Next(field);)
            {
                switch(field.number)
                {
                case 1:
                    uuid = field.value;
                    break;
                case 2:  // name
                case 10: // static_name
                    name = field.bytes;
                    break;
                case 4: // thread
                {
                    FieldReader thread(field.bytes);
                    for(Field item; thread.Next(item);)
                    {
                        if(item.number == 5)
                        {
                            threadName = item.bytes;
                        }
                    }
                    break;
                }
                default:
                    break;
                }
            }
            if(const auto label = name.empty() ? threadName : name; !label.empty())
            {
                mTracks[uuid].name = label;
            }
        }

        void readTrackEvent(std::string_view data, std::int64_t timeNs, const Sequence &sequence)
        {
            Event event{.timeNs = timeNs};
            auto track = sequence.defaultTrack;

            const auto lookup = [](const auto &table, std::uint64_t id) {
                const auto found = table.find(id);
                return found != table.end() ? found->second : 0u;
            };
            FieldReader reader(data);
            for(Field field; reader.Next(field);)
            {
                switch(field.number)
                {
                case 3: // category_iids
                    event.category = lookup(sequence.categories, field.value);
                    break;
                case 9: // type
                    event.type = field.value;
                    break;
                case 10: // name_iid
                    event.name = lookup(sequence.names, field.value);
                    break;
                case 11: // track_uuid
                    track = field.value;
                    break;
                case 22: // categories
                    event.category = intern(field.bytes);
                    break;
                case 23: // name
                    event.name = intern(field.bytes);
                    break;
                default:
                    break;
                }
            }
            if(reader.Failed())
            {
                mTrace.mIncomplete = true;
                return;
            }
            if(event.type >= kSliceBegin && event.type <= kInstant)
            {
                mTracks[track].events.push_back(event);
            }
        }

        std::uint32_t intern(std::string_view name)
        {
            const auto [entry, added] = mNameIds.try_emplace(
                std::string(name), static_cast<std::uint32_t>(mTrace.mNames.size()));
            if(added)
            {
                mTrace.mNames.emplace_back(name);
            }
            return entry->second;
        }

        void buildTrack(std::uint64_t uuid, TrackState &state, std::int64_t originNs)
        {
            // Threads flush their packets independently, so a track shared by several sequences
            // is not in time order in the file.
            std::ranges::stable_sort(state.events, {}, &Event::timeNs);

            struct Open
            {
                std::size_t row   = 0;
                std::size_t index = 0;
                bool isLabel      = false;
            };
            TraceTrack track;
            track.uuid = uuid;
            track.name = std::move(state.name);
            std::vector<Open> stack;
            std::size_t depth = 0;

            const auto close = [&](std::int64_t endNs, bool unfinished) {
                const auto open = stack.back();
                stack.pop_back();
                if(open.isLabel)
                {
                    return;
                }
                --depth;
                auto &slice      = track.rows[open.row][open.index];
                slice.durationNs = endNs - slice.startNs;
                slice.selfNs += slice.durationNs;
                slice.unfinished = unfinished;
                if(slice.parent != TraceSlice::kNoParent)
                {
                    track.rows[open.row - 1][slice.parent].selfNs -= slice.durationNs;
                }
            };

            for(const auto &event: state.events)
            {
                const auto timeNs = event.timeNs - originNs;
                if(event.type == kInstant)
                {
                    track.instants.push_back({timeNs, event.name});
                }
                else if(event.type == kSliceEnd)
                {
                    // Scopes opened before the recording started have no begin event.
                    if(!stack.empty())
                    {
                        close(timeNs, false);
                    }
                }
                else if(const auto &name = mTrace.mNames[event.name];
                        IsLaneLabel(name) && (track.name.empty() || track.name == name))
                {
                    track.name = name;
                    stack.push_back({.isLabel = true});
                }
                else
                {
                    if(track.rows.size() == depth)
                    {
                        track.rows.emplace_back();
                    }
                    auto &row = track.rows[depth];
                    row.push_back({
                        .startNs  = timeNs,
                        .name     = event.name,
                        .category = event.category,
                        .parent   = depth == 0 ? TraceSlice::kNoParent
                                               : static_cast<std::uint32_t>(
                                                     track.rows[depth - 1].size() - 1),
                    });
                    stack.push_back({.row = depth, .index = row.size() - 1});
                    ++depth;
                    ++mTrace.mSliceCount;
                }
            }
            while(!stack.empty())
            {
                close(mTrace.mDurationNs, true);
            }
            if(track.rows.empty() && track.instants.empty())
            {
                return;
            }
            if(track.name.empty())
            {
                track.name = std::format("Track {:x}", uuid);
            }
            mTrace.mTracks.push_back(std::move(track));
        }

        void collectFrames()
        {
            const auto frameName = mNameIds.find("Frame");
            if(frameName == mNameIds.end())
            {
                return;
            }
            // One thread owns the frames. Their depth varies: the scopes around the ECS update
            // are not there yet in the frame the recording started in.
            for(const auto &track: mTrace.mTracks)
            {
                for(const auto &row: track.rows)
                {
                    for(const auto &slice: row)
                    {
                        if(slice.name == frameName->second)
                        {
                            mTrace.mFrames.push_back(
                                {slice.startNs, slice.durationNs, slice.durationNs});
                        }
                    }
                }
                if(!mTrace.mFrames.empty())
                {
                    break;
                }
            }
            std::ranges::sort(mTrace.mFrames, {}, &TraceFrame::startNs);
            for(std::size_t i = 1; i < mTrace.mFrames.size(); ++i)
            {
                mTrace.mFrames[i - 1].intervalNs =
                    mTrace.mFrames[i].startNs - mTrace.mFrames[i - 1].startNs;
            }
        }

        PerfettoTrace mTrace;
        std::unordered_map<std::string, std::uint32_t> mNameIds;
        std::unordered_map<std::uint64_t, Sequence> mSequences;
        std::unordered_map<std::uint64_t, TrackState> mTracks;
        std::unordered_map<std::uint64_t, std::int64_t> mClockOffsets;
        bool mCompressed = false;
        /// Id 0 is the empty name, used when an event has none.
        [[maybe_unused]] std::uint32_t mEmptyName = intern({});
    };

    std::expected<PerfettoTrace, std::string> PerfettoTrace::Parse(std::string_view data)
    {
        return PerfettoTraceBuilder().Build(data);
    }

    std::expected<PerfettoTrace, std::string> PerfettoTrace::Load(const std::filesystem::path &path)
    {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        std::ifstream input(path, std::ios::binary);
        if(error || !input)
        {
            return std::unexpected(std::format("Unable to open {}", path.string()));
        }
        std::string data(static_cast<std::size_t>(size), '\0');
        input.read(data.data(), static_cast<std::streamsize>(data.size()));
        if(static_cast<std::size_t>(input.gcount()) != data.size())
        {
            return std::unexpected(std::format("Unable to read {}", path.string()));
        }
        return Parse(data);
    }

    std::vector<TraceSliceStats> PerfettoTrace::Stats(std::int64_t startNs,
                                                      std::int64_t endNs) const
    {
        std::vector<TraceSliceStats> stats(mNames.size());
        for(std::size_t t = 0; t < mTracks.size(); ++t)
        {
            const auto &rows = mTracks[t].rows;
            for(std::size_t r = 0; r < rows.size(); ++r)
            {
                for(auto i = FirstSliceEndingAfter(rows[r], startNs);
                    i < rows[r].size() && rows[r][i].startNs < endNs; ++i)
                {
                    const auto &slice = rows[r][i];
                    const auto clipped =
                        std::min(slice.EndNs(), endNs) - std::max(slice.startNs, startNs);
                    auto &entry = stats[slice.name];
                    if(entry.count++ == 0 || slice.durationNs > entry.maxNs)
                    {
                        entry.maxNs   = slice.durationNs;
                        entry.longest = {t, r, i};
                    }
                    entry.totalNs += clipped;
                    entry.selfNs += clipped;
                    if(slice.parent != TraceSlice::kNoParent)
                    {
                        stats[rows[r - 1][slice.parent].name].selfNs -= clipped;
                    }
                }
            }
        }
        for(std::size_t i = 0; i < stats.size(); ++i)
        {
            stats[i].name = static_cast<std::uint32_t>(i);
        }
        std::erase_if(stats, [](const TraceSliceStats &entry) { return entry.count == 0; });
        std::ranges::stable_sort(stats, std::greater{}, &TraceSliceStats::selfNs);
        return stats;
    }

    std::size_t FirstSliceEndingAfter(std::span<const TraceSlice> row, std::int64_t timeNs)
    {
        const auto found = std::ranges::upper_bound(row, timeNs, {}, &TraceSlice::EndNs);
        return static_cast<std::size_t>(found - row.begin());
    }

    std::vector<std::filesystem::path> FindRecordedTraces(const std::filesystem::path &directory)
    {
        std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> found;
        std::error_code error;
        for(std::filesystem::directory_iterator it(directory, error), end; !error && it != end;
            it.increment(error))
        {
            const auto &path = it->path();
            if(path.extension() == ".pftrace" &&
               path.filename().string().starts_with("freyr_trace_"))
            {
                std::error_code timeError;
                const auto time = it->last_write_time(timeError);
                if(!timeError)
                {
                    found.emplace_back(time, path);
                }
            }
        }
        std::ranges::sort(found, std::greater{});
        std::vector<std::filesystem::path> paths;
        paths.reserve(found.size());
        for(auto &[time, path]: found)
        {
            paths.push_back(std::move(path));
        }
        return paths;
    }
} // namespace diagnostics
