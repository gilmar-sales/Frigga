#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>
#include <Frigga/ECS/EulerAngles.hpp>

namespace
{
    void ExpectSameRotation(const fra::Quat &a, const fra::Quat &b)
    {
        EXPECT_NEAR(std::abs(fra::Dot(a, b)), 1.0f, 1e-5f);
    }
} // namespace

TEST(EulerAnglesSpec, SingleAxisMatchesAngleAxis)
{
    const float angle = fra::Radians(40.0f);
    ExpectSameRotation(fg::FromEulerAngles({angle, 0, 0}), fra::AngleAxis(angle, {1, 0, 0}));
    ExpectSameRotation(fg::FromEulerAngles({0, angle, 0}), fra::AngleAxis(angle, {0, 1, 0}));
    ExpectSameRotation(fg::FromEulerAngles({0, 0, angle}), fra::AngleAxis(angle, {0, 0, 1}));
}

TEST(EulerAnglesSpec, ComposesRollYawPitch)
{
    const fra::Vec3 euler {0.4f, -0.7f, 1.2f};
    ExpectSameRotation(fg::FromEulerAngles(euler), fra::AngleAxis(euler.z, {0, 0, 1}) *
                                                       fra::AngleAxis(euler.y, {0, 1, 0}) *
                                                       fra::AngleAxis(euler.x, {1, 0, 0}));
}

TEST(EulerAnglesSpec, RoundTripsAngles)
{
    const fra::Vec3 euler {0.4f, -0.7f, 1.2f};
    const fra::Vec3 result = fg::ToEulerAngles(fg::FromEulerAngles(euler));
    EXPECT_NEAR(result.x, euler.x, 1e-5f);
    EXPECT_NEAR(result.y, euler.y, 1e-5f);
    EXPECT_NEAR(result.z, euler.z, 1e-5f);
}

TEST(EulerAnglesSpec, IdentityIsZero)
{
    EXPECT_EQ(fg::ToEulerAngles(fra::Quat::Identity()), fra::Vec3(0.0f));
}

TEST(EulerAnglesSpec, PreservesRotationAtAndNearGimbalLock)
{
    // Float precision costs up to ~0.2 degrees next to the pole; this guards against jumps.
    for(const float yaw: {-90.0f, -89.999f, -89.99f, 89.99f, 89.999f, 90.0f})
    {
        for(int pitch = -180; pitch <= 180; pitch += 15)
        {
            for(int roll = -180; roll <= 180; roll += 15)
            {
                const fra::Vec3 euler {static_cast<float>(pitch), yaw, static_cast<float>(roll)};
                const fra::Quat q      = fg::FromEulerAngles(euler * fra::Radians(1.0f));
                const fra::Quat result = fg::FromEulerAngles(fg::ToEulerAngles(q));
                const fra::Quat delta  = result * fra::Conjugate(q);
                EXPECT_NEAR(std::hypot(delta.x, delta.y, delta.z), 0.0f, 5e-3f)
                    << "pitch " << pitch << " yaw " << yaw << " roll " << roll;
            }
        }
    }
}
