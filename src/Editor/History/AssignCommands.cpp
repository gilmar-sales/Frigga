#include "AssignCommands.hpp"

#include <Frigga/ECS/TransformUtil.hpp>

#include <algorithm>
#include <utility>

MaterialAssignCommand::MaterialAssignCommand(skr::Arc<fr::Registry> registry,
                                             skr::Arc<EntityRemap> remap, fr::EntityHandle entity,
                                             std::optional<std::uint32_t> before,
                                             std::uint32_t after)
    : mRegistry(std::move(registry)), mRemap(std::move(remap)), mEntity(entity), mBefore(before),
      mAfter(after)
{
}

std::unique_ptr<MaterialAssignCommand> MaterialAssignCommand::Make(
    const skr::Arc<fr::Registry> &registry, const skr::Arc<EntityRemap> &remap,
    fr::EntityHandle entity, std::optional<std::uint32_t> before, std::uint32_t after)
{
    if(before && *before == after)
    {
        return nullptr;
    }
    return std::unique_ptr<MaterialAssignCommand>(
        new MaterialAssignCommand(registry, remap, entity, before, after));
}

bool MaterialAssignCommand::apply(std::optional<std::uint32_t> id)
{
    const auto entity = mRemap->Resolve(*mRegistry, mEntity);
    if(!entity)
    {
        return false;
    }
    const bool has = mRegistry->HasComponent<fg::MaterialComponent>(*entity);
    if(!id)
    {
        if(has)
        {
            mRegistry->RemoveComponents<fg::MaterialComponent>(*entity);
        }
    }
    else if(has)
    {
        mRegistry->TryGetComponents<fg::MaterialComponent>(
            *entity, [&](fg::MaterialComponent &material) { material.materialId = *id; });
    }
    else
    {
        mRegistry->AddComponents(*entity, fg::MaterialComponent {.materialId = *id});
    }
    fg::TransformUtil::Flush(*mRegistry);
    return true;
}

bool MaterialAssignCommand::Undo()
{
    return apply(mBefore);
}

bool MaterialAssignCommand::Redo()
{
    return apply(mAfter);
}

LayerAssignCommand::LayerAssignCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                                       std::vector<LayerChange> changes)
    : mRegistry(std::move(registry)), mRemap(std::move(remap)), mChanges(std::move(changes))
{
}

std::unique_ptr<LayerAssignCommand> LayerAssignCommand::Make(
    const skr::Arc<fr::Registry> &registry, const skr::Arc<EntityRemap> &remap,
    std::vector<LayerChange> changes)
{
    std::erase_if(changes,
                  [](const LayerChange &change) { return change.before == change.after; });
    if(changes.empty())
    {
        return nullptr;
    }
    return std::unique_ptr<LayerAssignCommand>(
        new LayerAssignCommand(registry, remap, std::move(changes)));
}

bool LayerAssignCommand::apply(bool useBefore)
{
    // Resolve everything first: a missing entity leaves the scene untouched.
    std::vector<fr::Entity> targets;
    targets.reserve(mChanges.size());
    for(const auto &change: mChanges)
    {
        const auto entity = mRemap->Resolve(*mRegistry, change.entity);
        if(!entity)
        {
            return false;
        }
        targets.push_back(*entity);
    }

    for(std::size_t i = 0; i < mChanges.size(); ++i)
    {
        const auto &value = useBefore ? mChanges[i].before : mChanges[i].after;
        const auto entity = targets[i];
        const bool has    = mRegistry->HasComponent<fg::LayerComponent>(entity);
        if(!value)
        {
            if(has)
            {
                mRegistry->RemoveComponents<fg::LayerComponent>(entity);
            }
        }
        else if(has)
        {
            mRegistry->TryGetComponents<fg::LayerComponent>(
                entity, [&](fg::LayerComponent &component) { component.layer = *value; });
        }
        else
        {
            mRegistry->AddComponents(entity, fg::LayerComponent {.layer = *value});
        }
    }
    fg::TransformUtil::Flush(*mRegistry);
    return true;
}

bool LayerAssignCommand::Undo()
{
    return apply(true);
}

bool LayerAssignCommand::Redo()
{
    return apply(false);
}
