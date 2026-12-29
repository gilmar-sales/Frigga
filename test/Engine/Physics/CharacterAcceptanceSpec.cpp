// Acceptance criteria of phase F1 in docs/physics-character-plan.md. The contract under test is
// documented on IPhysicsWorld; change the thresholds only together with that document.

#include "EmptyApp.hpp"

#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Physics/Physics.hpp>

#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace
{
    constexpr float kDt        = 1.0f / 60.0f;
    constexpr float kTolerance = 0.001f; // 1 mm
    constexpr float kSpeed     = 3.0f;
    constexpr float kRadius    = 0.3f;

    constexpr std::uint8_t kFloorLayer     = 0;
    constexpr std::uint8_t kCharacterLayer = 1;
    constexpr std::uint8_t kSensorLayer    = 2;
    constexpr std::uint8_t kGhostLayer     = 3;

    constexpr std::uint64_t kCharacter      = 100;
    constexpr std::uint64_t kOtherCharacter = 101;
    constexpr std::uint64_t kBox            = 200;
    constexpr std::uint64_t kSensor         = 300;

    const fra::Quat kIdentity{0.0f, 0.0f, 0.0f, 1.0f};
    const fra::Vec3 kForward{kSpeed, 0.0f, 0.0f};
    const fra::Vec3 kIdle{0.0f, 0.0f, 0.0f};

    fg::PhysicsBodyDesc MakeStaticBox(const fra::Vec3 &position, const fra::Vec3 &halfExtents,
                                      const fra::Quat &rotation = kIdentity)
    {
        fg::PhysicsBodyDesc desc{};
        desc.motion         = fg::BodyMotionType::Static;
        desc.shape          = fg::ColliderShape::Box;
        desc.position       = position;
        desc.rotation       = rotation;
        desc.halfExtents    = halfExtents;
        desc.collisionLayer = kFloorLayer;
        return desc;
    }

    void AddFloor(fg::JoltPhysicsWorld &world)
    {
        world.CreateBody(MakeStaticBox({0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f}));
    }

    /// Ramp rising towards +X whose top surface meets the floor at x = 1.
    void AddRamp(fg::JoltPhysicsWorld &world, float degrees)
    {
        const float angle = fra::Radians(degrees);
        const float s     = std::sin(angle);
        const float c     = std::cos(angle);
        world.CreateBody(MakeStaticBox(
            {1.0f + 4.0f * c + 0.25f * s, 4.0f * s - 0.25f * c, 0.0f}, {4.0f, 0.25f, 3.0f},
            fra::Quat{0.0f, 0.0f, std::sin(angle * 0.5f), std::cos(angle * 0.5f)}));
    }

    fg::PhysicsBodyHandle AddCharacter(fg::JoltPhysicsWorld &world,
                                       const fra::Vec3 &position = {0.0f, 0.0f, 0.0f},
                                       std::uint64_t entityId    = kCharacter)
    {
        fg::PhysicsCharacterDesc desc{};
        desc.position          = position;
        desc.radius            = kRadius;
        desc.height            = 1.0f;
        desc.collisionLayer    = kCharacterLayer;
        desc.collideWithLayers = static_cast<std::uint16_t>(0xffff & ~(1u << kGhostLayer));
        desc.entityId          = entityId;
        return world.CreateCharacter(desc);
    }

    fg::CharacterState StateOf(const fg::JoltPhysicsWorld &world, fg::PhysicsBodyHandle handle)
    {
        fg::CharacterState state{};
        EXPECT_TRUE(world.GetCharacterState(handle, state));
        return state;
    }

    fg::CharacterState Step(fg::JoltPhysicsWorld &world, fg::PhysicsBodyHandle handle,
                            const fra::Vec3 &velocity,
                            fg::CharacterStepMode mode = fg::CharacterStepMode::Live)
    {
        fg::CharacterState state{};
        EXPECT_TRUE(world.StepCharacter(handle, velocity, kDt, mode, state));
        return state;
    }

    /// One simulation tick in the order the engine uses: characters first, then the world.
    fg::CharacterState Tick(fg::JoltPhysicsWorld &world, fg::PhysicsBodyHandle handle,
                            const fra::Vec3 &velocity)
    {
        const auto state = Step(world, handle, velocity);
        world.StepFixed(1);
        return state;
    }

    void Settle(fg::JoltPhysicsWorld &world, fg::PhysicsBodyHandle handle, int ticks = 15)
    {
        for(int i = 0; i < ticks; ++i)
        {
            Tick(world, handle, kIdle);
        }
    }

    void ExpectNear(const fra::Vec3 &actual, const fra::Vec3 &expected, float tolerance)
    {
        EXPECT_NEAR(actual.x, expected.x, tolerance);
        EXPECT_NEAR(actual.y, expected.y, tolerance);
        EXPECT_NEAR(actual.z, expected.z, tolerance);
    }

    struct Scenario
    {
        const char *name;
        void (*build)(fg::JoltPhysicsWorld &);
        fra::Vec3 start;
        fra::Vec3 velocity;
        int settleTicks;
        int ticksBeforeSnapshot;
        int replayedTicks;
        /// Vertical velocity requested on the first tick after settling; 0 for none.
        float jumpSpeed;
        /// Guards against a scenario that passes without exercising its geometry.
        void (*check)(const fg::CharacterState &final);
    };

    const Scenario kScenarios[] = {
        {"floor",
         [](fg::JoltPhysicsWorld &w) { AddFloor(w); },
         {0, 0, 0},
         {kSpeed, 0, 1},
         15, 20,
         40, 0.0f,
         [](const fg::CharacterState &s) { EXPECT_GT(s.position.x, 2.5f); }},
        {"ramp",
         [](fg::JoltPhysicsWorld &w) {
             AddFloor(w);
             AddRamp(w, 20.0f);
         },                                            {0, 0, 0},
         {kSpeed, 0, 0},
         15, 35,
         40, 0.0f,
         [](const fg::CharacterState &s) {
             EXPECT_GT(s.position.y, 0.6f);
             EXPECT_EQ(s.ground, fg::CharacterGroundState::OnGround);
         }                                                                 },
        {"step",
         [](fg::JoltPhysicsWorld &w) {
             AddFloor(w);
             w.CreateBody(MakeStaticBox({3.0f, 0.15f, 0.0f}, {2.0f, 0.15f, 3.0f}));
         },                                            {0, 0, 0},
         {kSpeed, 0, 0},
         15, 14,
         40, 0.0f,
         [](const fg::CharacterState &s) {
             EXPECT_NEAR(s.position.y, 0.3f, 0.06f);
             EXPECT_GT(s.position.x, 1.5f);
         }                                                                 },
        {"wall",
         [](fg::JoltPhysicsWorld &w) {
             AddFloor(w);
             w.CreateBody(MakeStaticBox({2.0f, 2.0f, 0.0f}, {0.25f, 2.0f, 10.0f}));
         },                                            {0, 0, 0},
         {kSpeed, 0, 1.5f},
         15, 30,
         40, 0.0f,
         [](const fg::CharacterState &s) {
             EXPECT_LT(s.position.x, 1.75f - kRadius + 0.01f);
             EXPECT_GT(s.position.x, 1.2f);
             EXPECT_GT(s.position.z, 1.3f); // slides along the wall
         }                                                                 },
        {"fall",
         [](fg::JoltPhysicsWorld &w) { AddFloor(w); },
         {0, 3, 0},
         {1, 0, 0},
         0,  20,
         45, 0.0f,
         [](const fg::CharacterState &s) {
             EXPECT_NEAR(s.position.y, 0.0f, 0.05f);
             EXPECT_EQ(s.ground, fg::CharacterGroundState::OnGround);
         }                                                                 },
        {"jump",
         [](fg::JoltPhysicsWorld &w) { AddFloor(w); },
         {0, 0, 0},
         {1, 0, 0},
         15, 10,
         70, 5.0f,
         [](const fg::CharacterState &s) {
             EXPECT_NEAR(s.position.y, 0.0f, 0.05f);
             EXPECT_EQ(s.ground, fg::CharacterGroundState::OnGround);
         }                                                                 },
    };

    fra::Vec3 VelocityAt(const Scenario &scenario, int tick)
    {
        fra::Vec3 velocity = scenario.velocity;
        if(tick == 0)
        {
            velocity.y = scenario.jumpSpeed;
        }
        return velocity;
    }
} // namespace

