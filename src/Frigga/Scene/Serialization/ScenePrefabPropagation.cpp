#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    namespace
    {
        constexpr std::string_view kPropagated[] = {"mesh", "material", "rigidBody", "character"};

        /// One component of @p dto as a clipboard document; empty when the entity lacks it.
        std::string ComponentJson(const SceneEntityDto &dto, std::string_view kind)
        {
            ComponentClipboardDocument document {};
            document.kind = std::string(kind);
            if(kind == "mesh")
                document.mesh = dto.mesh;
            else if(kind == "material")
                document.material = dto.material;
            else if(kind == "character")
                document.character = dto.character;
            else
                document.rigidBody = dto.rigidBody;
            if(!document.mesh && !document.material && !document.rigidBody && !document.character)
                return {};

            std::string json;
            if(WriteJson(document, json))
                return {};
            return json;
        }

        /// Fills the optional fields, so that a file which omits a default compares equal to
        /// the live component, and drops the ids that do not describe how it looks.
        void Normalize(SceneEntityDto &dto)
        {
            if(dto.mesh)
            {
                dto.mesh->index       = dto.mesh->index.value_or(0);
                dto.mesh->castShadows = dto.mesh->castShadows.value_or(true);
            }
            if(dto.material)
            {
                dto.material->guid.reset();
                dto.material->runtimeMaterialId.reset();
            }
            if(dto.rigidBody)
            {
                auto &body    = *dto.rigidBody;
                body.isSensor = body.isSensor.value_or(false);
                if(body.halfExtents.empty())
                    body.halfExtents = {0.5f, 0.5f, 0.5f};
                if(body.centerOffset.empty())
                    body.centerOffset = {0.0f, 0.0f, 0.0f};
            }
        }
    } // namespace

    std::size_t SceneSerializer::PropagatePrefab(Scene &scene, std::string_view prefabSource,
                                                 std::string_view previousJson,
                                                 std::string_view currentJson, fr::Entity saved)
    {
        const auto readRoot = [&](std::string_view json, SceneEntityDto &out) {
            const auto migrated = MigrateSceneJson(std::string(json));
            const simdjson::padded_string padded(migrated);
            PrefabDocument document {};
            if(ReadJson(padded, document) || document.entities.empty())
                return false;
            out = std::move(document.entities.front());
            return true;
        };

        SceneEntityDto previous {};
        SceneEntityDto current {};
        if(!readRoot(previousJson, previous) || !readRoot(currentJson, current))
        {
            scene.mLogger->LogWarning("Prefab '{}': instances not updated (unreadable prefab)",
                                      std::string(prefabSource));
            return 0;
        }

        auto registry = scene.mEcsRegistry;
        scene.FlushEcs();
        std::vector<fr::Entity> instances;
        registry->CreateMutation()->Each([&](fr::Entity entity, PrefabComponent &prefab) {
            if(entity != saved && prefab.source == prefabSource)
                instances.push_back(entity);
        });

        auto oldLook = previous;
        auto newLook = current;
        Normalize(oldLook);
        Normalize(newLook);

        std::size_t updated = 0;
        for(const auto entity : instances)
        {
            auto live = FillEntityDto(*registry, scene.mPrimitives, scene.mAssets, scene.mLogger,
                                      scene.mUserComponents, entity, "instance");
            Normalize(live);

            bool changed = false;
            for(const auto kind : kPropagated)
            {
                const auto before = ComponentJson(oldLook, kind);
                // Untouched by this save, or edited on the instance itself: keep it.
                if(before == ComponentJson(newLook, kind) || ComponentJson(live, kind) != before)
                    continue;

                const auto after = ComponentJson(current, kind);
                if(!after.empty())
                {
                    changed = PasteComponent(scene, entity, after) || changed;
                }
                else if(kind == "rigidBody")
                {
                    // A character keeps its CharacterComponent: Play rebuilds the capsule.
                    registry->RemoveComponents<RigidBodyComponent>(entity);
                    scene.FlushEcs();
                    changed = true;
                }
                else if(kind == "character")
                {
                    registry->RemoveComponents<CharacterComponent>(entity);
                    scene.FlushEcs();
                    changed = true;
                }
            }
            updated += changed ? 1 : 0;
        }
        return updated;
    }
} // namespace FRIGGA_NAMESPACE
