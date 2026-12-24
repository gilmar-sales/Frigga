#include <Editor/Selection/HierarchyFilter.hpp>
#include <gtest/gtest.h>

using EditorHierarchy::Filter;
using EditorHierarchy::FoldCase;
using EditorHierarchy::NaturalLess;

TEST(HierarchyFilterSpec, BlankAndUnfinishedQueriesFilterNothing)
{
    EXPECT_TRUE(Filter::Parse("").Empty());
    EXPECT_TRUE(Filter::Parse("  \t ").Empty());
    EXPECT_TRUE(Filter::Parse("t:").Empty());
}

TEST(HierarchyFilterSpec, NameNeedsEveryWordInAnyOrderAndCase)
{
    const auto filter = Filter::Parse("wall  NORTH");
    EXPECT_TRUE(filter.MatchesName("North Wall 03"));
    EXPECT_FALSE(filter.MatchesName("South Wall"));
    EXPECT_TRUE(filter.MatchesTypes({}));
    EXPECT_TRUE(Filter::Parse("ÁRVORE").MatchesName("Uma árvore"));
}

TEST(HierarchyFilterSpec, TypesMatchAnyByPrefixIgnoringSeparators)
{
    const auto filter = Filter::Parse("t:Rigid_Body t:lig");
    EXPECT_TRUE(filter.MatchesTypes({"mesh", "rigidbody"}));
    EXPECT_TRUE(filter.MatchesTypes({"light"}));
    EXPECT_FALSE(filter.MatchesTypes({"mesh"}));
    EXPECT_FALSE(filter.MatchesTypes({}));
}

TEST(HierarchyFilterSpec, CompleteTypeNamesDoNotMatchLongerOnes)
{
    const std::vector<std::string> known {"health", "healthbar"};
    EXPECT_FALSE(Filter::Parse("t:Health").MatchesTypes({"healthbar"}, known));
    EXPECT_TRUE(Filter::Parse("t:Health").MatchesTypes({"health"}, known));
    EXPECT_TRUE(Filter::Parse("t:heal").MatchesTypes({"healthbar"}, known));
}

TEST(HierarchyFilterSpec, ToggleTypeKeepsTheRestOfTheQuery)
{
    const auto added = Filter::ToggleType("rock", "Rigid Body");
    EXPECT_EQ(added, "rock t:rigidbody");
    EXPECT_TRUE(Filter::Parse(added).HasType("Rigid Body"));
    EXPECT_FALSE(Filter::Parse("t:rig").HasType("Rigid Body"));
    EXPECT_EQ(Filter::ToggleType("t:light rock T:RigidBody", "rigidbody"), "t:light rock");
    EXPECT_EQ(Filter::ToggleType("", "light"), "t:light");
}

TEST(HierarchyFilterSpec, OrdersNumbersByValue)
{
    EXPECT_TRUE(NaturalLess("rock 2", "rock 10"));
    EXPECT_FALSE(NaturalLess("rock 10", "rock 2"));
    EXPECT_TRUE(NaturalLess("rock", "rock 1"));
    EXPECT_TRUE(NaturalLess("rock 2 a", "rock 02 b"));
    EXPECT_FALSE(NaturalLess("rock 0", "rock 0"));
    EXPECT_TRUE(NaturalLess(FoldCase("apple"), FoldCase("Banana")));
}
