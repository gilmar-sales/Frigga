#include <Frigga/Scene/SceneLayers.hpp>

#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Scene/Scene.hpp>

#include <algorithm>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneLayers
{
    fr::Entity TopLevel(fr::Registry &registry, fr::Entity entity)
    {
        for(auto parent = registry.GetParent(entity); parent != fr::NullEntity;
            parent      = registry.GetParent(entity))
        {
            entity = parent;
        }
        return entity;
    }

    std::string LayerOf(fr::Registry &registry, fr::Entity entity)
    {
        std::string result;
        registry.TryGetComponents<LayerComponent>(
            TopLevel(registry, entity),
            [&](LayerComponent &component) { result = component.layer; });
        return result;
    }

    SceneLayer *Find(Scene &scene, std::string_view name)
    {
        auto &layers  = scene.GetLayers();
        const auto it = std::ranges::find(layers, name, &SceneLayer::name);
        return it == layers.end() ? nullptr : &*it;
    }

    bool IsHidden(fr::Registry &registry, fr::Entity entity)
    {
        bool hidden = false;
        registry.TryGetComponents<LayerComponent>(
            TopLevel(registry, entity),
            [&](LayerComponent &component) { hidden = component.hidden; });
        return hidden;
    }

    bool AnyHidden(fr::Registry &registry)
    {
        bool any = false;
        registry.CreateMutation()->Each(
            [&](fr::Entity, LayerComponent &component) { any = any || component.hidden; });
        return any;
    }

    bool IsLocked(Scene &scene, fr::Registry &registry, fr::Entity entity)
    {
        const auto *layer = Find(scene, LayerOf(registry, entity));
        return layer != nullptr && layer->locked;
    }

    bool Create(Scene &scene, std::string_view name)
    {
        if(name.empty() || Find(scene, name) != nullptr)
        {
            return false;
        }
        scene.GetLayers().push_back({.name = std::string(name)});
        return true;
    }

    bool Rename(Scene &scene, fr::Registry &registry, std::string_view from, std::string_view to)
    {
        // Copies: the arguments may view the strings changed below.
        const std::string oldName(from);
        const std::string newName(to);
        auto *layer = Find(scene, oldName);
        if(layer == nullptr || newName.empty() ||
           (newName != oldName && Find(scene, newName) != nullptr))
        {
            return false;
        }
        layer->name = newName;
        registry.CreateMutation()->Each([&](fr::Entity, LayerComponent &component) {
            if(component.layer == oldName)
            {
                component.layer = newName;
            }
        });
        return true;
    }

    void Remove(Scene &scene, fr::Registry &registry, std::string_view name)
    {
        const std::string removed(name);
        std::vector<fr::Entity> members;
        registry.CreateMutation()->Each([&](fr::Entity entity, LayerComponent &component) {
            if(component.layer == removed)
            {
                members.push_back(entity);
            }
        });
        for(const auto entity: members)
        {
            registry.RemoveComponents<LayerComponent>(entity);
        }
        TransformUtil::Flush(registry);
        std::erase_if(scene.GetLayers(),
                      [&](const SceneLayer &layer) { return layer.name == removed; });
    }

    void Assign(fr::Registry &registry, const std::vector<fr::Entity> &entities,
                std::string_view name)
    {
        const std::string layer(name);
        std::unordered_set<fr::Entity> done;
        for(const auto entity: entities)
        {
            if(!registry.IsAlive(entity))
            {
                continue;
            }
            const auto root = TopLevel(registry, entity);
            if(!done.insert(root).second)
            {
                continue;
            }
            const bool has = registry.HasComponent<LayerComponent>(root);
            if(layer.empty())
            {
                if(has)
                {
                    registry.RemoveComponents<LayerComponent>(root);
                }
            }
            else if(has)
            {
                registry.TryGetComponents<LayerComponent>(
                    root, [&](LayerComponent &component) { component.layer = layer; });
            }
            else
            {
                registry.AddComponents(root, LayerComponent {.layer = layer});
            }
        }
        TransformUtil::Flush(registry);
    }

    void Refresh(Scene &scene, fr::Registry &registry, bool editing)
    {
        registry.CreateMutation()->Each([&](fr::Entity, LayerComponent &component) {
            // A no-op for known layers; empty names never create one.
            Create(scene, component.layer);
            const auto *layer = Find(scene, component.layer);
            component.hidden  = editing && layer != nullptr && !layer->visible;
        });
    }
} // namespace FRIGGA_NAMESPACE::SceneLayers
