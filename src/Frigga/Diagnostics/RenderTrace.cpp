#include "RenderTrace.hpp"

#include <Freya/Core/Renderer.hpp>
#include <Freyr/Diagnostics/Profiling.hpp>

#include <algorithm>
#include <format>

namespace FRIGGA_NAMESPACE
{
#ifdef FREYR_HAS_EXTERNAL_TRACKS
    namespace
    {
        // Above Freyr's thread lanes (0..worker count).
        constexpr std::uint64_t kMainLane = 0;
        constexpr std::uint64_t kGpuTrack = 1000;

        std::uint64_t NowIfTracing()
        {
            return fr::FreyrIsTracing() ? fr::FreyrTraceNowNs() : 0;
        }
    } // namespace

    void RenderTrace::Begin()
    {
        mLastNs = NowIfTracing();
        if(mLastNs == 0)
        {
            mTracksNamed = false;
            mGpuEndNs    = 0;
            mSubmitNs.clear();
        }
    }

    void RenderTrace::Mark(const char *name)
    {
        const auto now = NowIfTracing();
        // No start: the recording began inside this phase, so it is left out.
        if(mLastNs != 0 && now != 0)
        {
            fr::FreyrTraceSlice("USER", name, kMainLane, mLastNs, now);
        }
        mLastNs = now;
    }

    void RenderTrace::Submitting(const std::uint32_t framesInFlight)
    {
        mSubmitNs.push_back(NowIfTracing());
        while(mSubmitNs.size() > framesInFlight)
        {
            mSubmitNs.pop_front();
        }
    }

    void RenderTrace::Gpu(fra::Renderer &renderer, const std::uint32_t framesInFlight)
    {
        if(!fr::FreyrIsTracing() || framesInFlight == 0 || mSubmitNs.size() < framesInFlight ||
           mSubmitNs.front() == 0)
        {
            return;
        }
        fra::FrameGpuTimingSample sample;
        if(!renderer.PollFrameGpuTiming(sample) || !sample.enabled)
        {
            return;
        }
        if(!mTracksNamed)
        {
            fr::FreyrNameTraceTrack(kGpuTrack, "GPU (Freya)");
            mTracksNamed = true;
        }

        const auto toNs = [](float ms) { return static_cast<std::uint64_t>(ms * 1.0e6f); };
        const auto count =
            std::min<std::size_t>(sample.stageCount, sample.stages.size());
        std::uint64_t total = 0;
        for(std::size_t i = 0; i < count; ++i)
        {
            total += toNs(sample.stages[i].gpuMs);
        }

        const auto begin = std::max(mSubmitNs.front(), mGpuEndNs);
        fr::FreyrTraceSlice("USER", "GPU frame", kGpuTrack, begin, begin + total);
        auto at = begin;
        for(std::size_t i = 0; i < count; ++i)
        {
            const auto duration = toNs(sample.stages[i].gpuMs);
            if(duration == 0)
            {
                continue;
            }
            const auto name = std::format("GPU {}", sample.stages[i].name);
            fr::FreyrTraceSlice("USER", name.c_str(), kGpuTrack, at, at + duration);
            at += duration;
        }
        mGpuEndNs = begin + total;
    }
#else
    void RenderTrace::Begin() {}
    void RenderTrace::Mark(const char *) {}
    void RenderTrace::Submitting(std::uint32_t) {}
    void RenderTrace::Gpu(fra::Renderer &, std::uint32_t) {}
#endif
} // namespace FRIGGA_NAMESPACE
