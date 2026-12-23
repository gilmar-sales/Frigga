#pragma once
#include <Freya/Asset/Vertex.hpp>
#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>
#include <cstdint>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    struct TerrainSettings
    {
        std::uint32_t resolution = 1025;
        std::uint32_t chunkSize  = 64;
        float width              = 1024;
        float depth              = 1024;
        float minHeight          = -100;
        float maxHeight          = 500;
    };

    struct TerrainChunk
    {
        fra::Vec3 origin;
        fra::Vec3 spacing;
        std::uint32_t samplesPerSide;
        std::vector<float> heights;
        std::vector<fra::Vertex> vertices;
        std::vector<std::uint32_t> indices;
    };

    class FRI_API TerrainData
    {
      public:
        explicit TerrainData(TerrainSettings settings = {}, float initialHeight = 0);
        [[nodiscard]] const TerrainSettings &Settings() const
        {
            return mSettings;
        }
        [[nodiscard]] float Height(std::uint32_t x, std::uint32_t z) const;
        void SetHeight(std::uint32_t x, std::uint32_t z, float height);
        /// Local XZ in metres. Returns chunks requiring a mesh refresh, including normal borders.
        std::vector<fra::UVec2> Sculpt(fra::Vec2 center, float radius, float delta);
        [[nodiscard]] TerrainChunk BuildChunk(std::uint32_t x, std::uint32_t z) const;

      private:
        TerrainSettings mSettings;
        std::vector<float> mHeights;
    };
} // namespace FRIGGA_NAMESPACE
