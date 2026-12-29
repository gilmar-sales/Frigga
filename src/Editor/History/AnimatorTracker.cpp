#include "AnimatorTracker.hpp"

#include <algorithm>

namespace
{
    std::optional<AnimatorState> Read(fr::Registry &registry, fr::Entity entity)
    {
        std::optional<AnimatorState> state;
        registry.TryGetComponents<fg::AnimatorComponent>(
            entity, [&](fg::AnimatorComponent &animator) {
                state = AnimatorState::Capture(animator);
            });
        return state;
    }
} // namespace

void AnimatorTracker::Reset()
{
    mBaseline.clear();
    mValid = false;
}

std::unique_ptr<AnimatorCommand> AnimatorTracker::Update(
    const skr::Arc<fr::Registry> &registry, const skr::Arc<EntityRemap> &remap,
    std::span<const fr::EntityHandle> selection, std::uint64_t historyRevision, bool playing,
    bool interacting)
{
    if(playing || !registry)
    {
        Reset();
        return nullptr;
    }

    const bool stale = !mValid || historyRevision != mRevision;
    if(stale)
    {
        mBaseline.clear();
        mRevision = historyRevision;
        mValid    = true;
    }
    else if(interacting)
    {
        return nullptr;
    }

    std::vector<AnimatorChange> changes;
    // Compare in place: the graph is only copied when something changed.
    for(auto &base: mBaseline)
    {
        const auto entity = registry->Resolve(base.handle);
        if(!entity)
        {
            continue;
        }
        bool present = false;
        bool same    = false;
        registry->TryGetComponents<fg::AnimatorComponent>(
            *entity, [&](fg::AnimatorComponent &animator) {
                present = true;
                same    = base.state && base.state->Matches(animator);
            });
        if(present ? same : !base.state)
        {
            continue;
        }
        auto now = Read(*registry, *entity);
        changes.push_back(
            AnimatorChange {.handle = base.handle, .before = std::move(base.state), .after = now});
        base.state = std::move(now);
    }

    std::erase_if(mBaseline, [&](const Baseline &base) {
        return std::ranges::find(selection, base.handle) == selection.end();
    });
    for(const auto handle: selection)
    {
        const bool known = std::ranges::any_of(
            mBaseline, [&](const Baseline &base) { return base.handle == handle; });
        if(known)
        {
            continue;
        }
        if(const auto entity = registry->Resolve(handle))
        {
            mBaseline.push_back(Baseline {.handle = handle, .state = Read(*registry, *entity)});
        }
    }

    return AnimatorCommand::Make(registry, remap, std::move(changes));
}
