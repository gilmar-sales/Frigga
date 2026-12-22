#pragma once

#include <Freya/Math/Math.hpp>
#include <Freyr/Freyr.hpp>
#include <Frigga/ECS/EulerAngles.hpp>

#include <cmath>

/// Euler angles shown by the Transform inspector. A quaternion maps to many Euler triples and
/// ToEulerAngles only yields yaw in [-90, 90], so re-deriving the angles every frame makes them
/// jump mid-edit. The typed angles are kept while the component still holds the rotation they
/// produced, and re-derived only when something else (selection, gizmo, scripts) changes it.
class RotationEditState
{
  public:
    /// Editable angles in degrees for the entity's current rotation. Call Commit() after editing.
    fra::Vec3 &Sync(const fr::Entity entity, const fra::Quat &rotation)
    {
        const fra::Quat current = fra::Normalize(rotation);
        if(entity != mEntity || !isSameRotation(current, mRotation))
        {
            mEntity   = entity;
            mRotation = current;
            mDegrees  = fg::ToEulerAngles(current) * fra::Degrees(1.0f);
        }
        return mDegrees;
    }

    /// Rotation for the edited angles, to be written back to the component.
    [[nodiscard]] fra::Quat Commit()
    {
        mRotation = fra::Normalize(fg::FromEulerAngles(mDegrees * fra::Radians(1.0f)));
        return mRotation;
    }

  private:
    /// Tight enough to catch slow gizmo drags; q and -q are the same rotation.
    static bool isSameRotation(const fra::Quat &a, const fra::Quat &b)
    {
        const fra::Quat diff = a + (fra::Dot(a, b) < 0.0f ? b : -b);
        return fra::Length(diff) <= 1e-6f;
    }

    fr::Entity mEntity = fr::NullEntity;
    fra::Quat mRotation;
    fra::Vec3 mDegrees {0.0f};
};