TEST(CharacterAcceptance, CreatesAtRequestedPoseAndRejectsOtherHandles)
{
    fg::JoltPhysicsWorld world;
    const auto box       = world.CreateBody(MakeStaticBox({5, 0, 0}, {1, 1, 1}));
    const auto character = AddCharacter(world, {1.0f, 2.0f, 3.0f});
    ASSERT_TRUE(character.IsValid());
    ExpectNear(StateOf(world, character).position, {1.0f, 2.0f, 3.0f}, kTolerance);

    fg::CharacterState state{};
    fg::CharacterGroundInfo ground{};
    for(const auto handle: {box, fg::PhysicsBodyHandle{}})
    {
        EXPECT_FALSE(world.GetCharacterState(handle, state));
        EXPECT_FALSE(world.SetCharacterState(handle, state));
        EXPECT_FALSE(world.StepCharacter(handle, kIdle, kDt, fg::CharacterStepMode::Live, state));
        EXPECT_FALSE(world.GetCharacterGroundInfo(handle, ground));
    }
}

TEST(CharacterAcceptance, WalksOnFloorAtRequestedSpeed)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto character = AddCharacter(world);
    Settle(world, character);

    fg::CharacterState state{};
    for(int i = 0; i < 60; ++i)
    {
        state = Tick(world, character, kForward);
        EXPECT_EQ(state.ground, fg::CharacterGroundState::OnGround) << "tick " << i;
        EXPECT_NEAR(state.position.y, 0.0f, 0.05f) << "tick " << i;
    }
    EXPECT_NEAR(state.position.x, kSpeed, 0.05f);
}

