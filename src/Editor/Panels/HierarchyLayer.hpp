#pragma once

#include "Editor/App/EditorFileDialog.hpp"

#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Selection/HierarchyFilter.hpp"
#include "Editor/Selection/RotationEditState.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "TerrainPanel.hpp"
#include "Editor/Ui/MaterialPicker.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/ECS/Components/EntityRef.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/ECS/UserComponentRegistry.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Frigga.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class ResourcesLayer;

class HierarchyLayer: public fg::Layer
{
  public:
    HierarchyLayer(skr::Arc<fr::Registry> registry, skr::Arc<fg::Scene> scene,
                   skr::Arc<fg::PrimitiveMeshFactory> primitives,
                   skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                   skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fra::Window> window,
                   skr::Arc<fg::UserComponentRegistry> userComponents,
                   skr::Arc<ResourcesLayer> resources,
                   skr::Arc<fg::AudioController> audioController,
                   skr::Arc<MaterialPicker> materialPicker, skr::Arc<TerrainPanel> terrain,
                   skr::Arc<EditorPreferences> preferences);
    ~HierarchyLayer() override = default;

    void createEmptyEntity();
    void createPrimitiveEntity(fg::PrimitiveType type);
    void createCameraEntity();
    void createLightEntity(fra::LightType type);
    void createAudioSourceEntity();
    void createAudioListenerEntity();
    void createTerrainEntity();
    void addTerrainToSelection();
    void createBillboardEntity();
    void createParticleEntity();
    void createPostProcessEntity();
    void addRigidBodyToSelection();
    void addCharacterControllerToSelection();
    void addThirdPersonCameraToSelection();
    void addBillboardToSelection();
    void addParticleEmitterToSelection();
    void addHealthBarToSelection();
    void addBillboardTextToSelection();
    void addPostProcessToSelection();
    void addAudioSourceToSelection();
    void addAudioListenerToSelection();
    void addLightToSelection(fra::LightType type);
    void addLightToEntity(fr::Entity entity, fra::LightType type);
    void addUserComponentToSelection(std::string_view typeId);
    void addUserComponentToEntity(fr::Entity entity, std::string_view typeId);
    [[nodiscard]] bool hasUserComponentType(std::string_view typeId) const;
    void parentNewEntity(fr::Entity entity);
    void createPrefabFromSelection();
    /// Queues a copy of `entity` and its children; the copy is created and selected in onUpdate.
    void duplicateEntity(fr::Entity entity);
    /// Queues the removal of `entity` and its children, asking first when it has any.
    void deleteEntity(fr::Entity entity);
    void drawEntityAndComponentMenus();
    /// `path` is a stable key (names + duplicate index from the root) used to keep the
    /// expanded state across Play/Stop, which recreates every entity with a new id.
    void drawEntityNode(fr::Entity entity, fg::NameComponent &name, const std::string &path);

    static constexpr const char *kDragPayloadId = fg::kHierarchyEntityDragPayload;

    void drawComponents();
    void drawComponentsPanelActions();
    void drawModuleAddComponentMenus(fr::Entity entity);

    void copyComponent(std::string_view kind);
    void pasteComponent();
    void copyActiveComponent();
    [[nodiscard]] bool canPasteComponent() const;

    void onUpdate() override;
    void onGui() override;

    static const char *getLightDisplayName(fra::LightType type);
    static const char *getLightIcon(fra::LightType type);

  private:
    void drawEntityMenuItems();
    void drawComponentMenu();
    void addPostProcess(fr::Entity entity);
    enum class PendingTextureSlot
    {
        None,
        Albedo,
        Normal,
        Roughness,
        Emissive,
        Metalness,
        Occlusion,
        Billboard,
        Particle,
    };

    [[nodiscard]] bool isEntityLocked(fr::Entity entity) const;
    void setPrimaryCamera(fr::Entity entity);
    [[nodiscard]] const char *resolveEntityIcon(fr::Entity entity) const;
    static fg::LightComponent makeDefaultLight(fra::LightType type);
    static fg::TransformComponent makeDefaultLightTransform(fra::LightType type);
    [[nodiscard]] fg::RigidBodyComponent makeDefaultRigidBody(fr::Entity entity) const;
    [[nodiscard]] fg::RigidBodyComponent makeDefaultCharacterRigidBody() const;
    void ensureCharacterRigidBody(fr::Entity entity);

    [[nodiscard]] bool entityHasVisibleComponents(fr::Entity entity) const;
    void ensureTransformForPaste(fr::Entity entity);

