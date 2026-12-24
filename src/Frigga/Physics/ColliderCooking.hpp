#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"

#include <Skirnir/Skirnir.hpp>

#include <Freya/Math/Math.hpp>

#include <cstdint>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /// One mesh of a compound Mesh collider, placed relative to the entity that owns the body.
    struct ColliderPart
    {
        std::uint32_t meshId = 0;
        fra::Mat4 transform {1.0f};

        bool operator==(const ColliderPart &) const = default;
    };

    /// A Mesh collider hull computed ahead of the entity that will use it.
    struct CookedCollider
    {
        std::vector<ColliderPart> parts;
        skr::Arc<const ConvexHull> hull;
    };

    /// Slow for detailed models. Any thread. The order of @p parts does not matter.
    [[nodiscard]] FRI_API CookedCollider CookCollider(std::vector<ColliderPart> parts);

    /// MeshColliderHull takes the hull from here when the parts match, instead of cooking it.
    /// Replaces the previous set; pass an empty one when the bodies are built.
    FRI_API void SetCookedColliders(std::vector<CookedCollider> colliders);
} // namespace FRIGGA_NAMESPACE
