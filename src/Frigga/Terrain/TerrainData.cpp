#include <Frigga/Terrain/TerrainData.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace FRIGGA_NAMESPACE
{
    TerrainData::TerrainData(TerrainSettings settings, float initialHeight): mSettings(settings)
    {
        const auto &s = mSettings;
        if(s.resolution < 5 || s.resolution > 8193 || s.chunkSize < 4 || s.chunkSize > 256 ||
           (s.resolution - 1) % s.chunkSize != 0 || !std::isfinite(s.width) ||
           !std::isfinite(s.depth) || s.width <= 0 || s.depth <= 0 || !std::isfinite(s.minHeight) ||
           !std::isfinite(s.maxHeight) || s.minHeight >= s.maxHeight ||
           !std::isfinite(initialHeight) || initialHeight < s.minHeight ||
           initialHeight > s.maxHeight)
            throw std::invalid_argument("Invalid terrain settings");
        mHeights.assign(s.resolution * s.resolution, initialHeight);
    }

    float TerrainData::Height(std::uint32_t x, std::uint32_t z) const
    {
        if(x >= mSettings.resolution || z >= mSettings.resolution)
            throw std::out_of_range("Terrain sample");
        return mHeights[z * mSettings.resolution + x];
    }

    void TerrainData::SetHeight(std::uint32_t x, std::uint32_t z, float height)
    {
        if(x >= mSettings.resolution || z >= mSettings.resolution)
            throw std::out_of_range("Terrain sample");
        if(!std::isfinite(height)) throw std::invalid_argument("Invalid terrain height");
        mHeights[z * mSettings.resolution + x] =
            std::clamp(height, mSettings.minHeight, mSettings.maxHeight);
    }

    std::vector<fra::UVec2> TerrainData::Sculpt(fra::Vec2 center, float radius, float delta)
    {
        if(!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(radius) ||
           radius <= 0 || !std::isfinite(delta))
            throw std::invalid_argument("Invalid terrain brush");
        const auto last = mSettings.resolution - 1;
        const fra::Vec2 step{mSettings.width / float(last), mSettings.depth / float(last)};
        const auto bound = [last, step](fra::Vec2 p) {
            const auto axis = [last](float v, float s) {
                return static_cast<std::uint32_t>(std::clamp(v / s, 0.0f, float(last)));
            };
            return fra::UVec2{axis(p.x, step.x), axis(p.y, step.y)};
        };
        const auto start = bound(center - radius);
        const auto end   = bound(center + radius);
        std::uint32_t loX = last, loY = last, hiX = 0, hiY = 0;
        bool changed = false;
        for(auto z = start.y; z <= end.y; ++z)
            for(auto x = start.x; x <= end.x; ++x)
            {
                const float t =
                    fra::Distance(fra::Vec2(float(x), float(z)) * step, center) / radius;
                if(t >= 1) continue;
                const float before = Height(x, z);
                SetHeight(x, z, before + delta * (1 - fra::SmoothStep(0.0f, 1.0f, t)));
                if(before == Height(x, z)) continue;
                changed = true;
                loX     = std::min(loX, x);
                loY     = std::min(loY, z);
                hiX     = std::max(hiX, x);
                hiY     = std::max(hiY, z);
            }

        std::vector<fra::UVec2> dirty;
        if(!changed) return dirty;
        // Include a one-sample normal halo and both owners of shared edges.
        const auto size = mSettings.chunkSize;
        loX             = (std::max(loX, 2u) - 2u) / size;
        loY             = (std::max(loY, 2u) - 2u) / size;
        hiX             = std::min(hiX + 1u, last - 1) / size;
        hiY             = std::min(hiY + 1u, last - 1) / size;
        for(auto z = loY; z <= hiY; ++z)
            for(auto x = loX; x <= hiX; ++x) dirty.push_back({x, z});
        return dirty;
    }

    TerrainChunk TerrainData::BuildChunk(std::uint32_t x, std::uint32_t z) const
    {
        const auto last = mSettings.resolution - 1;
        const auto size = mSettings.chunkSize;
        if(x >= last / size || z >= last / size) throw std::out_of_range("Terrain chunk");
        const float dx  = mSettings.width / last;
        const float dz  = mSettings.depth / last;
        const auto side = size + 1;
        TerrainChunk chunk{};
        chunk.origin         = {float(x * size) * dx, 0.0f, float(z * size) * dz};
        chunk.spacing        = {dx, 1.0f, dz};
        chunk.samplesPerSide = side;
        chunk.heights.reserve(side * side);
        chunk.vertices.reserve(side * side);
        chunk.indices.reserve(size * size * 6);
        for(unsigned j = 0; j < side; ++j)
            for(unsigned i = 0; i < side; ++i)
            {
                const auto u = x * size + i, v = z * size + j;
                const auto left = u == 0 ? 0 : u - 1, right = std::min(u + 1, last);
                const auto back = v == 0 ? 0 : v - 1, front = std::min(v + 1, last);
                const float sx = (Height(right, v) - Height(left, v)) / ((right - left) * dx);
                const float sz = (Height(u, front) - Height(u, back)) / ((front - back) * dz);
                const float h  = Height(u, v);
                chunk.heights.push_back(h);
                chunk.vertices.push_back({
                    .position = {float(i) * dx, h, float(j) * dz},
                    .color    = fra::Vec3(1.0f),
                    .normal   = fra::Normalize(fra::Vec3(-sx, 1.0f, -sz)),
                    .tangent  = fra::Normalize(fra::Vec3(1.0f, sx, 0.0f)),
                    .texCoord = fra::Vec2(float(u), float(v)) / float(last)
                });
                if(i == size || j == size) continue;
                // Match Jolt HeightFieldShape's diagonal and upward winding.
                const auto a = j * side + i, b = a + side;
                chunk.indices.insert(chunk.indices.end(), {a, b, b + 1, a, b + 1, a + 1});
            }
        return chunk;
    }
} // namespace FRIGGA_NAMESPACE
