#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct PbrTextureSet
{
    std::string name;
    std::filesystem::path albedo;
    std::filesystem::path normal;
    std::filesystem::path roughness;
    std::filesystem::path metalness;
    std::filesystem::path occlusion;
    std::filesystem::path emissive;
};

/// Matches supported image files with the same material stem and a recognized map suffix.
/// The chosen file wins its slot. Other duplicates use filename order.
[[nodiscard]] std::optional<PbrTextureSet> MatchPbrTextureSet(
    const std::filesystem::path &chosen, const std::vector<std::filesystem::path> &siblings);
