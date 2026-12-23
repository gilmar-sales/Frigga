#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

namespace diagnostics
{
    struct ImageSize
    {
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
    };

    /// Writes tightly packed RGBA8 rows as a binary PPM (alpha dropped). Images wider than
    /// `maxWidth` are shrunk by averaging whole blocks of pixels. Returns the written size,
    /// 0 x 0 on failure.
    ImageSize WritePpm(const std::filesystem::path &path, std::span<const std::uint8_t> rgba,
                       ImageSize size, std::uint32_t maxWidth);
} // namespace diagnostics
