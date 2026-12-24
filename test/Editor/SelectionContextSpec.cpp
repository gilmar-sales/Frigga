#include "EmptyApp.hpp"

#include <Editor/Selection/SelectionContext.hpp>
#include <Editor/Viewport/GroupTransform.hpp>
#include <gtest/gtest.h>

#include <numbers>

using Items = std::vector<fr::Entity>;

TEST(SelectionContextSpec, LastPickedIsActive)
{
    SelectionContext selection;
    EXPECT_EQ(selection.Get(), SelectionContext::Invalid);
    selection.Select(1);
    selection.Toggle(2);
    selection.Add(3);
    EXPECT_EQ(selection.Get(), 3u);
    selection.Add(1);
    EXPECT_EQ(selection.Items(), (Items {2, 3, 1}));
    selection.Toggle(1);
    EXPECT_EQ(selection.Get(), 3u);
    EXPECT_FALSE(selection.Contains(1));
    selection.Select(5);
    EXPECT_EQ(selection.Items(), Items {5});
    EXPECT_FALSE(selection.Contains(2));
}

TEST(SelectionContextSpec, SelectingInvalidClears)
{
    SelectionContext selection;
    selection.Select(1);
    selection.Select(SelectionContext::Invalid);
    EXPECT_FALSE(selection.HasSelection());
}

TEST(SelectionContextSpec, RetainDropsTheRest)
{
    SelectionContext selection;
    for(const fr::Entity entity: {1, 2, 3})
    {
        selection.Add(entity);
    }
    selection.Retain([](fr::Entity entity) { return entity != 3; });
    EXPECT_EQ(selection.Get(), 2u);
    EXPECT_FALSE(selection.Contains(3));
}

TEST(SelectionContextSpec, RootsSkipDescendantsOfSelectedEntities)
{
    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::TransformComponent>();
                   })
                   .Build<EmptyApp>();
    auto &registry = *app->GetRootServiceProvider()->GetService<fr::Registry>();
    const auto create = [&] { return registry.CreateEntity(fg::TransformComponent {}); };
    const auto root = create(), middle = create(), leaf = create(), other = create();
    registry.ExecuteTasks();
    ASSERT_TRUE(registry.SetParent(middle, root));
    ASSERT_TRUE(registry.SetParent(leaf, middle));

    SelectionContext selection;
    selection.Add(leaf);
    selection.Add(other);
    selection.Add(root);
    EXPECT_EQ(selection.Roots(registry), (Items {other, root}));
    selection.Toggle(root);
    EXPECT_EQ(selection.Roots(registry), (Items {leaf, other}));
}

TEST(GroupTransformSpec, TurnsAroundTheActiveEntityAndScalesInPlace)
{
    using fg::TransformUtil::Pose;
    const Pose before {.position = {1.0f, 0.0f, 0.0f}, .scale = {2.0f, 1.0f, 1.0f}};
    Pose after     = before;
    after.position = {1.0f, 5.0f, 0.0f};
    after.rotation = fra::AngleAxis(std::numbers::pi_v<float> * 0.5f, fra::Vec3(0, 1, 0));
    after.scale    = {4.0f, 1.0f, 1.0f};

    const Pose other {.position = {3.0f, 0.0f, 0.0f}, .scale = {3.0f, 1.0f, 1.0f}};
    const auto moved = EditorViewport::FollowActive(before, after, other);
    EXPECT_NEAR(moved.position.x, 1.0f, 1e-5f);
    EXPECT_NEAR(moved.position.y, 5.0f, 1e-5f);
    EXPECT_NEAR(moved.position.z, -2.0f, 1e-5f);
    EXPECT_NEAR(moved.scale.x, 6.0f, 1e-5f);

    const auto still = EditorViewport::FollowActive(before, before, other);
    EXPECT_NEAR(fra::Length(still.position - other.position), 0.0f, 1e-5f);
}
