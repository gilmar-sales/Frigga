#pragma once

#include "DeleteEntitiesCommand.hpp"

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <memory>
#include <span>

/// Creation of one or more root subtrees: a primitive, a model, a prefab instance, a duplicate.
/// The entities already exist when the command is made. Creation is the inverse of deletion, so
/// the work is DeleteEntitiesCommand's, swapped: Undo deletes the roots and keeps their state,
/// Redo restores that state. An undone creation therefore comes back with the edits made to it
/// before the undo.
class CreateEntitiesCommand final: public ICommand
{
  public:
    /// Returns nullptr when a root cannot be captured (the reason is logged); the entities then
    /// stay, just without an undo entry.
    static std::unique_ptr<CreateEntitiesCommand> Make(
        const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
        const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
        const skr::Arc<EntityRemap> &remap, std::span<const fr::EntityHandle> roots);

    bool Undo() override
    {
        return mDelete->Redo();
    }

    bool Redo() override
    {
        return mDelete->Undo();
    }

  private:
    explicit CreateEntitiesCommand(std::unique_ptr<DeleteEntitiesCommand> remove)
        : mDelete(std::move(remove))
    {
    }

    std::unique_ptr<DeleteEntitiesCommand> mDelete;
};
