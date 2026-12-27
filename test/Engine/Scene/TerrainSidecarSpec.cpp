#include "../../../src/Frigga/Scene/Serialization/TerrainSidecar.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace
{
    using fg::SceneSerializationDetail::DecodeTerrainSidecar;
    using fg::SceneSerializationDetail::EncodeTerrainSidecar;

    constexpr std::size_t kHeaderBytes       = 16;
    constexpr std::uint64_t kMaxUncompressed = std::uint64_t{512} << 20;

    fra::TerrainData MakeTerrain(const std::uint32_t resolution)
    {
        // Chunks must divide the cell count: 64 for 257 and 2049, 32 for 33.
        fra::TerrainData data({.resolution = resolution,
                               .chunkSize  = std::min<std::uint32_t>(64, resolution - 1),
                               .width      = 256.0f,
                               .depth      = 256.0f,
                               .minHeight  = -64.0f,
                               .maxHeight  = 192.0f});
        fra::TerrainGenerator generator;
        generator.amplitude  = 48.0f;
        generator.noise.seed = 7;
        data.Generate(generator);
        return data;
    }

    // Non-flat terrain with painted weights, holes and a few sculpted samples.
    fra::TerrainData MakeDetailedTerrain()
    {
        fra::TerrainData data = MakeTerrain(257);

        fra::TerrainBrush brush;
        brush.center = fra::Vec2{30.0f, -20.0f};
        brush.radius = 40.0f;
        data.Paint(brush, 2, 0.7f);
        brush.center = fra::Vec2{-60.0f, 50.0f};
        data.Paint(brush, 5, 1.0f);

        data.SetWeights(10, 10, fra::TerrainWeights{10, 200, 0, 0, 0, 0, 0, 55});
        data.SetCellHole(5, 7, true);
        data.SetCellHole(100, 200, true);
        data.SetCellHole(255, 255, true);
        data.SetHeight(42, 42, 150.25f);
        data.SetHeight(43, 42, -63.5f);
        return data;
    }

    std::vector<fg::TerrainFoliageInstance> MakeFoliage()
    {
        return {
            {.type = 0, .x = -12.5f, .z = 3.25f,   .yaw = 0.5f, .scale = 1.1f},
            {.type = 1, .x = 80.0f,  .z = -99.75f, .yaw = 3.1f, .scale = 0.8f},
            {.type = 7, .x = 0.0f,   .z = 0.0f,    .yaw = 0.0f, .scale = 1.0f},
        };
    }

    std::vector<std::byte> Bytes(const std::vector<std::uint8_t> &values)
    {
        std::vector<std::byte> out;
        out.reserve(values.size());
        for(const auto value: values) out.push_back(static_cast<std::byte>(value));
        return out;
    }

    void SetU64(std::vector<std::byte> &bytes, const std::size_t at, const std::uint64_t value)
    {
        for(std::size_t i = 0; i < 8; ++i)
            bytes[at + i] = static_cast<std::byte>((value >> (8 * i)) & 0xFFu);
    }

    bool SameBits(const std::span<const float> a, const std::span<const float> b)
    {
        return a.size() == b.size() &&
               (a.empty() || std::memcmp(a.data(), b.data(), a.size_bytes()) == 0);
    }
} // namespace

TEST(TerrainSidecarSpec, RoundTripKeepsTerrainPaintHolesAndFoliage)
{
    const fra::TerrainData original = MakeDetailedTerrain();
    const auto foliage              = MakeFoliage();

    const auto bytes = EncodeTerrainSidecar(original, foliage);
    ASSERT_FALSE(bytes.empty());

    const auto decoded = DecodeTerrainSidecar(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->data.Serialize(), original.Serialize());
    EXPECT_EQ(decoded->foliage, foliage);

    // Heights must match Freya's own decoder bit for bit, not only after quantisation.
    const auto reference = fra::TerrainData::Deserialize(original.Serialize());
    ASSERT_TRUE(reference.has_value());
    EXPECT_TRUE(SameBits(decoded->data.Heights(), reference->Heights()));
    EXPECT_EQ(decoded->data.Desc(), original.Desc());
}

TEST(TerrainSidecarSpec, RoundTripsResolution2049)
{
    const fra::TerrainData original = MakeTerrain(2049);
    const auto foliage              = MakeFoliage();

    const auto bytes = EncodeTerrainSidecar(original, foliage);
    ASSERT_FALSE(bytes.empty());

    const auto decoded = DecodeTerrainSidecar(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->data.Desc().resolution, 2049u);
    EXPECT_EQ(decoded->data.Serialize(), original.Serialize());
    EXPECT_EQ(decoded->foliage, foliage);
}

