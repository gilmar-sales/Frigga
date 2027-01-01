#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Graphics/FoliageSettings.hpp"
#include "Frigga/Graphics/GraphicsConfig.hpp"

#include <Freya/Builders/EngineOptionsBuilder.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace FRIGGA_NAMESPACE
{

    [[nodiscard]] FRI_API std::string SerializeGraphicsConfig(const GraphicsConfig &config);
    [[nodiscard]] FRI_API bool ParseGraphicsConfig(std::string_view json, GraphicsConfig &out,
                                           std::string *error = nullptr);
    [[nodiscard]] FRI_API bool LoadGraphicsConfigFile(const std::filesystem::path &path,
                                              GraphicsConfig &out, std::string *error = nullptr);
    [[nodiscard]] FRI_API bool SaveGraphicsConfigFile(const std::filesystem::path &path,
                                              const GraphicsConfig &config,
                                              std::string *error = nullptr);

    /// Writes @p config when the file is missing; never overwrites an existing file.
    [[nodiscard]] FRI_API bool EnsureGraphicsConfigFile(const std::filesystem::path &path,
                                                const GraphicsConfig &config,
                                                std::string *error = nullptr);

    /// Maps Freya quality ordinals (0=Low … 3=Ultra, 4=Off) to JSON labels.
    [[nodiscard]] FRI_API std::string_view GraphicsQualityLabel(int quality);

    /// The foliage and wind part, for SceneRenderer::SetFoliageSettings.
    [[nodiscard]] FRI_API FoliageSettings MakeFoliageSettings(const GraphicsConfig &config);

    /// Applies project graphics settings to Freya before the device/window are built.
    FRI_API void ApplyGraphicsConfig(fra::EngineOptionsBuilder &builder, const GraphicsConfig &config);

} // namespace FRIGGA_NAMESPACE
