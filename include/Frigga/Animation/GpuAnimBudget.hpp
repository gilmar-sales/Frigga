#pragma once

#include <Frigga/Macro.hpp>

#include <cstdint>

namespace FRIGGA_NAMESPACE
{
    /// Engine default for WindowOptions::gpuAnimClipCapacity (clip header slots).
    /// Sized for a typical working set of ~40 resident clips, the pinned set of
    /// loaded characters, and 2-3 slots of headroom for leases in flight.
    /// Tune per game from GpuAnimDebugSnapshot; no measured numbers yet.
    inline constexpr std::uint32_t kDefaultGpuAnimClipCapacity = 64;

    /// Engine default for WindowOptions::gpuAnimBakeBytes (shared joint pool).
    /// 16 MiB holds 64 clips of 60 frames x 64 joints in float (11.8 MiB), or
    /// three times that with QuantizeJoints.
    inline constexpr std::uint64_t kDefaultGpuAnimBakeBytes = 16ull * 1024ull * 1024ull;
} // namespace FRIGGA_NAMESPACE
