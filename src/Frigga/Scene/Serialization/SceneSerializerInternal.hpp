#pragma once

// Declarations of the helpers shared by the SceneSerializer*.cpp translation units
// (migrations, enum/vector parsing, DTO conversion, entity/hierarchy handling). The definitions
// live in SceneSerializer<Topic>.cpp so that including this header stays cheap.

#include <Frigga/Asset/AssetFwd.hpp>
#include <Frigga/Asset/MaterialCreateInfo.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include "Frigga/ECS/Components/BillboardComponent.hpp"
#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/NavigationComponents.hpp"
#include "Frigga/ECS/Components/PhysicsJointComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"

#include "SceneSerializationData.hpp"
#include <Frigga/ECS/Components/PostProcessComponent.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    constexpr int64_t kSceneVersion = fg::FormatVersion::Scene;

    ScenePostProcessDto ToPostProcessDto(const PostProcessComponent &fx);
    bool ReadPostProcess(const ScenePostProcessDto &dto, PostProcessComponent &fx);

    // ---- Navigation and joints
    SceneNavMeshSurfaceDto ToDto(const NavMeshSurfaceComponent &component);
    bool FromDto(const SceneNavMeshSurfaceDto &dto, NavMeshSurfaceComponent &component);
    SceneNavAgentDto ToDto(const NavAgentComponent &component);
    bool FromDto(const SceneNavAgentDto &dto, NavAgentComponent &component);
    SceneNavFollowDto ToDto(const NavFollowComponent &component);
    bool FromDto(const SceneNavFollowDto &dto, NavFollowComponent &component);
    SceneNavPatrolDto ToDto(const NavPatrolComponent &component);
    bool FromDto(const SceneNavPatrolDto &dto, NavPatrolComponent &component);
    ScenePhysicsJointDto ToDto(const PhysicsJointComponent &component);
    bool FromDto(const ScenePhysicsJointDto &dto, PhysicsJointComponent &component);
    SceneCharacterDto ToDto(const CharacterComponent &component);
    bool FromDto(const SceneCharacterDto &dto, CharacterComponent &component);

    // ---- Shared tables (v18+)
    /// Moves the materials, rigid bodies and user component lists of @p document into
    /// document.shared, one table entry per distinct JSON value, and sets the entity refs. Keys
    /// are the serialized values, so runtimeMaterialId and guid take part. Linear in the size of
    /// the document. Expects a document without shared tables (Serialize builds a fresh one).
    /// Values that fail to serialize stay inline.
    void InternShared(SceneDocument &document);

    /// Copies the values behind the refs back into the entities and clears refs and shared.
    /// Fails on a ref that is negative or past its table, or on an entity that has the inline
    /// value and the ref at once. On failure the document is left partly expanded.
    [[nodiscard]] bool ExpandShared(SceneDocument &document, std::string &error);

    // ---- Migrations
    [[nodiscard]] std::string MigrateRigidBodyCenterOffset(std::string json);

    [[nodiscard]] std::string MigrateBillboardTextFontSource(std::string json);

    [[nodiscard]] std::string MigrateParentToChildOf(std::string json);

    [[nodiscard]] std::string MigrateSceneJson(std::string json);

    // ---- Math
    bool ReadVec3(const std::vector<float> &values, fra::Vec3 &out);

    bool ReadQuat(const std::vector<float> &values, fra::Quat &out);

    bool ReadVec4(const std::vector<float> &values, fra::Vec4 &out);

    bool ReadVec2(const std::vector<float> &values, fra::Vec2 &out);

    // ---- Enums
    const char *PropertyKindToString(PropertyKind kind);

    bool TryParsePropertyKind(std::string_view name, PropertyKind &out);

    const char *LightTypeToString(fra::LightType type);

    bool TryParseLightType(std::string_view name, fra::LightType &outType);

    const char *MotionToString(BodyMotionType motion);

    bool TryParseMotion(std::string_view name, BodyMotionType &out);

    const char *BillboardAlignToString(fra::BillboardAlign align);

    bool TryParseBillboardAlign(std::string_view name, fra::BillboardAlign &out);

    const char *EmitterShapeToString(fra::EmitterShape shape);

    bool TryParseEmitterShape(std::string_view name, fra::EmitterShape &out);

    const char *BillboardBlendToString(fra::BillboardBlend blend);

    bool TryParseBillboardBlend(std::string_view name, fra::BillboardBlend &out);

    const char *BillboardLayerToString(fra::BillboardLayer layer);

    bool TryParseBillboardLayer(std::string_view name, fra::BillboardLayer &out);

    const char *ShapeToString(ColliderShape shape);

    bool TryParseShape(std::string_view name, ColliderShape &out);

    // ---- Dto
    ScenePropertyDto PropertyToDto(const NamedProperty &property);

    bool PropertyFromDto(const ScenePropertyDto &dto, NamedProperty &out);

    SceneTransformDto ToDto(const TransformComponent &transform);

    bool FromDto(const SceneTransformDto &dto, TransformComponent &out);

    // ---- Particles
    /// Writes the forces, rotation, turbulence, shape and flipbook settings of @p emitter.
    void WriteParticleTuning(const fra::ParticleEmitter &emitter, SceneParticleEmitterDto &dto);

    /// Reads them back; absent values keep what @p emitter has. Returns an empty view on success,
    /// otherwise the name of the invalid field.
    std::string_view ReadParticleTuning(const SceneParticleEmitterDto &dto,
                                        fra::ParticleEmitter &emitter);

    // ---- Material
    std::optional<std::string> TexturePathOrNull(const skr::Arc<AssetRegistry> &assets,
                                                 std::optional<std::uint32_t> textureId);

    std::string ResolveBillboardFontId(const skr::Arc<AssetRegistry> &assets,
                                       const SceneBillboardTextDto &textDto,
                                       const std::string &fallbackFont);

    SceneMaterialDto MaterialToDto(const skr::Arc<PrimitiveMeshFactory> &primitives,
                                   const skr::Arc<AssetRegistry> &assets,
                                   std::uint32_t materialId);

    bool MaterialFromDto(const skr::Arc<PrimitiveMeshFactory> &primitives,
                         const skr::Arc<AssetRegistry> &assets,
                         const skr::Arc<skr::Logger<Scene>> &logger,
                         const SceneMaterialDto &dto, MaterialComponent &outMaterial);

    /// Builds the create-info (values and texture handles) for @p dto without creating a material.
    bool MaterialInfoFromDto(const skr::Arc<AssetRegistry> &assets,
                             const skr::Arc<skr::Logger<Scene>> &logger,
                             const SceneMaterialDto &dto, fg::MaterialCreateInfo &info);

    // ---- EntityFill
    SceneEntityDto FillEntityDto(fr::Registry &registry,
                                 const skr::Arc<PrimitiveMeshFactory> &primitives,
                                 const skr::Arc<AssetRegistry> &assets,
                                 const skr::Arc<skr::Logger<Scene>> &logger,
                                 const skr::Arc<UserComponentRegistry> &userComponents,
                                 fr::Entity entity, std::string_view name,
                                 bool keepRuntimeMaterialIds = false,
                                 bool withTerrainPayload     = true);

    // ---- Hierarchy
    void AssignChildOfIndices(fr::Registry &registry, const std::vector<fr::Entity> &entities,
                             std::vector<SceneEntityDto> &dtos);

    /// Entity properties become indices into @p entities. References to other entities become
    /// null (-1), or, with @p keepExternalRefs, the live id encoded as -(id + 2). Encoded ids
    /// are only valid in this process: never persist such a document.
    void AssignEntityRefIndices(const std::vector<fr::Entity> &entities,
                                std::vector<SceneEntityDto> &dtos,
                                bool keepExternalRefs = false);

    void RemapEntityPropertiesToEntities(UserComponentInstance &instance,
                                         const std::vector<fr::Entity> &createdEntities);

    void HoistSharedChildAnimators(fr::Registry &registry,
                                   const std::function<void()> &flush,
                                   const std::function<void(std::string_view, std::size_t)>
                                       &logHoist);

    [[nodiscard]] bool TryParseUserKind(std::string_view kind, std::string_view &typeIdOut);

    void StripCharacterController(const skr::Arc<UserComponentRegistry> &userComponents,
                                  fr::Registry &registry, fr::Entity entity);

    void StripRigidBody(fr::Registry &registry, fr::Entity entity);

    // ---- Shared template
    template<typename T>
    void UpsertComponent(fr::Registry &registry, fr::Entity entity, T component)
    {
        if(registry.HasComponent<T>(entity))
        {
            registry.TryGetComponents<T>(entity,
                                         [&](T &existing) { existing = std::move(component); });
        }
        else
        {
            registry.AddComponents(entity, std::move(component));
        }
    }

} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