TEST(CharacterAcceptance, StepCharacterLeavesOtherBodiesAndAccumulatorAlone)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    fg::PhysicsBodyDesc boxDesc = MakeStaticBox({1.0f, 3.0f, 0.0f}, {0.5f, 0.5f, 0.5f});
    boxDesc.motion              = fg::BodyMotionType::Dynamic;
    boxDesc.collisionLayer      = kCharacterLayer;
    const auto box              = world.CreateBody(boxDesc);
    const auto character        = AddCharacter(world);

    world.Step(kDt * 1.5f); // one tick, half a tick left in the accumulator
    const float alpha = world.GetInterpolationAlpha();
    fra::Vec3 before{};
    fra::Quat rotationBefore = kIdentity;
    world.GetTransform(box, before, rotationBefore);
    const auto velocityBefore = world.GetLinearVelocity(box);

    for(int i = 0; i < 30; ++i)
    {
        Step(world, character, kForward);
    }

    fra::Vec3 after{};
    fra::Quat rotationAfter = kIdentity;
    world.GetTransform(box, after, rotationAfter);
    ExpectNear(after, before, 0.0f);
    ExpectNear(world.GetLinearVelocity(box), velocityBefore, 0.0f);
    EXPECT_EQ(world.GetInterpolationAlpha(), alpha);
}

TEST(CharacterAcceptance, WorldStepDoesNotMoveCharacters)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto character = AddCharacter(world, {0.0f, 3.0f, 0.0f});
    world.SetLinearVelocity(character, kForward);
    world.StepFixed(30);
    ExpectNear(StateOf(world, character).position, {0.0f, 3.0f, 0.0f}, kTolerance);
}

TEST(CharacterAcceptance, RestoredStateReplaysTheSameTrajectory)
{
    for(const auto &scenario: kScenarios)
    {
        SCOPED_TRACE(scenario.name);
        fg::JoltPhysicsWorld world;
        scenario.build(world);
        const auto character = AddCharacter(world, scenario.start);
        Settle(world, character, scenario.settleTicks);

        for(int i = 0; i < scenario.ticksBeforeSnapshot; ++i)
        {
            Tick(world, character, VelocityAt(scenario, i));
        }
        const auto snapshot = StateOf(world, character);

        std::vector<fg::CharacterState> original;
        for(int i = 0; i < scenario.replayedTicks; ++i)
        {
            original.push_back(
                Tick(world, character, VelocityAt(scenario, scenario.ticksBeforeSnapshot + i)));
        }
        scenario.check(original.back());

        // Rewind in the same world, as client reconciliation does.
        ASSERT_TRUE(world.SetCharacterState(character, snapshot));
        // Apply to a world that never ran the trajectory, as a server state arriving does.
        fg::JoltPhysicsWorld fresh;
        scenario.build(fresh);
        const auto other = AddCharacter(fresh, {-5.0f, 0.0f, -5.0f});
        Settle(fresh, other);
        ASSERT_TRUE(fresh.SetCharacterState(other, snapshot));

        for(int i = 0; i < scenario.replayedTicks; ++i)
        {
            SCOPED_TRACE(i);
            const auto velocity = VelocityAt(scenario, scenario.ticksBeforeSnapshot + i);
            const auto rewound  = Step(world, character, velocity, fg::CharacterStepMode::Replay);
            const auto remote   = Step(fresh, other, velocity, fg::CharacterStepMode::Replay);
            ExpectNear(rewound.position, original[i].position, kTolerance);
            ExpectNear(remote.position, original[i].position, kTolerance);
            if(::testing::Test::HasFailure())
            {
                return; // the first diverging tick is the useful one
            }
        }
    }
}

