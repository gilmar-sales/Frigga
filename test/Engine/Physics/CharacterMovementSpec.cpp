// World half of phase F2 (docs/physics-character-plan.md): automatic character movement and
// kinematic targets, as documented on IPhysicsWorld.

#include <Frigga/Physics/JoltPhysicsWorld.hpp>

#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>

#include <algorithm>
#include <limits>
#include <thread>
#include <vector>

namespace
{
    constexpr float kDt    = 1.0f / 60.0f;
    constexpr float kSpeed = 3.0f;
    const fra::Quat kUp{0.0f, 0.0f, 0.0f, 1.0f};
    const fra::Vec3 kForward{kSpeed, 0.0f, 0.0f};
    const fra::Vec3 kIdle{0.0f, 0.0f, 0.0f};

    fg::PhysicsBodyHandle AddSlab(fg::JoltPhysicsWorld &world, fg::BodyMotionType motion)
    {
        fg::PhysicsBodyDesc desc{};
        desc.motion         = motion;
        desc.shape          = fg::ColliderShape::Box;
        desc.position       = {0.0f, -0.25f, 0.0f};
        desc.halfExtents    = {20.0f, 0.25f, 5.0f};
        desc.collisionLayer = motion == fg::BodyMotionType::Static ? 0 : 1;
        return world.CreateBody(desc);
    }

    fg::PhysicsBodyHandle AddCharacter(fg::JoltPhysicsWorld &world, const fra::Vec3 &position = {})
    {
        fg::PhysicsCharacterDesc desc{};
        desc.position = position;
        desc.radius   = 0.3f;
        desc.entityId = 100;
        return world.CreateCharacter(desc);
    }

    fg::CharacterState StateOf(const fg::JoltPhysicsWorld &world, fg::PhysicsBodyHandle handle)
    {
        fg::CharacterState state{};
        EXPECT_TRUE(world.GetCharacterState(handle, state));
        return state;
    }

    fra::Vec3 PositionOf(const fg::JoltPhysicsWorld &world, fg::PhysicsBodyHandle handle)
    {
        fra::Vec3 position{};
        fra::Quat rotation = kUp;
        world.GetTransform(handle, position, rotation);
        return position;
    }
} // namespace

TEST(CharacterMovement, MovesOncePerFixedTick)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kForward);

    world.StepFixed(60);
    EXPECT_NEAR(StateOf(world, character).position.x, kSpeed, 0.05f);

    const float before = StateOf(world, character).position.x;
    world.Step(kDt * 0.5f);
    EXPECT_EQ(StateOf(world, character).position.x, before);
    world.Step(kDt * 0.6f);
    EXPECT_NEAR(StateOf(world, character).position.x - before, kSpeed * kDt, 0.005f);
    world.Step(kDt * 2.0f);
    EXPECT_NEAR(StateOf(world, character).position.x - before, 3.0f * kSpeed * kDt, 0.005f);
}

TEST(CharacterMovement, IdleMovementFallsAndLands)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world, {0.0f, 3.0f, 0.0f});
    world.SetCharacterMovement(character, kIdle);
    world.StepFixed(90);
    EXPECT_NEAR(StateOf(world, character).position.y, 0.0f, 0.05f);
    EXPECT_EQ(StateOf(world, character).ground, fg::CharacterGroundState::OnGround);
}

TEST(CharacterMovement, JumpIsConsumedByOneTick)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kIdle);
    world.StepFixed(15);

    world.SetCharacterMovement(character, {0.0f, 5.0f, 0.0f});
    float apex = 0.0f;
    for(int i = 0; i < 90; ++i)
    {
        world.StepFixed(1);
        apex = std::max(apex, StateOf(world, character).position.y);
    }
    EXPECT_GT(apex, 1.1f);
    EXPECT_LT(apex, 1.4f);
    EXPECT_EQ(StateOf(world, character).ground, fg::CharacterGroundState::OnGround);
}

TEST(CharacterMovement, LiveStepTakesOverButReplayDoesNot)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kForward);
    fg::CharacterState out{};

    for(int i = 0; i < 30; ++i)
    {
        world.StepCharacter(character, kForward, kDt, fg::CharacterStepMode::Live, out);
        world.StepFixed(1);
    }
    EXPECT_NEAR(StateOf(world, character).position.x, 30 * kSpeed * kDt, 0.05f);

    world.StepFixed(30); // automatic again
    EXPECT_NEAR(StateOf(world, character).position.x, 60 * kSpeed * kDt, 0.05f);

    world.StepCharacter(character, kForward, kDt, fg::CharacterStepMode::Replay, out);
    world.StepFixed(1);
    EXPECT_NEAR(StateOf(world, character).position.x, 62 * kSpeed * kDt, 0.05f);
}

TEST(CharacterMovement, IgnoresNonFiniteMovement)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kForward);
    world.SetCharacterMovement(character, {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f});
    world.StepFixed(30);
    EXPECT_NEAR(StateOf(world, character).position.x, 30 * kSpeed * kDt, 0.05f);
}

TEST(CharacterMovement, PresentedPoseAdvancesEvenlyAt144Hz)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kForward);
    world.StepFixed(15);

    constexpr float frame = 1.0f / 144.0f;
    float previous        = 0.0f;
    for(int i = 0; i < 144; ++i)
    {
        world.Step(frame);
        fra::Vec3 position{};
        fra::Quat rotation = kUp;
        ASSERT_TRUE(world.GetInterpolatedBodyPose(character, world.GetInterpolationAlpha(),
                                                  position, rotation));
        if(i > 3)
        {
            ASSERT_NEAR(position.x - previous, kSpeed * frame, 0.002f) << "frame " << i;
        }
        previous = position.x;
    }
}

