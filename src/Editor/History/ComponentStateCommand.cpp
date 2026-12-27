#include "ComponentStateCommand.hpp"

#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <utility>

ComponentStateCommand::ComponentStateCommand(skr::Arc<fg::Scene> scene,
                                             skr::Arc<fr::Registry> registry,
                                             skr::Arc<EntityRemap> remap,
                                             std::vector<ComponentChange> changes)
    : mScene(std::move(scene)), mRegistry(std::move(registry)), mRemap(std::move(remap)),
      mChanges(std::move(changes))
{
}

std::unique_ptr<ComponentStateCommand> ComponentStateCommand::Make(
    const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
    const skr::Arc<EntityRemap> &remap, std::vector<ComponentChange> changes)
{
    std::erase_if(changes,
                  [](const ComponentChange &change) { return change.before == change.after; });
    if(changes.empty())
    {
        return nullptr;
    }
    return std::unique_ptr<ComponentStateCommand>(
        new ComponentStateCommand(scene, registry, remap, std::move(changes)));
}

bool ComponentStateCommand::apply(bool useBefore)
{
    // Resolve everything first: a missing entity leaves the scene untouched.
    std::vector<fr::Entity> targets;
    targets.reserve(mChanges.size());
    for(const auto &change: mChanges)
    {
        const auto entity = mRemap->Resolve(*mRegistry, change.handle);
        if(!entity)
        {
            return false;
        }
        targets.push_back(*entity);
    }

    for(std::size_t i = 0; i < mChanges.size(); ++i)
    {
        const auto &change = mChanges[i];
        const auto &json   = useBefore ? change.before : change.after;
        const bool  ok     = json.empty() ? fg::SceneSerializer::RemoveComponent(
                                                *mScene, targets[i], change.kind)
                                          : fg::SceneSerializer::PasteComponent(
                                                *mScene, targets[i], json);
        if(!ok)
        {
            return false;
        }
    }
    fg::TransformUtil::Flush(*mRegistry);
    return true;
}

bool ComponentStateCommand::Undo()
{
    return apply(true);
}

bool ComponentStateCommand::Redo()
{
    return apply(false);
}