TEST(CharacterAcceptance, JumpReachesBallisticHeight)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto character = AddCharacter(world);
    Settle(world, character);

    float apex = 0.0f;
    Tick(world, character, {0.0f, 5.0f, 0.0f});
    for(int i = 0; i < 90; ++i)
    {
        apex = std::max(apex, Tick(world, character, kIdle).position.y);
    }
    EXPECT_GT(apex, 1.1f); // v^2 / 2g = 1.27 m
    EXPECT_LT(apex, 1.4f);
    EXPECT_EQ(StateOf(world, character).ground, fg::CharacterGroundState::OnGround);
}

TEST(CharacterAcceptance, CeilingCancelsUpwardVelocity)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    world.CreateBody(MakeStaticBox({0.0f, 2.3f, 0.0f}, {3.0f, 0.25f, 3.0f})); // underside 2.05
    const auto character = AddCharacter(world);
    Settle(world, character);

    Tick(world, character, {0.0f, 8.0f, 0.0f});
    int ticksUntilFalling = 0;
    while(ticksUntilFalling < 60 && Tick(world, character, kIdle).velocity.y > 0.0f)
    {
        ++ticksUntilFalling;
    }
    EXPECT_LT(ticksUntilFalling, 8); // gravity alone would take 48 ticks
}

TEST(CharacterAcceptance, DoesNotClimbSlopeSteeperThanMaximum)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    AddRamp(world, 60.0f);
    const auto character = AddCharacter(world);
    Settle(world, character);
    for(int i = 0; i < 90; ++i)
    {
        Tick(world, character, kForward);
    }
    EXPECT_LT(StateOf(world, character).position.y, 0.45f);
}

TEST(CharacterAcceptance, IgnoresExcludedLayersAndIsBlockedByOtherCharacters)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    auto ghostWall           = MakeStaticBox({1.0f, 1.0f, 0.0f}, {0.1f, 1.0f, 2.0f});
    ghostWall.collisionLayer = kGhostLayer;
    world.CreateBody(ghostWall);
    const auto first  = AddCharacter(world);
    const auto second = AddCharacter(world, {3.0f, 0.0f, 0.0f}, kOtherCharacter);
    Settle(world, first);

    for(int i = 0; i < 90; ++i)
    {
        Tick(world, first, kForward);
    }
    const float x = StateOf(world, first).position.x;
    EXPECT_GT(x, 1.5f);                          // went through the excluded wall
    EXPECT_LT(x, 3.0f - 2.0f * kRadius + 0.05f); // stopped at the other character
    EXPECT_NEAR(StateOf(world, second).position.x, 3.0f, 0.02f);
}

namespace
{
    struct PushSetup
    {
        fg::JoltPhysicsWorld world;
        fg::PhysicsBodyHandle box;
        fg::PhysicsBodyHandle character;

        PushSetup()
        {
            AddFloor(world);
            auto desc           = MakeStaticBox({1.5f, 0.5f, 0.0f}, {0.5f, 0.5f, 0.5f});
            desc.motion         = fg::BodyMotionType::Dynamic;
            desc.collisionLayer = kCharacterLayer;
            desc.mass           = 2.0f;
            desc.entityId       = kBox;
            box                 = world.CreateBody(desc);
            character           = AddCharacter(world);
            Settle(world, character, 60);
            (void)world.DrainContactEvents();
            (void)world.DrainTriggerEvents();
        }

        fra::Vec3 BoxPosition() const
        {
            fra::Vec3 position{};
            fra::Quat rotation = kIdentity;
            world.GetTransform(box, position, rotation);
            return position;
        }
    };

    bool InvolvesCharacter(const fg::PhysicsContactEvent &event)
    {
        return event.entityA == kCharacter || event.entityB == kCharacter;
    }
} // namespace

