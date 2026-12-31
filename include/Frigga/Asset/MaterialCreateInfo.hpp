#pragma once

#include <Frigga/Export.hpp>

#include <Freya/Freya.hpp>

#include <array>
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
        /// Unset: 1 with a metalness map, 0 without one.
        std::optional<float> metalnessFactor;
        /// Unset: white with an emissive map, black without one.
        std::optional<fra::Vec3> emissiveFactor;
        float              aoFactor           = 1.f;
        float              alphaCutoff        = 0.f;
        fra::AlphaMode     alphaMode          = fra::AlphaMode::Opaque;
        float              clearcoat          = 0.f;
        float              clearcoatRoughness = 0.03f;
        float              transmission       = 0.f;
        float              ior                = 1.5f;
        fra::MaterialFlags flags              = fra::MaterialFlags::ReceiveShadow;
        std::uint32_t      techniqueId        = 0;
        /// Shader graph parameters by Blackboard slot. w is 1 when xyz replaces the graph default.
        std::array<fra::Vec4, fra::kMaterialCustomParams> custom {};

        /// The metalness the renderer uses. With PackedMR the roughness map carries it.
        [[nodiscard]] float EffectiveMetalnessFactor() const
        {
            const bool mapped = fra::HasFlag(flags, fra::MaterialFlags::PackedMR)
                                    ? roughness.has_value()
                                    : metalness.has_value();
            return metalnessFactor.value_or(mapped ? 1.f : 0.f);
        }
        [[nodiscard]] fra::Vec3 EffectiveEmissiveFactor() const
        {
            const float value = emissive.has_value() ? 1.f : 0.f;
            return emissiveFactor.value_or(fra::Vec3 {value, value, value});
        }
    };

    /// One bit per editable value of a MaterialCreateInfo.
    namespace MaterialField
    {
        enum : std::uint32_t
        {
            Albedo             = 1u << 0,
            Normal             = 1u << 1,
            Roughness          = 1u << 2,
            Emissive           = 1u << 3,
            Metalness          = 1u << 4,
            Occlusion          = 1u << 5,
            AlbedoFactor       = 1u << 6,
            RoughnessFactor    = 1u << 7,
            MetalnessFactor    = 1u << 8,
            EmissiveFactor     = 1u << 9,
            AoFactor           = 1u << 10,
            AlphaCutoff        = 1u << 11,
            AlphaMode          = 1u << 12,
            Clearcoat          = 1u << 13,
            ClearcoatRoughness = 1u << 14,
            Transmission       = 1u << 15,
            Ior                = 1u << 16,
            Flags              = 1u << 17,
            TechniqueId        = 1u << 18,
            /// First of fra::kMaterialCustomParams consecutive bits, one per custom slot.
            Custom = 1u << 19,
            All    = (1u << 27) - 1,
        };
    } // namespace MaterialField

    /// The values a user changed on a model material. The importer owns everything else, and
    /// Frigga cannot read it back, so only these are saved and applied over each import.
    struct FRI_API MaterialEdit
    {
        MaterialCreateInfo values {};
        std::uint32_t      fields = 0; ///< MaterialField bits set in `values`.
    };

    /// MaterialField bits whose value differs between `a` and `b`.
    [[nodiscard]] FRI_API std::uint32_t ChangedMaterialFields(const MaterialCreateInfo &a,
                                                              const MaterialCreateInfo &b);
    /// Copies the `fields` of `from` into `to`.
    FRI_API void CopyMaterialFields(const MaterialCreateInfo &from, std::uint32_t fields,
                                    MaterialCreateInfo &to);
    /// `fields` plus the unset factors whose effective value differs between `before` and
    /// `after`, which a builder that already holds a value has to be told about.
    [[nodiscard]] FRI_API std::uint32_t DependentMaterialFields(const MaterialCreateInfo &before,
                                                                const MaterialCreateInfo &after,
                                                                std::uint32_t fields);
    /// Writes only the `fields` of `info` into `builder`.
    FRI_API void ApplyMaterialFields(fra::MaterialBuilder &builder, const MaterialCreateInfo &info,
                                     std::uint32_t fields);

    /// Writes every field of `info` into `builder` (Freya fills unset fields with defaults).
    FRI_API void ApplyMaterialCreateInfo(fra::MaterialBuilder &builder, const MaterialCreateInfo &info);
} // namespace FRIGGA_NAMESPACE