TEST(TerrainSidecarSpec, FlatTerrainEncodesSmall)
{
    const fra::TerrainData flat({.resolution = 257,
                                 .chunkSize  = 64,
                                 .width      = 256.0f,
                                 .depth      = 256.0f,
                                 .minHeight  = -64.0f,
                                 .maxHeight  = 192.0f});

    const auto bytes = EncodeTerrainSidecar(flat, {});
    ASSERT_FALSE(bytes.empty());
    EXPECT_LT(bytes.size(), 10u * 1024u);

    const auto decoded = DecodeTerrainSidecar(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_TRUE(decoded->foliage.empty());
    EXPECT_EQ(decoded->data.Serialize(), flat.Serialize());
}

TEST(TerrainSidecarSpec, RejectsNonFiniteFoliage)
{
    const fra::TerrainData data = MakeTerrain(33);
    auto foliage                = MakeFoliage();
    foliage[1].x                = std::numeric_limits<float>::quiet_NaN();

    const auto bytes = EncodeTerrainSidecar(data, foliage);
    ASSERT_FALSE(bytes.empty());
    EXPECT_FALSE(DecodeTerrainSidecar(bytes).has_value());
}

TEST(TerrainSidecarSpec, RejectsEveryTruncation)
{
    const auto bytes = EncodeTerrainSidecar(MakeDetailedTerrain(), MakeFoliage());
    ASSERT_GT(bytes.size(), 64u);

    const std::size_t lengths[] = {0,
                                   1,
                                   3,
                                   4,
                                   8,
                                   kHeaderBytes,
                                   kHeaderBytes + 1,
                                   kHeaderBytes + 4,
                                   bytes.size() / 2,
                                   bytes.size() - 5,
                                   bytes.size() - 1};
    for(const auto length: lengths)
    {
        SCOPED_TRACE(length);
        EXPECT_FALSE(DecodeTerrainSidecar(std::span(bytes).first(length)).has_value());
    }
}

TEST(TerrainSidecarSpec, RejectsFlippedBytes)
{
    const auto bytes = EncodeTerrainSidecar(MakeDetailedTerrain(), MakeFoliage());
    ASSERT_GT(bytes.size(), 64u);

    // Header fields, the zstd frame header, the middle of the body and the checksum.
    const std::size_t positions[] = {
        0, 3, 4, 8, 15, kHeaderBytes, kHeaderBytes + 6, bytes.size() / 2, bytes.size() - 1};
    for(const auto position: positions)
    {
        SCOPED_TRACE(position);
        auto corrupt = bytes;
        corrupt[position] ^= std::byte{0x5A};
        EXPECT_FALSE(DecodeTerrainSidecar(corrupt).has_value());
    }
}

TEST(TerrainSidecarSpec, RejectsBadMagicAndVersion)
{
    const auto bytes = EncodeTerrainSidecar(MakeTerrain(33), MakeFoliage());
    ASSERT_FALSE(bytes.empty());

    auto badMagic = bytes;
    badMagic[0]   = std::byte{'X'};
    EXPECT_FALSE(DecodeTerrainSidecar(badMagic).has_value());

    auto badVersion = bytes;
    badVersion[4]   = std::byte{2};
    EXPECT_FALSE(DecodeTerrainSidecar(badVersion).has_value());
}

TEST(TerrainSidecarSpec, RejectsHugeOrMismatchedUncompressedSize)
{
    const auto bytes = EncodeTerrainSidecar(MakeTerrain(33), MakeFoliage());
    ASSERT_FALSE(bytes.empty());

    auto huge = bytes;
    SetU64(huge, 8, std::numeric_limits<std::uint64_t>::max());
    EXPECT_FALSE(DecodeTerrainSidecar(huge).has_value());

    auto overCap = bytes;
    SetU64(overCap, 8, kMaxUncompressed + 1);
    EXPECT_FALSE(DecodeTerrainSidecar(overCap).has_value());

    // Within the cap, but not the size the frame declares.
    auto atCap = bytes;
    SetU64(atCap, 8, kMaxUncompressed);
    EXPECT_FALSE(DecodeTerrainSidecar(atCap).has_value());

    auto off           = bytes;
    std::uint64_t size = 0;
    for(std::size_t i = 0; i < 8; ++i)
        size |= std::uint64_t{std::to_integer<std::uint8_t>(bytes[8 + i])} << (8 * i);
    SetU64(off, 8, size + 1);
    EXPECT_FALSE(DecodeTerrainSidecar(off).has_value());
}

TEST(TerrainSidecarSpec, RejectsGarbage)
{
    EXPECT_FALSE(DecodeTerrainSidecar({}).has_value());
    EXPECT_FALSE(DecodeTerrainSidecar(Bytes({'F', 'G', 'T', '1', 1, 0, 0, 0})).has_value());
    EXPECT_FALSE(DecodeTerrainSidecar(Bytes(std::vector<std::uint8_t>(64, 0xAB))).has_value());
}
