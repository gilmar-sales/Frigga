#include "FrameStatsHistory.hpp"

#include <algorithm>
#include <functional>
#include <numeric>

namespace diagnostics
{
    namespace
    {
        /// Share of the frame the CPU or GPU must fill to be what limits it.
        constexpr float kBusyShare = 0.85f;
    } // namespace

    float FrameSample::CpuMs() const
    {
        return std::max(frameMs - waitMs, 0.0f);
    }

    std::string_view FrameLimiterName(FrameLimiter limiter)
    {
        switch(limiter)
        {
        case FrameLimiter::Cpu:
            return "CPU";
        case FrameLimiter::Gpu:
            return "GPU";
        case FrameLimiter::Presentation:
            return "VSync / display";
        case FrameLimiter::Unknown:
            break;
        }
        return "Unknown";
    }

    FrameLimiter ClassifyFrameLimiter(const FrameSample &average)
    {
        if(average.frameMs <= 0.0f)
        {
            return FrameLimiter::Unknown;
        }
        const float cpu  = average.CpuMs();
        const float gpu  = average.gpuMs.value_or(0.0f);
        const float busy = average.frameMs * kBusyShare;
        if(std::max(cpu, gpu) >= busy)
        {
            return gpu > cpu ? FrameLimiter::Gpu : FrameLimiter::Cpu;
        }
        // Without GPU times, waiting on the GPU and waiting on the display look the same.
        return average.gpuMs ? FrameLimiter::Presentation : FrameLimiter::Unknown;
    }

    void FrameStatsHistory::Record(const FrameSample &sample)
    {
        if(sample.frameMs <= 0.0f)
        {
            return;
        }
        mSamples.push_back(sample);
        if(mSamples.size() > kCapacity)
        {
            mSamples.pop_front();
        }
    }

    void FrameStatsHistory::Clear()
    {
        mSamples.clear();
    }

    FrameStatsHistory::Summary FrameStatsHistory::Summarize() const
    {
        Summary summary;
        summary.frames = mSamples.size();
        if(mSamples.empty())
        {
            return summary;
        }

        FrameSample total;
        float       gpuTotal  = 0.0f;
        std::size_t count     = 0;
        std::size_t gpuFrames = 0;
        for(auto it = mSamples.rbegin();
            it != mSamples.rend() && total.frameMs < kAverageWindowMs; ++it)
        {
            total.frameMs += it->frameMs;
            total.waitMs += it->waitMs;
            total.systemsMs += it->systemsMs;
            ++count;
            if(it->gpuMs)
            {
                gpuTotal += *it->gpuMs;
                ++gpuFrames;
            }
        }
        const auto frames         = static_cast<float>(count);
        summary.average.frameMs   = total.frameMs / frames;
        summary.average.waitMs    = total.waitMs / frames;
        summary.average.systemsMs = total.systemsMs / frames;
        if(gpuFrames > 0)
        {
            summary.average.gpuMs = gpuTotal / static_cast<float>(gpuFrames);
        }
        summary.fps     = 1000.0f / summary.average.frameMs;
        summary.limiter = ClassifyFrameLimiter(summary.average);

        auto       times   = FrameTimes();
        const auto slowest = std::max<std::size_t>(times.size() / 100, 1);
        const auto end     = times.begin() + static_cast<std::ptrdiff_t>(slowest);
        std::ranges::partial_sort(times, end, std::greater {});
        summary.maxMs = times.front();
        summary.onePctLow =
            1000.0f * static_cast<float>(slowest) / std::accumulate(times.begin(), end, 0.0f);
        return summary;
    }

    std::vector<float> FrameStatsHistory::FrameTimes() const
    {
        std::vector<float> times;
        times.reserve(mSamples.size());
        for(const auto &sample : mSamples)
        {
            times.push_back(sample.frameMs);
        }
        return times;
    }
} // namespace diagnostics
