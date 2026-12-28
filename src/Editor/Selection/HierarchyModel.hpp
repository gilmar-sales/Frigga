#pragma once

#include "HierarchyFilter.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/// The Hierarchy tree as a flat list of rows, so the panel only draws the rows in view
/// (no ImGui, no ECS).
namespace EditorHierarchy
{
    struct Row
    {
        std::uint32_t entity = 0;
        /// Index of the layer group when the row is its header; -1 for an entity row.
        int group        = -1;
        int depth        = 0;
        bool hasChildren = false;
        bool expanded    = false;
        /// Key of the expanded state: entity ids change when Stop restores the scene.
        std::string path;
    };

    struct FlattenOptions
    {
        bool sorted = false;
        /// While searching every branch with a visible child is open.
        bool filtering = false;
    };

    /// '\x1f' (unit separator) cannot be typed into a name, so segments never collide. @p seen
    /// numbers siblings that share a name, in creation order.
    [[nodiscard]] inline std::string ChildPath(std::string_view parentPath, const std::string &name,
                                               std::unordered_map<std::string, int> &seen)
    {
        const int duplicate = seen[name]++;
        return std::format("{}\x1f{}#{}", parentPath, name, duplicate);
    }

    /// Appends the rows of @p siblings and of their expanded subtrees, in display order.
    /// @p source answers, for an entity id:
    ///  - Name(id)     its name, empty when it has none;
    ///  - Listed(id)   whether it gets a row;
    ///  - Visible(id)  whether the search keeps it;
    ///  - Children(id) a range of child ids, in creation order.
    template<class Source>
    void Flatten(const Source &source, const std::vector<std::uint32_t> &siblings,
                 const FlattenOptions &options,
                 const std::unordered_set<std::string> &expandedPaths, std::vector<Row> &rows,
                 const std::string &parentPath = {}, int depth = 0)
    {
        struct Sibling
        {
            std::string key;
            std::string path;
            std::uint32_t entity;
        };
        std::vector<Sibling> sorted;
        sorted.reserve(siblings.size());
        std::unordered_map<std::string, int> seen;
        for(const auto entity: siblings)
        {
            const std::string name = source.Name(entity);
            auto path              = ChildPath(parentPath, name, seen);
            if(source.Listed(entity) && source.Visible(entity))
            {
                sorted.push_back(
                    {options.sorted ? FoldCase(name) : std::string{}, std::move(path), entity});
            }
        }
        if(options.sorted)
        {
            std::ranges::stable_sort(sorted, NaturalLess, &Sibling::key);
        }

        for(auto &sibling: sorted)
        {
            std::vector<std::uint32_t> children;
            for(const auto child: source.Children(sibling.entity))
            {
                children.push_back(child);
            }
            const bool hasChildren =
                options.filtering
                    ? std::ranges::any_of(
                          children, [&](std::uint32_t child) { return source.Visible(child); })
                    : !children.empty();
            const bool expanded =
                hasChildren && (options.filtering || expandedPaths.contains(sibling.path));

            rows.push_back({.entity      = sibling.entity,
                            .depth       = depth,
                            .hasChildren = hasChildren,
                            .expanded    = expanded,
                            .path        = sibling.path});
            if(expanded)
            {
                Flatten(source, children, options, expandedPaths, rows, sibling.path, depth + 1);
            }
        }
    }
} // namespace EditorHierarchy
