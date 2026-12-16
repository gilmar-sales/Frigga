#pragma once

#include <Frigga/ECS/Components/PostProcessComponent.hpp>

#include <algorithm>
#include <optional>
#include <tuple>

namespace FRIGGA_NAMESPACE
{
    /// Rebuilt for each view. No ECS references survive the query.
    struct PostProcessProfile
    {
        struct Entry
        {
            fr::Entity entity;
            PostProcessScope scope;
            PostProcessKind kind;
            std::int32_t order;
            std::optional<std::uint32_t> material;
        };

        std::vector<Entry> entries;

        void Add(fr::Entity entity, const PostProcessComponent &fx, bool activeCamera,
                 std::optional<std::uint32_t> material)
        {
            if(!fx.enabled || (fx.scope == PostProcessScope::Camera && !activeCamera) ||
               (fx.scope == PostProcessScope::Highlight &&
                (!material || !SupportsHighlight(fx.kind))))
            {
                return;
            }
            entries.push_back({entity, fx.scope, fx.kind, fx.order, material});
        }

        void Resolve()
        {
            // Collect overrides before erasing so compaction cannot change the decision.
            bool overridden[256]{};
            for(const auto &entry: entries)
            {
                if(entry.scope == PostProcessScope::Camera)
                    overridden[static_cast<std::uint8_t>(entry.kind)] = true;
            }
            std::erase_if(entries, [&](const Entry &entry) {
                return entry.scope == PostProcessScope::Scene &&
                       overridden[static_cast<std::uint8_t>(entry.kind)];
            });
            std::ranges::sort(entries, {}, [](const Entry &entry) {
                return std::pair{entry.order, entry.entity};
            });
        }
    };
} // namespace FRIGGA_NAMESPACE
