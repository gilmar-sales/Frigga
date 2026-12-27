#pragma once

#include "CommandHistory.hpp"

#include <Frigga/Scene/Scene.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <memory>
#include <string>
#include <vector>

/// The state of one component on one entity before and after an edit. The JSON comes from
/// SceneSerializer::CopyComponent; an empty string means the component was absent.
struct ComponentChange
{
    fr::EntityHandle handle {};
    std::string      kind;
    std::string      before;
    std::string      after;
};

/// Component edits made by one user action (inspector fields, add/remove component, paste): one
/// entry for all of them. Undo and Redo write the captured JSON back through
/// SceneSerializer::PasteComponent, or remove the component when its side was absent. Handles are
/// resolved through the remap first, so nothing is written unless every entity resolves.
class ComponentStateCommand final: public ICommand
{
  public:
    /// Drops the changes whose JSON did not change. Returns nullptr when none is left.
    static std::unique_ptr<ComponentStateCommand> Make(const skr::Arc<fg::Scene> &scene,
                                                       const skr::Arc<fr::Registry> &registry,
                                                       const skr::Arc<EntityRemap> &remap,
                                                       std::vector<ComponentChange> changes);

    bool Undo() override;
    bool Redo() override;

  private:
    ComponentStateCommand(skr::Arc<fg::Scene> scene, skr::Arc<fr::Registry> registry,
                          skr::Arc<EntityRemap> remap, std::vector<ComponentChange> changes);

    bool apply(bool useBefore);

    skr::Arc<fg::Scene>    mScene;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<EntityRemap>  mRemap;
    std::vector<ComponentChange> mChanges;
};
