#pragma once

#include <Frigga/Export.hpp>

#include <Freya/Freya.hpp>

#include <cstdint>
#include <optional>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{
    /// Frigga-owned material record. Freya 0.70 no longer exposes a readable
    /// material description (its MaterialBuilder is write-only), so Frigga keeps
    /// the authoritative values here, mirrors them in the headless catalog, and
    /// pushes them into the MaterialPool through ApplyMaterialCreateInfo.
    struct FRI_API MaterialCreateInfo
    {
        std::optional<fra::TextureHandle> albedo;
        std::optional<fra::TextureHandle> normal;
        std::optional<fra::TextureHandle> roughness;
        std::optional<fra::TextureHandle> emissive;
        std::optional<fra::TextureHandle> metalness;
        std::optional<fra::TextureHandle> occlusion;

        fra::Vec4          albedoFactor { 1.f, 1.f, 1.f, 1.f };
        float              roughnessFactor    = 1.f;
        float              metalnessFactor    = 1.f;
        fra::Vec3          emissiveFactor { 1.f, 1.f, 1.f };
        float              aoFactor           = 1.f;
        float              alphaCutoff        = 0.f;
        fra::AlphaMode     alphaMode          = fra::AlphaMode::Opaque;
        float              clearcoat          = 0.f;
        float              clearcoatRoughness = 0.03f;
        float              transmission       = 0.f;
        float              ior                = 1.5f;
        fra::MaterialFlags flags              = fra::MaterialFlags::ReceiveShadow;
        std::uint32_t      techniqueId        = 0;
    };

    /// Writes every field of `info` into `builder` (Freya fills unset fields with defaults).
    FRI_API void ApplyMaterialCreateInfo(fra::MaterialBuilder &builder, const MaterialCreateInfo &info);
} // namespace FRIGGA_NAMESPACE
