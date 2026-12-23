#pragma once

#include <Frigga/Terrain/TerrainData.hpp>

namespace FRIGGA_NAMESPACE
{
    struct FRI_API TerrainComponent
    {
        static constexpr unsigned Side = 65;
        TerrainData data{
            {.resolution = Side, .width = 64, .depth = 64, .minHeight = -16, .maxHeight = 16}
        };
    };
} // namespace FRIGGA_NAMESPACE
