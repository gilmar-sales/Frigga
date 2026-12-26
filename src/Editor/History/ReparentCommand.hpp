#pragma once

#include "CommandHistory.hpp"

#include <Frigga/ECS/Components/TransformComponent.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <memory>
#include <string>
#include <vector>

/// Parent, local pose and layer of entities moved in the Hierarchy (drag and drop). Undo puts
/// each entity back under its old parent, with its old local pose and layer. Parents are kept as
/// handles and resolved through the remap, so a parent that an earlier undo re-created is found.
/// Nothing is changed unless every entry can be restored.
class ReparentCommand final: public ICommand
{
  public:
    struct Pose
    {
        /// fr::NullHandle for a top-level entity.
        fr::EntityHandle parent{};
        fg::TransformComponent local{};
        /// "" when the entity is in no layer.
        std::string layer;
    };

    struct Entry
    {
        fr::EntityHandle handle{};
        Pose before{};
        Pose after{};
    };

    /// The current parent, local pose and layer of @p entity.
    [[nodiscard]] static Pose Capture(fr::Registry &registry, fr::Entity entity);

    /// Keeps only the entries whose pose changed. nullptr when none did.
    static std::unique_ptr<ReparentCommand> Make(const skr::Arc<fr::Registry> &registry,
                                                 const skr::Arc<EntityRemap> &remap,
                                                 std::vector<Entry> entries);

    bool Undo() override;
    bool Redo() override;

  private:
    ReparentCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                    std::vector<Entry> entries);

    bool apply(bool useBefore);

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<EntityRemap> mRemap;
    std::vector<Entry> mEntries;
};