    void drawTextureSlot(const char *label, PendingTextureSlot slot,
                         std::optional<std::uint32_t> &textureId, bool &changed);
    void drawComponentContextMenu(std::string_view kind);
    [[nodiscard]] bool drawComponentHeader(const char *label, std::string_view kind,
                                           bool *open = nullptr);
    void handleComponentClipboardInput();
    void requestTextureForSlot(PendingTextureSlot slot);
    void processPendingTextureImport();
    void processPendingPrefabSave();
    void processPendingEntityParents();
    void processPendingDuplicate();
    void processPendingDelete();
    void drawDeleteDialog();
    void handleHierarchyInput();
    void requestSavePrefabDialog(fr::Entity entity);
    static void onTextureDialog(void *userdata, const std::filesystem::path &path);
    static void onPrefabSaveDialog(void *userdata, const std::filesystem::path &path);

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    RotationEditState mRotationEdit;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<ResourcesLayer> mResources;
    skr::Arc<fg::AudioController> mAudioController;
    skr::Arc<MaterialPicker> mMaterialPicker;
    skr::Arc<TerrainPanel> mTerrain;
    skr::Arc<EditorPreferences> mPreferences;
    fr::Entity nodeToRename;
    std::string mActiveComponentKind;
    /// True while an entity Hierarchy drag is active (skip select-on-release).
    bool mHierarchyEntityDragActive = false;
    /// Expanded Hierarchy nodes, keyed by stable path (everything starts collapsed).
    std::unordered_set<std::string> mExpandedPaths;
    /// The part of mExpandedPaths opened by a selection made outside the panel. Closed again by
    /// the next one, so picking in the viewport does not leave the whole tree open.
    std::unordered_set<std::string> mAutoExpandedPaths;
    /// The current selection was clicked in this panel.
    bool mSelectedInPanel = false;
    /// Last selection whose ancestors were expanded (reveals viewport picks).
    fr::Entity mRevealedSelection = SelectionContext::Invalid;
    /// Set when the selection changed; the selected row scrolls into view once drawn.
    bool mScrollToRevealed = false;

    [[nodiscard]] std::string entityNodeName(fr::Entity entity) const;
    [[nodiscard]] static std::string childNodePath(const std::string &parentPath,
                                                   const std::string &name,
                                                   std::unordered_map<std::string, int> &seen);
    void revealSelectionInHierarchy(const std::vector<fr::Entity> &roots);
    void selectInPanel(fr::Entity entity);
    void collapseAll();

    struct HierarchyRow
    {
        fr::Entity entity;
        std::string path;
    };
    /// Siblings to draw, in display order. Paths come from the unfiltered creation order, so
    /// they do not depend on the search or the sorting.
    [[nodiscard]] std::vector<HierarchyRow> hierarchyRows(const std::vector<fr::Entity> &siblings,
                                                          const std::string &parentPath) const;
    void drawHierarchyToolbar();
    void drawSearchTypeMenus();
    void drawHierarchyTree();
    void updateFilterResults();
    /// Search keys of every built-in and gameplay component type.
    [[nodiscard]] std::vector<std::string> knownTypeKeys() const;
    [[nodiscard]] std::vector<std::string> entityTypeKeys(fr::Entity entity) const;

    char mSearch[512] {};
    bool mFocusSearch = false;
    EditorHierarchy::Filter mFilter;
    /// Entities matching mFilter, and those plus their ancestors (the rows drawn).
    std::unordered_set<fr::Entity> mFilterMatches;
    std::unordered_set<fr::Entity> mFilterVisible;

    EditorFileDialog mFileDialog;
    PendingTextureSlot mPendingTextureSlot = PendingTextureSlot::None;
    std::optional<std::filesystem::path> mPendingTexturePath;
    fr::EntityHandle mPendingTextureEntity;
    std::optional<std::filesystem::path> mPendingPrefabPath;
    fr::EntityHandle mPendingPrefabEntity;

    struct PendingEntityParent
    {
        fr::Entity entity;
        fr::Entity parent;
    };
    std::vector<PendingEntityParent> mPendingEntityParents;
    std::optional<fr::EntityHandle> mPendingDuplicate;
    std::optional<fr::EntityHandle> mPendingDelete;
    /// Waiting for the answer of the delete dialog.
    std::optional<fr::EntityHandle> mConfirmDelete;

    /// Cache of texture id -> display label for drawTextureSlot. Cleared
    /// whenever the texture catalog size changes (import/remove).
    mutable std::unordered_map<std::uint32_t, std::string> mTexturePathLabels;
    mutable std::size_t mTexturePathLabelCatalogSize = 0;
};
