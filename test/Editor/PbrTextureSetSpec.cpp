#include "Editor/Project/PbrTextureSet.hpp"

#include <gtest/gtest.h>

TEST(PbrTextureSet, UsesSelectedNormalMapAndFindsSiblingSlots)
{
    const auto set = MatchPbrTextureSet(
        "Stone-NormalGL.PNG", {"stone_base_color.png", "stone_roughness.jpg", "stone_metallic.png",
                               "stone_ambient_occlusion.png", "STONE_emission.png"});
    ASSERT_TRUE(set);
    EXPECT_EQ(set->name, "Stone");
    EXPECT_EQ(set->normal, "Stone-NormalGL.PNG");
    EXPECT_EQ(set->albedo, "stone_base_color.png");
    EXPECT_EQ(set->roughness, "stone_roughness.jpg");
    EXPECT_EQ(set->metalness, "stone_metallic.png");
    EXPECT_EQ(set->occlusion, "stone_ambient_occlusion.png");
    EXPECT_EQ(set->emissive, "STONE_emission.png");
}

TEST(PbrTextureSet, IgnoresUnrelatedNamesAndUnsupportedExtensions)
{
    const auto set = MatchPbrTextureSet("brick_albedo.png",
                                        {"red_brick_normal.png", "brick_wall_metalness.png",
                                         "brick_roughness.txt", "brick_occlusion.png.backup"});
    ASSERT_TRUE(set);
    EXPECT_EQ(set->albedo, "brick_albedo.png");
    EXPECT_TRUE(set->normal.empty());
    EXPECT_TRUE(set->metalness.empty());
    EXPECT_TRUE(set->roughness.empty());
    EXPECT_TRUE(set->occlusion.empty());
    EXPECT_FALSE(MatchPbrTextureSet("brick_normal.txt", {"brick_albedo.png"}));
    EXPECT_FALSE(MatchPbrTextureSet("brick.png", {}));
}

TEST(PbrTextureSet, PreservesChosenMapAndResolvesOtherDuplicatesInFilenameOrder)
{
    const auto set =
        MatchPbrTextureSet("brick_normal.png", {"brick_normal.jpg", "brick_normalgl.png",
                                                "brick_diffuse.png", "brick_albedo.png"});
    ASSERT_TRUE(set);
    EXPECT_EQ(set->normal, "brick_normal.png");
    EXPECT_EQ(set->albedo, "brick_albedo.png");

    const auto reversed =
        MatchPbrTextureSet("brick_normal.png", {"brick_albedo.png", "brick_diffuse.png"});
    ASSERT_TRUE(reversed);
    EXPECT_EQ(reversed->albedo, set->albedo);
}
