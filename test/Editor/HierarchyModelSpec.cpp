#include <Editor/Selection/HierarchyModel.hpp>
#include <gtest/gtest.h>

#include <map>

using EditorHierarchy::Flatten;
using EditorHierarchy::FlattenOptions;
using EditorHierarchy::Row;

namespace
{
    struct FakeScene
    {
        std::map<std::uint32_t, std::string> names;
        std::map<std::uint32_t, std::vector<std::uint32_t>> children;
        std::unordered_set<std::uint32_t> hidden;
        std::unordered_set<std::uint32_t> unlisted;

        std::string Name(std::uint32_t id) const
        {
            const auto found = names.find(id);
            return found != names.end() ? found->second : std::string{};
        }
        bool Listed(std::uint32_t id) const
        {
            return !unlisted.contains(id);
        }
        bool Visible(std::uint32_t id) const
        {
            return !hidden.contains(id);
        }
        std::vector<std::uint32_t> Children(std::uint32_t id) const
        {
            const auto found = children.find(id);
            return found != children.end() ? found->second : std::vector<std::uint32_t>{};
        }
    };

    FakeScene Village()
    {
        FakeScene scene;
        scene.names = {
            {1, "House 10"},
            {2, "House 2" },
            {3, "Door"    },
            {4, "Door"    },
            {5, "Knob"    }
        };
        scene.children = {
            {1, {3, 4}},
            {4, {5}   }
        };
        return scene;
    }

    std::vector<std::uint32_t> Ids(const std::vector<Row> &rows)
    {
        std::vector<std::uint32_t> ids;
        for(const auto &row: rows)
        {
            ids.push_back(row.entity);
        }
        return ids;
    }

    std::vector<Row> Flat(const FakeScene &scene, const FlattenOptions &options,
                          const std::unordered_set<std::string> &expanded = {})
    {
        std::vector<Row> rows;
        Flatten(scene, {1, 2}, options, expanded, rows);
        return rows;
    }
} // namespace

TEST(HierarchyModelSpec, CollapsedBranchesContributeOnlyTheirParent)
{
    const auto rows = Flat(Village(), {});
    EXPECT_EQ(Ids(rows), (std::vector<std::uint32_t>{1, 2}));
    EXPECT_TRUE(rows[0].hasChildren);
    EXPECT_FALSE(rows[0].expanded);
    EXPECT_FALSE(rows[1].hasChildren);
}

TEST(HierarchyModelSpec, ExpandedBranchesFollowTheirParentWithDepth)
{
    const auto house = Flat(Village(), {})[0].path;
    const auto rows  = Flat(Village(), {}, {house});
    EXPECT_EQ(Ids(rows), (std::vector<std::uint32_t>{1, 3, 4, 2}));
    EXPECT_EQ(rows[1].depth, 1);
    EXPECT_EQ(rows[3].depth, 0);
}

TEST(HierarchyModelSpec, SiblingsWithTheSameNameKeepSeparateExpandedState)
{
    const auto house = Flat(Village(), {})[0].path;
    const auto doors = Flat(Village(), {}, {house});
    EXPECT_NE(doors[1].path, doors[2].path);

    const auto rows = Flat(Village(), {}, {house, doors[2].path});
    EXPECT_EQ(Ids(rows), (std::vector<std::uint32_t>{1, 3, 4, 5, 2}));
    EXPECT_EQ(rows[3].depth, 2);
}

TEST(HierarchyModelSpec, SortingIsNaturalAndDoesNotChangePaths)
{
    const auto unsorted = Flat(Village(), {});
    const auto sorted   = Flat(Village(), {.sorted = true});
    EXPECT_EQ(Ids(sorted), (std::vector<std::uint32_t>{2, 1}));
    EXPECT_EQ(sorted[1].path, unsorted[0].path);
}

TEST(HierarchyModelSpec, SearchOpensBranchesAndSkipsRejectedEntities)
{
    auto scene      = Village();
    scene.hidden    = {2, 3};
    const auto rows = Flat(scene, {.filtering = true});
    EXPECT_EQ(Ids(rows), (std::vector<std::uint32_t>{1, 4, 5}));
    EXPECT_TRUE(rows[0].expanded);
}

TEST(HierarchyModelSpec, UnlistedEntitiesGetNoRowButStillCountAsChildren)
{
    auto scene       = Village();
    scene.unlisted   = {3, 4};
    const auto house = Flat(scene, {})[0].path;
    const auto rows  = Flat(scene, {}, {house});
    EXPECT_TRUE(rows[0].hasChildren);
    EXPECT_EQ(Ids(rows), (std::vector<std::uint32_t>{1, 2}));
}
