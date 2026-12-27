#include "TerrainSidecar.hpp"

#include <zstd.h>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    namespace
    {
        constexpr std::byte kMagic[4]    = {std::byte{'F'}, std::byte{'G'}, std::byte{'T'},
                                            std::byte{'1'}};
        constexpr std::uint32_t kVersion = 1;
        // magic (4) + version (u32) + uncompressed size (u64); the zstd frame follows.
        constexpr std::size_t kHeaderBytes            = 16;
        constexpr std::uint64_t kMaxUncompressedBytes = std::uint64_t{512} << 20;
        constexpr int kCompressionLevel               = 9;
        // TerrainDesc: u32 resolution, u32 chunkSize, f32 width, depth, minHeight, maxHeight.
        constexpr std::size_t kDescBytes = 24;
        // u32 foliage count at the end of the heights/weights/holes block.
        constexpr std::size_t kCountBytes = 4;
        // One instance: u32 type, f32 x, z, yaw, scale.
        constexpr std::size_t kFoliageRecordBytes = 20;
        constexpr std::size_t kMinPayloadBytes    = kDescBytes + kCountBytes;

        // ---- little endian primitives -------------------------------------------------------

        void PutU32(std::vector<std::byte> &out, const std::uint32_t value)
        {
            for(int shift = 0; shift < 32; shift += 8)
                out.push_back(static_cast<std::byte>((value >> shift) & 0xFFu));
        }

        void PutU64(std::vector<std::byte> &out, const std::uint64_t value)
        {
            for(int shift = 0; shift < 64; shift += 8)
                out.push_back(static_cast<std::byte>((value >> shift) & 0xFFu));
        }

        void PutF32(std::vector<std::byte> &out, const float value)
        {
            PutU32(out, std::bit_cast<std::uint32_t>(value));
        }

        std::uint32_t GetU32(const std::byte *at)
        {
            std::uint32_t value = 0;
            for(int i = 3; i >= 0; --i)
                value = (value << 8) | std::to_integer<std::uint32_t>(at[i]);
            return value;
        }

        std::uint64_t GetU64(const std::byte *at)
        {
            std::uint64_t value = 0;
            for(int i = 7; i >= 0; --i)
                value = (value << 8) | std::to_integer<std::uint64_t>(at[i]);
            return value;
        }

        float GetF32(const std::byte *at)
        {
            return std::bit_cast<float>(GetU32(at));
        }

        // ---- heights -----------------------------------------------------------------------

        // Raw 16-bit height at sample @p i, little endian (the ExportRaw16 layout).
        std::uint16_t Sample(const std::byte *raw, const std::size_t i)
        {
            return static_cast<std::uint16_t>(
                std::to_integer<std::uint16_t>(raw[2 * i]) |
                (std::to_integer<std::uint16_t>(raw[2 * i + 1]) << 8));
        }

        // Planar predictor: left + up - upleft, missing neighbours count as 0, modulo 2^16.
        // The decoder calls it on samples it has already written, so both sides agree.
        std::uint16_t Predict(const std::byte *raw, const std::size_t res, const std::size_t x,
                              const std::size_t z)
        {
            const std::size_t i        = z * res + x;
            const std::uint32_t left   = x > 0 ? Sample(raw, i - 1) : 0u;
            const std::uint32_t up     = z > 0 ? Sample(raw, i - res) : 0u;
            const std::uint32_t upleft = (x > 0 && z > 0) ? Sample(raw, i - res - 1) : 0u;
            return static_cast<std::uint16_t>(left + up - upleft);
        }

        // Signed 16-bit residual to unsigned: 0, -1, 1, -2, 2, ... becomes 0, 1, 2, 3, 4, ...
        std::uint16_t ZigZag(const std::uint16_t delta)
        {
            return static_cast<std::uint16_t>((delta << 1) ^ ((delta & 0x8000u) ? 0xFFFFu : 0u));
        }

        std::uint16_t UnZigZag(const std::uint16_t zigzag)
        {
            return static_cast<std::uint16_t>((zigzag >> 1) ^ ((zigzag & 1u) ? 0xFFFFu : 0u));
        }

        bool AllFinite(const TerrainFoliageInstance &item)
        {
            return std::isfinite(item.x) && std::isfinite(item.z) && std::isfinite(item.yaw) &&
                   std::isfinite(item.scale);
        }
    } // namespace

    std::vector<std::byte> EncodeTerrainSidecar(
        const fra::TerrainData &data, const std::span<const TerrainFoliageInstance> foliage)
    {
        const fra::TerrainDesc &desc = data.Desc();
        const std::size_t res        = desc.resolution;
        const std::size_t samples    = res * res;
        const std::size_t cells      = (res - 1) * (res - 1);
        if(foliage.size() > std::numeric_limits<std::uint32_t>::max()) return {};

        std::vector<std::byte> payload;
        payload.reserve(kDescBytes + samples * (2 + fra::kTerrainMaxLayers) + cells + kCountBytes +
                        foliage.size() * kFoliageRecordBytes);

        PutU32(payload, desc.resolution);
        PutU32(payload, desc.chunkSize);
        PutF32(payload, desc.width);
        PutF32(payload, desc.depth);
        PutF32(payload, desc.minHeight);
        PutF32(payload, desc.maxHeight);

        // Heights: the ExportRaw16 values, predicted, zigzagged, split into two planes.
        const std::vector<std::byte> raw = data.ExportRaw16();
        std::vector<std::byte> low(samples);
        std::vector<std::byte> high(samples);
        for(std::size_t z = 0; z < res; ++z)
            for(std::size_t x = 0; x < res; ++x)
            {
                const std::size_t i = z * res + x;
                const auto delta    = static_cast<std::uint16_t>(Sample(raw.data(), i) -
                                                                 Predict(raw.data(), res, x, z));
                const std::uint16_t zigzag = ZigZag(delta);
                low[i]                     = static_cast<std::byte>(zigzag & 0xFFu);
                high[i]                    = static_cast<std::byte>(zigzag >> 8);
            }
        payload.insert(payload.end(), low.begin(), low.end());
        payload.insert(payload.end(), high.begin(), high.end());

        // Weights: one plane per layer.
        const auto weights = data.AllWeights();
        for(std::uint32_t layer = 0; layer < fra::kTerrainMaxLayers; ++layer)
            for(const auto &sample: weights)
                payload.push_back(static_cast<std::byte>(sample[layer]));

        // Holes: one byte per cell, row major.
        for(std::uint32_t z = 0; z + 1 < res; ++z)
            for(std::uint32_t x = 0; x + 1 < res; ++x)
                payload.push_back(static_cast<std::byte>(data.CellHole(x, z) ? 1 : 0));

        // Foliage, structure of arrays.
        PutU32(payload, static_cast<std::uint32_t>(foliage.size()));
        for(const auto &item: foliage) PutU32(payload, item.type);
        for(const auto &item: foliage) PutF32(payload, item.x);
        for(const auto &item: foliage) PutF32(payload, item.z);
        for(const auto &item: foliage) PutF32(payload, item.yaw);
        for(const auto &item: foliage) PutF32(payload, item.scale);

        if(payload.size() > kMaxUncompressedBytes) return {};

        const std::size_t bound = ZSTD_compressBound(payload.size());
        std::vector<std::byte> out;
        out.reserve(kHeaderBytes + bound);
        out.insert(out.end(), std::begin(kMagic), std::end(kMagic));
        PutU32(out, kVersion);
        PutU64(out, payload.size());

        // The content checksum makes a flipped byte inside the frame fail to decode instead of
        // silently producing other terrain.
        ZSTD_CCtx *context = ZSTD_createCCtx();
        if(!context) return {};
        const bool configured =
            !ZSTD_isError(
                ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, kCompressionLevel)) &&
            !ZSTD_isError(ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, 1));
        if(!configured)
        {
            ZSTD_freeCCtx(context);
            return {};
        }
        const std::size_t frameAt = out.size();
        out.resize(frameAt + bound);
        const std::size_t written =
            ZSTD_compress2(context, out.data() + frameAt, bound, payload.data(), payload.size());
        ZSTD_freeCCtx(context);
        if(ZSTD_isError(written)) return {};
        out.resize(frameAt + written);
        return out;
    }

    std::optional<TerrainSidecar> DecodeTerrainSidecar(const std::span<const std::byte> bytes)
    {
        if(bytes.size() <= kHeaderBytes) return std::nullopt;
        for(std::size_t i = 0; i < 4; ++i)
            if(bytes[i] != kMagic[i]) return std::nullopt;
        if(GetU32(bytes.data() + 4) != kVersion) return std::nullopt;

        const std::uint64_t uncompressed = GetU64(bytes.data() + 8);
        if(uncompressed < kMinPayloadBytes || uncompressed > kMaxUncompressedBytes)
            return std::nullopt;

        // Exactly one zstd frame, whose declared content size must be the header's size.
        // Unknown and error content sizes are both above the cap, so they never match.
        const std::span<const std::byte> frame = bytes.subspan(kHeaderBytes);
        if(ZSTD_getFrameContentSize(frame.data(), frame.size()) != uncompressed)
            return std::nullopt;
        if(ZSTD_findFrameCompressedSize(frame.data(), frame.size()) != frame.size())
            return std::nullopt;

        std::vector<std::byte> payload(static_cast<std::size_t>(uncompressed));
        const std::size_t decoded =
            ZSTD_decompress(payload.data(), payload.size(), frame.data(), frame.size());
        if(ZSTD_isError(decoded) || decoded != payload.size()) return std::nullopt;

        // Descriptor first. Everything after it is sized from it, and the payload must match.
        fra::TerrainDesc desc;
        desc.resolution = GetU32(payload.data() + 0);
        desc.chunkSize  = GetU32(payload.data() + 4);
        desc.width      = GetF32(payload.data() + 8);
        desc.depth      = GetF32(payload.data() + 12);
        desc.minHeight  = GetF32(payload.data() + 16);
        desc.maxHeight  = GetF32(payload.data() + 20);
        if(!fra::TerrainData::IsValid(desc)) return std::nullopt;

        // resolution <= 2049 here, so none of these products can overflow.
        const std::size_t res       = desc.resolution;
        const std::size_t samples   = res * res;
        const std::size_t cells     = (res - 1) * (res - 1);
        const std::size_t heightsAt = kDescBytes;
        const std::size_t weightsAt = heightsAt + 2 * samples;
        const std::size_t holesAt   = weightsAt + fra::kTerrainMaxLayers * samples;
        const std::size_t countAt   = holesAt + cells;
        const std::size_t recordsAt = countAt + kCountBytes;
        if(payload.size() < recordsAt) return std::nullopt;

        const std::uint64_t count = GetU32(payload.data() + countAt);
        if(static_cast<std::uint64_t>(payload.size() - recordsAt) != count * kFoliageRecordBytes)
            return std::nullopt;

        // Heights: undo the planar prediction into raw 16-bit values, then let Freya map them.
        const std::byte *lowPlane  = payload.data() + heightsAt;
        const std::byte *highPlane = lowPlane + samples;
        std::vector<std::byte> raw(2 * samples);
        for(std::size_t z = 0; z < res; ++z)
            for(std::size_t x = 0; x < res; ++x)
            {
                const std::size_t i = z * res + x;
                const auto zigzag =
                    static_cast<std::uint16_t>(std::to_integer<std::uint16_t>(lowPlane[i]) |
                                               (std::to_integer<std::uint16_t>(highPlane[i]) << 8));
                const auto value =
                    static_cast<std::uint16_t>(Predict(raw.data(), res, x, z) + UnZigZag(zigzag));
                raw[2 * i]     = static_cast<std::byte>(value & 0xFFu);
                raw[2 * i + 1] = static_cast<std::byte>(value >> 8);
            }

        fra::TerrainData data(desc);
        if(!data.ImportRaw16(raw)) return std::nullopt;

        // Weights and holes go in one Apply over the whole terrain, so they are touched once.
        const auto last         = static_cast<std::uint32_t>(res - 1);
        fra::TerrainPatch patch = data.Capture(fra::TerrainRect{0, 0, last, last});
        if(patch.heights.size() != samples) return std::nullopt;
        for(std::size_t layer = 0; layer < fra::kTerrainMaxLayers; ++layer)
        {
            const std::byte *plane = payload.data() + weightsAt + layer * samples;
            for(std::size_t i = 0; i < samples; ++i)
                patch.weights[i][layer] = std::to_integer<std::uint8_t>(plane[i]);
        }
        for(std::size_t z = 0; z + 1 < res; ++z)
            for(std::size_t x = 0; x + 1 < res; ++x)
            {
                const std::uint8_t hole =
                    std::to_integer<std::uint8_t>(payload[holesAt + z * (res - 1) + x]);
                if(hole > 1) return std::nullopt;
                patch.holes[z * res + x] = hole;
            }
        data.Apply(patch);

        std::vector<TerrainFoliageInstance> foliage(static_cast<std::size_t>(count));
        const std::byte *block = payload.data() + recordsAt;
        const auto column      = [&](const std::size_t field, const std::size_t k) {
            return block + (field * count + k) * 4;
        };
        for(std::size_t k = 0; k < foliage.size(); ++k)
        {
            auto &item = foliage[k];
            item.type  = GetU32(column(0, k));
            item.x     = GetF32(column(1, k));
            item.z     = GetF32(column(2, k));
            item.yaw   = GetF32(column(3, k));
            item.scale = GetF32(column(4, k));
            if(!AllFinite(item)) return std::nullopt;
        }

        return TerrainSidecar{.data = std::move(data), .foliage = std::move(foliage)};
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
