#pragma once

#include <Frigga/ECS/Components/NameComponent.hpp>

#include <Freyr/Freyr.hpp>

#include <string>
#include <vector>

/// Names from an entity up to its root. Finds an entity again after the scene was rebuilt, for
/// example by Stop, which gives every entity a new id.
using EntityPath = std::vector<std::string>;

[[nodiscard]] inline EntityPath PathOf(fr::Registry &registry, fr::Entity entity)
{
    EntityPath path;
    while(entity != fr::NullEntity && registry.IsAlive(entity))
    {
        std::string name;
        registry.TryGetComponents<fg::NameComponent>(
            entity, [&](fg::NameComponent &component) { name = component.name; });
        path.push_back(std::move(name));
        entity = registry.GetParent(entity);
    }
    return path;
}

/// The only entity with this path, or NullEntity when there is none or several.
[[nodiscard]] inline fr::Entity FindByPath(fr::Registry &registry, const EntityPath &path)
{
    if(path.empty())
    {
        return fr::NullEntity;
    }
    std::vector<fr::Entity> named;
    registry.CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &component) {
        if(component.name == path.front())
        {
            named.push_back(entity);
        }
    });
    std::erase_if(named, [&](fr::Entity entity) { return PathOf(registry, entity) != path; });
    return named.size() == 1 ? named.front() : fr::NullEntity;
}