TEST(CharacterMovement, KinematicTargetIsReachedOnTheNextTickAndHeld)
{
    fg::JoltPhysicsWorld world;
    const auto platform = AddSlab(world, fg::BodyMotionType::Kinematic);
    world.SetKinematicTarget(platform, {0.5f, -0.25f, 0.0f}, kUp);
    EXPECT_NEAR(PositionOf(world, platform).x, 0.0f, 1e-4f);
    world.StepFixed(1);
    EXPECT_NEAR(PositionOf(world, platform).x, 0.5f, 1e-3f);
    world.StepFixed(10);
    EXPECT_NEAR(PositionOf(world, platform).x, 0.5f, 1e-3f);
    EXPECT_NEAR(world.GetLinearVelocity(platform).x, 0.0f, 0.01f);

    world.SetKinematicTarget(platform, {50.0f, -0.25f, 0.0f}, kUp); // too far: teleport
    EXPECT_NEAR(PositionOf(world, platform).x, 50.0f, 1e-3f);
    EXPECT_NEAR(world.GetLinearVelocity(platform).x, 0.0f, 0.01f);

    world.SetKinematicTarget(platform, {50.5f, -0.25f, 0.0f}, kUp);
    world.SetTransform(platform, {10.0f, -0.25f, 0.0f}, kUp);
    world.StepFixed(2);
    EXPECT_NEAR(PositionOf(world, platform).x, 10.0f, 1e-3f);
}

TEST(CharacterMovement, KinematicTargetsCarryACharacter)
{
    fg::JoltPhysicsWorld world;
    const auto platform  = AddSlab(world, fg::BodyMotionType::Kinematic);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kIdle);
    world.StepFixed(15);

    float x = 0.0f;
    for(int i = 0; i < 90; ++i)
    {
        x += 2.0f * kDt;
        world.SetKinematicTarget(platform, {x, -0.25f, 0.0f}, kUp);
        world.StepFixed(1);
        ASSERT_NEAR(StateOf(world, character).position.x - PositionOf(world, platform).x, 0.0f,
                    0.05f)
            << "tick " << i;
    }
    EXPECT_NEAR(StateOf(world, character).platformVelocity.x, 2.0f, 0.02f);
}

TEST(CharacterMovement, ManualStepDropsAPendingJump)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kIdle);
    world.StepFixed(15);

    fg::CharacterState out{};
    world.SetCharacterMovement(character, {0.0f, 5.0f, 0.0f});
    world.StepCharacter(character, kIdle, kDt, fg::CharacterStepMode::Live, out);
    world.StepFixed(1);
    for(int i = 0; i < 30; ++i)
    {
        world.StepFixed(1);
        ASSERT_LT(StateOf(world, character).position.y, 0.1f) << "tick " << i;
    }
}

TEST(CharacterMovement, TeleportStopsTheMovementButTurningDoesNot)
{
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);
    const auto character = AddCharacter(world);
    world.SetCharacterMovement(character, kForward);
    world.StepFixed(30);

    world.SetTransform(character, PositionOf(world, character), {0.0f, 1.0f, 0.0f, 0.0f});
    const float turned = StateOf(world, character).position.x;
    world.StepFixed(30);
    EXPECT_GT(StateOf(world, character).position.x, turned + 1.0f);

    world.SetTransform(character, {-5.0f, 0.0f, 0.0f}, kUp);
    world.StepFixed(30);
    EXPECT_NEAR(StateOf(world, character).position.x, -5.0f, 0.01f);
}

TEST(CharacterMovement, TargetsAndStepsMayComeFromSeveralThreads)
{
    constexpr int kThreads   = 8;
    constexpr int kPerThread = 64;
    fg::JoltPhysicsWorld world;
    AddSlab(world, fg::BodyMotionType::Static);

    std::vector<fg::PhysicsBodyHandle> platforms;
    std::vector<fg::PhysicsBodyHandle> characters;
    for(int i = 0; i < kThreads * kPerThread; ++i)
    {
        fg::PhysicsBodyDesc desc{};
        desc.motion         = fg::BodyMotionType::Kinematic;
        desc.shape          = fg::ColliderShape::Box;
        desc.position       = {0.0f, 20.0f + static_cast<float>(i) * 3.0f, 0.0f};
        desc.collisionLayer = 1;
        platforms.push_back(world.CreateBody(desc));
    }
    for(int i = 0; i < kThreads; ++i)
    {
        characters.push_back(AddCharacter(world, {static_cast<float>(i) * 2.0f, 0.0f, 0.0f}));
    }

    for(int round = 1; round <= 5; ++round)
    {
        std::vector<std::thread> threads;
        for(int t = 0; t < kThreads; ++t)
        {
            threads.emplace_back([&, t, round] {
                for(int i = 0; i < kPerThread; ++i)
                {
                    const int index = t * kPerThread + i;
                    world.SetKinematicTarget(platforms[index],
                                             {0.1f * static_cast<float>(round),
                                              20.0f + static_cast<float>(index) * 3.0f, 0.0f},
                                             kUp);
                }
                fg::CharacterState out{};
                world.StepCharacter(characters[t], {0.0f, 0.0f, 1.0f}, kDt,
                                    fg::CharacterStepMode::Live, out);
            });
        }
        for(auto &thread: threads)
        {
            thread.join();
        }
        world.StepFixed(1);
    }

    for(const auto platform: platforms)
    {
        ASSERT_NEAR(PositionOf(world, platform).x, 0.5f, 1e-3f);
    }
    for(const auto character: characters)
    {
        EXPECT_NEAR(StateOf(world, character).position.z, 5 * kDt, 0.01f);
    }
}
