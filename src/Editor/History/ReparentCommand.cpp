#include "ReparentCommand.hpp"

#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Scene/SceneLayers.hpp>

#include <cmath>
#include <utility>

namespace
{
    constexpr float kChangeEpsilon = 1e-6f;

    bool SamePose(const ReparentCommand::Pose &a, const ReparentCommand::Pose &b)
    {
        const auto near = [](float x, float y) { return std::abs(x - y) <= kChangeEpsilon; };
        const auto &p   = a.local;
        const auto &q   = b.local;
        const float dot = std::abs(p.rotation.x * q.rotation.x + p.rotation.y * q.rotation.y +
                                   p.rotation.z * q.rotation.z + p.rotation.w * q.rotation.w);
        return a.parent == b.parent && a.layer == b.layer && near(p.position.x, q.position.x) &&
               near(p.position.y, q.position.y) && near(p.position.z, q.position.z) &&
               near(p.scale.x, q.scale.x) && near(p.scale.y, q.scale.y) &&
               near(p.scale.z, q.scale.z) && std::abs(1.0f - dot) <= kChangeEpsilon;
    }
} // namespace

ReparentCommand::Pose ReparentCommand::Capture(fr::Registry &registry, fr::Entity entity)
{
    Pose pose;
    const auto parent = registry.GetParent(entity);
    pose.parent       = parent == fr::NullEntity ? fr::NullHandle : registry.HandleOf(parent);
    registry.TryGetComponents<fg::TransformComponent>(
        entity, [&](fg::TransformComponent &local) { pose.local = local; });
    pose.layer = fg::SceneLayers::LayerOf(registry, entity);
    return pose;
}

ReparentCommand::ReparentCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                                 std::vector<Entry> entries)
    : mRegistry(std::move(registry)), mRemap(std::move(remap)), mEntries(std::move(entries))
{
}

std::unique_ptr<ReparentCommand> ReparentCommand::Make(const skr::Arc<fr::Registry> &registry,
                                                       const skr::Arc<EntityRemap> &remap,
                                                       std::vector<Entry> entries)
{
    std::erase_if(entries, [](const Entry &entry) { return SamePose(entry.before, entry.after); });
    if(entries.empty())
    {
        return nullptr;
    }
    return std::unique_ptr<ReparentCommand>(
        new ReparentCommand(registry, remap, std::move(entries)));
}

bool ReparentCommand::apply(bool useBefore)
{
    // Check everything against the current scene first, so a refusal changes nothing.
    struct Target
    {
        fr::Entity entity;
        fr::Entity parent;
    };
    std::vector<Target> targets;
    targets.reserve(mEntries.size());
    for(const auto &entry: mEntries)
    {
        const auto &pose  = useBefore ? entry.before : entry.after;
        const auto entity = mRemap->Resolve(*mRegistry, entry.handle);
        if(!entity || !mRegistry->HasComponent<fg::TransformComponent>(*entity))
        {
            return false;
        }
        fr::Entity parent = fr::NullEntity;
        if(pose.parent != fr::NullHandle)
        {
            const auto resolved = mRemap->Resolve(*mRegistry, pose.parent);
            if(!resolved)
            {
                return false;
            }
            parent = *resolved;
            // Would close a cycle: the parent is the entity itself or one of its descendants.
            if(parent == *entity || mRegistry->IsDescendantOf(parent, *entity))
            {
                return false;
            }
        }
        targets.push_back({*entity, parent});
    }

    for(std::size_t i = 0; i < mEntries.size(); ++i)
    {
        const auto &pose             = useBefore ? mEntries[i].before : mEntries[i].after;
        const auto &[entity, parent] = targets[i];
        fg::TransformUtil::Reparent(*mRegistry, entity, parent, false);
        mRegistry->TryGetComponents<fg::TransformComponent>(
            entity, [&](fg::TransformComponent &local) {
                local.position = pose.local.position;
                local.scale    = pose.local.scale;
                local.rotation = pose.local.rotation;
            });
        fg::SceneLayers::Assign(*mRegistry, {entity}, pose.layer);
        fg::TransformUtil::MarkDirty(*mRegistry, entity);
    }
    fg::TransformUtil::Flush(*mRegistry);
    return true;
}

bool ReparentCommand::Undo()
{
    return apply(true);
}

bool ReparentCommand::Redo()
{
    return apply(false);
}
