#include <Frigga/Terrain/Terrain.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <random>

namespace FRIGGA_NAMESPACE
{
    std::vector<TerrainSurfaceLayer> DefaultTerrainLayers()
    {
        return {
            {.name = "Grass", .tint = {0.09f, 0.18f, 0.04f}},
            {.name = "Dirt", .tint = {0.16f, 0.09f, 0.045f}},
            {.name = "Rock", .tint = {0.14f, 0.13f, 0.12f}, .roughness = 0.8f, .triplanar = true},
            {.name = "Sand", .tint = {0.48f, 0.37f, 0.19f}},
            {.name = "Snow", .tint = {0.82f, 0.85f, 0.9f}, .roughness = 0.6f},
        };
    }

    std::size_t ScatterTerrainFoliage(TerrainComponent &terrain, std::uint32_t type,
                                      fra::Vec2 center, float radius, float density,
                                      std::uint32_t seed)
    {
        if(type >= terrain.foliageTypes.size() || !(radius > 0.0f) || !(density > 0.0f))
        {
            return 0;
        }
        const auto &kind    = terrain.foliageTypes[type];
        const float spacing = std::max(kind.spacing, 0.1f);

        // Only neighbours under the brush can collide with new instances.
        std::vector<fra::Vec2> near;
        for(const auto &instance: terrain.foliage)
        {
            const fra::Vec2 p{instance.x, instance.z};
            if(instance.type == type && fra::Distance(p, center) <= radius + spacing)
            {
                near.push_back(p);
            }
        }

        std::minstd_rand random(seed + 1);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        const float capacity = radius * radius / (spacing * spacing);
        const auto attempts  = static_cast<std::size_t>(
            std::clamp(capacity * std::min(density, 1.0f) * 2.0f, 1.0f, 4000.0f));
        std::size_t added = 0;
        for(std::size_t i = 0; i < attempts; ++i)
        {
            const float angle    = unit(random) * 6.2831853f;
            const float distance = std::sqrt(unit(random)) * radius;
            const fra::Vec2 p    = center + fra::Vec2(std::cos(angle), std::sin(angle)) * distance;
            const float yaw      = unit(random) * 6.2831853f;
            const float scale    = kind.minScale + (kind.maxScale - kind.minScale) * unit(random);
            if(!terrain.data.Contains(p) || terrain.data.IsHole(p))
            {
                continue;
            }
            const float slope = terrain.data.SlopeDegrees(p);
            if(slope < kind.minSlope || slope > kind.maxSlope ||
               std::ranges::any_of(
                   near, [&](const fra::Vec2 &other) { return fra::Distance(other, p) < spacing; }))
            {
                continue;
            }
            near.push_back(p);
            terrain.foliage.push_back(
                {.type = type, .x = p.x, .z = p.y, .yaw = yaw, .scale = scale});
            ++added;
        }
        if(added > 0)
        {
            ++terrain.foliageRevision;
        }
        return added;
    }

    std::size_t EraseTerrainFoliage(TerrainComponent &terrain, fra::Vec2 center, float radius,
                                    std::optional<std::uint32_t> type)
    {
        const auto removed = std::erase_if(terrain.foliage, [&](const TerrainFoliageInstance &i) {
            return (!type || i.type == *type) && fra::Distance({i.x, i.z}, center) <= radius;
        });
        if(removed > 0)
        {
            ++terrain.foliageRevision;
        }
        return removed;
    }

    void RemoveTerrainFoliageType(TerrainComponent &terrain, std::uint32_t type)
    {
        if(type >= terrain.foliageTypes.size())
        {
            return;
        }
        terrain.foliageTypes.erase(terrain.foliageTypes.begin() + type);
        std::erase_if(terrain.foliage,
                      [type](const TerrainFoliageInstance &i) { return i.type == type; });
        for(auto &instance: terrain.foliage)
        {
            if(instance.type > type)
            {
                --instance.type;
            }
        }
        ++terrain.foliageRevision;
    }

    std::uint32_t TerrainGrassTile(const TerrainGrass &grass,
                                   const TerrainFoliageInstance &instance)
    {
        const auto count = std::clamp(grass.columns, 1u, 8u) * std::clamp(grass.rows, 1u, 8u);
        if(grass.tile > 0)
        {
            return std::min(grass.tile, count) - 1;
        }
        auto hash = std::bit_cast<std::uint32_t>(instance.x) * 0x9E3779B1u ^
                    std::bit_cast<std::uint32_t>(instance.z) * 0x85EBCA77u;
        hash ^= hash >> 15;
        hash *= 0x2C1B3C6Du;
        return (hash >> 16) % count;
    }

