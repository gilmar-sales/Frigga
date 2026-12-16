#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/AssetManifest.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    struct FRI_API AssetCookResult
    {
        bool ok = false;
        std::vector<std::string> copied;
        AssetManifest::ValidationResult validation;
        std::string error;
    };

    class FRI_API AssetCooker
    {
      public:
        /// Validate the project manifest and copy its Resources tree to a
        /// deterministic cooked directory. Up-to-date files (same size and
        /// timestamp) are skipped; the rest are replaced.
        [[nodiscard]] static AssetCookResult Cook(
            const std::filesystem::path &resourcesRoot,
            const std::filesystem::path &destination);
    };
} // namespace FRIGGA_NAMESPACE