TEST(CharacterAcceptance, LiveStepPushesBodiesAndReportsContacts)
{
    PushSetup setup;
    bool reported = false;
    for(int i = 0; i < 90; ++i)
    {
        Tick(setup.world, setup.character, kForward);
        for(const auto &event: setup.world.DrainContactEvents())
        {
            reported |= event.kind == fg::PhysicsContactKind::CharacterBody &&
                        InvolvesCharacter(event) &&
                        (event.entityA == kBox || event.entityB == kBox);
        }
    }
    EXPECT_GT(setup.BoxPosition().x, 1.8f);
    EXPECT_TRUE(reported);
}

TEST(CharacterAcceptance, ReplayStepHasNoSideEffects)
{
    PushSetup setup;
    const auto start  = StateOf(setup.world, setup.character);
    const auto before = setup.BoxPosition();
    fg::CharacterState state{};
    for(int i = 0; i < 60; ++i)
    {
        state = Step(setup.world, setup.character, kForward, fg::CharacterStepMode::Replay);
    }
    EXPECT_LT(state.position.x, 1.0f - kRadius + 0.05f); // still blocked by the box
    EXPECT_GT(state.position.x, 0.5f);

    ASSERT_TRUE(setup.world.SetCharacterState(setup.character, start));
    setup.world.StepFixed(1);
    ExpectNear(setup.BoxPosition(), before, kTolerance);
    for(const auto &event: setup.world.DrainContactEvents())
    {
        EXPECT_FALSE(InvolvesCharacter(event));
    }
    for(const auto &event: setup.world.DrainTriggerEvents())
    {
        EXPECT_NE(event.otherEntity, kCharacter);
    }
}

TEST(CharacterAcceptance, QueriesReportTheCharacterEntity)
{
    fg::JoltPhysicsWorld world;
    const auto character = AddCharacter(world);

    const auto hit = world.Raycast({0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 10.0f);
    ASSERT_TRUE(hit.hit);
    EXPECT_EQ(hit.entityId, kCharacter);
    EXPECT_EQ(hit.body.id, character.id);
    EXPECT_NEAR(hit.point.y, 1.0f + 2.0f * kRadius, 0.05f);

    fg::QueryFilter filter{};
    filter.ignoreEntity = kCharacter;
    EXPECT_FALSE(world.Raycast({0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 10.0f, filter).hit);
}

TEST(CharacterAcceptance, StaticSensorSeesCharacterEnterAndExit)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    auto desc           = MakeStaticBox({2.0f, 1.0f, 0.0f}, {0.5f, 1.0f, 2.0f});
    desc.isSensor       = true;
    desc.collisionLayer = kSensorLayer;
    desc.entityId       = kSensor;
    world.CreateBody(desc);
    const auto character = AddCharacter(world);
    Settle(world, character);
    (void)world.DrainTriggerEvents();

    int enters = 0;
    int exits  = 0;
    for(int i = 0; i < 90; ++i)
    {
        Tick(world, character, kForward);
        for(const auto &event: world.DrainTriggerEvents())
        {
            if(event.sensorEntity != kSensor || event.otherEntity != kCharacter)
            {
                continue;
            }
            enters += event.type == fg::TriggerEventType::Enter;
            exits += event.type == fg::TriggerEventType::Exit;
        }
    }
    EXPECT_EQ(enters, 1);
    EXPECT_EQ(exits, 1);
}

TEST(CharacterAcceptance, CorrectionKeepsInterpolationSamplesAndTeleportCollapsesThem)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto character = AddCharacter(world);
    Settle(world, character);
    const auto before = StateOf(world, character);
    const auto after  = Tick(world, character, kForward);

    const auto xAt = [&](float alpha) {
        fra::Vec3 position{};
        fra::Quat rotation = kIdentity;
        EXPECT_TRUE(world.GetInterpolatedBodyPose(character, alpha, position, rotation));
        return position.x;
    };
    EXPECT_NEAR(xAt(0.0f), before.position.x, kTolerance);
    EXPECT_NEAR(xAt(1.0f), after.position.x, kTolerance);

    auto corrected       = after;
    corrected.position.x = 7.0f;
    ASSERT_TRUE(world.SetCharacterState(character, corrected));
    EXPECT_NEAR(xAt(0.0f), before.position.x, kTolerance);

    world.SetTransform(character, {4.0f, 0.0f, 0.0f}, kIdentity);
    EXPECT_NEAR(StateOf(world, character).position.x, 4.0f, kTolerance);
    EXPECT_NEAR(xAt(0.0f), 4.0f, kTolerance);
    EXPECT_NEAR(xAt(1.0f), 4.0f, kTolerance);
}

