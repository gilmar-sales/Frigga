#include "CreateEntitiesCommand.hpp"

std::unique_ptr<CreateEntitiesCommand> CreateEntitiesCommand::Make(
    const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
    const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger, const skr::Arc<EntityRemap> &remap,
    std::span<const fr::EntityHandle> roots)
{
    auto remove = DeleteEntitiesCommand::Track(scene, registry, logger, remap, roots);
    if(!remove)
    {
        return nullptr;
    }
    return std::unique_ptr<CreateEntitiesCommand>(new CreateEntitiesCommand(std::move(remove)));
}
