#pragma once

#include <Frigga/Macro.hpp>
#include <Frigga/Serialization/FormatVersionProject.hpp>

#include <cstdint>

namespace FRIGGA_NAMESPACE::FormatVersion
{
    inline constexpr std::uint32_t Scene                = 23;
    inline constexpr std::uint32_t Prefab = Scene;
    inline constexpr std::uint32_t Material             = 5;
    inline constexpr std::uint32_t AssetManifest = 2;
    inline constexpr std::uint32_t ClipEventSidecar = 1;
    inline constexpr std::uint32_t AnimationMaskSidecar = 1;
    inline constexpr std::uint32_t RuntimeProject = 1;
    inline constexpr std::uint32_t AudioBank = 2;
    inline constexpr std::uint32_t AudioMixer = 1;
    inline constexpr std::uint32_t SdkAbi               = 30;
} // namespace FRIGGA_NAMESPACE::FormatVersion
