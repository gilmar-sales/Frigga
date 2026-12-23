#include "RenderStatsHistory.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <utility>

namespace diagnostics
{
    namespace
    {
        using View = fra::DeferredDebugView;

        constexpr std::array<std::pair<View, std::string_view>, 14> kViews {{
            {View::None, "None"},
            {View::Albedo, "Albedo"},
            {View::Normal, "Normal"},
            {View::Depth, "Depth"},
            {View::Roughness, "Roughness"},
            {View::Metalness, "Metalness"},
            {View::MaterialAO, "MaterialAO"},
            {View::MaterialId, "MaterialId"},
            {View::Velocity, "Velocity"},
            {View::SsaoBlurred, "SsaoBlurred"},
            {View::SsaoRaw, "SsaoRaw"},
            {View::Shadows, "Shadows"},
            {View::Emissive, "Emissive"},
            {View::SsrRaw, "SsrRaw"},
        }};
    } // namespace

    std::string_view DebugViewName(fra::DeferredDebugView view)
    {
        for(const auto &[value, name] : kViews)
        {
            if(value == view)
            {
                return name;
            }
        }
        return "Unknown";
    }

    std::optional<fra::DeferredDebugView> ParseDebugView(std::string_view name)
    {
        for(const auto &[value, label] : kViews)
        {
            if(label == name)
            {
                return value;
            }
        }
        return std::nullopt;
    }

    std::string DebugViewNamesJson()
    {
        std::string json = "[";
        for(const auto &[value, name] : kViews)
        {
            json += std::format("{}\"{}\"", json.size() > 1 ? "," : "", name);
        }
        return json + "]";
    }

    void RenderStatsHistory::Record(float deltaTime, const fra::VsmStats &vsm)
    {
        mSamples.push_back(Sample {++mFrame, deltaTime, vsm});
        if(mSamples.size() > kCapacity)
        {
            mSamples.pop_front();
        }
    }

    std::string RenderStatsHistory::ToJson(std::size_t frames, bool samples) const
    {
        const auto count = std::min(frames, mSamples.size());
        const auto first = mSamples.end() - static_cast<std::ptrdiff_t>(count);

        std::size_t   valid        = 0;
        std::size_t   failedFrames = 0;
        std::size_t   drawOverflow = 0;
        std::uint64_t failedTotal  = 0;
        std::uint32_t failedMax    = 0;
        std::uint32_t requestedMax = 0;
        std::uint32_t dirtyMax     = 0;
        std::uint32_t freeMin      = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t pages        = 0;
        float         biasMin      = std::numeric_limits<float>::max();
        float         biasMax      = 0.0f;
        std::string   rows;
        for(auto it = first; it != mSamples.end(); ++it)
        {
            const auto &vsm = it->vsm;
            if(samples)
            {
                rows += std::format("{}[{},{:.4f},{},{},{},{},{},{},{:.3f}]",
                                    rows.empty() ? "" : ",", it->frame, it->deltaTime,
                                    vsm.valid ? 1 : 0, vsm.freePages, vsm.requestedAllocations,
                                    vsm.failedAllocations, vsm.dirtyPages, vsm.requestedDraws,
                                    vsm.lodBias);
            }
            if(!vsm.valid)
            {
                continue;
            }
            ++valid;
            failedFrames += vsm.failedAllocations > 0 ? 1 : 0;
            drawOverflow += vsm.requestedDraws > vsm.emittedDraws ? 1 : 0;
            failedTotal += vsm.failedAllocations;
            failedMax    = std::max(failedMax, vsm.failedAllocations);
            requestedMax = std::max(requestedMax, vsm.requestedAllocations);
            dirtyMax     = std::max(dirtyMax, vsm.dirtyPages);
            freeMin      = std::min(freeMin, vsm.freePages);
            pages        = vsm.physicalPages;
            biasMin      = std::min(biasMin, vsm.lodBias);
            biasMax      = std::max(biasMax, vsm.lodBias);
        }
        if(valid == 0)
        {
            freeMin = 0;
            biasMin = 0.0f;
        }

        auto json = std::format(
            R"({{"frames":{},"valid_frames":{},"physical_pages":{},"min_free_pages":{},)"
            R"("max_requested_allocations":{},"frames_with_failed_allocations":{},)"
            R"("max_failed_allocations":{},"total_failed_allocations":{},"max_dirty_pages":{},)"
            R"("frames_with_dropped_draws":{},"lod_bias_min":{:.3f},"lod_bias_max":{:.3f})",
            count, valid, pages, freeMin, requestedMax, failedFrames, failedMax, failedTotal,
            dirtyMax, drawOverflow, biasMin, biasMax);
        if(samples)
        {
            json += R"(,"sample_columns":["frame","delta_time","valid","free_pages",)"
                    R"("requested_allocations","failed_allocations","dirty_pages",)"
                    R"("requested_draws","lod_bias"],"samples":[)" +
                    rows + "]";
        }
        return json + "}";
    }
} // namespace diagnostics
