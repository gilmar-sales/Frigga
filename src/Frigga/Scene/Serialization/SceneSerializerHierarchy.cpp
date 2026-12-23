#include "SceneSerializerInternal.hpp"
#include "SceneSerializerIncludes.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    void AssignChildOfIndices(fr::Registry &registry, const std::vector<fr::Entity> &entities,
                             std::vector<SceneEntityDto> &dtos)
    {
        std::unordered_map<fr::Entity, int64_t> indexByEntity;
        indexByEntity.reserve(entities.size());
        for(int64_t i = 0; i < static_cast<int64_t>(entities.size()); ++i)
        {
            indexByEntity[entities[static_cast<std::size_t>(i)]] = i;
        }
        registry.FlushHierarchyComponents();
        for(int64_t i = 0; i < static_cast<int64_t>(entities.size()); ++i)
        {
            registry.TryGetComponents<fr::ChildOf>(
                entities[static_cast<std::size_t>(i)], [&](fr::ChildOf &childOf) {
                    const auto parent = registry.Resolve(childOf.parent);
                    if(!parent)
                    {
                        return;
                    }
                    if(const auto found = indexByEntity.find(*parent);
                       found != indexByEntity.end())
                    {
                        dtos[static_cast<std::size_t>(i)].childOf = found->second;
                    }
                });
        }
    }

    void AssignEntityRefIndices(const std::vector<fr::Entity> &entities,
                                std::vector<SceneEntityDto> &dtos, bool keepExternalRefs)
    {
        std::unordered_map<fr::Entity, int64_t> indexByEntity;
        indexByEntity.reserve(entities.size());
        for(int64_t i = 0; i < static_cast<int64_t>(entities.size()); ++i)
        {
            indexByEntity[entities[static_cast<std::size_t>(i)]] = i;
        }

        for(auto &dto : dtos)
        {
            if(!dto.userComponents)
            {
                continue;
            }
            for(auto &userDto : *dto.userComponents)
            {
                for(auto &propertyDto : userDto.properties)
                {
                    PropertyKind kind = PropertyKind::Float;
                    if(!TryParsePropertyKind(propertyDto.kind, kind) ||
                       kind != PropertyKind::Entity)
                    {
                        continue;
                    }
                    const auto raw = propertyDto.intValue.value_or(-1);
                    if(raw < 0)
                    {
                        propertyDto.intValue = -1;
                        continue;
                    }
                    const auto entity = static_cast<fr::Entity>(raw);
                    if(entity == fr::NullEntity)
                    {
                        propertyDto.intValue = -1;
                        continue;
                    }
                    if(const auto found = indexByEntity.find(entity);
                       found != indexByEntity.end())
                    {
                        propertyDto.intValue = found->second;
                    }
                    else
                    {
                        propertyDto.intValue = keepExternalRefs ? -(raw + 2) : -1;
                    }
                }
            }
        }
    }

    void RemapEntityPropertiesToEntities(UserComponentInstance &instance,
                                         const std::vector<fr::Entity> &createdEntities)
    {
        for(auto &property : instance.properties)
        {
            if(property.value.kind != PropertyKind::Entity)
            {
                continue;
            }
            if(property.value.intValue < -1)
            {
                // External reference kept by AssignEntityRefIndices.
                property.value.intValue = -property.value.intValue - 2;
                continue;
            }
            if(property.value.intValue < 0 ||
               static_cast<std::size_t>(property.value.intValue) >= createdEntities.size())
            {
                property.value.intValue = -1;
                continue;
            }
            property.value.intValue = static_cast<std::int64_t>(
                createdEntities[static_cast<std::size_t>(property.value.intValue)]);
        }
    }

    /// Legacy multi-submesh scenes put one Animator per child. Hoist a shared
    /// Animator onto the parent when ≥2 direct children share the same modelSource.
    /// Batched into two flushes (all Adds, then all Removes): each structural op
    /// targets a distinct entity, so one ExecuteTasks per phase is sufficient.
    void HoistSharedChildAnimators(fr::Registry &registry,
                                   const std::function<void()> &flush,
                                   const std::function<void(std::string_view, std::size_t)>
                                       &logHoist)
    {
        std::vector<fr::Entity> parents;
        registry.CreateMutation()->Each([&](fr::Entity entity, NameComponent &) {
            if(!registry.Children(entity).empty())
            {
                parents.push_back(entity);
            }
        });

        std::vector<std::pair<std::string, std::vector<fr::Entity>>> hoistedBatches;
        for(const auto parent : parents)
        {
            if(registry.HasComponent<AnimatorComponent>(parent))
            {
                continue;
            }

            std::vector<fr::Entity> animatedChildren;
            std::string             sharedSource;
            bool                    sourcesMatch = true;

            for(const auto child : registry.Children(parent))
            {
                if(!registry.HasComponent<AnimatorComponent>(child))
                {
                    continue;
                }
                std::string childSource;
                registry.TryGetComponents<AnimatorComponent>(
                    child,
                    [&](AnimatorComponent &animator) { childSource = animator.modelSource; });
                if(childSource.empty())
                {
                    continue;
                }
                if(sharedSource.empty())
                {
                    sharedSource = childSource;
                }
                else if(sharedSource != childSource)
                {
                    sourcesMatch = false;
                    break;
                }
                animatedChildren.push_back(child);
            }

            if(!sourcesMatch || animatedChildren.size() < 2)
            {
                continue;
            }

            AnimatorComponent hoisted {};
            registry.TryGetComponents<AnimatorComponent>(
                animatedChildren.front(),
                [&](AnimatorComponent &animator) { hoisted = animator; });
            hoisted.timeSec    = 0.0f;
            hoisted.boneOffset = fra::kNoSkin;
            hoisted.boneCount  = 0;
            hoisted.bonePaletteSource.clear();
            hoisted.lodAccum     = 0.f;
            hoisted.lodTier      = 0;
            hoisted.clipTimePrev = 0.f;
            hoisted.gpuSkinned   = false;

            if(!registry.HasComponent<TransformComponent>(parent))
            {
                registry.AddComponents(parent, TransformComponent {});
            }
            registry.AddComponents(parent, std::move(hoisted));
            hoistedBatches.emplace_back(sharedSource, std::move(animatedChildren));
        }

        if(!hoistedBatches.empty())
        {
            flush();
            for(const auto &batch : hoistedBatches)
            {
                for(const auto child : batch.second)
                {
                    registry.RemoveComponent<AnimatorComponent>(child);
                }
            }
            flush();
            for(const auto &batch : hoistedBatches)
            {
                logHoist(batch.first, batch.second.size());
            }
        }
    }

    [[nodiscard]] bool TryParseUserKind(std::string_view kind, std::string_view &typeIdOut)
    {
        constexpr std::string_view prefix = "user:";
        if(!kind.starts_with(prefix))
        {
            return false;
        }
        typeIdOut = kind.substr(prefix.size());
        return !typeIdOut.empty();
    }

    void StripCharacterController(const skr::Arc<UserComponentRegistry> &userComponents,
                                  fr::Registry &registry, fr::Entity entity)
    {
        if(!userComponents)
        {
            return;
        }
        const auto ops = userComponents->Find(kCharacterControllerTypeId);
        if(ops && ops->has && ops->has(registry, entity) && ops->remove)
        {
            ops->remove(registry, entity);
        }
    }

    void StripRigidBody(fr::Registry &registry, fr::Entity entity)
    {
        if(registry.HasComponent<RigidBodyComponent>(entity))
        {
            registry.RemoveComponent<RigidBodyComponent>(entity);
        }
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
