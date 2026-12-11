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

        bool HasUnresolvedTexture(const fra::MaterialCreateInfo &info,
                                  const SceneMaterialDto &dto)
        {
            return SlotUnresolved(info.albedo, dto.albedo) ||
                   SlotUnresolved(info.normal, dto.normal) ||
                   SlotUnresolved(info.roughness, dto.roughness) ||
                   SlotUnresolved(info.emissive, dto.emissive) ||
                   SlotUnresolved(info.metalness, dto.metalness) ||
                   SlotUnresolved(info.occlusion, dto.occlusion);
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
                const auto guid = scene.mAssets->GetMaterialGuid(asset.materialId);
                if(guid.starts_with("model:"))
                {
                    continue;
                }
                const auto info = scene.mPrimitives->GetMaterialCreateInfo(asset.materialId);
                auto material   = MaterialToDto(scene.mPrimitives, scene.mAssets, asset.materialId);
                if(HasUnresolvedTexture(info, material))
                {
                    scene.mLogger->LogWarning(
                        "Material library: skipping '{}' (a texture has no asset path)",
                        asset.name);
                    continue;
                }
                library.materials.push_back(SceneMaterialLibraryEntryDto {
                    .name     = asset.name,
                    .guid     = guid,
                    .material = std::move(material),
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

        if(!scene.mAssets)
        {
            return false;
        }

        for(const auto &entry: library.materials)
        {
            fra::MaterialCreateInfo info {};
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
        }
        return true;
    }
} // namespace FRIGGA_NAMESPACE
