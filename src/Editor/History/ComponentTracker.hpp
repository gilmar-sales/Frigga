#pragma once

#include "CommandHistory.hpp"
#include "ComponentStateCommand.hpp"

#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Scene/Scene.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

/// Records component edits without instrumenting each widget. It keeps a baseline of every
/// selected entity's components (as CopyComponent JSON) and, once the interaction is over, diffs
/// the live state against it. The result is one ComponentStateCommand for everything that changed.
///
/// Tracked: the built-in kinds listed in ComponentTracker.cpp and every user component. Not
/// tracked here: camera (primary and locked affect other entities), material (shared ids),
/// animator (AnimatorTracker: its clip time moves during an Edit preview), terrain (its own
/// history), layer and prefab links. Transform is tracked too; the gizmo's TransformCommand is pushed through the
/// same history, which makes the baseline stale, so the next update rebuilds it instead of
/// recording the drag a second time.
///
/// Headless: no ImGui. The caller says whether an interaction is in progress.
class ComponentTracker
{
  public:
    /// Called once per editor update. Returns the command for the edits since the last settled
    /// update, or nullptr. Nothing is recorded while @p playing, while @p interacting (a drag, an
    /// open text field), or when the history or the selection changed under the baseline; in
    /// those cases the baseline is rebuilt or kept for later, so no edit is recorded twice.
    [[nodiscard]] std::unique_ptr<ComponentStateCommand>
    Update(const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
           const skr::Arc<fg::UserComponentRegistry> &userComponents,
           const skr::Arc<EntityRemap> &remap, std::span<const fr::EntityHandle> selection,
           std::uint64_t historyRevision, bool playing, bool interacting);

    /// Forgets the baseline; the next settled update starts from the current selection.
    void Reset();

  private:
    using Components = std::vector<std::pair<std::string, std::string>>;

    struct Baseline
    {
        fr::EntityHandle handle {};
        Components       components;
    };

    std::vector<Baseline> mBaseline;
    std::uint64_t         mRevision = 0;
    bool                  mValid    = false;
};
