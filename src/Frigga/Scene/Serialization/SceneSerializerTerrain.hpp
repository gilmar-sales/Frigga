#pragma once

#include "SceneSerializationData.hpp"

#include <Frigga/ECS/Components/TerrainComponent.hpp>

#include <optional>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    [[nodiscard]] SceneTerrainDto TerrainToDto(const TerrainComponent &terrain);

    /// Leaves @p out empty when the entity has no terrain. False when the data is invalid.
    [[nodiscard]] bool TerrainFromDto(const SceneEntityDto &entity,
                                      std::optional<TerrainComponent> &out);
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
