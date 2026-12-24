#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    namespace
    {
        std::string NameOf(fr::Registry &registry, fr::Entity entity)
        {
            std::string result;
            registry.TryGetComponents<NameComponent>(
                entity, [&](NameComponent &name) { result = name.name; });
            return result.empty() ? "Entity" : result;
        }

        /// "Enemy (3)" -> "Enemy"; names without a numeric suffix are returned unchanged.
        std::string_view StripCopySuffix(std::string_view name)
        {
            const auto open = name.rfind(" (");
            if(open == std::string_view::npos || open == 0 || !name.ends_with(')'))
            {
                return name;
            }
            const auto digits = name.substr(open + 2, name.size() - open - 3);
            const bool numeric =
                !digits.empty() &&
                digits.find_first_not_of("0123456789") == std::string_view::npos;
            return numeric ? name.substr(0, open) : name;
        }

        std::string UniqueSiblingName(fr::Registry &registry, fr::Entity source)
        {
            const auto parent = registry.GetParent(source);
            std::unordered_set<std::string> taken;
            registry.CreateMutation()->Each([&](fr::Entity entity, NameComponent &name) {
                if(registry.GetParent(entity) == parent)
                {
                    taken.insert(name.name);
                }
            });

            const auto name = NameOf(registry, source);
            const std::string base {StripCopySuffix(name)};
            for(int suffix = 1;; ++suffix)
            {
                auto candidate = base + " (" + std::to_string(suffix) + ")";
                if(!taken.contains(candidate))
                {
                    return candidate;
                }
            }
        }
    } // namespace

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
            // Layers belong to the scene, not to the asset.
            dto.editorLayer.reset();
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

    bool SceneSerializer::DuplicateEntity(Scene &scene, fr::Entity source, fr::Entity &outRoot)
    {
        outRoot       = fr::NullEntity;
        auto registry = scene.mEcsRegistry;
        if(source == fr::NullEntity || !registry->IsAlive(source) ||
           !registry->HasComponent<NameComponent>(source))
        {
            scene.mLogger->LogError("Cannot duplicate entity: it is not a live named entity");
            return false;
        }

        std::vector<fr::Entity> entities {source};
        registry->ForEachDescendant(source,
                                    [&](fr::Entity entity) { entities.push_back(entity); });

        PrefabDocument document {};
        document.version = kSceneVersion;
        document.entities.reserve(entities.size());
        for(const auto entity : entities)
        {
            const auto name =
                entity == source ? UniqueSiblingName(*registry, source) : NameOf(*registry, entity);
            // Live material ids: the copy shares materials, including ones without a path.
            auto dto = FillEntityDto(*registry, scene.mPrimitives, scene.mAssets, scene.mLogger,
                                     scene.mUserComponents, entity, name, true);
            if(dto.camera)
            {
                dto.camera->primary = false;
                dto.camera->locked  = false;
            }
            document.entities.push_back(std::move(dto));
        }

        AssignChildOfIndices(*registry, entities, document.entities);
        AssignEntityRefIndices(entities, document.entities, true);

        std::string json;
        if(const auto error = WriteJson(document, json); error)
        {
            scene.mLogger->LogError("Failed to duplicate entity: {}",
                                    simdjson::error_message(error));
            return false;
        }

        const auto parent = registry->GetParent(source);
        if(!InstantiatePrefab(scene, json, fr::NullEntity, outRoot))
        {
            return false;
        }

        // The copied pose is already local to the parent, so it must not be converted.
        if(parent != fr::NullEntity)
        {
            if(!TransformUtil::Reparent(*registry, outRoot, parent, false))
            {
                scene.mLogger->LogWarning("Failed to parent the duplicated entity");
            }
            scene.FlushEcs();
        }
        return true;
    }

} // namespace FRIGGA_NAMESPACE
