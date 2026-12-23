#pragma once

#include <cstddef>
#include <deque>
#include <optional>
#include <string_view>
#include <vector>

namespace diagnostics
{
    /// Timings of one finished frame, in milliseconds.
    struct FrameSample
    {
        float frameMs = 0.0f;
        /// Time blocked on the GPU or the display (BeginFrame and Present).
        float waitMs = 0.0f;
        /// ECS pipelines: gameplay, physics, animation.
        float systemsMs = 0.0f;
        /// Scene render passes; empty when the device has no timestamp queries.
        std::optional<float> gpuMs;

        /// Main-thread work: the part of the frame not spent waiting.
        [[nodiscard]] float CpuMs() const;
    };

    enum class FrameLimiter
    {
        Unknown,
        Cpu,
        Gpu,
        /// Neither side fills the frame: VSync or the compositor paces it.
        Presentation,
    };

    [[nodiscard]] std::string_view FrameLimiterName(FrameLimiter limiter);
    [[nodiscard]] FrameLimiter ClassifyFrameLimiter(const FrameSample &average);

    /// Recent frame timings for the Gameplay panel. Averages cover a short window so the numbers
    /// can be read; the worst-frame figures cover the whole history so hitches stay visible.
    class FrameStatsHistory
    {
      public:
        static constexpr std::size_t kCapacity        = 600;
        static constexpr float       kAverageWindowMs = 500.0f;

        struct Summary
        {
            std::size_t  frames = 0;
            FrameSample  average;
            float        fps       = 0.0f;
            float        onePctLow = 0.0f; ///< FPS over the slowest 1% of the history.
            float        maxMs     = 0.0f;
            FrameLimiter limiter   = FrameLimiter::Unknown;
        };

        void Record(const FrameSample &sample);
        void Clear();

        [[nodiscard]] Summary Summarize() const;
        /// Frame times, oldest first.
        [[nodiscard]] std::vector<float> FrameTimes() const;

      private:
        std::deque<FrameSample> mSamples;
    };
} // namespace diagnostics