TEST(CharacterAcceptance, RigidBodyCallsActOnTheCharacter)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto character = AddCharacter(world, {1.0f, 0.0f, 0.0f});
    Settle(world, character);

    fra::Vec3 position{};
    fra::Quat rotation = kIdentity;
    world.GetTransform(character, position, rotation);
    ExpectNear(position, StateOf(world, character).position, kTolerance);

    world.SetLinearVelocity(character, kForward);
    ExpectNear(world.GetLinearVelocity(character), kForward, kTolerance);
    world.SetLinearVelocity(character, kIdle);

    world.AddImpulse(character, {0.0f, 70.0f * 5.0f, 0.0f}); // default mass 70 kg
    EXPECT_NEAR(world.GetLinearVelocity(character).y, 5.0f, 0.01f);
    Tick(world, character, kIdle);
    EXPECT_GT(Tick(world, character, kIdle).position.y, 0.1f);

    world.DestroyBody(character);
    fg::CharacterState state{};
    EXPECT_FALSE(world.GetCharacterState(character, state));
    EXPECT_FALSE(world.Raycast({1.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 4.5f).hit);
}

TEST(CharacterAcceptance, RejectsNonFiniteInput)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto character = AddCharacter(world);
    Settle(world, character);
    const auto before = StateOf(world, character);

    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float inf = std::numeric_limits<float>::infinity();
    fg::CharacterState out{};
    const auto live = fg::CharacterStepMode::Live;
    EXPECT_FALSE(world.StepCharacter(character, {nan, 0, 0}, kDt, live, out));
    EXPECT_FALSE(world.StepCharacter(character, {0, inf, 0}, kDt, live, out));
    EXPECT_FALSE(world.StepCharacter(character, kForward, 0.0f, live, out));
    EXPECT_FALSE(world.StepCharacter(character, kForward, -kDt, live, out));
    EXPECT_FALSE(world.StepCharacter(character, kForward, nan, live, out));

    auto bad       = before;
    bad.position.z = nan;
    EXPECT_FALSE(world.SetCharacterState(character, bad));
    bad            = before;
    bad.velocity.x = inf;
    EXPECT_FALSE(world.SetCharacterState(character, bad));
    bad                    = before;
    bad.platformVelocity.z = nan;
    EXPECT_FALSE(world.SetCharacterState(character, bad));
    bad            = before;
    bad.rotation.w = nan;
    EXPECT_FALSE(world.SetCharacterState(character, bad));

    ExpectNear(StateOf(world, character).position, before.position, 0.0f);
}

TEST(CharacterAcceptance, ClearAndDestructionReleaseLiveCharacters)
{
    auto world = std::make_unique<fg::JoltPhysicsWorld>();
    AddFloor(*world);
    const auto first = AddCharacter(*world);
    AddCharacter(*world, {2.0f, 0.0f, 0.0f}, kOtherCharacter);
    Settle(*world, first);

    world->Clear();
    fg::CharacterState state{};
    EXPECT_FALSE(world->GetCharacterState(first, state));

    AddFloor(*world);
    const auto again = AddCharacter(*world);
    ASSERT_TRUE(again.IsValid());
    Settle(*world, again);
    world.reset(); // destroyed with a live character
}

