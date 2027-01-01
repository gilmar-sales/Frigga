#include <Frigga/Terrain/Grass.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr float kPi = 3.14159265f;

        std::uint32_t Mix(std::uint32_t value)
        {
            value ^= value >> 16;
            value *= 0x7FEB352Du;
            value ^= value >> 15;
            value *= 0x846CA68Bu;
            return value ^ (value >> 16);
        }

        /// Repeatable values in 0..1.
        struct Random
        {
            std::uint32_t state;

            float operator()()
            {
                state += 0x9E3779B9u;
                return float(Mix(state) >> 8) * (1.0f / 16777216.0f);
            }
        };
    } // namespace

    FoliagePreset FoliagePresetFor(FoliageQuality quality, std::uint32_t planes)
    {
        planes = std::clamp(planes, 1u, 4u);
        switch(quality)
        {
        case FoliageQuality::Low:
            return {.planes = std::max(planes, 3u) - 1, .variants = 2, .density = 0.5f};
        case FoliageQuality::Medium:
            return {.planes = planes, .variants = 4, .density = 1.0f};
        case FoliageQuality::High:
            return {.planes = planes + 2, .variants = 6, .density = 2.0f};
        case FoliageQuality::Ultra:
            return {.planes   = std::min(planes + 4, 8u),
                    .variants = 8,
                    .density  = 3.0f,
                    .shadows  = true};
        case FoliageQuality::Off:
            break;
        }
        return {.planes = 0, .variants = 0, .density = 0.0f};
    }

    fra::Vec3 GrassBaseColor(const fra::Vec3 &ground, const fra::Vec3 &average,
                             const fra::Vec3 &tint)
    {
        // The cap keeps a nearly black channel of the texture from blowing up.
        const auto channel = [](float wanted, float has) {
            return std::clamp(std::max(wanted, 0.0f) / std::max(has, 0.01f), 0.0f, 8.0f);
        };
        return {channel(ground.x, average.x * tint.x), channel(ground.y, average.y * tint.y),
                channel(ground.z, average.z * tint.z)};
    }

    GrassMeshData BuildGrassMesh(const TerrainGrass &grass, std::uint32_t planes,
                                 std::uint32_t variant, std::uint32_t tile,
                                 const std::optional<fra::Vec3> &baseColor)
    {
        planes             = std::clamp(planes, 1u, 8u);
        const auto columns = std::clamp(grass.columns, 1u, 8u);
        const auto rows    = std::clamp(grass.rows, 1u, 8u);
        const auto tiles   = columns * rows;
        const float offset = std::clamp(grass.offset, 0.0f, 1.0f);
        const float lean   = std::clamp(grass.lean, 0.0f, 45.0f) * kPi / 180.0f;
        const float vary   = std::clamp(grass.sizeVariation, 0.0f, 0.6f);
        const float shade  = 1.0f - std::min(std::max(grass.baseFade, 0.0f) * 2.0f, 0.6f);
        // Leaning moves the top sideways, in width units, by the height in metres.
        const float aspect = grass.width > 0.0f ? grass.height / grass.width : 1.0f;
        // Short quads in front fill the base of a varied tuft.
        const std::uint32_t small = vary > 0.0f ? (planes >= 6 ? 2u : planes >= 4 ? 1u : 0u) : 0u;
        const auto full           = planes - small;
        const fra::Vec2 size(1.0f / float(columns), 1.0f / float(rows));
        // Inset so filtering and mipmaps do not pull in the neighbouring tiles.
        const float inset = tiles > 1 ? 0.01f : 0.0f;

        GrassMeshData mesh;
        for(std::uint32_t plane = 0; plane < planes; ++plane)
        {
            Random random{Mix(variant * 0x85EBCA77u + plane + 1)};
            const bool front   = plane >= full;
            const float slot   = front ? float(plane - full) + 0.5f : float(plane);
            const float count  = float(front ? small : full);
            const float jitter = vary > 0.0f ? (random() - 0.5f) * 0.6f : 0.0f;
            const float angle  = kPi * (slot + jitter) / count;
            const fra::Vec3 side(std::cos(angle), 0.0f, std::sin(angle));
            const fra::Vec3 across(-side.z, 0.0f, side.x);
            const float away  = random() < 0.5f ? -1.0f : 1.0f;
            const float reach = offset * (0.5f + 0.5f * random()) + (front ? offset : 0.0f);
            float width       = 1.0f - vary + random() * vary * 1.6f;
            float height      = 1.0f - vary + random() * vary * 1.6f;
            if(front)
            {
                width *= 0.7f;
                height *= 0.55f;
            }
            const float tilt     = lean * (0.25f + 0.75f * random());
            const fra::Vec3 base = across * (away * reach);
            // The top goes back over the centre.
            const fra::Vec3 top = base - across * (away * std::tan(tilt) * height * aspect) +
                                  fra::Vec3(0.0f, height, 0.0f);
            const float hue     = (random() - 0.5f) * vary * 0.5f;
            const fra::Vec3 colour(1.0f + hue, 1.0f, 1.0f - hue);

            const auto picked = grass.tile > 0 ? tile : (tile + plane) % tiles;
            // Freya loads images bottom row first: v = 0 is the bottom of the file, so the first
            // row of tiles sits at the high end of v.
            const fra::Vec2 corner(float(picked % columns) * size.x,
                                   1.0f - float(picked / columns + 1) * size.y);
            const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
            const float fade  = std::min(grass.baseFade, 1.0f);
            const bool blends = baseColor && fade > 0.0f;
            // Rows from the base up, as fractions of the height.
            std::vector<float> levels{0.0f, 1.0f};
            if(blends && fade < 1.0f)
            {
                levels.insert(levels.begin() + 1, fade);
            }
            for(const float level: levels)
            {
                const fra::Vec3 middle = base + (top - base) * level;
                const fra::Vec3 tone   = level > 0.0f ? colour
                                         : blends     ? *baseColor
                                                      : colour * shade;
                // Left to right along the top row, so a quad reads base edge then top edge.
                for(const float u: level > 0.0f ? std::array{1.0f, 0.0f} : std::array{0.0f, 1.0f})
                {
                    const float s  = grass.flipX ? 1.0f - u : u;
                    const float up = grass.flipY ? 1.0f - level : level;
                    // Normals point up so both sides take the light the ground takes.
                    mesh.vertices.push_back(
                        {.position = middle + side * ((u - 0.5f) * width),
                         .color    = tone,
                         .normal   = {0.0f, 1.0f, 0.0f},
                         .tangent  = side,
                         .texCoord = {corner.x + size.x * (inset + s * (1.0f - 2.0f * inset)),
                                      corner.y + size.y * (inset + up * (1.0f - 2.0f * inset))}});
                }
            }
            for(std::uint32_t row = 0; row + 1 < levels.size(); ++row)
            {
                // Rows are stored left-right at the base and right-left above it.
                const auto low   = first + row * 2;
                const auto left  = row == 0 ? low : low + 1;
                const auto right = row == 0 ? low + 1 : low;
                // Both windings: a double sided material would flip the normal on the back.
                for(const std::uint32_t i:
                    {left, right, low + 2, left, low + 2, low + 3, left, low + 2, right, left,
                     low + 3, low + 2})
                {
                    mesh.indices.push_back(i);
                }
            }
        }
        return mesh;
    }

    std::vector<GrassTuft> TerrainGrassTufts(const TerrainComponent &terrain,
                                             const TerrainFoliageInstance &instance,
                                             FoliageQuality quality)
    {
        std::vector<GrassTuft> tufts;
        if(quality == FoliageQuality::Off || instance.type >= terrain.foliageTypes.size())
        {
            return tufts;
        }
        const auto &type  = terrain.foliageTypes[instance.type];
        const auto preset = FoliagePresetFor(quality, type.grass.planes);
        const float vary  = std::clamp(type.grass.sizeVariation, 0.0f, 0.6f);
        Random random{Mix(std::bit_cast<std::uint32_t>(instance.x) * 0x9E3779B1u ^
                          std::bit_cast<std::uint32_t>(instance.z) * 0x85EBCA77u ^ instance.type)};
        const auto add = [&](const TerrainFoliageInstance &at) {
            const auto variant =
                std::min(std::uint32_t(random() * float(preset.variants)), preset.variants - 1);
            const float width  = 1.0f + (random() - 0.5f) * vary;
            const float height = 1.0f + (random() - 0.5f) * vary * 1.5f;
            tufts.push_back(
                {.instance = at, .variant = variant, .widthScale = width, .heightScale = height});
        };

        if(preset.density < 1.0f)
        {
            if(random() < preset.density)
            {
                auto larger = instance;
                larger.scale *= 1.25f;
                add(larger);
            }
            return tufts;
        }
        add(instance);
        const auto extras  = std::uint32_t(preset.density) - 1;
        const float spread = std::max(type.spacing, 0.1f);
        const float start  = random() * 2.0f * kPi;
        for(std::uint32_t i = 0; i < extras; ++i)
        {
            const float angle = start + 2.0f * kPi * (float(i) + 0.3f * random()) / float(extras);
            const float distance = spread * (0.35f + 0.2f * random());
            auto extra           = instance;
            extra.x += std::cos(angle) * distance;
            extra.z += std::sin(angle) * distance;
            extra.yaw   = random() * 2.0f * kPi;
            extra.scale = instance.scale * (0.55f + 0.25f * random());
            const fra::Vec2 p{extra.x, extra.z};
            if(!terrain.data.Contains(p) || terrain.data.IsHole(p))
            {
                continue;
            }
            const float slope = terrain.data.SlopeDegrees(p);
            if(slope >= type.minSlope && slope <= type.maxSlope)
            {
                add(extra);
            }
        }
        return tufts;
    }
} // namespace FRIGGA_NAMESPACE
