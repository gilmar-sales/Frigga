#include "ComponentTracker.hpp"

#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

namespace
{
    /// Built-in kinds CopyComponent can serialize and PasteComponent restores. Excluded on purpose
    /// (see the header): camera, material, animator and terrain.
    constexpr std::array<std::string_view, 17> kTrackedKinds {
        "transform",  "light",       "audioSource",  "audioListener", "navMeshSurface",
        "navAgent",   "navFollow",   "navPatrol",    "physicsJoint",  "postProcess",
        "healthBar",  "mesh",        "rigidBody",    "billboard",     "particles",
        "billboardText", "character",
    };

    using Components = std::vector<std::pair<std::string, std::string>>;

    Components Snapshot(const fg::Scene &scene, const fg::UserComponentRegistry &userComponents,
                        fr::Entity entity)
    {
        Components out;
        for(const auto kind: kTrackedKinds)
        {
            std::string json;
            if(fg::SceneSerializer::CopyComponent(scene, entity, kind, json))
            {
                out.emplace_back(std::string {kind}, std::move(json));
            }
        }
        for(const auto &ops: userComponents.GetTypesRef())
        {
            std::string kind = "user:" + ops.typeId;
            std::string json;
            if(fg::SceneSerializer::CopyComponent(scene, entity, kind, json))
            {
                out.emplace_back(std::move(kind), std::move(json));
            }
        }
        return out;
    }

    const std::string *Find(const Components &components, std::string_view kind)
    {
        for(const auto &[name, json]: components)
        {
            if(name == kind)
            {
                return &json;
            }
        }
        return nullptr;
    }

    void Diff(fr::EntityHandle handle, const Components &before, const Components &after,
              std::vector<ComponentChange> &out)
    {
        for(const auto &[kind, json]: before)
        {
            const auto *now = Find(after, kind);
            if(!now || *now != json)
            {
                out.push_back(ComponentChange {.handle = handle,
                                               .kind   = kind,
                                               .before = json,
                                               .after  = now ? *now : std::string {}});
            }
        }
        for(const auto &[kind, json]: after)
        {
            if(!Find(before, kind))
            {
                out.push_back(ComponentChange {.handle = handle, .kind = kind, .before = {},
                                               .after  = json});
            }
        }
    }
} // namespace

void ComponentTracker::Reset()
{
    mBaseline.clear();
    mValid = false;
}

std::unique_ptr<ComponentStateCommand> ComponentTracker::Update(
    const skr::Arc<fg::Scene> &scene, const skr::Arc<fr::Registry> &registry,
    const skr::Arc<fg::UserComponentRegistry> &userComponents, const skr::Arc<EntityRemap> &remap,
    std::span<const fr::EntityHandle> selection, std::uint64_t historyRevision, bool playing,
    bool interacting)
{
    if(playing || !scene || !registry || !userComponents)
    {
        Reset();
        return nullptr;
    }

    const auto rebuild = [&] {
        mBaseline.clear();
        fg::TransformUtil::Flush(*registry);
        for(const auto handle: selection)
        {
            if(const auto entity = registry->Resolve(handle))
            {
                mBaseline.push_back(Baseline {
                    .handle = handle, .components = Snapshot(*scene, *userComponents, *entity)});
            }
        }
        mRevision = historyRevision;
        mValid    = true;
    };

    if(!mValid || historyRevision != mRevision)
    {
        rebuild();
        return nullptr;
    }
    if(interacting)
    {
        return nullptr;
    }

    // Settled: diff every baseline entity, then keep the new selection as the baseline.
    fg::TransformUtil::Flush(*registry);
    std::vector<ComponentChange> changes;
    std::vector<Baseline> next;
    for(auto &base: mBaseline)
    {
        const auto entity = registry->Resolve(base.handle);
        if(!entity)
        {
            continue;
        }
        auto now = Snapshot(*scene, *userComponents, *entity);
        Diff(base.handle, base.components, now, changes);
        const bool stillSelected = std::ranges::find(selection, base.handle) != selection.end();
        if(stillSelected)
        {
            next.push_back(Baseline {.handle = base.handle, .components = std::move(now)});
        }
    }
    for(const auto handle: selection)
    {
        const bool known = std::ranges::any_of(
            next, [&](const Baseline &base) { return base.handle == handle; });
        if(known)
        {
            continue;
        }
        if(const auto entity = registry->Resolve(handle))
        {
            next.push_back(Baseline {
                .handle = handle, .components = Snapshot(*scene, *userComponents, *entity)});
        }
    }
    mBaseline = std::move(next);

    return ComponentStateCommand::Make(scene, registry, remap, std::move(changes));
}