TEST(CharacterAcceptance, FacadeResolvesTheEntityCharacter)
{
    auto app      = skr::ApplicationBuilder()
                        .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithComponent<fg::TransformComponent>()
                           .WithComponent<fg::RigidBodyComponent>()
                           .WithPipeline([](fr::PipelineBuilder &pipeline) {
                               pipeline.WithName("Simulation");
                           });
                        })
                        .Build<EmptyApp>();
    auto registry = app->GetRootServiceProvider()->GetService<fr::Registry>();
    auto world    = skr::MakeArc<fg::JoltPhysicsWorld>();
    fg::Physics physics(registry, world);
    AddFloor(*world);

    const auto handle = AddCharacter(*world);
    const auto entity =
        registry->CreateEntity(fg::NameComponent{.name = "Hero"}, fg::TransformComponent{},
                               fg::RigidBodyComponent{.body = handle});
    const auto plain = registry->CreateEntity(fg::NameComponent{.name = "Plain"},
                                              fg::TransformComponent{}, fg::RigidBodyComponent{});

    registry->ExecuteTasks(); // components are queued until then

    for(int i = 0; i < 15; ++i)
    {
        EXPECT_TRUE(physics.StepCharacter(entity, kIdle, kDt));
        world->StepFixed(1);
    }
    EXPECT_TRUE(physics.IsCharacterGrounded(entity));
    EXPECT_NEAR(physics.GetCharacterGroundInfo(entity).normal.y, 1.0f, 0.01f);

    fg::CharacterState state{};
    ASSERT_TRUE(physics.GetCharacterState(entity, state));
    state.position.x = 2.0f;
    EXPECT_TRUE(physics.SetCharacterState(entity, state));
    ASSERT_TRUE(physics.GetCharacterState(entity, state));
    EXPECT_NEAR(state.position.x, 2.0f, kTolerance);

    physics.TeleportCharacter(entity, {0.0f, 4.0f, 0.0f});
    ASSERT_TRUE(physics.GetCharacterState(entity, state));
    ExpectNear(state.position, {0.0f, 4.0f, 0.0f}, kTolerance);
    EXPECT_FALSE(physics.IsCharacterGrounded(entity));

    EXPECT_FALSE(physics.StepCharacter(plain, kIdle, kDt));
    EXPECT_FALSE(physics.GetCharacterState(plain, state));
    EXPECT_FALSE(physics.SetCharacterState(plain, state));
}

TEST(CharacterAcceptance, RidesARisingPlatformWithoutLosingSupport)
{
    fg::JoltPhysicsWorld world;
    auto desc            = MakeStaticBox({0.0f, -0.25f, 0.0f}, {2.0f, 0.25f, 2.0f});
    desc.motion          = fg::BodyMotionType::Kinematic;
    desc.collisionLayer  = kCharacterLayer;
    const auto platform  = world.CreateBody(desc);
    const auto character = AddCharacter(world);
    Settle(world, character);

    world.SetLinearVelocity(platform, {0.0f, 1.0f, 0.0f});
    for(int i = 0; i < 90; ++i)
    {
        const auto state = Tick(world, character, kIdle);
        if(i > 5)
        {
            EXPECT_EQ(state.ground, fg::CharacterGroundState::OnGround) << "tick " << i;
        }
        if(::testing::Test::HasFailure())
        {
            return;
        }
    }
    EXPECT_NEAR(StateOf(world, character).position.y, 1.5f, 0.1f);
}

TEST(CharacterAcceptance, GroundInfoReportsTheCharacterPosition)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto character = AddCharacter(world, {1.0f, 0.0f, 2.0f});
    Settle(world, character);

    fg::CharacterGroundInfo ground{};
    ASSERT_TRUE(world.GetCharacterGroundInfo(character, ground));
    ExpectNear(ground.position, StateOf(world, character).position, kTolerance);

    auto airborne       = StateOf(world, character);
    airborne.position.y = 10.0f;
    ASSERT_TRUE(world.SetCharacterState(character, airborne));
    ASSERT_TRUE(world.GetCharacterGroundInfo(character, ground));
    EXPECT_FALSE(ground.grounded);
    ExpectNear(ground.normal, {0.0f, 1.0f, 0.0f}, kTolerance);
}

TEST(CharacterAcceptance, ContactBetweenCharactersHasItsOwnKind)
{
    fg::JoltPhysicsWorld world;
    AddFloor(world);
    const auto first = AddCharacter(world);
    AddCharacter(world, {1.0f, 0.0f, 0.0f}, kOtherCharacter);
    Settle(world, first);

    int characterPairs = 0;
    for(int i = 0; i < 60; ++i)
    {
        Tick(world, first, kForward);
        for(const auto &event: world.DrainContactEvents())
        {
            EXPECT_EQ(event.kind, fg::PhysicsContactKind::CharacterCharacter);
            ++characterPairs;
        }
    }
    EXPECT_GT(characterPairs, 0);
}

namespace
{
    constexpr float kPlatformSpeed = 2.0f;

    /// A character settled on a long platform that then starts moving towards +X.
    struct PlatformSetup
    {
        fg::JoltPhysicsWorld world;
        fg::PhysicsBodyHandle platform;
        fg::PhysicsBodyHandle character;

