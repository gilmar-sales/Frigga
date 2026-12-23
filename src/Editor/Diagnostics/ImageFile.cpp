#include "ImageFile.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <fstream>
#include <string>

namespace diagnostics
{
    ImageSize WritePpm(const std::filesystem::path &path, std::span<const std::uint8_t> rgba,
                       ImageSize size, std::uint32_t maxWidth)
    {
        if(size.width == 0 || size.height == 0 ||
           rgba.size() != std::size_t {size.width} * size.height * 4)
        {
            return {};
        }
        maxWidth = std::max(maxWidth, 1u);

        // At least one block fits: the factor never exceeds the smaller side.
        const auto factor = std::min((size.width + maxWidth - 1) / maxWidth,
                                     std::min(size.width, size.height));
        const ImageSize out {size.width / factor, size.height / factor};

        std::string pixels;
        pixels.reserve(std::size_t {out.width} * out.height * 3);
        for(std::uint32_t y = 0; y < out.height; ++y)
        {
            for(std::uint32_t x = 0; x < out.width; ++x)
            {
                std::array<std::uint32_t, 3> sum {};
                for(std::uint32_t dy = 0; dy < factor; ++dy)
                {
                    for(std::uint32_t dx = 0; dx < factor; ++dx)
                    {
                        const auto offset =
                            (std::size_t {y * factor + dy} * size.width + x * factor + dx) * 4;
                        for(std::size_t channel = 0; channel < sum.size(); ++channel)
                        {
                            sum[channel] += rgba[offset + channel];
                        }
                    }
                }
                for(const auto value : sum)
                {
                    pixels += static_cast<char>(value / (factor * factor));
                }
            }
        }

        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << std::format("P6\n{} {}\n255\n", out.width, out.height);
        file.write(pixels.data(), static_cast<std::streamsize>(pixels.size()));
        file.close();
        return file ? out : ImageSize {};
    }
} // namespace diagnostics
