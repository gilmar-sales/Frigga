#pragma once

#include <Freya/WindowOptions.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace diagnostics
{
    [[nodiscard]] std::string_view DebugViewName(fra::DeferredDebugView view);
    /// Accepts the names returned by DebugViewName; empty when unknown.
    [[nodiscard]] std::optional<fra::DeferredDebugView> ParseDebugView(std::string_view name);
    /// JSON array with every debug view name.
    [[nodiscard]] std::string DebugViewNamesJson();

    /// Shadow-map (VSM) counters of the last frames. Problems such as shadows vanishing while
    /// the camera turns last a few frames, so one sample is not enough to see them.
    class RenderStatsHistory
    {
      public:
        static constexpr std::size_t kCapacity = 1200;

        struct Sample
        {
            std::uint64_t frame     = 0;
            float         deltaTime = 0.0f;
            fra::VsmStats vsm {};
        };

        /// Records one frame. Invalid stats (shadow pass idle) are kept and reported.
        void Record(float deltaTime, const fra::VsmStats &vsm);

        /// JSON object: totals over the last `frames` frames, plus one row per frame when
        /// `samples` is set.
        [[nodiscard]] std::string ToJson(std::size_t frames, bool samples) const;

      private:
        std::uint64_t      mFrame = 0;
        std::deque<Sample> mSamples;
    };
} // namespace diagnostics
