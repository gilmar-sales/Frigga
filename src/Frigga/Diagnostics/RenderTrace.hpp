#pragma once

#include <cstdint>
#include <deque>

namespace fra
{
    class Renderer;
}

namespace FRIGGA_NAMESPACE
{
    /// Writes the render side of a frame into the Freyr trace: the CPU phases around the ECS
    /// update on the main thread's lane, and Freya's GPU stage times on a "GPU (Freya)" track.
    /// Does nothing unless Freyr is recording (and can record external tracks). Main thread only.
    class RenderTrace
    {
      public:
        /// Start of the frame: the next Mark measures from here.
        void Begin();
        /// Records a slice from the previous Begin/Mark to now.
        void Mark(const char *name);
        /// Call right before Renderer::Present, which submits the frame.
        void Submitting(std::uint32_t framesInFlight);
        /// Call after Renderer::EndScene, which reads back the timestamps of the frame that used
        /// this slot before. Freya reports durations only: the stages are laid out back to back
        /// from the time that frame was submitted.
        void Gpu(fra::Renderer &renderer, std::uint32_t framesInFlight);

      private:
        std::uint64_t mLastNs   = 0;
        std::uint64_t mGpuEndNs = 0;
        std::deque<std::uint64_t> mSubmitNs; ///< One per frame in flight, oldest first.
        bool mTracksNamed = false;
    };
} // namespace FRIGGA_NAMESPACE
