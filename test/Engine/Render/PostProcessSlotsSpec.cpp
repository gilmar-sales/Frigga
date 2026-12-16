#include "../../../src/Frigga/Render/PostProcessSlots.hpp"
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/Render/PostProcessProfile.hpp>
#include <Skirnir/Skirnir.hpp>
#include <gtest/gtest.h>

namespace
{
    struct Pass
    {
        bool enabled = true;
        void SetEnabled(bool value)
        {
            enabled = value;
        }
    };

    struct Slot
    {
        skr::Arc<Pass> effect;
        fg::PostProcessKind kind{};
        std::string fragment;
        std::vector<std::uint32_t> masks;
    };
} // namespace

TEST(PostProcessSlots, ReopeningProjectsReusesStagesAndDisablesMissingEffects)
{
    std::vector<Slot> slots;
    std::vector<std::string> installed;
    auto install = [&](const std::string &name) {
        installed.push_back(name);
        return skr::MakeArc<Pass>();
    };
    fg::PostProcessComponent grade{.kind = fg::PostProcessKind::ColorGrade};
    for(int i = 0; i < 4; ++i)
    {
        grade.name = std::to_string(i);
        fg::ResolvePostProcessSlot(slots, 0, grade, install);
        EXPECT_TRUE(slots[0].effect->enabled);
        fg::DisableUnusedPasses(slots, 0);
        EXPECT_FALSE(slots[0].effect->enabled);
    }
    ASSERT_EQ(installed.size(), 1u);
    fg::ResolvePostProcessSlot(slots, 0, grade, install);
    fg::ResolvePostProcessSlot(slots, 1, grade, install);
    EXPECT_NE(installed[0], installed[1]);
    auto previous  = slots[0].effect;
    slots[0].masks = {12};
    fg::ResolvePostProcessSlot(slots, 0, fg::PostProcessComponent{}, install);
    fg::DisableUnusedPasses(slots, 1);
    ASSERT_EQ(installed.size(), 3u);
    EXPECT_EQ(installed[0], installed[2]);
    EXPECT_FALSE(previous->enabled);
    EXPECT_TRUE(slots[0].effect->enabled);
    EXPECT_TRUE(slots[0].masks.empty());
    EXPECT_FALSE(slots[1].effect->enabled);
}

TEST(PostProcessProfile, OnlyActiveCameraOverridesMatchingScenePresets)
{
    fg::PostProcessProfile profile;
    fg::PostProcessComponent grade{.kind = fg::PostProcessKind::ColorGrade};
    profile.Add(1, grade, false, {});
    profile.Add(2, fg::PostProcessComponent{}, false, {});
    grade.scope = fg::PostProcessScope::Camera;
    grade.order = -10;
    profile.Add(3, grade, false, {});
    profile.Resolve();
    ASSERT_EQ(profile.entries.size(), 2u);
    EXPECT_EQ(profile.entries[0].entity, 1u);
    profile.Add(4, grade, true, {});
    profile.Resolve();
    ASSERT_EQ(profile.entries.size(), 2u);
    EXPECT_EQ(profile.entries[0].entity, 4u);
    EXPECT_EQ(profile.entries[1].entity, 2u);
}

TEST(PostProcessProfile, HighlightsNeverFallBackToFullScreen)
{
    fg::PostProcessProfile profile;
    fg::PostProcessComponent fx{.kind  = fg::PostProcessKind::Glow,
                                .scope = fg::PostProcessScope::Highlight};
    profile.Add(1, fx, false, {});
    profile.Add(2, fx, false, 0u);
    fx.kind = fg::PostProcessKind::ColorGrade;
    profile.Add(3, fx, false, 3u);
    profile.Resolve();
    ASSERT_EQ(profile.entries.size(), 1u);
    EXPECT_EQ(profile.entries.front().material, 0u);
}

TEST(PostProcessProfile, HeatHazeUsesOnlyTheResolvedMaterial)
{
    fg::PostProcessProfile profile;
    fg::PostProcessComponent fx{.kind  = fg::PostProcessKind::HeatHaze,
                                .scope = fg::PostProcessScope::Highlight};
    profile.Add(1, fx, false, {});
    profile.Add(2, fx, false, 42u);
    profile.Resolve();
    ASSERT_EQ(profile.entries.size(), 1u);
    EXPECT_EQ(profile.entries.front().kind, fg::PostProcessKind::HeatHaze);
    EXPECT_EQ(profile.entries.front().material, 42u);
}
