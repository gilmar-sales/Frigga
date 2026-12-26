#pragma once

#include "CommandHistory.hpp"

#include <Frigga/ECS/Components/TransformComponent.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <memory>
#include <vector>

/// Local TransformComponent edits made by one drag (gizmo, or a multi-selection moved together).
/// Each entry keeps the local pose before and after the drag. Undo and Redo write them back, and
/// resolve the handles through the remap, so an entity that an earlier undo re-created is still
/// found. Nothing is written unless every entry resolves.
class TransformCommand final: public ICommand
{
  public:
    struct Entry
    {
        fr::EntityHandle handle{};
        fg::TransformComponent before{};
        fg::TransformComponent after{};
    };

    /// Keeps only the entries whose local pose really changed. Returns nullptr when none did, so a
    /// click without movement adds nothing to the history.
    static std::unique_ptr<TransformCommand> Make(const skr::Arc<fr::Registry> &registry,
                                                  const skr::Arc<EntityRemap> &remap,
                                                  std::vector<Entry> entries);

    bool Undo() override;
    bool Redo() override;

  private:
    TransformCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                     std::vector<Entry> entries);

    bool apply(bool useBefore);

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<EntityRemap> mRemap;
    std::vector<Entry> mEntries;
};
