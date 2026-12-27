#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/Export.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /// Scatters instances of `type` under a circular brush in terrain local XZ, keeping the
    /// type's spacing, slope range and avoiding holes. `density` 0..1 limits the attempts of one
    /// call. Returns the number added.
    FRI_API std::size_t ScatterTerrainFoliage(TerrainComponent &terrain, std::uint32_t type,
                                              fra::Vec2 center, float radius, float density,
                                              std::uint32_t seed);

    /// Removes instances under the circle, of one type or of all. Returns the number removed.
    FRI_API std::size_t EraseTerrainFoliage(TerrainComponent &terrain, fra::Vec2 center,
                                            float radius,
                                            std::optional<std::uint32_t> type = std::nullopt);

    /// Removes a foliage type and its instances.
    FRI_API void RemoveTerrainFoliageType(TerrainComponent &terrain, std::uint32_t type);

    /// Atlas tile of one grass instance, from 0. It follows the position, so erasing or adding
    /// neighbours never changes it.
    [[nodiscard]] FRI_API std::uint32_t TerrainGrassTile(const TerrainGrass &grass,
                                                         const TerrainFoliageInstance &instance);

    /// Instance transform in terrain local space.
    [[nodiscard]] FRI_API fra::Mat4 TerrainFoliageMatrix(const TerrainComponent &terrain,
                                                         const TerrainFoliageInstance &instance);

    /// Bounds of a prefab relative to its root pivot.
    struct TerrainPieceBounds
    {
        fra::Vec3 min{-0.5f, 0.0f, -0.5f};
        fra::Vec3 max{0.5f, 1.0f, 0.5f};
    };

    using TerrainPieceMeasure = std::function<TerrainPieceBounds(const std::string &prefab)>;

    struct TerrainSplinePlacement
    {
        std::string prefab;
        fra::Mat4 matrix{1.0f}; ///< Terrain local space
    };

    /// The curve of a spline in terrain local XZ, as a polyline.
    [[nodiscard]] FRI_API std::vector<fra::Vec2> SampleTerrainSpline(const TerrainSpline &spline);

    /// The curve at the height it is built at, subdivided about every metre: on the ground, or
    /// for a suspended spline along its deck (sink included).
    [[nodiscard]] FRI_API std::vector<fra::Vec3> SampleTerrainSplinePath(
        const TerrainComponent &terrain, const TerrainSpline &spline);

    /// Where each piece of a spline goes. Deterministic. Unless the spline is suspended, pieces
    /// over holes or outside the terrain are left out.
    [[nodiscard]] FRI_API std::vector<TerrainSplinePlacement> LayoutTerrainSpline(
        const TerrainComponent &terrain, const TerrainSpline &spline,
        const TerrainPieceMeasure &measure);

    /// Height samples for a static heightfield collider, row major from the (-width/2,
    /// -depth/2) corner. Samples surrounded by holes get FLT_MAX, which removes collision.
    [[nodiscard]] FRI_API std::vector<float> TerrainCollisionHeights(const fra::TerrainData &data);

    [[nodiscard]] FRI_API std::string EncodeBase64(std::span<const std::byte> bytes);
    [[nodiscard]] FRI_API std::optional<std::vector<std::byte>> DecodeBase64(std::string_view text);

} // namespace FRIGGA_NAMESPACE
