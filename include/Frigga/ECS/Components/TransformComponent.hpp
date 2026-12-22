#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <Freyr/Freyr.hpp>
#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE {

/// Local pose (relative to the fr::ChildOf parent). Propagated into WorldTransformComponent by
/// TransformPolicy; call registry.MarkHierarchyDirty<TransformComponent>(entity) after edits.
struct FRI_API TransformComponent: fr::HierarchyLocal
{
    fra::Vec3 position{};
    fra::Vec3 scale{1, 1, 1};
    fra::Quat rotation{0, 0, 0, 1};
};

}