    fra::Mat4 TerrainFoliageMatrix(const TerrainComponent &terrain,
                                   const TerrainFoliageInstance &instance)
    {
        const fra::Vec2 p{instance.x, instance.z};
        float sink = 0.0f;
        bool align = false;
        if(instance.type < terrain.foliageTypes.size())
        {
            const auto &type = terrain.foliageTypes[instance.type];
            sink             = type.sink * instance.scale;
            align            = type.alignToNormal;
        }
        fra::Quat rotation = fra::AngleAxis(instance.yaw, fra::Vec3(0.0f, 1.0f, 0.0f));
        if(align)
        {
            const fra::Vec3 up(0.0f, 1.0f, 0.0f);
            const fra::Vec3 normal = terrain.data.SampleNormal(p);
            const fra::Vec3 axis   = fra::Cross(up, normal);
            const float length     = fra::Length(axis);
            if(length > 1e-4f)
            {
                const float angle = std::acos(std::clamp(fra::Dot(up, normal), -1.0f, 1.0f));
                rotation          = fra::AngleAxis(angle, axis / length) * rotation;
            }
        }
        const fra::Vec3 position(instance.x, terrain.data.SampleHeight(p) - sink, instance.z);
        return fra::Translate(fra::Mat4(1.0f), position) * fra::ToMat4(rotation) *
               fra::Scale(fra::Mat4(1.0f), fra::Vec3(instance.scale));
    }

    std::vector<float> TerrainCollisionHeights(const fra::TerrainData &data)
    {
        const auto side = data.Desc().resolution;
        std::vector<float> heights(data.Heights().begin(), data.Heights().end());
        for(std::uint32_t z = 0; z < side; ++z)
        {
            for(std::uint32_t x = 0; x < side; ++x)
            {
                bool solid = false;
                for(std::uint32_t j = z > 0 ? z - 1 : 0; j <= std::min(z, side - 2); ++j)
                {
                    for(std::uint32_t i = x > 0 ? x - 1 : 0; i <= std::min(x, side - 2); ++i)
                    {
                        solid |= !data.CellHole(i, j);
                    }
                }
                if(!solid)
                {
                    heights[std::size_t(z) * side + x] = FLT_MAX;
                }
            }
        }
        return heights;
    }

    namespace
    {
        constexpr std::string_view kBase64 =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    }

    std::string EncodeBase64(std::span<const std::byte> bytes)
    {
        std::string out;
        out.reserve((bytes.size() + 2) / 3 * 4);
        for(std::size_t i = 0; i < bytes.size(); i += 3)
        {
            const auto count = std::min<std::size_t>(3, bytes.size() - i);
            std::uint32_t v  = 0;
            for(std::size_t k = 0; k < 3; ++k)
            {
                v = (v << 8) | (k < count ? std::to_integer<std::uint32_t>(bytes[i + k]) : 0u);
            }
            for(std::size_t k = 0; k < 4; ++k)
            {
                out.push_back(k <= count ? kBase64[(v >> (18 - 6 * k)) & 63u] : '=');
            }
        }
        return out;
    }

    std::optional<std::vector<std::byte>> DecodeBase64(std::string_view text)
    {
        if(text.size() % 4 != 0)
        {
            return std::nullopt;
        }
        std::array<std::int8_t, 256> values{};
        values.fill(-1);
        for(std::size_t i = 0; i < kBase64.size(); ++i)
        {
            values[static_cast<unsigned char>(kBase64[i])] = static_cast<std::int8_t>(i);
        }
        std::vector<std::byte> out;
        out.reserve(text.size() / 4 * 3);
        for(std::size_t i = 0; i < text.size(); i += 4)
        {
            std::uint32_t v = 0;
            int padding     = 0;
            for(std::size_t k = 0; k < 4; ++k)
            {
                const char c = text[i + k];
                if(c == '=' && k >= 2 && i + 4 == text.size())
                {
                    ++padding;
                    v <<= 6;
                    continue;
                }
                const auto value = values[static_cast<unsigned char>(c)];
                if(value < 0 || padding > 0)
                {
                    return std::nullopt;
                }
                v = (v << 6) | static_cast<std::uint32_t>(value);
            }
            for(int k = 0; k < 3 - padding; ++k)
            {
                out.push_back(static_cast<std::byte>((v >> (16 - 8 * k)) & 255u));
            }
        }
        return out;
    }

} // namespace FRIGGA_NAMESPACE
