#pragma once

#include <Frigga/Animation/AnimGraphDefinition.hpp>
#include <Frigga/Macro.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#define SIMDJSON_STATIC_REFLECTION 1
#include <simdjson.h>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    constexpr int64_t kComponentClipboardVersion = 2;

    struct TerrainSidecar;

    struct SceneTransformDto
    {
        // Keep empty: simdjson static reflection appends into existing std::vector
        // values (seeded defaults + JSON => size 6/8 and breaks strict readers).
        std::vector<float> position;
        std::vector<float> scale;
        std::vector<float> rotation; // wxyz
    };

    struct SceneMeshDto
    {
        std::optional<std::string> primitive;
        std::optional<std::string> source;
        std::optional<int64_t>     index;
        std::optional<bool>        castShadows;
    };

    struct SceneMaterialDto
    {
        [[= simdjson::rename<"default">]] bool isDefault = true;
        std::optional<std::string>             albedo;
        std::optional<std::string>             normal;
        std::optional<std::string>             roughness;
        std::optional<std::string>             emissive;
        std::optional<std::string>             metalness;
        std::optional<std::string>             occlusion;
        std::optional<std::vector<float>>      albedoFactor;
        std::optional<float>                   roughnessFactor;
        std::optional<float>                   metalnessFactor;
        std::optional<std::vector<float>>      emissiveFactor;
        std::optional<float>                   aoFactor;
        std::optional<float>                   alphaCutoff;
        std::optional<std::string>             alphaMode;
        std::optional<float>                   clearcoat;
        std::optional<float>                   clearcoatRoughness;
        std::optional<float>                   transmission;
        std::optional<float>                   ior;
        std::optional<bool>                    unlit;
        std::optional<bool>                    doubleSided;
        std::optional<bool>                    receiveShadows;
        std::optional<bool>                    packedMetallicRoughness;
        std::optional<std::uint32_t>           techniqueId;
        /// Overridden shader graph parameters as consecutive [slot, x, y, z] groups.
        std::optional<std::vector<float>>      customParams;
        /// Live material id, written only by simulation (Play/Stop) snapshots. Never set in
        /// files; see SceneSerializer::Serialize.
        std::optional<std::uint32_t>           runtimeMaterialId;
        /// Stable identity (AssetRegistry::GetMaterialGuid). Resolved on load before the values.
        std::optional<std::string>             guid;
    };

    /// First scene and material library formats where a factor without its map is rendered.
    constexpr int64_t kMappedFactorsSceneVersion   = 23;
    constexpr int64_t kMappedFactorsLibraryVersion = 5;

    /// Older files wrote a metalness and an emissive factor of 1 on materials without those
    /// maps, where they had no effect. Unsets them in a whole-material snapshot.
    void DropUnmappedFactors(SceneMaterialDto &material);

    /// One named entry of the project material library (Resources/Materials/library.json).
    struct SceneMaterialLibraryEntryDto
    {
        std::string      name;
        std::string      guid;
        SceneMaterialDto material;
        // v3 retains the resolved snapshot for missing parents and standalone consumers.
        std::string parentGuid;
        std::string modelSource;
        std::uint32_t overrides = 0;
    };

    struct SceneMaterialLibraryDto
    {
        std::uint32_t                             version = 0;
        std::vector<SceneMaterialLibraryEntryDto> materials;
    };

    struct SceneCameraDto
    {
        float fovDegrees = 60.0f;
        float nearPlane  = 0.1f;
        float farPlane   = 1000.0f;
        bool  primary    = false;
        bool  locked     = false;
    };

    struct SceneLightDto
    {
        std::string        type {"Point"};
        std::vector<float> color;
        float              radius            = 40.0f;
        float              intensity         = 30.0f;
        float              innerAngleDegrees = 25.0f;
        float              outerAngleDegrees = 35.0f;
        // Optional for forward-compat with fixtures that predate these fields.
        std::optional<float> halfWidth;
        std::optional<float> halfHeight;
        std::optional<bool>  castShadows;
    };

    struct SceneRigidBodyDto
    {
        std::string        motion {"Dynamic"};
        std::string        shape {"Box"};
        std::vector<float> halfExtents;
        float              radius           = 0.5f;
        float              height            = 1.0f;
        float              mass              = 1.0f;
        float              friction          = 0.5f;
        float              restitution       = 0.0f;
        int64_t            collisionLayer    = 1;
        int64_t            collideWithLayers = 0xffff;
        std::optional<bool> isSensor;
        /// Injected by MigrateRigidBodyCenterOffset for pre-v6 scenes.
        std::vector<float> centerOffset;
    };

    struct SceneBillboardDto
    {
        std::vector<float> size;
        std::vector<float> color;
        std::vector<float> uvRect;
        std::optional<std::string> texture;
        std::string        align {"Screen"};
        std::string        blend {"Alpha"};
        std::string        layer {"Vfx"};
        bool               depthTest = true;
        bool               sdf       = false;
        float              clipMax   = 1.0f;
        std::vector<float> localOffset;
    };

    struct SceneParticleEmitterDto
    {
        std::vector<float> velocity;
        std::vector<float> velocityJitter;
        float              spawnRate = 24.0f;
        float              lifetime  = 0.7f;
        float              size0     = 0.12f;
        float              size1     = 0.02f;
        std::vector<float> color0;
        std::vector<float> color1;
        std::string        blend {"Additive"};
        std::optional<std::string> texture;
        int64_t            maxParticles = 256;
        bool               playing      = true;
        // v15+. Optional so that older files keep the emitter defaults. `origin` is not stored:
        // the renderer takes it from the entity's world transform every frame.
        std::optional<std::vector<float>> gravity;
        std::optional<float>              drag;
        std::optional<float>              angularVelocity;
        std::optional<float>              angularVelocityJitter;
        std::optional<float>              turbulenceStrength;
        std::optional<float>              turbulenceScale;
        std::optional<float>              turbulenceSpeed;
        std::optional<std::string>        shape;
        std::optional<float>              shapeRadius;
        std::optional<float>              shapeConeAngle;
        std::optional<std::vector<float>> shapeExtents;
        std::optional<int64_t>            atlasColumns;
        std::optional<int64_t>            atlasRows;
        std::optional<float>              animFps;
    };

    struct SceneHealthBarDto
    {
        float              fill   = 1.0f;
        float              width  = 0.85f;
        float              height = 0.08f;
        std::vector<float> offset;
        std::vector<float> background;
        std::vector<float> foreground;
        std::string        align {"Cylindrical"};
    };

    struct SceneBillboardTextDto
    {
        std::string                text;
        /// Stable FontAsset.assetId. Resolved to the catalog font on load.
        std::optional<std::string> fontId;
        float                      heightMeters = 0.16f;
        std::vector<float>         color;
        float                      borderWidth = 0.0f;
        std::vector<float>         borderColor;
        std::vector<float>         offset;
        std::string                align {"Cylindrical"};
        std::string                layer {"Ui"};
    };

    struct ScenePostProcessDto
    {
        std::optional<std::uint32_t> kind;
        std::string                  name {"Cell"};
        std::string                  fragment {"Cell/cell.frag.spv"};
        bool                         enabled = true;
        std::vector<std::uint32_t>   materialMaskIds;
        float                        bands           = 4.0f;
        float                        edgeDepthScale  = 80.0f;
        float                        edgeNormalScale = 2.0f;
        float                        strength        = 1.0f;
        std::vector<float>           edgeColor;
        float                        shadowLift = 0.22f;
        float                        edgeWidth  = 1.0f;
        std::optional<float>         contrast;
        std::optional<float>         saturation;
        std::optional<float>         exposure;
        std::optional<float>         vignette;
        std::optional<float>         glowIntensity;
        std::optional<float>         glowRadius;
        std::optional<float>         muGlowLevel;
        // v10. Older files migrate to a scene pass in the original entity order.
        std::optional<std::uint32_t> scope;
        std::optional<std::int32_t> order;
        std::vector<float> lift;
        std::vector<float> gain;
        std::vector<float> tintColor;
        std::vector<float> glowColor;
        std::optional<float> tintStrength;
        std::optional<float> fogDensity;
        std::optional<float> maxDepth;
        std::optional<float> heatSpeed;
        std::optional<float> glowFill;
    };

    struct SceneAnimatorDto
    {
        std::string                modelSource;
        std::optional<std::string> clipName;
        std::optional<float>       timeSec;
        std::optional<float>       speed;
        std::optional<bool>        playing;
        std::optional<bool>        loop;
        std::optional<bool>        useGpu;
        std::optional<bool>        previewInEdit;
        std::optional<bool>        useAnimGraph;
        std::optional<std::string> footstepEventPath;
        std::optional<bool>        routeClipEvents;
        std::optional<AnimGraphDefinition> animGraph;
    };

    struct SceneAudioSourceDto
    {
        std::string eventPath;
        float       volume       = 1.0f;
        float       pitch        = 1.0f;
        bool        playOnAwake  = false;
        bool        loop         = false;
        bool        is3D         = true;
        float       minDistance  = 1.0f;
        float       maxDistance  = 50.0f;
    };

    struct SceneAudioListenerDto
    {
        bool active = true;
    };

    struct SceneAudioZoneDto
    {
        std::string        shape;
        std::vector<float> halfExtents;
        float              radius        = 5.0f;
        float              blendDistance = 2.0f;
        int64_t            priority      = 0;
        std::string        snapshot;
        std::string        reverbBus;
        float              sendDb = -6.0f;
        std::string        ambienceEvent;
    };

    // Vectors carry no default initialisers: simdjson reflection appends into seeded ones.
    struct SceneNavMeshSurfaceDto
    {
        float agentRadius = 0.5f;
        float agentHeight = 2.0f;
        float agentMaxClimb = 0.4f;
        float agentMaxSlopeDegrees = 45.0f;
        float cellSize = 0.3f;
        float cellHeight = 0.2f;
        // Absent in scenes written before tiles; missing keys fail the reflected read otherwise.
        std::optional<int64_t> tileSize;
        float maxEdgeLength = 12.0f;
        float maxSimplificationError = 1.3f;
        int64_t minRegionArea = 8;
        int64_t mergeRegionArea = 20;
        int64_t maxVerticesPerPoly = 6;
        float detailSampleDistance = 6.0f;
        float detailSampleMaxError = 1.0f;
        int64_t includeLayers = 0xffff;
        bool drawDebug = false;
    };

    struct SceneNavAgentDto
    {
        float radius = 0.5f;
        float height = 2.0f;
        float maxSpeed = 3.5f;
        float maxAcceleration = 8.0f;
        float stoppingDistance = 0.3f;
        float baseOffset = 0.0f;
        bool updateRotation = true;
        float turnSpeedDegrees = 540.0f;
        bool avoidance = true;
    };

    struct SceneNavFollowDto
    {
        std::string targetName;
        float repathDistance = 0.75f;
    };

    struct SceneNavPatrolDto
    {
        std::vector<float> points; // xyz triples
        bool loop = true;
        float waitSeconds = 0.0f;
    };

    struct ScenePhysicsJointDto
    {
        std::string type;
        std::string connectedEntity;
        std::vector<float> anchor;
        std::vector<float> connectedAnchor;
        bool autoConnectedAnchor = true;
        std::vector<float> axis;
        bool useLimits = false;
        float limitMin = 0.0f;
        float limitMax = 0.0f;
        float coneHalfAngle = 0.5f;
        std::string motorMode;
        float motorTarget = 0.0f;
        float motorMaxForce = 1000.0f;
    };

    struct ScenePropertyDto
    {
        std::string                name;
        std::string                kind {"Float"};
        std::optional<bool>        boolValue;
        std::optional<int64_t>     intValue;
        std::optional<float>       floatValue;
        std::optional<std::string> stringValue;
        std::optional<std::vector<float>> vec;
    };

    struct SceneUserComponentDto
    {
        std::string                  typeId;
        std::vector<ScenePropertyDto> properties;
    };

    struct SceneTerrainLayerDto
    {
        std::string name;
        std::string albedo;
        std::string normal;
        std::string orm;
        std::vector<float> tint;
        float tileSize       = 4.0f;
        float roughness      = 0.9f;
        float metalness      = 0.0f;
        float normalStrength = 1.0f;
        float heightBlend    = 0.5f;
        bool triplanar       = false;
    };

    struct SceneTerrainGrassDto
    {
        std::string texture;
        float width          = 0.8f;
        float height         = 0.6f;
        std::uint32_t planes = 3;
        std::vector<float> tint;
        float alphaCutoff = 0.4f;
        /// Atlas; absent means a single image.
        std::optional<std::uint32_t> columns;
        std::optional<std::uint32_t> rows;
        std::optional<std::uint32_t> tile;
        std::optional<bool> flipX;
        std::optional<bool> flipY;
        /// v24+; absent takes the TerrainGrass default.
        std::optional<float> offset;
        std::optional<float> lean;
        std::optional<float> sizeVariation;
        std::optional<float> baseFade;
        std::optional<bool> matchGround;
        std::optional<std::vector<float>> groundColor;
    };

    struct SceneTerrainFoliageDto
    {
        std::string name;
        /// Read only: v14 and v15 named the primitive or model here.
        std::optional<std::string> mesh;
        std::optional<std::string> asset;
        /// Present for grass types (v16+).
        std::optional<SceneTerrainGrassDto> grass;
        float minScale     = 0.8f;
        float maxScale     = 1.2f;
        float spacing      = 3.0f;
        float sink         = 0.0f;
        float minSlope     = 0.0f;
        float maxSlope     = 35.0f;
        bool alignToNormal = false;
        bool castShadows   = true;
    };

    struct SceneTerrainSplinePieceDto
    {
        std::string prefab;
        std::uint32_t repeat = 1;
    };

    struct SceneTerrainSplineDto
    {
        std::string name;
        /// [x, z] per point.
        std::vector<float> points;
        std::vector<SceneTerrainSplinePieceDto> pieces;
        std::string post;
        std::string startCap;
        std::string endCap;
        std::string mode   = "chain";
        bool closed        = false;
        bool smooth        = false;
        bool stretch       = true;
        bool followSlope   = true;
        bool shuffle       = false;
        float gap          = 0.0f;
        float spacing      = 2.0f;
        float startMargin  = 0.0f;
        float endMargin    = 0.0f;
        float offset       = 0.0f;
        float rowSpacing   = 1.0f;
        std::uint32_t rows = 1;
        float sink         = 0.0f;
        float yaw          = 0.0f;
        float jitter       = 0.0f;
        float yawJitter    = 0.0f;
        float minScale     = 1.0f;
        float maxScale     = 1.0f;
        std::uint32_t seed = 1;
        /// Suspended curves (v17+).
        std::optional<bool> suspended;
        std::optional<float> sag;
    };

    struct SceneTerrainDto
    {
        /// Name of the sidecar beside the scene that holds the heights, weights, holes and
        /// foliage (v18+). Written by Save only; mutually exclusive with data and foliage.
        std::optional<std::string> file;
        /// Base64 of fra::TerrainData::Serialize. Empty when the terrain lives in a sidecar.
        std::string data;
        std::vector<SceneTerrainLayerDto> layers;
        std::vector<SceneTerrainFoliageDto> foliageTypes;
        /// [type, x, z, yaw, scale] per instance. Empty when the terrain lives in a sidecar.
        std::vector<float> foliage;
        /// Prefabs along curves (v16+).
        std::optional<std::vector<SceneTerrainSplineDto>> splines;
        float antiTiling     = 0.5f;
        float macroVariation = 0.15f;
        bool castShadows     = true;
        bool collision       = true;
        /// Not in the JSON. ParseScene sets it to the decoded sidecar named by `file`, so the
        /// terrain is built without encoding it again.
        std::shared_ptr<const SceneSerializationDetail::TerrainSidecar> sidecar;
    };

    struct SceneEntityDto
    {
        std::string                        name;
        std::optional<SceneTransformDto>   transform;
        std::optional<SceneMeshDto>        mesh;
        std::optional<SceneMaterialDto>    material;
        std::optional<SceneCameraDto>      camera;
        std::optional<SceneLightDto>       light;
        std::optional<SceneRigidBodyDto>   rigidBody;
        std::optional<SceneAnimatorDto>    animator;
        std::optional<SceneAudioSourceDto> audioSource;
        std::optional<SceneAudioListenerDto> audioListener;
        std::optional<SceneAudioZoneDto> audioZone;
        std::optional<SceneNavMeshSurfaceDto> navMeshSurface;
        std::optional<SceneNavAgentDto> navAgent;
        std::optional<SceneNavFollowDto> navFollow;
        std::optional<SceneNavPatrolDto> navPatrol;
        std::optional<ScenePhysicsJointDto> physicsJoint;
        /// Read only: the 65 x 65 prototype of v11 to v13.
        std::optional<std::vector<float>> terrainHeights;
        std::optional<SceneTerrainDto> terrain;
        std::optional<SceneBillboardDto>   billboard;
        std::optional<SceneParticleEmitterDto> particles;
        std::optional<SceneHealthBarDto>   healthBar;
        std::optional<SceneBillboardTextDto> billboardText;
        std::optional<ScenePostProcessDto> postProcess;
        std::optional<std::vector<SceneUserComponentDto>> userComponents;
        /// Indices into SceneDocument::shared (v18+). Set only by InternShared / ExpandShared
        /// round trips; a file never holds the inline value and its ref together.
        std::optional<int64_t>                 materialRef;
        std::optional<int64_t>                 rigidBodyRef;
        std::optional<int64_t>                 userComponentsRef;
        std::optional<std::string>             prefabSource;
        /// Editor layer of a top-level entity (v12+).
        std::optional<std::string>             editorLayer;
        /// Index of the fr::ChildOf parent in `entities` (v8+; was `parent`).
        std::optional<int64_t>                 childOf;
    };

    struct SceneEditorCameraDto
    {
        SceneTransformDto transform {};
        float             fovDegrees = 50.0f;
        float             nearPlane  = 0.1f;
        float             farPlane   = 1000.0f;
    };

    struct SceneLayerDto
    {
        std::string         name;
        std::optional<bool> visible;
        std::optional<bool> locked;
    };

    /// One user component list of an entity. Wrapped so the shared table can hold lists.
    struct SceneUserComponentListDto
    {
        std::vector<SceneUserComponentDto> components;
    };

    /// Values that several entities of a scene share (v18+), written once under "shared".
    struct SceneSharedDto
    {
        std::vector<SceneMaterialDto>          materials;
        std::vector<SceneRigidBodyDto>         rigidBodies;
        std::vector<SceneUserComponentListDto> userComponents;
    };

    struct SceneDocument
    {
        int64_t                     version = fg::FormatVersion::Scene;
        SceneEditorCameraDto        editorCamera {};
        /// Editor layers (v12+). Unset when instantiating a prefab, which keeps the scene's.
        std::optional<std::vector<SceneLayerDto>> layers;
        /// Shared tables (v18+). Unset when empty. Scenes only; prefabs and clipboards stay inline.
        std::optional<SceneSharedDto> shared;
        std::vector<SceneEntityDto> entities {};
    };

    struct PrefabDocument
    {
        int64_t                     version = fg::FormatVersion::Scene;
        std::vector<SceneEntityDto> entities {};
    };

    struct ComponentClipboardDocument
    {
        int64_t                            version = kComponentClipboardVersion;
        std::string                        kind;
        std::optional<std::string>         userTypeId;
        std::optional<SceneTransformDto>   transform;
        std::optional<SceneCameraDto>      camera;
        std::optional<SceneLightDto>       light;
        std::optional<SceneMeshDto>        mesh;
        std::optional<SceneMaterialDto>    material;
        std::optional<SceneRigidBodyDto>   rigidBody;
        std::optional<SceneAnimatorDto>    animator;
        std::optional<SceneAudioSourceDto> audioSource;
        std::optional<SceneAudioListenerDto> audioListener;
        std::optional<SceneAudioZoneDto> audioZone;
        std::optional<SceneNavMeshSurfaceDto> navMeshSurface;
        std::optional<SceneNavAgentDto> navAgent;
        std::optional<SceneNavFollowDto> navFollow;
        std::optional<SceneNavPatrolDto> navPatrol;
        std::optional<ScenePhysicsJointDto> physicsJoint;
        std::optional<SceneBillboardDto>   billboard;
        std::optional<SceneParticleEmitterDto> particles;
        std::optional<SceneHealthBarDto>   healthBar;
        std::optional<SceneBillboardTextDto> billboardText;
        std::optional<ScenePostProcessDto> postProcess;
        std::optional<SceneUserComponentDto> userComponent;
    };

    simdjson::error_code ReadJson(const simdjson::padded_string &json, SceneDocument &document);
    simdjson::error_code ReadJson(const simdjson::padded_string &json, PrefabDocument &document);
    simdjson::error_code ReadJson(const simdjson::padded_string &json, ComponentClipboardDocument &document);
    simdjson::error_code WriteJson(const SceneDocument &document, std::string &json);
    simdjson::error_code WriteJson(const PrefabDocument &document, std::string &json);
    simdjson::error_code WriteJson(const ComponentClipboardDocument &document, std::string &json);
    simdjson::error_code ReadJson(const simdjson::padded_string &json,
                                  SceneMaterialLibraryDto &document);
    simdjson::error_code WriteJson(const SceneMaterialLibraryDto &document, std::string &json);
}
