#pragma once

#include "AnimatorCommand.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

/// ComponentTracker for animators: diffs the authored fields of the selected entities once the
/// interaction is over. Adding and removing the component is recorded too, since
/// ComponentTracker does not track it.
///
/// Headless: no ImGui. The caller says whether an interaction is in progress.
class AnimatorTracker
{
  public:
    /// Same contract as ComponentTracker::Update.
    [[nodiscard]] std::unique_ptr<AnimatorCommand>
    Update(const skr::Arc<fr::Registry> &registry, const skr::Arc<EntityRemap> &remap,
           std::span<const fr::EntityHandle> selection, std::uint64_t historyRevision,
           bool playing, bool interacting);

    /// Forgets the baseline; the next settled update starts from the current selection.
    void Reset();

  private:
    struct Baseline
    {
        fr::EntityHandle             handle {};
        std::optional<AnimatorState> state;
    };

    std::vector<Baseline> mBaseline;
    std::uint64_t         mRevision = 0;
    bool                  mValid    = false;
};
