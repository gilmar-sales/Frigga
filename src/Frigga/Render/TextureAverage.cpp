#include "TextureAverage.hpp"

// A private copy of the decoder (STB_IMAGE_STATIC): Freya does not export its own.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <Freya/Vendor/stb_image.h>

#include <array>
#include <cmath>
#include <memory>

namespace FRIGGA_NAMESPACE
{
    std::optional<fra::Vec3> AverageOpaqueColor(const std::filesystem::path &file, float cutoff)
    {
        int width = 0, height = 0, channels = 0;
        const std::unique_ptr<stbi_uc, void (*)(void *)> pixels(
            stbi_load(file.string().c_str(), &width, &height, &channels, 4), stbi_image_free);
        if(!pixels)
        {
            return std::nullopt;
        }
        std::array<float, 256> linear{};
        for(int i = 0; i < 256; ++i)
        {
            linear[i] = std::pow(float(i) / 255.0f, 2.2f);
        }
        double r = 0.0, g = 0.0, b = 0.0;
        std::size_t count = 0;
        const auto *texel = pixels.get();
        for(std::size_t i = 0; i < std::size_t(width) * std::size_t(height); ++i, texel += 4)
        {
            if(float(texel[3]) / 255.0f >= cutoff)
            {
                r += linear[texel[0]];
                g += linear[texel[1]];
                b += linear[texel[2]];
                ++count;
            }
        }
        if(count == 0)
        {
            return std::nullopt;
        }
        return fra::Vec3(float(r / double(count)), float(g / double(count)),
                         float(b / double(count)));
    }
} // namespace FRIGGA_NAMESPACE
