#pragma once

#include <Frigga/Export.hpp>

#include <Freyr/Freyr.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    inline constexpr std::string_view kEcsLayoutFileName      = "ecs.json";
    inline constexpr std::string_view kSimulationPipelineName = "Simulation";
    inline constexpr std::string_view kMainPipelineName       = "Main";
    inline constexpr std::string_view kDefaultEcsPipelineName = kMainPipelineName;
    inline constexpr std::string_view kRenderPipelineName     = "Render";
    /// Created by fr::FreyrExtension::WithHierarchyPropagation; always enabled, right before Render.
    inline constexpr std::string_view kHierarchyPipelineName  = "HierarchyPropagation";
    inline constexpr float            kSimulationRateHz       = 60.0f;

    struct FRI_API EcsPipelineLayout
    {
        std::string              name;
        float                    hz      = 0.0f;
        bool                     enabled = true;
        std::vector<std::string> systems;
    };

    struct FRI_API EcsLayout
    {
        int64_t                       version = 1;
        std::string                   defaultPipeline {kDefaultEcsPipelineName};
        std::vector<EcsPipelineLayout> pipelines;
    };

    struct FRI_API EcsLayoutApplyResult
    {
        bool ok                   = false;
        bool addedModuleSystems   = false;
        std::string error;
    };

    [[nodiscard]] FRI_API std::string ShortTypeLabel(std::string_view full);
    [[nodiscard]] FRI_API bool        IsBuiltinPipelineName(std::string_view name);
    [[nodiscard]] FRI_API bool        IsEngineSystemLabel(std::string_view label);
    [[nodiscard]] FRI_API const char *EngineSystemBuiltinPipeline(std::string_view label);
    FRI_API void                      EnforceBuiltinGameLoop(fr::Registry &registry);

    [[nodiscard]] FRI_API float StoredRateToHz(float storedRate);
    [[nodiscard]] FRI_API EcsLayout CaptureEcsLayout(fr::Registry &registry);

    FRI_API EcsLayoutApplyResult ApplyEcsLayout(fr::Registry &registry, const EcsLayout &layout);

    [[nodiscard]] FRI_API bool ParseEcsLayout(std::string_view json, EcsLayout &out, std::string *error = nullptr);
    [[nodiscard]] FRI_API bool SerializeEcsLayout(const EcsLayout &layout, std::string &outJson,
                                          std::string *error = nullptr);
    [[nodiscard]] FRI_API bool LoadEcsLayoutFile(const std::filesystem::path &path, EcsLayout &out,
                                         std::string *error = nullptr);
    [[nodiscard]] FRI_API bool SaveEcsLayoutFile(const std::filesystem::path &path, const EcsLayout &layout,
                                         std::string *error = nullptr);

    /// Load ecs.json if present, apply, and rewrite the file when new plugin systems appeared.
    /// Missing file: capture live runtime (after plugin attach) and write it.
    FRI_API EcsLayoutApplyResult SyncEcsLayoutFile(fr::Registry &registry, const std::filesystem::path &path);

} // namespace FRIGGA_NAMESPACE
