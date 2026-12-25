#include "SceneSerializerTerrain.hpp"

#include <Frigga/Terrain/Terrain.hpp>

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    namespace
    {
        bool Finite(std::initializer_list<float> values)
        {
            return std::ranges::all_of(values, [](float v) { return std::isfinite(v); });
        }

        /// The fixed grid of scenes v11 to v13.
        bool FromLegacyHeights(const std::vector<float> &samples, TerrainComponent &terrain)
        {
            constexpr std::uint32_t side = 65;
            if(samples.size() != side * side || !std::ranges::all_of(samples, [](float h) {
                   return std::isfinite(h) && h >= -16.0f && h <= 16.0f;
               }))
            {
                return false;
            }
            terrain.data = fra::TerrainData({.resolution = side,
                                             .chunkSize  = 64,
                                             .width      = 64.0f,
                                             .depth      = 64.0f,
                                             .minHeight  = -16.0f,
                                             .maxHeight  = 16.0f});
            for(std::uint32_t i = 0; i < side * side; ++i)
            {
                terrain.data.SetHeight(i % side, i / side, samples[i]);
            }
            return true;
        }
    } // namespace

    SceneTerrainDto TerrainToDto(const TerrainComponent &terrain)
    {
        SceneTerrainDto dto{.data           = EncodeBase64(terrain.data.Serialize()),
                            .antiTiling     = terrain.antiTiling,
                            .macroVariation = terrain.macroVariation,
                            .castShadows    = terrain.castShadows,
                            .collision      = terrain.collision};
        for(const auto &layer: terrain.layers)
        {
            dto.layers.push_back({
                .name           = layer.name,
                .albedo         = layer.albedo,
                .normal         = layer.normal,
                .orm            = layer.orm,
                .tint           = {layer.tint.x, layer.tint.y, layer.tint.z},
                .tileSize       = layer.tileSize,
                .roughness      = layer.roughness,
                .metalness      = layer.metalness,
                .normalStrength = layer.normalStrength,
                .heightBlend    = layer.heightBlend,
                .triplanar      = layer.triplanar
            });
        }
        for(const auto &type: terrain.foliageTypes)
        {
            dto.foliageTypes.push_back({.name          = type.name,
                                        .mesh          = type.mesh,
                                        .minScale      = type.minScale,
                                        .maxScale      = type.maxScale,
                                        .spacing       = type.spacing,
                                        .sink          = type.sink,
                                        .minSlope      = type.minSlope,
                                        .maxSlope      = type.maxSlope,
                                        .alignToNormal = type.alignToNormal,
                                        .castShadows   = type.castShadows});
        }
        dto.foliage.reserve(terrain.foliage.size() * 5);
        for(const auto &i: terrain.foliage)
        {
            dto.foliage.insert(dto.foliage.end(),
                               {static_cast<float>(i.type), i.x, i.z, i.yaw, i.scale});
        }
        return dto;
    }

    bool TerrainFromDto(const SceneEntityDto &entity, std::optional<TerrainComponent> &out)
    {
        if(!entity.terrain)
        {
            if(!entity.terrainHeights)
            {
                return true;
            }
            return FromLegacyHeights(*entity.terrainHeights, out.emplace());
        }

        const auto &dto  = *entity.terrain;
        const auto bytes = DecodeBase64(dto.data);
        auto data        = bytes ? fra::TerrainData::Deserialize(*bytes) : std::nullopt;
        if(!data || dto.layers.size() > fra::kTerrainMaxLayers || dto.foliage.size() % 5 != 0 ||
           !Finite({dto.antiTiling, dto.macroVariation}))
        {
            return false;
        }
        auto &terrain          = out.emplace();
        terrain.data           = std::move(*data);
        terrain.antiTiling     = dto.antiTiling;
        terrain.macroVariation = dto.macroVariation;
        terrain.castShadows    = dto.castShadows;
        terrain.collision      = dto.collision;

        terrain.layers.clear();
        for(const auto &layer: dto.layers)
        {
            if(layer.tint.size() != 3 ||
               !Finite({layer.tint[0], layer.tint[1], layer.tint[2], layer.tileSize,
                        layer.roughness, layer.metalness, layer.normalStrength, layer.heightBlend}))
            {
                return false;
            }
            terrain.layers.push_back({
                .name           = layer.name,
                .albedo         = layer.albedo,
                .normal         = layer.normal,
                .orm            = layer.orm,
                .tint           = {layer.tint[0], layer.tint[1], layer.tint[2]},
                .tileSize       = layer.tileSize,
                .roughness      = layer.roughness,
                .metalness      = layer.metalness,
                .normalStrength = layer.normalStrength,
                .heightBlend    = layer.heightBlend,
                .triplanar      = layer.triplanar
            });
        }
        for(const auto &type: dto.foliageTypes)
        {
            if(!Finite({type.minScale, type.maxScale, type.spacing, type.sink, type.minSlope,
                        type.maxSlope}))
            {
                return false;
            }
            terrain.foliageTypes.push_back({.name          = type.name,
                                            .mesh          = type.mesh,
                                            .minScale      = type.minScale,
                                            .maxScale      = type.maxScale,
                                            .spacing       = type.spacing,
                                            .sink          = type.sink,
                                            .minSlope      = type.minSlope,
                                            .maxSlope      = type.maxSlope,
                                            .alignToNormal = type.alignToNormal,
                                            .castShadows   = type.castShadows});
        }
        for(std::size_t i = 0; i < dto.foliage.size(); i += 5)
        {
            const float type = dto.foliage[i];
            if(!Finite({type, dto.foliage[i + 1], dto.foliage[i + 2], dto.foliage[i + 3],
                        dto.foliage[i + 4]}) ||
               type < 0.0f || type >= static_cast<float>(terrain.foliageTypes.size()))
            {
                return false;
            }
            terrain.foliage.push_back({.type  = static_cast<std::uint32_t>(type),
                                       .x     = dto.foliage[i + 1],
                                       .z     = dto.foliage[i + 2],
                                       .yaw   = dto.foliage[i + 3],
                                       .scale = dto.foliage[i + 4]});
        }
        return true;
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
