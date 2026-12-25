#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

/// CPU thumbnail generation. No GPU and no AssetRegistry, so it can run on a worker thread and
/// listing an asset never loads it into the scene's memory.
namespace editorassets
{
    inline constexpr std::uint32_t kThumbnailSize = 128;

    /// What a thumbnail pass learns about the file, shown in the browser and pickers.
    struct AssetInfo
    {
        std::uint32_t width     = 0; ///< Textures.
        std::uint32_t height    = 0;
        std::uint32_t meshes    = 0; ///< Models.
        std::uint32_t triangles = 0;
        std::uint32_t materials = 0;
        std::uint32_t joints    = 0;
        float durationSec       = 0.0f; ///< Audio.
        std::vector<std::string> clips;
    };

    struct Thumbnail
    {
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> rgba; ///< width * height * 4; empty when there is no picture.
        AssetInfo info;
    };

    /// Downscaled copy of an image file, keeping its aspect ratio inside a square.
    [[nodiscard]] std::optional<Thumbnail> MakeImageThumbnail(const std::filesystem::path &file);
    /// Software render of a model seen from a three quarter view.
    [[nodiscard]] std::optional<Thumbnail> MakeModelThumbnail(const std::filesystem::path &file);
    /// Waveform bars for peaks in [0, 1].
    [[nodiscard]] Thumbnail MakeWaveformThumbnail(std::span<const float> peaks, float durationSec);

    /// File name that changes whenever the source does, so stale entries are never read.
    [[nodiscard]] std::string ThumbnailCacheName(const std::string &assetPath, std::uintmax_t size,
                                                 std::int64_t modified);
    bool SaveThumbnail(const std::filesystem::path &file, const Thumbnail &thumbnail);
    [[nodiscard]] std::optional<Thumbnail> LoadThumbnail(const std::filesystem::path &file);
} // namespace editorassets
