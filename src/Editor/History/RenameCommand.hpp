#pragma once

#include "CommandHistory.hpp"

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <memory>
#include <string>

/// Name change of one entity. Undo and Redo resolve the entity through the remap, like the other
/// commands; they fail when it no longer exists.
class RenameCommand final: public ICommand
{
  public:
    /// nullptr when the name does not change.
    static std::unique_ptr<RenameCommand> Make(const skr::Arc<fr::Registry> &registry,
                                               const skr::Arc<EntityRemap> &remap,
                                               fr::EntityHandle entity, std::string before,
                                               std::string after);

    bool Undo() override;
    bool Redo() override;

  private:
    RenameCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                  fr::EntityHandle entity, std::string before, std::string after);

    bool apply(const std::string &name);

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<EntityRemap> mRemap;
    fr::EntityHandle mEntity;
    std::string mBefore;
    std::string mAfter;
};
