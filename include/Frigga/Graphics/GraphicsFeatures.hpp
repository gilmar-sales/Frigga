#pragma once

#include <Freya/WindowOptions.hpp>
#include <Frigga/Macro.hpp>

#include <algorithm>

namespace FRIGGA_NAMESPACE::GraphicsFeatures
{
    /// Builds Freya's nested settings structs from a GraphicsConfig or the Editor's
    /// GraphicsPreferences. Both carry the same field names, so one template serves them.

    template <typename G> [[nodiscard]] fra::FogSettings FogOf(const G &g)
    {
        fra::FogSettings fog;
        fog.density       = static_cast<float>(g.fogDensity);
        fog.heightFalloff = static_cast<float>(g.fogHeightFalloff);
        fog.baseHeight    = static_cast<float>(g.fogBaseHeight);
        fog.distanceStart = static_cast<float>(g.fogDistanceStart);
        fog.sunInScatter  = static_cast<float>(g.fogSunInScatter);
        fog.color         = fra::Vec3(static_cast<float>(g.fogColorR),
                                      static_cast<float>(g.fogColorG),
                                      static_cast<float>(g.fogColorB));
        fog.skyFadeStart = static_cast<float>(g.fogSkyFadeStart);
        fog.skyFadeEnd   = static_cast<float>(g.fogSkyFadeEnd);
        return fog;
    }

    template <typename G>
    [[nodiscard]] fra::VolumetricFogSettings VolumetricFogOf(const G &g)
    {
        fra::VolumetricFogSettings fog;
        fog.density         = static_cast<float>(g.volFogDensity);
        fog.heightFalloff   = static_cast<float>(g.volFogHeightFalloff);
        fog.baseHeight      = static_cast<float>(g.volFogBaseHeight);
        fog.maxDistance     = static_cast<float>(g.volFogMaxDistance);
        fog.anisotropy      = static_cast<float>(g.volFogAnisotropy);
        fog.sunStrength     = static_cast<float>(g.volFogSunStrength);
        fog.ambientStrength = static_cast<float>(g.volFogAmbientStrength);
        fog.ambientColor    = fra::Vec3(static_cast<float>(g.volFogAmbientR),
                                        static_cast<float>(g.volFogAmbientG),
                                        static_cast<float>(g.volFogAmbientB));
        return fog;
    }

    template <typename G> [[nodiscard]] fra::SsrSettings SsrOf(const G &g)
    {
        fra::SsrSettings ssr;
        ssr.maxRoughness = static_cast<float>(g.ssrMaxRoughness);
        ssr.maxDistance  = static_cast<float>(g.ssrMaxDistance);
        ssr.maxSteps     = static_cast<std::uint32_t>(std::max(1, g.ssrMaxSteps));
        return ssr;
    }

    template <typename G> [[nodiscard]] fra::VsmSettings VsmOf(const G &g)
    {
        fra::VsmSettings vsm;
        vsm.physicalPages   = static_cast<std::uint32_t>(std::max(64, g.vsmPhysicalPages));
        vsm.resolutionScale = static_cast<float>(g.vsmResolutionScale);
        vsm.localTexelScale = static_cast<float>(g.vsmLocalTexelScale);
        vsm.maxLocalViews   = static_cast<std::uint32_t>(std::max(0, g.vsmMaxLocalViews));
        vsm.filter          = static_cast<fra::VsmFilter>(std::clamp(g.vsmFilter, 0, 2));
        return vsm;
    }
} // namespace FRIGGA_NAMESPACE::GraphicsFeatures
