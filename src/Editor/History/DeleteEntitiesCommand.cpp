#include "DeleteEntitiesCommand.hpp"

#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/PrefabComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Scene/SceneLayers.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <algorithm>

namespace
{
    /// Same name rule as SerializePrefab, so captured names line up with the document.
    std::string NameOf(fr::Registry &registry, fr::Entity entity)
    {
        std::string name;
        registry.TryGetComponents<fg::NameComponent>(
            entity, [&](fg::NameComponent &component) { name = component.name; });
        return name.empty() ? "Entity" : name;
    }

    /// Same traversal as SerializePrefab: the root, then ForEachDescendant order.
    std::vector<fr::Entity> SubtreeOf(fr::Registry &registry, fr::Entity root)
    {
        std::vector<fr::Entity> entities {root};
        registry.ForEachDescendant(root, [&](fr::Entity entity) { entities.push_back(entity); });
        return entities;
    }

    bool SceneHasLayer(const fg::Scene &scene, std::string_view name)
    {
        return std::ranges::any_of(scene.GetLayers(),
                                   [&](const fg::SceneLayer &layer) { return layer.name == name; });
    }

    template <typename Component>
    void SetOrAdd(fr::Registry &registry, fr::Entity entity, Component component,
                  auto &&assign)
    {
        if(registry.HasComponent<Component>(entity))
        {
            registry.TryGetComponents<Component>(
                entity, [&](Component &existing) { assign(existing); });
        }
        else
        {
            registry.AddComponents(entity, std::move(component));
        }
    }
} // namespace

DeleteEntitiesCommand::DeleteEntitiesCommand(skr::Arc<fg::Scene> scene,
                                             skr::Arc<fr::Registry> registry,
                                             skr::Arc<skr::Logger<DeleteEntitiesCommand>> logger,
                                             skr::Arc<EntityRemap> remap,
                                             std::vector<Root> roots) :
    mScene(std::move(scene)), mRegistry(std::move(registry)), mLogger(std::move(logger)),
    mRemap(std::move(remap)), mRoots(std::move(roots))
{
}

std::unique_ptr<DeleteEntitiesCommand> DeleteEntitiesCommand::Execute(
    const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
    const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
    const skr::Arc<EntityRemap> &remap, std::span<const fr::EntityHandle> handles)
{
    // Capture everything before destroying anything: the captures read the live subtrees.
    std::vector<Root> roots;
    std::vector<fr::Entity> live;
    const bool complete = captureRoots(*scene, *registry, handles, logger, roots, live);

    // Deleted even when a capture failed: the command is the only part that is skipped.
    for(const auto entity: live)
    {
        registry->DestroyEntity(entity);
    }
    fg::TransformUtil::Flush(*registry);

    if(!complete || roots.empty())
    {
        return nullptr;
    }
    return std::unique_ptr<DeleteEntitiesCommand>(
        new DeleteEntitiesCommand(scene, registry, logger, remap, std::move(roots)));
}

std::unique_ptr<DeleteEntitiesCommand> DeleteEntitiesCommand::Track(
    const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
    const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger, const skr::Arc<EntityRemap> &remap,
    std::span<const fr::EntityHandle> handles)
{
    std::vector<Root> roots;
    std::vector<fr::Entity> live;
    const bool complete = captureRoots(*scene, *registry, handles, logger, roots, live);
    if(!complete || roots.empty())
    {
        return nullptr;
    }
    return std::unique_ptr<DeleteEntitiesCommand>(
        new DeleteEntitiesCommand(scene, registry, logger, remap, std::move(roots)));
}

bool DeleteEntitiesCommand::captureRoots(fg::Scene &scene, fr::Registry &registry,
                                         std::span<const fr::EntityHandle> handles,
                                         const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
                                         std::vector<Root> &roots, std::vector<fr::Entity> &live)
{
    bool complete = true;
    for(const auto handle: handles)
    {
        const auto entity = registry.Resolve(handle);
        if(!entity)
        {
            continue;
        }
        live.push_back(*entity);

        auto root = Capture(scene, registry, *entity, logger);
        if(!root)
        {
            complete = false;
            continue;
        }
        roots.push_back(std::move(*root));
    }
    return complete;
}

