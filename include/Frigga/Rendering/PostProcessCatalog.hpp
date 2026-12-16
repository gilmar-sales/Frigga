#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/ECS/Components/PostProcessComponent.hpp"

#include <Freya/Advanced.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    struct FRI_API PostProcessPushState
    {
        float timeSec     = 0.0f;
        bool  reverseZ    = false;
        const PostProcessComponent *component = nullptr;
    };

    [[nodiscard]] FRI_API std::string PostProcessFragmentPath(PostProcessKind kind,
                                                      std::string_view customFragment);

    FRI_API void ConfigurePostProcessBuilder(fra::PostProcessBuilder &builder,
                                     std::string_view stageName,
                                     const PostProcessComponent &component);

    FRI_API void ApplyPostProcessPushConstants(fra::PostProcess &effect,
                                       const PostProcessPushState &state);

    FRI_API void SyncPostProcessMaterials(fra::PostProcess &effect,
                                  const PostProcessComponent &component);

} // namespace FRIGGA_NAMESPACE
