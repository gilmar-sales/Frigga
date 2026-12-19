#include <Frigga/Physics/JoltPhysicsWorld.hpp>

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace
{
    fg::PhysicsBodyDesc MakeFreeBox(const glm::vec3 &position)
    {
        fg::PhysicsBodyDesc desc {};
        desc.motion         = fg::BodyMotionType::Dynamic;
        desc.shape          = fg::ColliderShape::Box;
        desc.position       = position;
        desc.halfExtents    = {0.5f, 0.5f, 0.5f};
        desc.mass           = 2.0f;
        desc.collisionLayer = 1;
        return desc;
    }
} // namespace

TEST(PhysicsPresentation, AlphaBlendsBetweenTheLastTwoTicks)
{
    fg::JoltPhysicsWorld world;
    const auto           body = world.CreateBody(MakeFreeBox({0.0f, 50.0f, 0.0f}));
    world.SetLinearVelocity(body, {6.0f, 0.0f, 0.0f});

    world.StepFixed(1); // first sample: prev == curr
    world.StepFixed(1); // prev = tick N-1, curr = tick N

    glm::vec3 prev {}, curr {};
    glm::quat rotation {};
    ASSERT_TRUE(world.GetInterpolatedBodyPose(body, 0.0f, prev, rotation));
    world.GetTransform(body, curr, rotation);

    glm::vec3 mid {};
    ASSERT_TRUE(world.GetInterpolatedBodyPose(body, 0.5f, mid, rotation));
    EXPECT_NEAR(mid.x, 0.5f * (prev.x + curr.x), 1e-4f);
    EXPECT_GT(curr.x, prev.x);

    glm::vec3 latest {};
    ASSERT_TRUE(world.GetInterpolatedBodyPose(body, 1.0f, latest, rotation));
    EXPECT_NEAR(latest.x, curr.x, 1e-4f);
}

TEST(PhysicsPresentation, TeleportCollapsesSamplesToTheNewPose)
{
    fg::JoltPhysicsWorld world;
    const auto           body = world.CreateBody(MakeFreeBox({0.0f, 50.0f, 0.0f}));
    world.SetLinearVelocity(body, {6.0f, 0.0f, 0.0f});
    world.StepFixed(2);

    const glm::vec3 target {-20.0f, 50.0f, 3.0f};
    world.SetTransform(body, target, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));

    glm::vec3 position {};
    glm::quat rotation {};
    ASSERT_TRUE(world.GetInterpolatedBodyPose(body, 0.5f, position, rotation));
    EXPECT_NEAR(position.x, target.x, 1e-5f);
    EXPECT_NEAR(position.y, target.y, 1e-5f);
    EXPECT_NEAR(position.z, target.z, 1e-5f);
}

TEST(PhysicsPresentation, TurnInPlaceKeepsPositionInterpolation)
{
    fg::JoltPhysicsWorld world;
    const auto           body = world.CreateBody(MakeFreeBox({0.0f, 50.0f, 0.0f}));
    world.SetLinearVelocity(body, {6.0f, 0.0f, 0.0f});
    world.StepFixed(1);
    world.StepFixed(1); // prev = tick N-1, curr = tick N

    glm::vec3 current {};
    glm::quat rotation {};
    world.GetTransform(body, current, rotation);

    glm::vec3 before {};
    ASSERT_TRUE(world.GetInterpolatedBodyPose(body, 0.5f, before, rotation));

    // Facing change at the same spot: must not collapse the position samples.
    const glm::quat turned = glm::angleAxis(glm::radians(90.0f), glm::vec3 {0.0f, 1.0f, 0.0f});
    world.SetTransform(body, current, turned);

    glm::vec3 after {};
    glm::quat presentedRotation {};
    ASSERT_TRUE(world.GetInterpolatedBodyPose(body, 0.5f, after, presentedRotation));
    EXPECT_NEAR(after.x, before.x, 1e-4f);
    EXPECT_NEAR(after.y, before.y, 1e-4f);
    EXPECT_NEAR(after.z, before.z, 1e-4f);
    EXPECT_NEAR(glm::dot(presentedRotation, turned), 1.0f, 1e-4f);
}
