#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>

#include <Freya/Terrain/TerrainData.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    /// Terrain payload stored beside a scene: the heightfield, its paint and holes, and the
    /// foliage instances.
    struct TerrainSidecar
    {
        fra::TerrainData data;
        std::vector<TerrainFoliageInstance> foliage;
    };

    /// Encodes a terrain and its foliage into the "FGT1" sidecar format (little endian, one zstd
    /// frame). Returns an empty vector only if zstd fails or the payload would exceed the
    /// decoder's size cap, which no valid terrain reaches.
    [[nodiscard]] FRI_API std::vector<std::byte> EncodeTerrainSidecar(
        const fra::TerrainData &data, std::span<const TerrainFoliageInstance> foliage);

    /// Decodes a sidecar. Truncated, corrupted or oversized input yields nullopt; the decoder
    /// never allocates from a size it has not validated.
    [[nodiscard]] FRI_API std::optional<TerrainSidecar> DecodeTerrainSidecar(
        std::span<const std::byte> bytes);
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
