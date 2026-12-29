#include "AnimatorCommand.hpp"

#include <Frigga/ECS/TransformUtil.hpp>

#include <algorithm>

AnimatorState AnimatorState::Capture(const fg::AnimatorComponent &animator)
{
    return AnimatorState {
        .modelSource       = animator.modelSource,
        .clipName          = animator.clipName,
        .speed             = animator.speed,
        .loop              = animator.loop,
        .useGpu            = animator.useGpu,
        .previewInEdit     = animator.previewInEdit,
        .useAnimGraph      = animator.useAnimGraph,
        .animGraph         = animator.animGraph,
        .footstepEventPath = animator.footstepEventPath,
        .clipEventRoutes   = animator.clipEventRoutes,
        .routeClipEvents   = animator.routeClipEvents,
    };
}

bool AnimatorState::Matches(const fg::AnimatorComponent &animator) const
{
    return modelSource == animator.modelSource && useAnimGraph == animator.useAnimGraph &&
           (useAnimGraph || clipName == animator.clipName) && speed == animator.speed &&
           loop == animator.loop && useGpu == animator.useGpu &&
           previewInEdit == animator.previewInEdit &&
           footstepEventPath == animator.footstepEventPath &&
           clipEventRoutes == animator.clipEventRoutes &&
           routeClipEvents == animator.routeClipEvents && animGraph == animator.animGraph;
}

void AnimatorState::Apply(fg::AnimatorComponent &animator) const
{
    if(animator.modelSource != modelSource || (!useAnimGraph && animator.clipName != clipName))
    {
        animator.timeSec      = 0.0f;
        animator.clipTimePrev = 0.0f;
    }
    animator.modelSource = modelSource;
    if(!useAnimGraph)
    {
        animator.clipName = clipName;
    }
    animator.speed             = speed;
    animator.loop              = loop;
    animator.useGpu            = useGpu;
    animator.previewInEdit     = previewInEdit;
    animator.useAnimGraph      = useAnimGraph;
    animator.animGraph         = animGraph;
    animator.footstepEventPath = footstepEventPath;
    animator.clipEventRoutes   = clipEventRoutes;
    animator.routeClipEvents   = routeClipEvents;
}

AnimatorCommand::AnimatorCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                                 std::vector<AnimatorChange> changes)
    : mRegistry(std::move(registry)), mRemap(std::move(remap)), mChanges(std::move(changes))
{
}

std::unique_ptr<AnimatorCommand> AnimatorCommand::Make(const skr::Arc<fr::Registry> &registry,
                                                       const skr::Arc<EntityRemap> &remap,
                                                       std::vector<AnimatorChange> changes)
{
    if(changes.empty())
    {
        return nullptr;
    }
    return std::unique_ptr<AnimatorCommand>(
        new AnimatorCommand(registry, remap, std::move(changes)));
}

bool AnimatorCommand::apply(bool undo)
{
    std::vector<fr::Entity> targets;
    targets.reserve(mChanges.size());
    for(const auto &change: mChanges)
    {
        const auto entity     = mRemap->Resolve(*mRegistry, change.handle);
        const auto &expected  = undo ? change.after : change.before;
        if(!entity ||
           mRegistry->HasComponent<fg::AnimatorComponent>(*entity) != expected.has_value())
        {
            return false;
        }
        targets.push_back(*entity);
    }

    for(std::size_t i = 0; i < mChanges.size(); ++i)
    {
        const auto &change = mChanges[i];
        const auto &target = undo ? change.before : change.after;
        const bool  exists = (undo ? change.after : change.before).has_value();
        if(!target)
        {
            mRegistry->RemoveComponent<fg::AnimatorComponent>(targets[i]);
        }
        else if(!exists)
        {
            fg::AnimatorComponent animator {};
            target->Apply(animator);
            mRegistry->AddComponents(targets[i], std::move(animator));
        }
        else
        {
            mRegistry->TryGetComponents<fg::AnimatorComponent>(
                targets[i], [&](fg::AnimatorComponent &animator) { target->Apply(animator); });
        }
    }
    fg::TransformUtil::Flush(*mRegistry);
    return true;
}

bool AnimatorCommand::Undo()
{
    return apply(true);
}

bool AnimatorCommand::Redo()
{
    return apply(false);
}

ClipEventsCommand::ClipEventsCommand(Writer writer, Events before, Events after)
    : mWriter(std::move(writer)), mBefore(std::move(before)), mAfter(std::move(after))
{
}

bool ClipEventsCommand::Same(const Events &left, const Events &right)
{
    return std::ranges::equal(left, right, [](const auto &a, const auto &b) {
        return a.name == b.name && a.timeSec == b.timeSec;
    });
}

std::unique_ptr<ClipEventsCommand> ClipEventsCommand::Make(Writer writer, Events before,
                                                           Events after)
{
    if(!writer || Same(before, after))
    {
        return nullptr;
    }
    return std::unique_ptr<ClipEventsCommand>(
        new ClipEventsCommand(std::move(writer), std::move(before), std::move(after)));
}

bool ClipEventsCommand::Undo()
{
    return mWriter(mBefore);
}

bool ClipEventsCommand::Redo()
{
    return mWriter(mAfter);
}
