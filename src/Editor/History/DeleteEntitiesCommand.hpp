#pragma once

#include "CommandHistory.hpp"

#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/Scene/Scene.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

/// Deletion of one or more root subtrees. Each root is captured with SceneSerializer::SerializePrefab
/// before anything is destroyed and restored with InstantiatePrefab under its original parent.
///
/// Not preserved by undo (see test/Editor/CommandHistorySpec.cpp): entity ids, sibling order,
/// references from entities outside the subtree (they come back null), references from survivors
/// to the deleted entities (they keep the dead ids), identity of shared non-default materials,
/// which camera is the scene's main camera (the scene pointer is not re-pointed), the terrain
/// panel's own sculpt-undo stack, and runtime handles (physics, lights, audio), which are rebuilt.
///
/// Restored: every component of the entity and its descendants (built-in and user components),
/// including terrain with exact float heights, the children and their local transforms, the parent,
/// the editor layer and the prefab link. Camera primary/locked come back unless another camera
/// holds them by then; the current one wins.
///
/// Not undoable (deleted, but no command is pushed, and the reason is logged): a subtree whose
/// captured document the loader rejects, such as an animator without a model, and any root that
/// cannot be serialized.
class DeleteEntitiesCommand final: public ICommand
{
  public:
    /// Captures every live entity in @p roots, then destroys them all, as deleting always has.
    /// Returns the undo command when every captured root could be serialized and at least one
    /// entity was deleted. Otherwise returns nullptr: the entities are still deleted, they just
    /// cannot be undone, and the reason is logged.
    static std::unique_ptr<DeleteEntitiesCommand>
    Execute(const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
            const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
            const skr::Arc<EntityRemap> &remap, std::span<const fr::EntityHandle> roots);

    /// Same capture as Execute, but nothing is destroyed: the entities stay in place. Creation
    /// uses it, since undoing a creation is a delete. Returns nullptr like Execute when a root
    /// cannot be captured or none is alive.
    static std::unique_ptr<DeleteEntitiesCommand> Track(
        const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
        const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
        const skr::Arc<EntityRemap> &remap, std::span<const fr::EntityHandle> roots);

    bool Undo() override;
    bool Redo() override;

  private:
    /// What the scene layers and prefab links said about one entity when it was captured.
    struct CameraFlags
    {
        bool primary = false;
        bool locked  = false;
    };

    struct Node
    {
        std::string                name;
        std::optional<std::string> layer;
        std::optional<std::string> prefabSource;
        /// Taken from the live component: SerializePrefab clears these flags and stores terrain
        /// heights quantised to 16 bits, so the restored copy would differ.
        std::optional<CameraFlags>            camera;
        std::optional<fg::TerrainComponent> terrain;
    };

    struct Root
    {
        /// The entity this root currently answers to: the one captured, or the one destroyed by
        /// the latest Undo/Redo. Undo records handle -> restored handle in the remap.
        fr::EntityHandle handle {};
        /// Parent at capture time; fr::NullHandle for top-level entities.
        fr::EntityHandle parent {};
        /// SerializePrefab output.
        std::string json;
        /// The root first, then its descendants in SerializePrefab order.
        std::vector<Node> nodes;
    };

    /// Re-applies a node's layer, prefab link, camera flags and terrain on @p entity.
    void applyNode(fr::Entity entity, const Node &node);

    /// Captures every live handle into @p roots and records its entity in @p live. False when a
    /// root could not be captured.
    static bool captureRoots(fg::Scene &scene, fr::Registry &registry,
                             std::span<const fr::EntityHandle> handles,
                             const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
                             std::vector<Root> &roots, std::vector<fr::Entity> &live);

    /// Serializes @p entity and its subtree. Logs and returns nullopt when it cannot be captured.
    static std::optional<Root> Capture(fg::Scene &scene, fr::Registry &registry, fr::Entity entity,
                                       const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger);

    DeleteEntitiesCommand(skr::Arc<fg::Scene> scene, skr::Arc<fr::Registry> registry,
                          skr::Arc<skr::Logger<DeleteEntitiesCommand>> logger,
                          skr::Arc<EntityRemap> remap, std::vector<Root> roots);

    skr::Arc<fg::Scene>                          mScene;
    skr::Arc<fr::Registry>                       mRegistry;
    skr::Arc<skr::Logger<DeleteEntitiesCommand>> mLogger;
    skr::Arc<EntityRemap>                        mRemap;
    std::vector<Root>                            mRoots;
};
