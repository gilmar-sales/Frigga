#include "TransformCommand.hpp"

#include <Frigga/ECS/TransformUtil.hpp>

#include <cmath>
#include <utility>

namespace
{
    /// Below the precision of a gizmo drag, so a click that only re-decomposes the matrix does not
    /// count as an edit.
    constexpr float kChangeEpsilon = 1e-6f;

    bool SameLocal(const fg::TransformComponent &a, const fg::TransformComponent &b)
    {
        const auto near = [](float x, float y) { return std::abs(x - y) <= kChangeEpsilon; };
        // |dot| == 1 for the same rotation, so compare it against 1 with the same tolerance.
        const float dot = std::abs(a.rotation.x * b.rotation.x + a.rotation.y * b.rotation.y +
                                   a.rotation.z * b.rotation.z + a.rotation.w * b.rotation.w);
        return near(a.position.x, b.position.x) && near(a.position.y, b.position.y) &&
               near(a.position.z, b.position.z) && near(a.scale.x, b.scale.x) &&
               near(a.scale.y, b.scale.y) && near(a.scale.z, b.scale.z) &&
               std::abs(1.0f - dot) <= kChangeEpsilon;
    }
} // namespace

TransformCommand::TransformCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                                   std::vector<Entry> entries)
    : mRegistry(std::move(registry)), mRemap(std::move(remap)), mEntries(std::move(entries))
{
}

std::unique_ptr<TransformCommand> TransformCommand::Make(const skr::Arc<fr::Registry> &registry,
                                                         const skr::Arc<EntityRemap> &remap,
                                                         std::vector<Entry> entries)
{
    std::erase_if(entries, [](const Entry &entry) { return SameLocal(entry.before, entry.after); });
    if(entries.empty())
    {
        return nullptr;
    }
    return std::unique_ptr<TransformCommand>(
        new TransformCommand(registry, remap, std::move(entries)));
}

bool TransformCommand::apply(bool useBefore)
{
    // Resolve everything first: a missing entity leaves the scene untouched.
    std::vector<fr::Entity> targets;
    targets.reserve(mEntries.size());
    for(const auto &entry: mEntries)
    {
        const auto entity = mRemap->Resolve(*mRegistry, entry.handle);
        if(!entity || !mRegistry->HasComponent<fg::TransformComponent>(*entity))
        {
            return false;
        }
        targets.push_back(*entity);
    }

    for(std::size_t i = 0; i < mEntries.size(); ++i)
    {
        const auto &pose = useBefore ? mEntries[i].before : mEntries[i].after;
        // Only the pose: the base HierarchyLocal belongs to the hierarchy, not to the edit.
        mRegistry->TryGetComponents<fg::TransformComponent>(targets[i],
                                                            [&](fg::TransformComponent &local) {
                                                                local.position = pose.position;
                                                                local.scale    = pose.scale;
                                                                local.rotation = pose.rotation;
                                                            });
        fg::TransformUtil::MarkDirty(*mRegistry, targets[i]);
    }
    fg::TransformUtil::Flush(*mRegistry);
    return true;
}

bool TransformCommand::Undo()
{
    return apply(true);
}

bool TransformCommand::Redo()
{
    return apply(false);
}
