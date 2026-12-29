// Worker threads that do not get scheduled leave finished jobs in Jolt's queue until its pool
// runs out. Jolt recovers by waiting for them; that must not abort Debug builds.

#include <Frigga/Physics/JoltPhysicsWorld.hpp>

#include <gtest/gtest.h>

#ifdef __linux__
#include <sched.h>
#endif

TEST(JoltJobStarvation, ManyTicksOnOneCoreDoNotAbort)
{
#ifndef __linux__
    GTEST_SKIP() << "needs sched_setaffinity";
#else
    cpu_set_t previous;
    ASSERT_EQ(sched_getaffinity(0, sizeof(previous), &previous), 0);
    cpu_set_t single;
    CPU_ZERO(&single);
    for(int cpu = 0; cpu < CPU_SETSIZE; ++cpu)
    {
        if(CPU_ISSET(cpu, &previous))
        {
            CPU_SET(cpu, &single);
            break;
        }
    }
    // Before the world exists, so its workers inherit the single core.
    ASSERT_EQ(sched_setaffinity(0, sizeof(single), &single), 0);

    {
        fg::JoltPhysicsWorld world;
        fg::PhysicsBodyDesc box{};
        box.collisionLayer = 1;
        box.position       = {0.0f, 100.0f, 0.0f};
        const auto body    = world.CreateBody(box);
        world.StepFixed(2000);

        fra::Vec3 position{};
        fra::Quat rotation{0.0f, 0.0f, 0.0f, 1.0f};
        world.GetTransform(body, position, rotation);
        EXPECT_LT(position.y, 0.0f); // every tick ran
    }

    ASSERT_EQ(sched_setaffinity(0, sizeof(previous), &previous), 0);
#endif
}
