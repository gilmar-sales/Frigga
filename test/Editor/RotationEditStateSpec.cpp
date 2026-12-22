#include <Editor/Selection/RotationEditState.hpp>
#include <gtest/gtest.h>

namespace
{
    constexpr fr::Entity kEntity = 1;

    void ExpectDegrees(const fra::Vec3 &actual, const fra::Vec3 &expected)
    {
        EXPECT_NEAR(actual.x, expected.x, 1e-2f);
        EXPECT_NEAR(actual.y, expected.y, 1e-2f);
        EXPECT_NEAR(actual.z, expected.z, 1e-2f);
    }

    void ExpectSameRotation(const fra::Quat &a, const fra::Quat &b)
    {
        const fra::Quat delta = a * fra::Conjugate(b);
        EXPECT_NEAR(std::hypot(delta.x, delta.y, delta.z), 0.0f, 1e-4f);
    }

    /// Mimics the inspector: each frame re-syncs from the component, then drags Y one step.
    void DragYaw(const fra::Vec3 &start, float step, int frames)
    {
        RotationEditState state;
        fra::Quat rotation = fg::FromEulerAngles(start * fra::Radians(1.0f));
        for(int frame = 1; frame <= frames; ++frame)
        {
            state.Sync(kEntity, rotation).y += step;
            rotation = state.Commit();

            const fra::Vec3 expected {start.x, start.y + step * static_cast<float>(frame), start.z};
            ExpectDegrees(state.Sync(kEntity, rotation), expected);
            ExpectSameRotation(rotation, fg::FromEulerAngles(expected * fra::Radians(1.0f)));
            if(testing::Test::HasFailure())
            {
                FAIL() << "yaw drag broke at frame " << frame << ", expected Y " << expected.y;
            }
        }
    }
} // namespace

TEST(RotationEditStateSpec, DraggingYawPastPositive90KeepsAngles)
{
    DragYaw({0, 85, 0}, 0.5f, 40);
}

TEST(RotationEditStateSpec, DraggingYawPastNegative90KeepsAngles)
{
    DragYaw({0, -85, 0}, -0.5f, 40);
}

TEST(RotationEditStateSpec, DraggingYawPast90KeepsPitchAndRoll)
{
    DragYaw({20, 85, 30}, 0.5f, 40);
    DragYaw({20, -85, 30}, -0.5f, 40);
}

TEST(RotationEditStateSpec, DraggingPitchPast180DoesNotMirror)
{
    RotationEditState state;
    state.Sync(kEntity, fra::Quat::Identity()).x = 190.0f;
    const fra::Quat rotation                     = state.Commit();

    ExpectSameRotation(rotation, fra::AngleAxis(fra::Radians(190.0f), {1, 0, 0}));
    ExpectDegrees(state.Sync(kEntity, rotation), {190, 0, 0});
}

TEST(RotationEditStateSpec, ExternalRotationChangeRefreshesAngles)
{
    RotationEditState state;
    state.Sync(kEntity, fra::Quat::Identity()).y = 120.0f;
    (void) state.Commit();

    // Gizmo, undo, scripts: the component no longer holds what was typed.
    const fra::Quat external = fra::AngleAxis(fra::Radians(30.0f), {0, 1, 0});
    ExpectDegrees(state.Sync(kEntity, external), {0, 30, 0});
}

TEST(RotationEditStateSpec, SwitchingEntityDiscardsTypedAngles)
{
    RotationEditState state;
    state.Sync(kEntity, fra::Quat::Identity()).x = 270.0f;
    const fra::Quat rotation                     = state.Commit();

    ExpectDegrees(state.Sync(kEntity + 1, rotation), {-90, 0, 0});
}