std::optional<DeleteEntitiesCommand::Root>
DeleteEntitiesCommand::Capture(fg::Scene &scene, fr::Registry &registry, fr::Entity entity,
                               const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger)
{
    Root root;
    root.handle = registry.HandleOf(entity);
    // Logs the reason itself (no NameComponent, or a serialization error).
    if(!fg::SceneSerializer::SerializePrefab(scene, entity, root.json))
    {
        logger->LogError("Delete cannot be undone: an entity could not be serialized");
        return std::nullopt;
    }
    // Undo restores through the same loader. A document it rejects (an animator without a model,
    // for one) would delete the entity with no way back, so check it now, before anything is
    // destroyed. The probe instance is removed again at once.
    fr::Entity probe = fr::NullEntity;
    if(!fg::SceneSerializer::InstantiatePrefab(scene, root.json, fr::NullEntity, probe))
    {
        logger->LogError("Delete cannot be undone: the entity's captured state would not restore");
        return std::nullopt;
    }
    registry.DestroyEntity(probe);
    fg::TransformUtil::Flush(registry);

    const auto parent = registry.GetParent(entity);
    root.parent       = parent == fr::NullEntity ? fr::NullHandle : registry.HandleOf(parent);
    for(const auto entry: SubtreeOf(registry, entity))
    {
        Node node {.name = NameOf(registry, entry)};
        registry.TryGetComponents<fg::LayerComponent>(entry, [&](fg::LayerComponent &layer) {
            if(!layer.layer.empty())
            {
                node.layer = layer.layer;
            }
        });
        registry.TryGetComponents<fg::PrefabComponent>(entry, [&](fg::PrefabComponent &prefab) {
            if(!prefab.source.empty())
            {
                node.prefabSource = prefab.source;
            }
        });
        registry.TryGetComponents<fg::CameraComponent>(entry, [&](fg::CameraComponent &camera) {
            node.camera = CameraFlags {.primary = camera.primary, .locked = camera.locked};
        });
        registry.TryGetComponents<fg::TerrainComponent>(entry, [&](fg::TerrainComponent &terrain) {
            node.terrain = terrain;
        });
        root.nodes.push_back(std::move(node));
    }
    return root;
}

void DeleteEntitiesCommand::applyNode(fr::Entity entity, const Node &node)
{
    if(node.layer)
    {
        if(SceneHasLayer(*mScene, *node.layer))
        {
            SetOrAdd(*mRegistry, entity, fg::LayerComponent {.layer = *node.layer},
                     [&](fg::LayerComponent &existing) { existing.layer = *node.layer; });
        }
        else
        {
            mLogger->LogWarning("Undo delete: layer '{}' no longer exists; '{}' was restored "
                                "without it",
                                *node.layer, node.name);
        }
    }
    if(node.prefabSource)
    {
        SetOrAdd(*mRegistry, entity, fg::PrefabComponent {.source = *node.prefabSource},
                 [&](fg::PrefabComponent &existing) { existing.source = *node.prefabSource; });
    }
    if(node.terrain)
    {
        // Runtime state is rebuilt by the systems; everything else comes back as it was.
        fg::TerrainComponent terrain = *node.terrain;
        terrain.body                 = {};
        terrain.cursor               = {};
        SetOrAdd(*mRegistry, entity, terrain,
                 [&](fg::TerrainComponent &existing) { existing = terrain; });
    }
    if(node.camera)
    {
        // A camera that became primary or locked meanwhile keeps it: the current one wins.
        bool otherPrimary = false;
        bool otherLocked  = false;
        mRegistry->CreateMutation()->Each([&](fr::Entity other, fg::CameraComponent &camera) {
            if(other != entity)
            {
                otherPrimary = otherPrimary || camera.primary;
                otherLocked  = otherLocked || camera.locked;
            }
        });
        mRegistry->TryGetComponents<fg::CameraComponent>(entity, [&](fg::CameraComponent &camera) {
            camera.primary = node.camera->primary && !otherPrimary;
            camera.locked  = node.camera->locked && !otherLocked;
        });
    }
}

