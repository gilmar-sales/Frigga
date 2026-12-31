#pragma once

#include <Frigga/Macro.hpp>

#include <cstddef>

namespace FRIGGA_NAMESPACE
{
    /// Chunk meshes of the drawn terrains. A new terrain is built over several frames and shows
    /// once complete.
    struct TerrainBuildStatus
    {
        std::size_t built = 0;
        std::size_t total = 0;

        [[nodiscard]] bool IsPending() const
        {
            return built < total;
        }
    };
} // namespace FRIGGA_NAMESPACE
