#pragma once

#include <Frigga/Macro.hpp>

#include <cstdint>

namespace FRIGGA_NAMESPACE
{
    /// Engine default for WindowOptions::gpuAnimClipCapacity (clip header slots).
    /// Characters commonly ship 16-24 clips, so this holds about ten of them. A header is a few
    /// bytes; the joint pool below is the real memory cost, and the LRU handles any overflow.
    inline constexpr std::uint32_t kDefaultGpuAnimClipCapacity = 256;

    /// Engine default for WindowOptions::gpuAnimBakeBytes (shared joint pool).
    /// 16 MiB holds 64 clips of 60 frames x 64 joints in float (11.8 MiB), or
    /// three times that with QuantizeJoints.
    inline constexpr std::uint64_t kDefaultGpuAnimBakeBytes = 16ull * 1024ull * 1024ull;

    /// True when a clip fits the cache without evicting: a free header and a contiguous run.
    [[nodiscard]] constexpr bool CanPreloadGpuClip(std::uint64_t samples,
                                                   std::uint32_t residentClips,
                                                   std::uint32_t clipCapacity,
                                                   std::uint32_t largestFreeRun)
    {
        return residentClips < clipCapacity && samples <= largestFreeRun;
    }
} // namespace FRIGGA_NAMESPACE
