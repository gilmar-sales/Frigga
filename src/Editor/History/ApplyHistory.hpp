#pragma once

#include "CommandHistory.hpp"

#include "DeleteEntitiesCommand.hpp"
#include "Editor/Selection/SelectionContext.hpp"

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

/// Takes the request pending in @p history and runs it. The request is consumed even when it
/// cannot run (nothing to undo, or playing: edits are not recorded in Play mode).
///
/// The selection keeps the entities that survive the step, matched by handle: an undo can
/// re-create entities under ids that were already freed, so a raw id is not trusted afterwards.
/// Returns true when a step ran.
bool ApplyPendingHistory(CommandHistory &history, SelectionContext &selection,
                         fr::Registry &registry, bool playing);

/// Commits the creations recorded since the last call as one undo entry. The new entities get
/// their components flushed first, so their state is captured complete. Creations made while
/// playing are dropped, not recorded. Returns true when an entry was pushed.
bool CommitPendingCreations(CommandHistory &history, const skr::Arc<fg::Scene> &scene,
                            const skr::Arc<fr::Registry> &registry,
                            const skr::Arc<skr::Logger<DeleteEntitiesCommand>> &logger,
                            bool playing);
