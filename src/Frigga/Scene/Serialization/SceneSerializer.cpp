#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"
#include "SceneBlueprint.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    bool SceneSerializer::Serialize(Scene &scene, std::string &outJson, bool keepRuntimeMaterialIds)
    {
        SceneDocument document {};
        document.version = kSceneVersion;

        const auto &editorCamera = scene.GetEditorCamera();
        document.editorCamera    = SceneEditorCameraDto {
               .transform  = ToDto(editorCamera.transform),
               .fovDegrees = editorCamera.fovDegrees,
               .nearPlane  = editorCamera.nearPlane,
               .farPlane   = editorCamera.farPlane,
        };

        auto &layers = document.layers.emplace();
        for(const auto &layer : scene.GetLayers())
        {
            layers.push_back(
                {.name = layer.name, .visible = layer.visible, .locked = layer.locked});
        }

        auto registry = scene.mEcsRegistry;

        // Parents before children, siblings in Freyr's child order, so loading re-attaches
        // children (registry.SetParent appends) in the same order.
        std::vector<fr::Entity> named;
        registry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) { named.push_back(entity); });
        const std::unordered_set<fr::Entity> namedSet(named.begin(), named.end());

        std::vector<fr::Entity> serializedEntities;
        serializedEntities.reserve(named.size());
        for(const auto entity : named)
        {
            if(!namedSet.contains(registry->GetParent(entity)))
            {
                serializedEntities.push_back(entity);
                registry->ForEachDescendant(
                    entity, [&](fr::Entity e) { return namedSet.contains(e); },
                    [&](fr::Entity e) { serializedEntities.push_back(e); });
            }
        }

        for(const auto entity : serializedEntities)
        {
            registry->TryGetComponents<NameComponent>(entity, [&](NameComponent &name) {
                document.entities.push_back(FillEntityDto(
                    *registry, scene.mPrimitives, scene.mAssets, scene.mLogger,
                    scene.mUserComponents, entity, name.name, keepRuntimeMaterialIds));
            });
        }

        AssignChildOfIndices(*registry, serializedEntities, document.entities);
        AssignEntityRefIndices(serializedEntities, document.entities);

        std::string minified;
        if(const auto error = WriteJson(document, minified); error)
        {
            scene.mLogger->LogError("Failed to serialize scene: {}",
                                    simdjson::error_message(error));
            return false;
        }
        outJson = PrettifyJson(minified);

        return true;
    }

    bool SceneSerializer::Save(Scene &scene, const std::filesystem::path &path)
    {
        std::string json;
        if(!Serialize(scene, json))
        {
            return false;
        }

        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if(!file)
        {
            scene.mLogger->LogError("Failed to open scene file for writing: {}", path.string());
            return false;
        }

        file << json;
        if(!json.empty() && json.back() != '\n')
        {
            file << '\n';
        }

        if(!file)
        {
            scene.mLogger->LogError("Failed to write scene file: {}", path.string());
            return false;
        }

        scene.mLogger->LogInformation("Saved scene to {}", path.string());
        return true;
    }

    void SceneSerializer::Replace(Scene &scene, SceneBlueprint blueprint,
                                  std::filesystem::path path)
    {
        scene.ClearEntities();
        scene.mPath = std::move(path);
        Instantiate(scene, std::move(blueprint));
        scene.FlushEcs();
        scene.ClearRenderIsolation();
    }

    bool SceneSerializer::Load(Scene &scene, const std::filesystem::path &path)
    {
        simdjson::padded_string json;
        if(const auto error = simdjson::padded_string::load(path.string()).get(json); error)
        {
            scene.mLogger->LogError("Failed to read scene '{}': {}", path.string(),
                                    simdjson::error_message(error));
            return false;
        }

        if(!Deserialize(scene, std::string_view(json.data(), json.size())))
        {
            return false;
        }

        scene.mLogger->LogInformation("Loaded scene from {}", path.string());
        return true;
    }

} // namespace FRIGGA_NAMESPACE
