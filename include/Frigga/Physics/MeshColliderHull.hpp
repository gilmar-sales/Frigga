#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <Freya/Math/Math.hpp>

#include <cstdint>
#include <functional>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    /// Mesh-space vertex positions, one cloud per registered mesh id (same order).
    using MeshPointLoader = std::function<std::vector<std::vector<fra::Vec3>>()>;

    /// Associates mesh ids with their source geometry. Process-wide, like the handle tables in
    /// FreyaHandles.hpp: ids are never reused. `loader` runs at most once, on the first
    /// FindMeshHull for any of the ids, so meshes without a Mesh collider cost nothing.
    FRI_API void RegisterMeshHulls(std::vector<std::uint32_t> meshIds, MeshPointLoader loader);

    /// Convex hull of a registered mesh, cooked once and cached. Null when the id is unknown or
    /// its geometry has no hull. Thread-safe; the first call may read the model file.
    [[nodiscard]] FRI_API skr::Arc<const ConvexHull> FindMeshHull(std::uint32_t meshId);

    /// Hull used by a `ColliderShape::Mesh` body on `entity`, in the entity's local space. It
    /// encloses the entity's mesh and those of its descendants, or is a unit cube when there are
    /// none. Descendants with their own RigidBodyComponent are separate bodies: they are left out
    /// together with their subtree. Cached per entity and recooked when a mesh or a relative
    /// transform changes. Shared by the physics bodies and the collider gizmo.
    ///
    /// `keepCooked` returns the last hull cooked for the entity even if descendants moved since:
    /// a live body keeps the shape it was created with.
    [[nodiscard]] FRI_API skr::Arc<const ConvexHull> MeshColliderHull(fr::Registry &registry,
                                                                      fr::Entity entity,
                                                                      bool keepCooked = false);

} // namespace FRIGGA_NAMESPACE
