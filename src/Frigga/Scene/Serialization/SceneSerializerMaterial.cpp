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

    /// Path for a material texture slot. The default material's textures are created by
    /// PrimitiveMeshFactory and never registered by path, so a duplicate of the default
    /// material would otherwise lose them: fall back to the known default resource path.
    std::optional<std::string> MaterialSlotPathOrNull(
        const skr::Arc<AssetRegistry> &assets, std::optional<fra::TextureHandle> slot,
        std::optional<fra::TextureHandle> defaultSlot, std::string_view defaultPath)
    {
        const auto id = FromTextureSlot(slot);
        if(auto path = TexturePathOrNull(assets, id))
        {
            return path;
        }
        if(id && id == FromTextureSlot(defaultSlot))
        {
            return std::string(defaultPath);
        }
        return std::nullopt;
    }

    SceneMaterialDto MaterialToDto(const skr::Arc<PrimitiveMeshFactory> &primitives,
                                   const skr::Arc<AssetRegistry> &assets,
                                   std::uint32_t materialId)
    {
        if(materialId == primitives->GetDefaultMaterial())
        {
            return SceneMaterialDto {.isDefault = true};
        }

        const auto info     = primitives->GetMaterialCreateInfo(materialId);
        const auto defaults = primitives->GetMaterialCreateInfo(primitives->GetDefaultMaterial());
        SceneMaterialDto dto {.isDefault = false};
        if(assets)
        {
            if(auto guid = assets->GetMaterialGuid(materialId); !guid.empty())
            {
                dto.guid = std::move(guid);
            }
        }
        dto.albedo = MaterialSlotPathOrNull(assets, info.albedo, defaults.albedo,
                                            PrimitiveMeshFactory::DefaultAlbedoTexturePath);
        dto.normal    = TexturePathOrNull(assets, FromTextureSlot(info.normal));
        dto.roughness =
            MaterialSlotPathOrNull(assets, info.roughness, defaults.roughness,
                                   PrimitiveMeshFactory::DefaultRoughnessTexturePath);
        dto.emissive  = TexturePathOrNull(assets, FromTextureSlot(info.emissive));
        dto.metalness = TexturePathOrNull(assets, FromTextureSlot(info.metalness));
        dto.occlusion = TexturePathOrNull(assets, FromTextureSlot(info.occlusion));
        dto.albedoFactor = std::vector<float> {info.albedoFactor.x, info.albedoFactor.y,
                                               info.albedoFactor.z, info.albedoFactor.w};
        dto.roughnessFactor = info.roughnessFactor;
        dto.metalnessFactor = info.metalnessFactor;
        if(const auto &emissive = info.emissiveFactor)
        {
            dto.emissiveFactor = std::vector<float> {emissive->x, emissive->y, emissive->z};
        }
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
        for(std::uint32_t slot = 0; slot < fra::kMaterialCustomParams; ++slot)
        {
            const auto &value = info.custom[slot];
            if(value.w == 0.f)
                continue;
            if(!dto.customParams)
                dto.customParams.emplace();
            dto.customParams->insert(dto.customParams->end(),
                                     {static_cast<float>(slot), value.x, value.y, value.z});
        }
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

    bool MaterialInfoFromDto(const skr::Arc<AssetRegistry> &assets,
                             const skr::Arc<skr::Logger<Scene>> &logger,
                             const SceneMaterialDto &dto, fg::MaterialCreateInfo &info)
    {
        auto loadSlot = [&](const std::optional<std::string> &path,
                            std::optional<fra::TextureHandle> &slot) {
            if(!path || path->empty())
            {
                return true;
            }
            std::uint32_t textureId = 0;
            if(!assets || !assets->TryGetTextureId(*path, textureId))
            {
                // A missing texture must not fail the whole scene: keep the material, without
                // this slot, and say so.
                logger->LogWarning("Material texture '{}' is missing; slot left empty", *path);
                return true;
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
                info.emissiveFactor = fra::Vec3 {v[0], v[1], v[2]};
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
        if(dto.customParams)
        {
            const auto &values = *dto.customParams;
            for(std::size_t i = 0; i + 3 < values.size(); i += 4)
            {
                const auto slot = values[i];
                if(slot >= 0.f && slot < static_cast<float>(fra::kMaterialCustomParams))
                {
                    info.custom[static_cast<std::size_t>(slot)] = {values[i + 1], values[i + 2],
                                                                   values[i + 3], 1.f};
                }
            }
        }
        return true;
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

        // Play/Stop: the material was never destroyed, so its live id still holds every
        // texture and factor, including ones that have no registered path (glTF submesh
        // textures, duplicated default textures). Rebuilding from paths would drop them.
        if(dto.runtimeMaterialId && AsMaterialHandle(*dto.runtimeMaterialId).IsValid())
        {
            outMaterial.materialId = *dto.runtimeMaterialId;
            return true;
        }

        // A guid names a listed or model-owned material. Resolving to it keeps the entity on
        // that material (library item or model submesh) instead of a copy built from values.
        if(dto.guid && assets)
        {
            if(const auto id = assets->FindMaterialByGuid(*dto.guid); id != 0)
            {
                outMaterial.materialId = id;
                return true;
            }
        }

        fg::MaterialCreateInfo info {};
        if(!MaterialInfoFromDto(assets, logger, dto, info))
        {
            return false;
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