bool DeleteEntitiesCommand::Undo()
{
    // Resolve every parent before creating anything, so a failure leaves the scene untouched.
    std::vector<fr::Entity> parents;
    parents.reserve(mRoots.size());
    for(const auto &root: mRoots)
    {
        if(root.parent == fr::NullHandle)
        {
            parents.push_back(fr::NullEntity);
            continue;
        }
        const auto parent = mRemap->Resolve(*mRegistry, root.parent);
        if(!parent)
        {
            mLogger->LogError("Cannot undo delete: its parent no longer exists in the scene");
            return false;
        }
        parents.push_back(*parent);
    }

    std::vector<fr::Entity> created;
    created.reserve(mRoots.size());
    for(std::size_t i = 0; i < mRoots.size(); ++i)
    {
        fr::Entity entity = fr::NullEntity;
        if(!fg::SceneSerializer::InstantiatePrefab(*mScene, mRoots[i].json, parents[i], entity))
        {
            // All or nothing: take back the roots already restored.
            for(const auto done: created)
            {
                mRegistry->DestroyEntity(done);
            }
            fg::TransformUtil::Flush(*mRegistry);
            mLogger->LogError("Cannot undo delete: a prefab could not be restored");
            return false;
        }
        created.push_back(entity);
    }

    for(std::size_t i = 0; i < mRoots.size(); ++i)
    {
        auto &root = mRoots[i];
        const auto entity = created[i];

        // InstantiatePrefab keeps the subtree's order, but the match is only trusted when the
        // names agree; otherwise only the root's own layer and prefab link are restored.
        std::vector<fr::Entity> actual = SubtreeOf(*mRegistry, entity);
        bool matches = actual.size() == root.nodes.size();
        for(std::size_t j = 0; matches && j < actual.size(); ++j)
        {
            matches = NameOf(*mRegistry, actual[j]) == root.nodes[j].name;
        }
        if(!matches)
        {
            mLogger->LogWarning("Undo delete: descendants do not match their capture; their "
                                "layer and prefab links were not restored");
        }
        const auto count = matches ? actual.size() : std::size_t {1};
        for(std::size_t j = 0; j < count; ++j)
        {
            applyNode(actual[j], root.nodes[j]);
        }

        mRemap->Record(root.handle, mRegistry->HandleOf(entity));
        root.handle = mRegistry->HandleOf(entity);
    }
    fg::TransformUtil::Flush(*mRegistry);
    return true;
}

bool DeleteEntitiesCommand::Redo()
{
    // Capture the state as it is now, so edits made since the undo are kept. Nothing is destroyed
    // unless every root captures.
    std::vector<Root> fresh;
    std::vector<fr::Entity> current;
    fresh.reserve(mRoots.size());
    for(const auto &root: mRoots)
    {
        const auto entity = mRemap->Resolve(*mRegistry, root.handle);
        if(!entity)
        {
            mLogger->LogError("Cannot redo delete: the entity no longer exists in the scene");
            return false;
        }
        auto captured = Capture(*mScene, *mRegistry, *entity, mLogger);
        if(!captured)
        {
            mLogger->LogError("Cannot redo delete: nothing was deleted");
            return false;
        }
        fresh.push_back(std::move(*captured));
        current.push_back(*entity);
    }

    for(const auto entity: current)
    {
        mRegistry->DestroyEntity(entity);
    }
    fg::TransformUtil::Flush(*mRegistry);

    for(std::size_t i = 0; i < mRoots.size(); ++i)
    {
        // The handle stays the destroyed one: the next Undo records it as re-created.
        mRoots[i] = std::move(fresh[i]);
    }
    return true;
}
