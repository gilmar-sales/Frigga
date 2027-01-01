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

    enum class TerrainFoliageKind : std::uint8_t
    {
        Prefab,
        Grass, ///< Tufts of quads generated from one texture
    };

    struct TerrainGrass
    {
        std::string texture;         ///< Relative to Resources/; alpha cuts the shape
        float width          = 0.8f; ///< Metres at scale 1
        float height         = 0.6f; ///< Metres at scale 1
        std::uint32_t planes = 3;    ///< Quads per tuft at Medium quality, 1 to 4
        fra::Vec3 tint{1.0f, 1.0f, 1.0f};
        float alphaCutoff = 0.4f;
        std::uint32_t columns = 1; ///< Tiles across the texture atlas, 1 to 8
        std::uint32_t rows    = 1; ///< Tiles down the texture atlas, 1 to 8
        /// 0 gives each tuft a random tile; 1 and up pick one, counted row by row.
        std::uint32_t tile  = 0;
        bool flipX          = false; ///< Mirrors the image
        bool flipY          = false; ///< Turns the image upside down
        float offset        = 0.2f;  ///< How far planes sit from the centre, in widths, 0 to 1
        float lean          = 20.0f; ///< Largest tilt of a plane's top to the centre, degrees
        float sizeVariation = 0.25f; ///< Random size of planes and tufts, 0 to 0.6
        float baseFade      = 0.25f; ///< Darkens the base, 0 to 1
        /// Colours the base like the ground instead of darkening it; `baseFade` is then the
        /// fraction of the height over which it turns back into the texture.
        bool matchGround = false;
        fra::Vec3 groundColor{0.09f, 0.18f, 0.04f}; ///< Linear, as a terrain layer tint

        bool operator==(const TerrainGrass &) const = default;
    };

    /// Something that can be scattered over the terrain.
    struct TerrainFoliageType
    {
        std::string name;
        TerrainFoliageKind kind = TerrainFoliageKind::Prefab;
        /// Prefab path relative to Resources/. Older scenes may hold a primitive name or a
        /// static model path here, which still draws.
        std::string asset;
        TerrainGrass grass;
        float minScale     = 0.8f;
        float maxScale     = 1.2f;
        float spacing      = 3.0f; ///< Minimum distance between instances, metres
        float sink         = 0.0f; ///< Metres pushed into the ground at scale 1
        float minSlope     = 0.0f; ///< Degrees
        float maxSlope     = 35.0f;
        bool alignToNormal = false;
        bool castShadows   = true; ///< Legacy primitives and models; prefabs use their meshes

        bool operator==(const TerrainFoliageType &) const = default;
    };

    enum class TerrainSplineMode : std::uint8_t
    {
        Chain,   ///< Pieces end to end (fences, walls)
        Spacing, ///< Pivots at a fixed distance (bushes, lamp posts)
    };

    struct TerrainSplinePiece
    {
        std::string prefab;       ///< Relative to Resources/
        std::uint32_t repeat = 1; ///< Times in a row before the next piece

        bool operator==(const TerrainSplinePiece &) const = default;
    };

    /// Prefabs laid along a curve. The pieces are derived from this every time it changes.
    /// A piece runs along its local X axis; `yaw` turns models authored along another one.
    struct TerrainSpline
    {
        std::string name;
        std::vector<fra::Vec2> points; ///< Terrain local XZ
        std::vector<TerrainSplinePiece> pieces;
        std::string post;     ///< Chain: placed at every joint
        std::string startCap; ///< Replaces the first post
        std::string endCap;   ///< Replaces the last post
        TerrainSplineMode mode = TerrainSplineMode::Chain;
        bool closed            = false;
        bool smooth            = false; ///< Curve through the points instead of straight runs
        bool stretch           = true;  ///< Scale or respace so each run is filled exactly
        bool followSlope       = true;  ///< Chain: pitch pieces with the ground or deck
        bool shuffle           = false; ///< Random piece order, weighted by `repeat`
        float gap              = 0.0f;  ///< Chain: metres between pieces
        float spacing          = 2.0f;  ///< Spacing: metres between pivots
        float startMargin      = 0.0f;
        float endMargin        = 0.0f;
        float offset           = 0.0f; ///< Metres to the right of the curve
        float rowSpacing       = 1.0f;
        std::uint32_t rows     = 1;
        float sink             = 0.0f;
        float yaw              = 0.0f; ///< Degrees, added to every piece
        float jitter           = 0.0f; ///< Spacing: random metres
        float yawJitter        = 0.0f; ///< Spacing: random degrees
        float minScale         = 1.0f;
        float maxScale         = 1.0f;
        std::uint32_t seed     = 1;
        /// Hangs from the ground at the first and last points instead of following it, over
        /// water, gaps and holes (bridges). A closed curve hangs from its first point.
        bool suspended = false;
        float sag      = 1.0f; ///< Suspended: metres the middle hangs; negative arches up

        bool operator==(const TerrainSpline &) const = default;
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
        std::vector<TerrainSpline> splines;
        float antiTiling     = 0.5f;
        float macroVariation = 0.15f;
        bool castShadows     = true;
        bool collision       = true;

        /// Bump after changing `foliage`, `foliageTypes` or `splines`.
        std::uint64_t foliageRevision = 0;
        PhysicsBodyHandle body{};    ///< Runtime only
        TerrainCursorState cursor{}; ///< Editor only
    };

} // namespace FRIGGA_NAMESPACE
