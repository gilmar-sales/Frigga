#pragma once

#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>
#include <Frigga/Physics/PhysicsBodyHandle.hpp>

#include <Freya/Terrain/TerrainData.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /// One paintable surface. Texture paths are relative to Resources/; empty uses the tint.
    struct TerrainSurfaceLayer
    {
        std::string name;
        std::string albedo;
        std::string normal;
        std::string orm; ///< R occlusion, G roughness, B metalness
        fra::Vec3 tint{1.0f, 1.0f, 1.0f};
        float tileSize       = 4.0f;
        float roughness      = 0.9f;
        float metalness      = 0.0f;
        float normalStrength = 1.0f;
        float heightBlend    = 0.5f;
        bool triplanar       = false;

        bool operator==(const TerrainSurfaceLayer &) const = default;
    };

    /// A mesh that can be scattered over the terrain.
    struct TerrainFoliageType
    {
        std::string name;
        /// Primitive name ("Cone", "Sphere", ...) or a model path relative to Resources/.
        std::string mesh   = "Cone";
        float minScale     = 0.8f;
        float maxScale     = 1.2f;
        float spacing      = 3.0f; ///< Minimum distance between instances, metres
        float sink         = 0.0f; ///< Metres pushed into the ground at scale 1
        float minSlope     = 0.0f; ///< Degrees
        float maxSlope     = 35.0f;
        bool alignToNormal = false;
        bool castShadows   = true;

        bool operator==(const TerrainFoliageType &) const = default;
    };

    /// Placement in terrain local XZ; the height follows the ground.
    struct TerrainFoliageInstance
    {
        std::uint32_t type = 0;
        float x            = 0.0f;
        float z            = 0.0f;
        float yaw          = 0.0f; ///< Radians
        float scale        = 1.0f;

        bool operator==(const TerrainFoliageInstance &) const = default;
    };

    /// Brush outline requested by the editor for the next frame. Not persisted.
    struct TerrainCursorState
    {
        bool visible = false;
        fra::Vec3 center{}; ///< World space
        float radius   = 1.0f;
        float hardness = 0.0f;
    };

    [[nodiscard]] FRI_API std::vector<TerrainSurfaceLayer> DefaultTerrainLayers();

    /// Heightfield centred on the entity pivot. Rendering, collision and navigation follow
    /// `data`; edit it through fra::TerrainData so they notice the change.
    struct FRI_API TerrainComponent
    {
        fra::TerrainData data{
            {.resolution = 257,
             .chunkSize  = 64,
             .width      = 256.0f,
             .depth      = 256.0f,
             .minHeight  = -64.0f,
             .maxHeight  = 192.0f}
        };
        std::vector<TerrainSurfaceLayer> layers = DefaultTerrainLayers();
        std::vector<TerrainFoliageType> foliageTypes;
        std::vector<TerrainFoliageInstance> foliage;
        float antiTiling     = 0.5f;
        float macroVariation = 0.15f;
        bool castShadows     = true;
        bool collision       = true;

        /// Bump after changing `foliage` or `foliageTypes`.
        std::uint64_t foliageRevision = 0;
        PhysicsBodyHandle body{};    ///< Runtime only
        TerrainCursorState cursor{}; ///< Editor only
    };

} // namespace FRIGGA_NAMESPACE
