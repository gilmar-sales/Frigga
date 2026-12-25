#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/App/ProjectSession.hpp"

#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Core/Layer.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ResourcesLayer: public fg::Layer
{
  public:
    using EntryKind           = editorassets::AssetType;
    using ResourceDragPayload = AssetDragPayload;

    static constexpr const char *kDragPayloadId = kAssetDragPayloadId;

    enum class ViewMode : std::uint8_t
    {
        List = 0,
        Grid,
        Details,
    };

    ResourcesLayer(skr::Arc<fg::PrimitiveMeshFactory> primitives,
                   skr::Arc<fg::AssetRegistry> assets, skr::Arc<fr::Registry> registry,
                   skr::Arc<fg::Scene> scene, skr::Arc<SelectionContext> selection,
                   skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fra::Window> window,
                   skr::Arc<AssetLibrary> library, skr::Arc<ProjectSession> session);
    ~ResourcesLayer() override = default;

    void onUpdate() override;
    void onGui() override;

    void MarkDirty();
    [[nodiscard]] bool InstantiatePrefab(const std::filesystem::path &relativePath,
                                         fr::Entity parent = static_cast<fr::Entity>(-1));
    bool HandleDrop(const ResourceDragPayload &payload, fr::Entity parent);
    bool CreatePrefabFromEntity(fr::Entity entity, std::filesystem::path destRelative = {});

    struct AssetEntry
    {
        EntryKind kind = EntryKind::File;
        std::string label;
        std::filesystem::path relativePath;
        fg::PrimitiveType primitive = fg::PrimitiveType::Cube;
        std::uint32_t materialId    = 0;
        std::uint32_t meshId        = 0;
        std::uint32_t textureId     = 0;
        std::uint32_t submeshIndex  = 0;
    };

    struct AssetFolder
    {
        std::string name;
        std::vector<AssetEntry> entries;
        std::vector<AssetFolder> children;
    };

  private:
    enum class PendingImport
    {
        None,
        Model,
        Texture,
        Audio,
    };

    void refresh();
    [[nodiscard]] AssetFolder &folderFor(std::string_view relativePath);
    void ensureStandardFolders();
    [[nodiscard]] const AssetFolder *currentFolder() const;
    void enterFolder(std::string_view name);
    void goUp();
    void drawToolbar();
    void drawBreadcrumbs();
    void drawBrowser();
    void drawContents(const AssetFolder &folder);
    void drawListView(const AssetFolder &folder);
    void drawGridView(const AssetFolder &folder);
    void drawDetailsView(const AssetFolder &folder);
    bool drawFolderRow(const AssetFolder &folder, ViewMode mode);
    void drawEntryRow(const AssetEntry &entry, ViewMode mode);
    void handleEntryInteraction(const AssetEntry &entry);
    void drawInspector();
    void drawReferences(const std::string &path);
    void revealRequested();
    void requestMove(const std::string &path);
    void drawMovePopup();
    void processPendingMove();
    [[nodiscard]] static AssetItem toItem(const AssetEntry &entry);
    void handleEntryActivation(const AssetEntry &entry);
    [[nodiscard]] bool isSelected(const AssetEntry &entry) const;
    void selectEntry(const AssetEntry &entry);
    void selectFolder(const AssetFolder &folder);
    void beginDrag(const AssetEntry &entry) const;
    void collectMatches(const AssetFolder &folder, const editorassets::SearchQuery &query,
                        AssetFolder &out) const;
    [[nodiscard]] std::filesystem::path currentRelativePath() const;
    [[nodiscard]] static std::filesystem::path writablePrefabFolder(
        const std::filesystem::path &relative);
    void acceptHierarchyPrefabDrop(const std::filesystem::path &destRelative);

    void requestImportModel();
    void requestImportTexture();
    void requestImportAudio();
    void processPendingImports();
    void spawnSelected();
    void spawnPrimitive(fg::PrimitiveType type);
    void spawnModel(const std::filesystem::path &relativePath);
    void spawnMesh(std::uint32_t meshId, const std::string &name);
    void spawnPrefab(const std::filesystem::path &relativePath);
    void createMaterialAsset();
    void assignMaterialToSelection(std::uint32_t materialId);
    void assignAudioClipToSelection(const std::filesystem::path &relativePath);

    static void onImportModelDialog(void *userdata, const std::filesystem::path &path);
    static void onImportTextureDialog(void *userdata, const std::filesystem::path &path);
    static void onImportAudioDialog(void *userdata, const std::filesystem::path &path);

    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<AssetLibrary> mLibrary;

    AssetFolder mRoot {};
    std::uint64_t mDatabaseRevision  = 0;
    std::uint64_t mCatalogGeneration = 0;
    std::size_t mMaterialCount       = 0;
    bool mNeedsRefresh               = true;
    /// 0 shows every type.
    editorassets::TypeMask mTypeFilter = 0;
    float mThumbnailSize               = 88.0f;
    bool mScrollToSelected             = false;
    /// Result of the last "Find References", for the asset in mReferencesOf.
    std::string mReferencesOf;
    std::vector<std::string> mReferences;
    std::string mFilter;
    std::optional<AssetEntry> mSelected;
    std::optional<std::string> mSelectedFolder;
    std::optional<std::string> mPendingFolder;
    std::vector<std::string> mFolderPath;
    ViewMode mViewMode = ViewMode::Grid;
    std::string mStatus;

    skr::Arc<ProjectSession> mSession;

    /// The rename dialog: the asset, the folder and the name without its fixed suffix.
    std::string mMoveFrom;
    char mMoveFolder[256] {};
    char mMoveName[128] {};
    bool mOpenMovePopup = false;
    /// Confirmed destination, applied outside the frame so no thumbnail is drawn mid reload.
    std::optional<std::string> mPendingMove;
    std::optional<AssetItem> mMovedItem;
    std::uint64_t mMoveGeneration = 0;

    EditorFileDialog mFileDialog;
    PendingImport mPendingImport = PendingImport::None;
    std::optional<std::filesystem::path> mPendingPath;
};
