#include "ApplyHistory.hpp"

#include "CreateEntitiesCommand.hpp"

#include <Frigga/ECS/TransformUtil.hpp>

#include <vector>

bool ApplyPendingHistory(CommandHistory &history, SelectionContext &selection,
                         fr::Registry &registry, bool playing)
{
    const auto step = history.TakeRequest();
    if(step == HistoryStep::None || playing)
    {
        return false;
    }
    if(step == HistoryStep::Undo ? !history.CanUndo() : !history.CanRedo())
    {
        return false;
    }

    // Handles, not ids: they are resolved again once the step has run.
    std::vector<fr::EntityHandle> kept;
    kept.reserve(selection.Count());
    for(const auto entity: selection.Items())
    {
        if(registry.IsAlive(entity))
        {
            kept.push_back(registry.HandleOf(entity));
        }
    }
    selection.Clear();

    const bool ran = step == HistoryStep::Undo ? history.Undo() : history.Redo();
    fg::TransformUtil::Flush(registry);

    for(const auto handle: kept)
    {
        if(const auto entity = registry.Resolve(handle))
        {
            selection.Add(*entity);
        }
    }
    return ran;
}

bool CommitPendingCreations(CommandHistory &history, const skr::Arc<fg::Scene> &scene,
                            const skr::Arc<fr::Registry> &registry,
                            const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
                            bool playing)
{
    const auto created = history.TakeCreated();
    if(created.empty() || playing)
    {
        return false;
    }
    // Components of new entities become visible only after the flush.
    fg::TransformUtil::Flush(*registry);
    auto command = CreateEntitiesCommand::Make(scene, registry, logger, history.Remap(), created);
    if(!command)
    {
        return false;
    }
    history.Push(std::move(command));
    return true;
}
