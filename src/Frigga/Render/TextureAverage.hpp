#pragma once

#include <Frigga/Macro.hpp>

#include <Freya/Asset/Vertex.hpp>

#include <filesystem>
#include <optional>

namespace FRIGGA_NAMESPACE
{
    /// Linear mean colour of the texels of an image whose alpha passes `cutoff`. Empty when
    /// the file cannot be decoded or nothing passes. Reads the whole image.
    [[nodiscard]] std::optional<fra::Vec3> AverageOpaqueColor(const std::filesystem::path &file,
                                                              float cutoff);
} // namespace FRIGGA_NAMESPACE
