#include "RenameCommand.hpp"

#include <Frigga/ECS/Components/NameComponent.hpp>

#include <utility>

RenameCommand::RenameCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                             fr::EntityHandle entity, std::string before, std::string after)
    : mRegistry(std::move(registry)), mRemap(std::move(remap)), mEntity(entity),
      mBefore(std::move(before)), mAfter(std::move(after))
{
}

std::unique_ptr<RenameCommand> RenameCommand::Make(const skr::Arc<fr::Registry> &registry,
                                                   const skr::Arc<EntityRemap> &remap,
                                                   fr::EntityHandle entity, std::string before,
                                                   std::string after)
{
    if(before == after)
    {
        return nullptr;
    }
    return std::unique_ptr<RenameCommand>(
        new RenameCommand(registry, remap, entity, std::move(before), std::move(after)));
}

bool RenameCommand::apply(const std::string &name)
{
    const auto entity = mRemap->Resolve(*mRegistry, mEntity);
    if(!entity || !mRegistry->HasComponent<fg::NameComponent>(*entity))
    {
        return false;
    }
    mRegistry->TryGetComponents<fg::NameComponent>(
        *entity, [&](fg::NameComponent &component) { component.name = name; });
    return true;
}

bool RenameCommand::Undo()
{
    return apply(mBefore);
}

bool RenameCommand::Redo()
{
    return apply(mAfter);
}
