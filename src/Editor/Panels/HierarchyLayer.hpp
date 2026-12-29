#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/History/AnimatorTracker.hpp"
#include "Editor/History/CommandHistory.hpp"
#include "Editor/History/ComponentTracker.hpp"
#include "Editor/History/DeleteEntitiesCommand.hpp"
#include "Editor/History/ReparentCommand.hpp"

#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Selection/HierarchyFilter.hpp"
#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Editor/Selection/RotationEditState.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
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
#include "Frigga/Scene/SceneLayers.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"
#include "TerrainPanel.hpp"

#include "Editor/Selection/HierarchyModel.hpp"
#include <Frigga/Frigga.hpp>

#include <chrono>
#include <cstdint>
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
                   skr::Arc<fg::AudioController> audioController, skr::Arc<AssetLibrary> library,
                   skr::Arc<TerrainPanel> terrain, skr::Arc<EditorPreferences> preferences,
                   skr::Arc<CommandHistory> history,
                   skr::Arc<skr::Logger<DeleteEntitiesCommand>> historyLogger,
                   skr::Arc<MaterialSelectionContext> materialSelection);
    ~HierarchyLayer() override = default;

    void createEmptyEntity();
    void createPrimitiveEntity(fg::PrimitiveType type);
    void createCameraEntity();
    void createLightEntity(fra::LightType type);
    void createAudioSourceEntity();
    void createAudioListenerEntity();
    void createAudioZoneEntity();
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
    void addAudioZoneToSelection();
    void addLightToSelection(fra::LightType type);
    void addLightToEntity(fr::Entity entity, fra::LightType type);
    void addUserComponentToSelection(std::string_view typeId);
    void addUserComponentToEntity(fr::Entity entity, std::string_view typeId);
    [[nodiscard]] bool hasUserComponentType(std::string_view typeId) const;
    void parentNewEntity(fr::Entity entity);
    /// A create function made @p entity (a new root): it becomes one undo entry on the next update.
    void recordCreated(fr::Entity entity);
    void createPrefabFromSelection();
    /// Queues a copy of the selection and its children; onUpdate creates and selects the copies.
    void duplicateSelection();
    /// Queues the removal of the selection and its children, asking first when that is more than
    /// one entity.
    void deleteSelection();
    void drawEntityAndComponentMenus();
    /// `path` is a stable key (names + duplicate index from the root) used to keep the
    /// expanded state across Play/Stop, which recreates every entity with a new id.
    void drawEntityNode(const EditorHierarchy::Row &row, fg::NameComponent &name);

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
    void drawComponentMenuItems();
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
    void drawNavigationInspector(fr::Entity entity);
    // One Components-panel section each, in HierarchyInspectors.cpp. drawComponents() calls them in
    // this order for the selected entity; a section does nothing when its component is absent.
    void drawPrefabInspector(fr::Entity selection);
    void drawTransformInspector(fr::Entity selection);
    void drawCameraInspector(fr::Entity selection);
    void drawAudioListenerInspector(fr::Entity selection);
    void drawAudioSourceInspector(fr::Entity selection);
    void drawAudioZoneInspector(fr::Entity selection);
    void drawTerrainInspector(fr::Entity selection);
    void drawBillboardInspector(fr::Entity selection);
    void drawParticleEmitterInspector(fr::Entity selection);
    void drawHealthBarInspector(fr::Entity selection);
    void drawBillboardTextInspector(fr::Entity selection);
    void drawPostProcessInspector(fr::Entity selection);
    void drawLightInspector(fr::Entity selection);
    void drawMeshInspector(fr::Entity selection);
    void drawMaterialInspector(fr::Entity selection);
    void drawRigidBodyInspector(fr::Entity selection);
    void drawAnimatorInspector(fr::Entity selection);
    void drawUserComponentInspectors(fr::Entity selection);
    void drawNavigationMenu(fr::Entity entity);
    [[nodiscard]] bool drawComponentHeader(const char *label, std::string_view kind,
                                           bool *open = nullptr);
    void handleComponentClipboardInput();
    void requestTextureForSlot(PendingTextureSlot slot);
    void processPendingTextureImport();
    void processPendingPrefabSave();
    void processPendingEntityParents();
    void processPendingDuplicate();
    void processPendingDelete();
    /// Ctrl+Z / Ctrl+Y while the hierarchy has focus. Returns true when the key was consumed.
    bool handleHistoryShortcut();
    void processPendingLayers();
    /// Pushes the drag-and-drop moves of this update as one entry, once their layers are assigned.
    void processPendingReparents();
    void recordComponentEdits();
    /// Pushes the LayerComponent changes since @p before (a capture of every layer) as one entry.
    void recordLayerChanges(const std::vector<std::pair<fr::EntityHandle, std::string>> &before);
    void drawDeleteDialog();
    /// Queues moving the entities (through their top-level ancestors) to a layer; "" is none.
    void assignLayer(const std::vector<fr::Entity> &entities, std::string_view layer);
    /// Asks for a name; @p entities move to the new layer.
    void requestNewLayer(const std::vector<fr::Entity> &entities);
    void drawLayerDialog();
    void drawMoveToLayerMenu();
    void handleHierarchyInput();
    void requestSavePrefabDialog(fr::Entity entity);
    static void onTextureDialog(void *userdata, const std::filesystem::path &path);
    static void onPrefabSaveDialog(void *userdata, const std::filesystem::path &path);

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<MaterialSelectionContext> mMaterialSelection;
    RotationEditState mRotationEdit;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<ResourcesLayer> mResources;
    skr::Arc<fg::AudioController> mAudioController;
    skr::Arc<AssetLibrary> mLibrary;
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
    void revealSelectionInHierarchy(const std::vector<fr::Entity> &roots);
    /// Click on a row: Ctrl toggles it, Shift extends the selection from the last clicked row.
    void clickRow(fr::Entity entity);
    /// Right click: keeps a selection that already contains the row.
    void selectForMenu(fr::Entity entity);
    void selectAllRows();
    /// Call after changing the selection from this panel.
    void selectionChangedInPanel(fr::Entity clicked);
    /// Moves a dragged row, or the whole selection when the row is part of it.
    void reparentDragged(fr::Entity dragged, fr::Entity parent);
    void collapseAll();

    void drawHierarchyToolbar();
    void drawSearchTypeMenus();
    void drawHierarchyTree();
    /// Rebuilds mRows when a name, a parent, a layer or what is expanded changed; every frame
    /// while searching.
    void updateRows(const std::vector<fr::Entity> &roots, std::size_t sceneSignature);
    /// Hash of what the user opened, closed or chose in the panel.
    [[nodiscard]] std::size_t viewState() const;
    /// Submits the rows in view, plus the ones something depends on.
    void drawRows();
    /// Header of a layer group (LayerGroup of @p row).
    void drawLayerHeader(const EditorHierarchy::Row &row);
    void drawLayerMenu(fg::SceneLayer &layer, const std::vector<fr::Entity> &members);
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
    std::vector<fr::EntityHandle> mPendingDuplicate;
    std::vector<fr::EntityHandle> mPendingDelete;
    /// Shared with the Editor viewport and the scene-unloading listener, which clears it on every
    /// scene replacement.
    skr::Arc<CommandHistory> mHistory;
    skr::Arc<skr::Logger<DeleteEntitiesCommand>> mHistoryLogger;
    /// Component edits (inspectors, add/remove, paste) of the selection, recorded when settled.
    ComponentTracker mComponentTracker;
    /// Animator fields and the component itself, which mComponentTracker leaves out.
    AnimatorTracker mAnimatorTracker;
    /// Waiting for the answer of the delete dialog.
    std::vector<fr::EntityHandle> mConfirmDelete;
    /// Part of the selection is locked and stays.
    bool mDeleteKeepsLocked = false;
    bool mWasPlaying        = false;
    skr::Arc<fr::ListenerHandle> mSceneUnloading;

    struct PendingLayerAssignment
    {
        std::vector<fr::EntityHandle> entities;
        std::string layer;
    };
    struct PendingReparent
    {
        fr::EntityHandle entity;
        ReparentCommand::Pose before;
    };
    /// Moves made by drag and drop; their "after" pose is read in onUpdate.
    std::vector<PendingReparent> mPendingReparents;

    std::vector<PendingLayerAssignment> mPendingLayers;
    std::string mPendingLayerRemoval;
    /// Closed layer groups, by name.
    std::unordered_set<std::string> mCollapsedLayers;

    struct LayerDialog
    {
        bool open = false;
        /// Layer being renamed; empty when creating one.
        std::string renaming;
        std::vector<fr::EntityHandle> entities;
        char name[65] {};
    };
    LayerDialog mLayerDialog;

    struct LayerGroup
    {
        /// Empty for the entities without a layer.
        std::string name;
        std::vector<fr::Entity> members;
    };
    std::vector<LayerGroup> mGroups;
    /// The tree as drawn, top to bottom.
    std::vector<EditorHierarchy::Row> mRows;
    /// Hash of what mRows was built from; 0 forces a rebuild.
    std::size_t mRowSignature = 0;
    /// Last search for scene changes, and the view state it saw.
    std::chrono::steady_clock::time_point mLastScan{};
    std::size_t mViewState = 0;
    /// Rows that must be submitted while scrolled away: an open context menu or a drag.
    fr::Entity mMenuEntity = SelectionContext::Invalid;
    fr::Entity mDragEntity = SelectionContext::Invalid;
    std::optional<std::string> mMenuLayer;

    /// Selectable rows from top to bottom.
    std::vector<fr::Entity> mVisibleRows;
    /// Row where a Shift+click range starts.
    fr::Entity mRangeAnchor = SelectionContext::Invalid;

};
