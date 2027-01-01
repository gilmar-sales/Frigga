#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/Export.hpp>
#include <Frigga/Graphics/FoliageSettings.hpp>

#include <Freya/Asset/Vertex.hpp>

#include <cstdint>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    struct GrassMeshData
    {
        std::vector<fra::Vertex> vertices;
        std::vector<std::uint32_t> indices;
    };

    /// One tuft of quads: base at y = 0, one unit wide and high before the type's size. Each
    /// quad is four vertices, bottom edge first, wound for both sides. Deterministic for a
    /// `variant`. `tile` is the atlas tile of the first quad; with a random tile the others
    /// take the following ones.
    [[nodiscard]] FRI_API GrassMeshData BuildGrassMesh(const TerrainGrass &grass,
                                                       std::uint32_t planes, std::uint32_t variant,
                                                       std::uint32_t tile);

    /// One tuft to draw.
    struct GrassTuft
    {
        TerrainFoliageInstance instance;
        std::uint32_t variant = 0;
        float widthScale      = 1.0f; ///< On top of the instance scale
        float heightScale     = 1.0f;
    };

    /// The tufts a painted grass instance becomes at a quality level. They follow the position,
    /// so nothing is saved. Extra tufts avoid holes, the terrain edge and slopes out of range.
    [[nodiscard]] FRI_API std::vector<GrassTuft> TerrainGrassTufts(
        const TerrainComponent &terrain, const TerrainFoliageInstance &instance,
        FoliageQuality quality);
} // namespace FRIGGA_NAMESPACE
