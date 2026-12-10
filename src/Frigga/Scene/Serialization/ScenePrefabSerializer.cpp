#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    bool SceneSerializer::SerializePrefab(Scene &scene, fr::Entity root, std::string &outJson)
    {
        if(root == fr::NullEntity)
        {
            return false;
        }

        auto registry = scene.mEcsRegistry;
        if(!registry->HasComponent<NameComponent>(root))
        {
            scene.mLogger->LogError("Cannot serialize prefab: entity has no NameComponent");
            return false;
        }

        std::vector<fr::Entity> entities;
        entities.push_back(root);
        registry->ForEachDescendant(root, [&](fr::Entity entity) { entities.push_back(entity); });

        PrefabDocument document {};
        document.version = kSceneVersion;
        document.entities.reserve(entities.size());

        for(const auto entity : entities)
        {
            std::string name;
            registry->TryGetComponents<NameComponent>(
                entity, [&](NameComponent &component) { name = component.name; });
            if(name.empty())
            {
                name = "Entity";
            }
            auto dto = FillEntityDto(*registry, scene.mPrimitives, scene.mAssets,
                                       scene.mLogger, scene.mUserComponents, entity, name);
            dto.prefabSource.reset();
            if(dto.camera)
            {
                dto.camera->primary = false;
                dto.camera->locked  = false;
            }
            if(entity == root && dto.transform)
            {
                const auto world = TransformUtil::GetWorldPose(*registry, root);
                TransformComponent worldTransform {
                    .position = world.position,
                    .scale    = world.scale,
                    .rotation = world.rotation,
                };
                dto.transform = ToDto(worldTransform);
            }
            document.entities.push_back(std::move(dto));
        }

        AssignChildOfIndices(*registry, entities, document.entities);
        AssignEntityRefIndices(entities, document.entities);
        if(!document.entities.empty())
        {
            document.entities.front().childOf.reset();
        }

        std::string minified;
        if(const auto error = WriteJson(document, minified); error)
        {
            scene.mLogger->LogError("Failed to serialize prefab: {}",
                                    simdjson::error_message(error));
            return false;
        }
        outJson = PrettifyJson(minified);
        return true;
    }

    bool SceneSerializer::InstantiatePrefab(Scene &scene, std::string_view json, fr::Entity parent,
                                            fr::Entity &outRoot, std::string_view prefabSource)
    {
        outRoot = fr::NullEntity;
        const auto migrated = MigrateSceneJson(std::string(json));
        const simdjson::padded_string padded(migrated);
        PrefabDocument document {};
        if(const auto error = ReadJson(padded, document); error)
        {
            scene.mLogger->LogError("Failed to parse prefab: {}", simdjson::error_message(error));
            return false;
        }

        if(document.entities.empty())
        {
            scene.mLogger->LogError("Prefab has no entities");
            return false;
        }

        const auto savedEditor = scene.GetEditorCamera();
        const auto savedMain   = scene.mMainCameraEntity;

        SceneDocument sceneDocument {};
        sceneDocument.version      = document.version;
        sceneDocument.entities     = document.entities;
        sceneDocument.editorCamera = SceneEditorCameraDto {
            .transform  = ToDto(savedEditor.transform),
            .fovDegrees = savedEditor.fovDegrees,
            .nearPlane  = savedEditor.nearPlane,
            .farPlane   = savedEditor.farPlane,
        };

        std::string wrapped;
        if(const auto error = WriteJson(sceneDocument, wrapped); error)
        {
            scene.mLogger->LogError("Failed to wrap prefab for instantiate: {}",
                                    simdjson::error_message(error));
            return false;
        }

        std::unordered_set<fr::Entity> before;
        scene.mEcsRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) { before.insert(entity); });

        if(!Deserialize(scene, wrapped))
        {
            scene.mEditorCamera     = savedEditor;
            scene.mMainCameraEntity = savedMain;
            return false;
        }

        scene.mEditorCamera     = savedEditor;
        scene.mMainCameraEntity = savedMain;

        std::vector<fr::Entity> created;
        scene.mEcsRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) {
                if(!before.contains(entity))
                {
                    created.push_back(entity);
                }
            });

        if(created.empty())
        {
            scene.mLogger->LogError("Prefab instantiate produced no entities");
            return false;
        }

        std::vector<fr::Entity> roots;
        for(const auto entity : created)
        {
            const auto entityParent = scene.mEcsRegistry->GetParent(entity);
            if(entityParent == fr::NullEntity || before.contains(entityParent))
            {
                roots.push_back(entity);
            }
        }
        if(roots.empty())
        {
            roots.push_back(created.front());
        }

        outRoot = roots.front();
        if(parent != fr::NullEntity)
        {
            for(const auto root : roots)
            {
                if(!TransformUtil::Reparent(*scene.mEcsRegistry, root, parent, true))
                {
                    scene.mLogger->LogWarning("Failed to parent prefab instance under selection");
                }
            }
        }

        if(!prefabSource.empty())
        {
            const std::string source {prefabSource};
            if(scene.mEcsRegistry->HasComponent<PrefabComponent>(outRoot))
            {
                scene.mEcsRegistry->TryGetComponents<PrefabComponent>(
                    outRoot, [&](PrefabComponent &prefab) { prefab.source = source; });
            }
            else
            {
                scene.mEcsRegistry->AddComponents(outRoot, PrefabComponent {.source = source});
            }
        }

        scene.FlushEcs();
        return true;
    }

} // namespace FRIGGA_NAMESPACE
