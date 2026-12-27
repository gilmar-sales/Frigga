#pragma once

#include "SceneSerializationData.hpp"

#include <Frigga/ECS/Components/TerrainComponent.hpp>

#include <optional>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    /// @p withPayload false leaves data and foliage empty: the caller stores them in a sidecar.
    [[nodiscard]] SceneTerrainDto TerrainToDto(const TerrainComponent &terrain,
                                               bool withPayload = true);

    /// Leaves @p out empty when the entity has no terrain. False when the data is invalid. A
    /// terrain with `file` needs its decoded sidecar in the DTO (ParseScene sets it).
    [[nodiscard]] bool TerrainFromDto(const SceneEntityDto &entity,
                                      std::optional<TerrainComponent> &out);
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
