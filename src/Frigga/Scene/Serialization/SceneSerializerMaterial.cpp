#include "SceneSerializerInternal.hpp"
#include "SceneSerializerIncludes.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    std::optional<std::string> TexturePathOrNull(const skr::Arc<AssetRegistry> &assets,
                                                 std::optional<std::uint32_t> textureId)
    {
        if(!textureId || !assets)
        {
            return std::nullopt;
        }
        std::string path;
        if(!assets->TryGetTexturePath(*textureId, path))
        {
            return std::nullopt;
        }
        return path;
    }

    /// JSON stores only fontId. Value may be a GUID or (after migration) a legacy path.
    /// Returns the stable FontAsset.assetId to keep on the component.
    /// @p fallbackFont is DefaultBillboardFontId() cached once per
    /// Serialize/Deserialize call (it walks the font catalog).
    std::string ResolveBillboardFontId(const skr::Arc<AssetRegistry> &assets,
                                       const SceneBillboardTextDto &textDto,
                                       const std::string &fallbackFont)
    {
        if(!textDto.fontId || textDto.fontId->empty())
        {
            return assets ? fallbackFont : std::string {};
        }

        const auto &raw = *textDto.fontId;
        if(assets)
        {
            if(assets->FindFontById(raw))
            {
                return raw;
            }

            // Migrated pre-v7 path still sitting in the fontId field.
            std::string id;
            if(assets->TryGetFontId(raw, id))
            {
                return id;
            }
            if(assets->LoadFont(raw) && assets->TryGetFontId(raw, id))
            {
                return id;
            }

            return assets ? fallbackFont : raw;
        }
        return raw;
    }

    SceneMaterialDto MaterialToDto(const skr::Arc<PrimitiveMeshFactory> &primitives,
                                   const skr::Arc<AssetRegistry> &assets,
                                   std::uint32_t materialId)
    {
        if(materialId == primitives->GetDefaultMaterial())
        {
            return SceneMaterialDto {.isDefault = true};
        }

        const auto info = primitives->GetMaterialCreateInfo(materialId);
        SceneMaterialDto dto {.isDefault = false};
        dto.albedo    = TexturePathOrNull(assets, FromTextureSlot(info.albedo));
        dto.normal    = TexturePathOrNull(assets, FromTextureSlot(info.normal));
        dto.roughness = TexturePathOrNull(assets, FromTextureSlot(info.roughness));
        dto.emissive  = TexturePathOrNull(assets, FromTextureSlot(info.emissive));
        dto.metalness = TexturePathOrNull(assets, FromTextureSlot(info.metalness));
        dto.occlusion = TexturePathOrNull(assets, FromTextureSlot(info.occlusion));
        dto.albedoFactor = std::vector<float> {info.albedoFactor.x, info.albedoFactor.y,
                                               info.albedoFactor.z, info.albedoFactor.w};
        dto.roughnessFactor = info.roughnessFactor;
        dto.metalnessFactor = info.metalnessFactor;
        dto.emissiveFactor =
            std::vector<float> {info.emissiveFactor.x, info.emissiveFactor.y,
                                info.emissiveFactor.z};
        dto.aoFactor     = info.aoFactor;
        dto.alphaCutoff  = info.alphaCutoff;
        dto.clearcoat    = info.clearcoat;
        dto.clearcoatRoughness = info.clearcoatRoughness;
        dto.transmission       = info.transmission;
        dto.ior                = info.ior;
        dto.unlit          = fra::HasFlag(info.flags, fra::MaterialFlags::Unlit);
        dto.doubleSided    = fra::HasFlag(info.flags, fra::MaterialFlags::DoubleSided);
        dto.receiveShadows = fra::HasFlag(info.flags, fra::MaterialFlags::ReceiveShadow);
        dto.packedMetallicRoughness = fra::HasFlag(info.flags, fra::MaterialFlags::PackedMR);
        dto.techniqueId             = info.techniqueId;
        switch(info.alphaMode)
        {
        case fra::AlphaMode::Mask:
            dto.alphaMode = "mask";
            break;
        case fra::AlphaMode::Blend:
            dto.alphaMode = "blend";
            break;
        case fra::AlphaMode::Opaque:
        default:
            dto.alphaMode = "opaque";
            break;
        }
        return dto;
    }

    bool MaterialFromDto(const skr::Arc<PrimitiveMeshFactory> &primitives,
                         const skr::Arc<AssetRegistry> &assets,
                         const skr::Arc<skr::Logger<Scene>> &logger,
                         const SceneMaterialDto &dto, MaterialComponent &outMaterial)
    {
        if(dto.isDefault)
        {
            outMaterial.materialId = primitives->GetDefaultMaterial();
            return true;
        }

        fra::MaterialCreateInfo info {};
        auto loadSlot = [&](const std::optional<std::string> &path,
                            std::optional<fra::TextureHandle> &slot) {
            if(!path || path->empty())
            {
                return true;
            }
            std::uint32_t textureId = 0;
            if(!assets || !assets->TryGetTextureId(*path, textureId))
            {
                logger->LogError("Failed to load material texture '{}'", *path);
                return false;
            }
            slot = AsTextureHandle(textureId);
            return true;
        };

        if(!loadSlot(dto.albedo, info.albedo) || !loadSlot(dto.normal, info.normal) ||
           !loadSlot(dto.roughness, info.roughness) || !loadSlot(dto.emissive, info.emissive) ||
           !loadSlot(dto.metalness, info.metalness) || !loadSlot(dto.occlusion, info.occlusion))
        {
            return false;
        }

        if(dto.albedoFactor)
        {
            const auto &v = *dto.albedoFactor;
            if(v.size() == 3)
            {
                info.albedoFactor = {v[0], v[1], v[2], 1.0f};
            }
            else if(v.size() >= 4)
            {
                info.albedoFactor = {v[0], v[1], v[2], v[3]};
            }
        }
        if(dto.emissiveFactor)
        {
            const auto &v = *dto.emissiveFactor;
            if(v.size() >= 3)
            {
                info.emissiveFactor = {v[0], v[1], v[2]};
            }
        }
        if(dto.roughnessFactor)
        {
            info.roughnessFactor = *dto.roughnessFactor;
        }
        if(dto.metalnessFactor)
        {
            info.metalnessFactor = *dto.metalnessFactor;
        }
        if(dto.aoFactor)
        {
            info.aoFactor = *dto.aoFactor;
        }
        if(dto.alphaCutoff)
        {
            info.alphaCutoff = *dto.alphaCutoff;
        }
        if(dto.alphaMode)
        {
            if(*dto.alphaMode == "mask")
            {
                info.alphaMode = fra::AlphaMode::Mask;
            }
            else if(*dto.alphaMode == "blend")
            {
                info.alphaMode = fra::AlphaMode::Blend;
            }
            else
            {
                info.alphaMode = fra::AlphaMode::Opaque;
            }
        }
        if(dto.clearcoat)
        {
            info.clearcoat = *dto.clearcoat;
        }
        if(dto.clearcoatRoughness)
        {
            info.clearcoatRoughness = *dto.clearcoatRoughness;
        }
        if(dto.transmission)
        {
            info.transmission = *dto.transmission;
        }
        if(dto.ior)
        {
            info.ior = *dto.ior;
        }
        if(dto.unlit)
        {
            fra::SetFlag(info.flags, fra::MaterialFlags::Unlit, *dto.unlit);
        }
        if(dto.doubleSided)
        {
            fra::SetFlag(info.flags, fra::MaterialFlags::DoubleSided, *dto.doubleSided);
        }
        if(dto.receiveShadows)
        {
            fra::SetFlag(info.flags, fra::MaterialFlags::ReceiveShadow, *dto.receiveShadows);
        }
        if(dto.packedMetallicRoughness)
        {
            fra::SetFlag(info.flags, fra::MaterialFlags::PackedMR, *dto.packedMetallicRoughness);
        }
        if(dto.techniqueId)
        {
            info.techniqueId = *dto.techniqueId;
        }

        if(assets)
        {
            outMaterial.materialId = assets->GetOrCreateSharedMaterial(info);
        }
        else
        {
            outMaterial.materialId = primitives->CreateMaterial(info);
        }
        return true;
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
