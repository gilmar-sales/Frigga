#pragma once

#include "CommandHistory.hpp"

#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/// Material assignment to one entity (drag or library, see
/// ResourcesLayer::assignMaterialToSelection).
/// Only the material id changes, so the shared material stays the same object. An empty `before`
/// means the entity had no MaterialComponent; undo removes the one that the assignment added.
class MaterialAssignCommand final: public ICommand
{
  public:
    /// nullptr when the id does not change.
    static std::unique_ptr<MaterialAssignCommand> Make(const skr::Arc<fr::Registry> &registry,
                                                       const skr::Arc<EntityRemap> &remap,
                                                       fr::EntityHandle entity,
                                                       std::optional<std::uint32_t> before,
                                                       std::uint32_t after);

    bool Undo() override;
    bool Redo() override;

  private:
    MaterialAssignCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                          fr::EntityHandle entity, std::optional<std::uint32_t> before,
                          std::uint32_t after);

    bool apply(std::optional<std::uint32_t> id);

    skr::Arc<fr::Registry>        mRegistry;
    skr::Arc<EntityRemap>         mRemap;
    fr::EntityHandle              mEntity;
    std::optional<std::uint32_t>  mBefore;
    std::uint32_t                 mAfter = 0;
};

/// The LayerComponent of one entity before and after a layer change. An empty optional means no
/// LayerComponent.
struct LayerChange
{
    fr::EntityHandle            entity {};
    std::optional<std::string>  before;
    std::optional<std::string>  after;
};

/// Layer assignment, creation and removal, as one entry. The changes are captured by diffing every
/// LayerComponent before and after the step, so a removed layer's entities are covered too.
class LayerAssignCommand final: public ICommand
{
  public:
    /// Drops the changes that did not change. nullptr when none is left.
    static std::unique_ptr<LayerAssignCommand> Make(const skr::Arc<fr::Registry> &registry,
                                                    const skr::Arc<EntityRemap> &remap,
                                                    std::vector<LayerChange> changes);

    bool Undo() override;
    bool Redo() override;

  private:
    LayerAssignCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                       std::vector<LayerChange> changes);

    bool apply(bool useBefore);

    skr::Arc<fr::Registry>   mRegistry;
    skr::Arc<EntityRemap>    mRemap;
    std::vector<LayerChange> mChanges;
};
