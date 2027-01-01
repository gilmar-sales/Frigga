#include "SceneSerializerTerrain.hpp"

#include <Frigga/Terrain/Terrain.hpp>
#include "TerrainSidecar.hpp"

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

    SceneTerrainDto TerrainToDto(const TerrainComponent &terrain, bool withPayload)
    {
        SceneTerrainDto dto{.data           = withPayload ? EncodeBase64(terrain.data.Serialize())
                                                          : std::string{},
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
            SceneTerrainFoliageDto item{.name          = type.name,
                                        .asset         = type.asset,
                                        .minScale      = type.minScale,
                                        .maxScale      = type.maxScale,
                                        .spacing       = type.spacing,
                                        .sink          = type.sink,
                                        .minSlope      = type.minSlope,
                                        .maxSlope      = type.maxSlope,
                                        .alignToNormal = type.alignToNormal,
                                        .castShadows   = type.castShadows};
            if(type.kind == TerrainFoliageKind::Grass)
            {
                const auto &grass = type.grass;
                item.grass        = SceneTerrainGrassDto{
                    .texture       = grass.texture,
                    .width         = grass.width,
                    .height        = grass.height,
                    .planes        = grass.planes,
                    .tint          = {grass.tint.x, grass.tint.y, grass.tint.z},
                    .alphaCutoff   = grass.alphaCutoff,
                    .columns       = grass.columns,
                    .rows          = grass.rows,
                    .tile          = grass.tile,
                    .flipX         = grass.flipX,
                    .flipY         = grass.flipY,
                    .offset        = grass.offset,
                    .lean          = grass.lean,
                    .sizeVariation = grass.sizeVariation,
                    .baseFade      = grass.baseFade,
                    .matchGround   = grass.matchGround,
                    .groundColor   = std::vector<float>{grass.groundColor.x, grass.groundColor.y,
                                                        grass.groundColor.z}
                };
            }
            dto.foliageTypes.push_back(std::move(item));
        }
        for(const auto &spline: terrain.splines)
        {
            if(!dto.splines) dto.splines.emplace();
            auto &item = dto.splines->emplace_back(SceneTerrainSplineDto{
                .name        = spline.name,
                .post        = spline.post,
                .startCap    = spline.startCap,
                .endCap      = spline.endCap,
                .mode        = spline.mode == TerrainSplineMode::Spacing ? "spacing" : "chain",
                .closed      = spline.closed,
                .smooth      = spline.smooth,
                .stretch     = spline.stretch,
                .followSlope = spline.followSlope,
                .shuffle     = spline.shuffle,
                .gap         = spline.gap,
                .spacing     = spline.spacing,
                .startMargin = spline.startMargin,
                .endMargin   = spline.endMargin,
                .offset      = spline.offset,
                .rowSpacing  = spline.rowSpacing,
                .rows        = spline.rows,
                .sink        = spline.sink,
                .yaw         = spline.yaw,
                .jitter      = spline.jitter,
                .yawJitter   = spline.yawJitter,
                .minScale    = spline.minScale,
                .maxScale    = spline.maxScale,
                .seed        = spline.seed,
                .suspended   = spline.suspended,
                .sag         = spline.sag});
            for(const auto &point: spline.points)
            {
                item.points.insert(item.points.end(), {point.x, point.y});
            }
            for(const auto &piece: spline.pieces)
            {
                item.pieces.push_back({.prefab = piece.prefab, .repeat = piece.repeat});
            }
        }
        if(!withPayload)
        {
            return dto;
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

        const auto &dto = *entity.terrain;
        // The payload is either the decoded sidecar or the inline base64 of older scenes.
        const bool sidecar = dto.file.has_value();
        if(sidecar && (!dto.sidecar || !dto.data.empty() || !dto.foliage.empty()))
        {
            return false;
        }
        std::optional<fra::TerrainData> inlineData;
        if(!sidecar)
        {
            const auto bytes = DecodeBase64(dto.data);
            inlineData       = bytes ? fra::TerrainData::Deserialize(*bytes) : std::nullopt;
            if(!inlineData)
            {
                return false;
            }
        }
        if(dto.layers.size() > fra::kTerrainMaxLayers || dto.foliage.size() % 5 != 0 ||
           !Finite({dto.antiTiling, dto.macroVariation}))
        {
            return false;
        }
        auto &terrain = out.emplace();
        if(sidecar)
        {
            terrain.data = dto.sidecar->data;
        }
        else
        {
            terrain.data = std::move(*inlineData);
        }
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
            auto &item = terrain.foliageTypes.emplace_back(TerrainFoliageType{
                .name          = type.name,
                .asset         = type.asset ? *type.asset : type.mesh.value_or(std::string{}),
                .minScale      = type.minScale,
                .maxScale      = type.maxScale,
                .spacing       = type.spacing,
                .sink          = type.sink,
                .minSlope      = type.minSlope,
                .maxSlope      = type.maxSlope,
                .alignToNormal = type.alignToNormal,
                .castShadows   = type.castShadows});
            if(const auto &grass = type.grass)
            {
                if(grass->tint.size() != 3 ||
                   !Finite({grass->tint[0], grass->tint[1], grass->tint[2], grass->width,
                            grass->height, grass->alphaCutoff}))
                {
                    return false;
                }
                const TerrainGrass defaults;
                const auto offset = grass->offset.value_or(defaults.offset);
                const auto lean   = grass->lean.value_or(defaults.lean);
                const auto vary   = grass->sizeVariation.value_or(defaults.sizeVariation);
                const auto fade   = grass->baseFade.value_or(defaults.baseFade);
                const auto ground = grass->groundColor.value_or(std::vector<float>{
                    defaults.groundColor.x, defaults.groundColor.y, defaults.groundColor.z});
                if(!Finite({offset, lean, vary, fade}) || ground.size() != 3 ||
                   !Finite({ground[0], ground[1], ground[2]}))
                {
                    return false;
                }
                item.kind  = TerrainFoliageKind::Grass;
                item.grass = {
                    .texture       = grass->texture,
                    .width         = grass->width,
                    .height        = grass->height,
                    .planes        = std::clamp(grass->planes, 1u, 4u),
                    .tint          = {grass->tint[0], grass->tint[1], grass->tint[2]},
                    .alphaCutoff   = grass->alphaCutoff,
                    .columns       = std::clamp(grass->columns.value_or(1u), 1u, 8u),
                    .rows          = std::clamp(grass->rows.value_or(1u), 1u, 8u),
                    .tile          = grass->tile.value_or(0u),
                    .flipX         = grass->flipX.value_or(false),
                    .flipY         = grass->flipY.value_or(false),
                    .offset        = std::clamp(offset, 0.0f, 1.0f),
                    .lean          = std::clamp(lean, 0.0f, 45.0f),
                    .sizeVariation = std::clamp(vary, 0.0f, 0.6f),
                    .baseFade      = std::clamp(fade, 0.0f, 1.0f),
                    .matchGround   = grass->matchGround.value_or(false),
                    .groundColor   = {ground[0], ground[1], ground[2]}
                };
            }
        }
        for(const auto &spline: dto.splines.value_or(std::vector<SceneTerrainSplineDto>{}))
        {
            if(spline.points.size() % 2 != 0 ||
               !std::ranges::all_of(spline.points, [](float v) { return std::isfinite(v); }) ||
               (spline.mode != "chain" && spline.mode != "spacing") ||
               !Finite({spline.gap, spline.spacing, spline.startMargin, spline.endMargin,
                        spline.offset, spline.rowSpacing, spline.sink, spline.yaw, spline.jitter,
                        spline.yawJitter, spline.minScale, spline.maxScale,
                        spline.sag.value_or(0.0f)}))
            {
                return false;
            }
            auto &item = terrain.splines.emplace_back(TerrainSpline{
                .name        = spline.name,
                .post        = spline.post,
                .startCap    = spline.startCap,
                .endCap      = spline.endCap,
                .mode        = spline.mode == "spacing" ? TerrainSplineMode::Spacing
                                                        : TerrainSplineMode::Chain,
                .closed      = spline.closed,
                .smooth      = spline.smooth,
                .stretch     = spline.stretch,
                .followSlope = spline.followSlope,
                .shuffle     = spline.shuffle,
                .gap         = spline.gap,
                .spacing     = spline.spacing,
                .startMargin = spline.startMargin,
                .endMargin   = spline.endMargin,
                .offset      = spline.offset,
                .rowSpacing  = spline.rowSpacing,
                .rows        = std::clamp(spline.rows, 1u, 16u),
                .sink        = spline.sink,
                .yaw         = spline.yaw,
                .jitter      = spline.jitter,
                .yawJitter   = spline.yawJitter,
                .minScale    = spline.minScale,
                .maxScale    = spline.maxScale,
                .seed        = spline.seed,
                .suspended   = spline.suspended.value_or(false),
                .sag         = spline.sag.value_or(1.0f)});
            for(std::size_t i = 0; i < spline.points.size(); i += 2)
            {
                item.points.emplace_back(spline.points[i], spline.points[i + 1]);
            }
            for(const auto &piece: spline.pieces)
            {
                item.pieces.push_back({.prefab = piece.prefab, .repeat = piece.repeat});
            }
        }
        if(sidecar)
        {
            for(const auto &instance: dto.sidecar->foliage)
            {
                if(!Finite({instance.x, instance.z, instance.yaw, instance.scale}) ||
                   instance.type >= terrain.foliageTypes.size())
                {
                    return false;
                }
                terrain.foliage.push_back(instance);
            }
            return true;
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