        PlatformSetup()
        {
            auto desc           = MakeStaticBox({0.0f, -0.25f, 0.0f}, {20.0f, 0.25f, 5.0f});
            desc.motion         = fg::BodyMotionType::Kinematic;
            desc.collisionLayer = kCharacterLayer;
            platform            = world.CreateBody(desc);
            character           = AddCharacter(world);
            Settle(world, character);
            world.SetLinearVelocity(platform, {kPlatformSpeed, 0.0f, 0.0f});
        }

        float PlatformX() const
        {
            fra::Vec3 position{};
            fra::Quat rotation = kIdentity;
            world.GetTransform(platform, position, rotation);
            return position.x;
        }

        /// Character position along X as seen from the platform.
        float RelativeX() const
        {
            return StateOf(world, character).position.x - PlatformX();
        }
    };
} // namespace

TEST(CharacterAcceptance, PlatformCarriesAnIdleCharacter)
{
    PlatformSetup setup;
    for(int i = 0; i < 90; ++i)
    {
        const auto state = Tick(setup.world, setup.character, kIdle);
        ASSERT_EQ(state.ground, fg::CharacterGroundState::OnGround) << "tick " << i;
        ASSERT_NEAR(setup.RelativeX(), 0.0f, 0.05f) << "tick " << i;
    }
    EXPECT_NEAR(StateOf(setup.world, setup.character).platformVelocity.x, kPlatformSpeed, 0.01f);

    setup.world.SetLinearVelocity(setup.platform, kIdle);
    Tick(setup.world, setup.character, kIdle);
    const float stopped = StateOf(setup.world, setup.character).position.x;
    for(int i = 0; i < 30; ++i)
    {
        Tick(setup.world, setup.character, kIdle);
    }
    EXPECT_NEAR(StateOf(setup.world, setup.character).position.x, stopped, 0.01f);
}

TEST(CharacterAcceptance, WalkingOnAPlatformIsRelativeToIt)
{
    PlatformSetup setup;
    for(int i = 0; i < 60; ++i)
    {
        Tick(setup.world, setup.character, kForward);
    }
    EXPECT_NEAR(setup.RelativeX(), kSpeed, 0.1f);
}

TEST(CharacterAcceptance, JumpFromAPlatformKeepsItsMomentum)
{
    PlatformSetup setup;
    Tick(setup.world, setup.character, kIdle);
    Tick(setup.world, setup.character, {0.0f, 5.0f, 0.0f});
    for(int i = 0; i < 90; ++i)
    {
        Tick(setup.world, setup.character, kIdle);
        ASSERT_NEAR(setup.RelativeX(), 0.0f, 0.1f) << "tick " << i;
    }
    EXPECT_EQ(StateOf(setup.world, setup.character).ground, fg::CharacterGroundState::OnGround);
}

TEST(CharacterAcceptance, InheritedVelocityIsPartOfTheStateAndEndsOnStaticGround)
{
    PlatformSetup setup;
    Tick(setup.world, setup.character, kIdle);
    Tick(setup.world, setup.character, {0.0f, 5.0f, 0.0f});
    for(int i = 0; i < 10; ++i)
    {
        Tick(setup.world, setup.character, kIdle);
    }
    const auto airborne = StateOf(setup.world, setup.character);
    ASSERT_NEAR(airborne.platformVelocity.x, kPlatformSpeed, 0.01f);

    // A world with no platform: the momentum can only come from the state.
    fg::JoltPhysicsWorld fresh;
    AddFloor(fresh);
    const auto other = AddCharacter(fresh);
    ASSERT_TRUE(fresh.SetCharacterState(other, airborne));
    for(int i = 0; i < 25; ++i)
    {
        const auto expected = Tick(setup.world, setup.character, kIdle);
        const auto actual   = Step(fresh, other, kIdle, fg::CharacterStepMode::Replay);
        ExpectNear(actual.position, expected.position, kTolerance);
        if(::testing::Test::HasFailure())
        {
            return;
        }
    }

    for(int i = 0; i < 60; ++i)
    {
        Tick(fresh, other, kIdle);
    }
    const auto landed = StateOf(fresh, other);
    EXPECT_EQ(landed.ground, fg::CharacterGroundState::OnGround);
    ExpectNear(landed.platformVelocity, kIdle, kTolerance);
    ExpectNear(landed.velocity, kIdle, 0.2f);
}
