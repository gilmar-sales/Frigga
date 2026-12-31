#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"

#include <filesystem>
#include <fstream>
#include <system_error>

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    namespace
    {
        /// A texture slot that is set but was not given a path cannot be written to the library.
        bool SlotUnresolved(const std::optional<fra::TextureHandle> &slot,
                            const std::optional<std::string> &path)
        {
            return FromTextureSlot(slot).has_value() && !path.has_value();
        }

        bool HasUnresolvedTexture(const fg::MaterialCreateInfo &info,
                                  const SceneMaterialDto &dto)
        {
            return SlotUnresolved(info.albedo, dto.albedo) ||
                   SlotUnresolved(info.normal, dto.normal) ||
                   SlotUnresolved(info.roughness, dto.roughness) ||
                   SlotUnresolved(info.emissive, dto.emissive) ||
                   SlotUnresolved(info.metalness, dto.metalness) ||
                   SlotUnresolved(info.occlusion, dto.occlusion);
        }

        /// Writes only the changed values. An empty texture path means the slot was cleared.
        SceneMaterialDto EditToDto(const skr::Arc<AssetRegistry> &assets, const MaterialEdit &edit)
        {
            const auto &info = edit.values;
            const auto has   = [&edit](std::uint32_t field) { return (edit.fields & field) != 0; };
            const auto slot  = [&](std::uint32_t field,
                                  const std::optional<fra::TextureHandle> &texture)
                -> std::optional<std::string> {
                if(!has(field))
                {
                    return std::nullopt;
                }
                const auto id = FromTextureSlot(texture);
                return id ? TexturePathOrNull(assets, id) : std::string {};
            };

            SceneMaterialDto dto {.isDefault = false};
            dto.albedo    = slot(MaterialField::Albedo, info.albedo);
            dto.normal    = slot(MaterialField::Normal, info.normal);
            dto.roughness = slot(MaterialField::Roughness, info.roughness);
            dto.emissive  = slot(MaterialField::Emissive, info.emissive);
            dto.metalness = slot(MaterialField::Metalness, info.metalness);
            dto.occlusion = slot(MaterialField::Occlusion, info.occlusion);
            if(has(MaterialField::AlbedoFactor))
                dto.albedoFactor = std::vector<float> {info.albedoFactor.x, info.albedoFactor.y,
                                                       info.albedoFactor.z, info.albedoFactor.w};
            if(has(MaterialField::EmissiveFactor) && info.emissiveFactor)
                dto.emissiveFactor = std::vector<float> {
                    info.emissiveFactor->x, info.emissiveFactor->y, info.emissiveFactor->z};
            if(has(MaterialField::RoughnessFactor)) dto.roughnessFactor = info.roughnessFactor;
            if(has(MaterialField::MetalnessFactor)) dto.metalnessFactor = info.metalnessFactor;
            if(has(MaterialField::AoFactor)) dto.aoFactor = info.aoFactor;
            if(has(MaterialField::AlphaCutoff)) dto.alphaCutoff = info.alphaCutoff;
            if(has(MaterialField::Clearcoat)) dto.clearcoat = info.clearcoat;
            if(has(MaterialField::ClearcoatRoughness))
                dto.clearcoatRoughness = info.clearcoatRoughness;
            if(has(MaterialField::Transmission)) dto.transmission = info.transmission;
            if(has(MaterialField::Ior)) dto.ior = info.ior;
            if(has(MaterialField::TechniqueId)) dto.techniqueId = info.techniqueId;
            for(std::uint32_t index = 0; index < fra::kMaterialCustomParams; ++index)
            {
                const auto &value = info.custom[index];
                if(!has(MaterialField::Custom << index) || value.w == 0.f)
                    continue;
                if(!dto.customParams)
                    dto.customParams.emplace();
                dto.customParams->insert(dto.customParams->end(),
                                         {static_cast<float>(index), value.x, value.y, value.z});
            }
            if(has(MaterialField::AlphaMode))
                dto.alphaMode = info.alphaMode == fra::AlphaMode::Mask    ? "mask"
                                : info.alphaMode == fra::AlphaMode::Blend ? "blend"
                                                                          : "opaque";
            if(has(MaterialField::Flags))
            {
                dto.unlit       = fra::HasFlag(info.flags, fra::MaterialFlags::Unlit);
                dto.doubleSided = fra::HasFlag(info.flags, fra::MaterialFlags::DoubleSided);
                dto.receiveShadows = fra::HasFlag(info.flags, fra::MaterialFlags::ReceiveShadow);
                dto.packedMetallicRoughness =
                    fra::HasFlag(info.flags, fra::MaterialFlags::PackedMR);
            }
            return dto;
        }

        MaterialEdit EditFromDto(const skr::Arc<AssetRegistry> &assets,
                                 const skr::Arc<skr::Logger<Scene>> &logger,
                                 const SceneMaterialDto &dto)
        {
            MaterialEdit edit {};
            (void)MaterialInfoFromDto(assets, logger, dto, edit.values);
            const auto mark = [&edit](bool present, std::uint32_t field) {
                if(present)
                {
                    edit.fields |= field;
                }
            };
            // A texture that is missing on disk leaves the imported one alone.
            const auto markSlot = [&mark](const std::optional<std::string> &path,
                                          const std::optional<fra::TextureHandle> &texture,
                                          std::uint32_t field) {
                mark(path && (path->empty() || texture), field);
            };
            markSlot(dto.albedo, edit.values.albedo, MaterialField::Albedo);
            markSlot(dto.normal, edit.values.normal, MaterialField::Normal);
            markSlot(dto.roughness, edit.values.roughness, MaterialField::Roughness);
            markSlot(dto.emissive, edit.values.emissive, MaterialField::Emissive);
            markSlot(dto.metalness, edit.values.metalness, MaterialField::Metalness);
            markSlot(dto.occlusion, edit.values.occlusion, MaterialField::Occlusion);
            mark(dto.albedoFactor.has_value(), MaterialField::AlbedoFactor);
            mark(dto.emissiveFactor.has_value(), MaterialField::EmissiveFactor);
            mark(dto.roughnessFactor.has_value(), MaterialField::RoughnessFactor);
            mark(dto.metalnessFactor.has_value(), MaterialField::MetalnessFactor);
            mark(dto.aoFactor.has_value(), MaterialField::AoFactor);
            mark(dto.alphaCutoff.has_value(), MaterialField::AlphaCutoff);
            mark(dto.alphaMode.has_value(), MaterialField::AlphaMode);
            mark(dto.clearcoat.has_value(), MaterialField::Clearcoat);
            mark(dto.clearcoatRoughness.has_value(), MaterialField::ClearcoatRoughness);
            mark(dto.transmission.has_value(), MaterialField::Transmission);
            mark(dto.ior.has_value(), MaterialField::Ior);
            mark(dto.unlit.has_value(), MaterialField::Flags);
            mark(dto.techniqueId.has_value(), MaterialField::TechniqueId);
            for(std::uint32_t index = 0; index < fra::kMaterialCustomParams; ++index)
            {
                mark(edit.values.custom[index].w != 0.f, MaterialField::Custom << index);
            }
            return edit;
        }
    } // namespace

    bool SceneSerializer::SaveMaterialLibrary(Scene &scene, const std::filesystem::path &path)
    {
        SceneMaterialLibraryDto library {};
        library.version = FormatVersion::Material;

        if(scene.mAssets)
        {
            const auto defaultMaterial = scene.mPrimitives->GetDefaultMaterial();
            for(const auto &asset: scene.mAssets->GetMaterials())
            {
                if(asset.materialId == defaultMaterial)
                {
                    continue;
                }
                // Model submesh materials belong to their model, which recreates them on import.
                // Only the user's changes to them are saved, below.
                const auto guid = scene.mAssets->GetMaterialGuid(asset.materialId);
                if(guid.starts_with("model:"))
                {
                    continue;
                }
                const auto info = scene.mPrimitives->GetMaterialCreateInfo(asset.materialId);
                const auto source = scene.mAssets->MaterialModelSource(asset.materialId);
                if(!source.empty())
                {
                    const MaterialEdit edit{info,
                                            scene.mAssets->MaterialOverrides(asset.materialId)};
                    library.materials.push_back(SceneMaterialLibraryEntryDto{
                        .name        = asset.name,
                        .guid        = guid,
                        .material    = EditToDto(scene.mAssets, edit),
                        .modelSource = source,
                    });
                    continue;
                }
                auto material   = MaterialToDto(scene.mPrimitives, scene.mAssets, asset.materialId);
                if(HasUnresolvedTexture(info, material))
                {
                    scene.mLogger->LogWarning(
                        "Material library: skipping '{}' (a texture has no asset path)",
                        asset.name);
                    continue;
                }
                library.materials.push_back(SceneMaterialLibraryEntryDto{
                    .name       = asset.name,
                    .guid       = guid,
                    .material   = std::move(material),
                    .parentGuid = scene.mAssets->GetMaterialGuid(
                        scene.mAssets->MaterialParent(asset.materialId)),
                    .overrides = scene.mAssets->MaterialOverrides(asset.materialId),
                });
            }

            for(const auto &[guid, edit]: scene.mAssets->GetMaterialEdits())
            {
                library.materials.push_back(SceneMaterialLibraryEntryDto {
                    .name     = guid,
                    .guid     = guid,
                    .material = EditToDto(scene.mAssets, edit),
                });
            }
        }

        std::string json;
        if(const auto error = WriteJson(library, json); error)
        {
            scene.mLogger->LogError("Failed to serialize material library: {}",
                                    simdjson::error_message(error));
            return false;
        }

        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if(!file)
        {
            scene.mLogger->LogError("Failed to open material library for writing: {}",
                                    path.string());
            return false;
        }
        file << json << '\n';
        if(!file)
        {
            scene.mLogger->LogError("Failed to write material library: {}", path.string());
            return false;
        }
        return true;
    }

    bool SceneSerializer::LoadMaterialLibrary(Scene &scene, const std::filesystem::path &path)
    {
        std::error_code ec;
        if(!std::filesystem::exists(path, ec))
        {
            return true;
        }

        simdjson::padded_string padded;
        if(const auto error = simdjson::padded_string::load(path.string()).get(padded); error)
        {
            scene.mLogger->LogError("Failed to read material library: {}", path.string());
            return false;
        }

        SceneMaterialLibraryDto library {};
        if(const auto error = ReadJson(padded, library); error)
        {
            scene.mLogger->LogError("Failed to parse material library {}: {}", path.string(),
                                    simdjson::error_message(error));
            return false;
        }

        if(!scene.mAssets || library.version > FormatVersion::Material)
        {
            return false;
        }

        if(library.version < kMappedFactorsLibraryVersion)
        {
            for(auto &entry: library.materials)
            {
                // A model edit holds only what changed: a missing path keeps the imported map.
                if(!entry.guid.starts_with("model:") && entry.modelSource.empty())
                {
                    DropUnmappedFactors(entry.material);
                }
            }
        }

        // Legacy libraries have only snapshots. Resolve links after all GUIDs are known.
        std::vector<std::pair<std::uint32_t, const SceneMaterialLibraryEntryDto *>> instances;
        for(const auto &entry: library.materials)
        {
            if(entry.guid.starts_with("model:"))
            {
                // Apply model edits only after copies have captured their original maps.
                continue;
            }
            if(library.version >= 3 && !entry.modelSource.empty())
            {
                const auto edit = EditFromDto(scene.mAssets, scene.mLogger, entry.material);
                const auto id =
                    scene.mAssets->RestoreModelMaterialCopy(entry.modelSource, edit, entry.name);
                if(!id)
                {
                    scene.mLogger->LogWarning("Invalid model source for '{}'", entry.name);
                    continue;
                }
                if(!entry.guid.empty())
                {
                    scene.mAssets->SetMaterialGuid(id, entry.guid);
                }
                continue;
            }
            fg::MaterialCreateInfo info {};
            if(!MaterialInfoFromDto(scene.mAssets, scene.mLogger, entry.material, info))
            {
                scene.mLogger->LogWarning("Material library: skipping '{}' (texture missing)",
                                          entry.name);
                continue;
            }
            // Listed and unshared, so the material stays editable in the library. The saved guid
            // keeps scenes that reference it resolving to this material.
            const auto id = scene.mAssets->CreateMaterial(info, entry.name);
            if(!entry.guid.empty())
            {
                scene.mAssets->SetMaterialGuid(id, entry.guid);
            }
            if(library.version >= 3 && !entry.parentGuid.empty())
            {
                instances.emplace_back(id, &entry);
            }
        }
        for(const auto &entry: library.materials)
        {
            if(entry.guid.starts_with("model:"))
            {
                scene.mAssets->SetMaterialEdit(
                    entry.guid, EditFromDto(scene.mAssets, scene.mLogger, entry.material));
            }
        }
        for(const auto &[id, entry]: instances)
        {
            const auto parent = scene.mAssets->FindMaterialByGuid(entry->parentGuid);
            if(!parent || !scene.mAssets->SetMaterialParent(id, parent, entry->overrides))
            {
                scene.mLogger->LogWarning(
                    "Material library: invalid parent for '{}', keeping snapshot", entry->name);
            }
        }
        return true;
    }
} // namespace FRIGGA_NAMESPACE
