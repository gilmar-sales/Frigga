#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/App/ProjectSession.hpp"
#include "Editor/Assets/AssetFileOps.hpp"
#include "Editor/History/CommandHistory.hpp"

#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Viewport/Placement.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Core/Layer.hpp>

#include <Freya/Asset/MeshPool.hpp>
#include <Freya/Config.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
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
                   skr::Arc<AssetLibrary> library, skr::Arc<ProjectSession> session,
                   skr::Arc<fra::MeshPool> meshPool, skr::Arc<CommandHistory> history);
    ~ResourcesLayer() override = default;

    void onUpdate() override;
    void onGui() override;

    void MarkDirty();
    [[nodiscard]] bool InstantiatePrefab(const std::filesystem::path &relativePath,
                                         fr::Entity parent = static_cast<fr::Entity>(-1));
    bool HandleDrop(const ResourceDragPayload &payload, fr::Entity parent);
    [[nodiscard]] static bool IsSpawnable(EntryKind kind);
    /// Adds a spawnable asset to the scene on the next update, resting on @p surface, or in
    /// front of the editor camera without one.
    void QueueSpawn(AssetHandle handle, std::optional<EditorViewport::SurfacePoint> surface = {});
    bool CreatePrefabFromEntity(fr::Entity entity, std::filesystem::path destRelative = {});

    using AssetEntry = AssetItem;

    struct AssetFolder
    {
        std::string name;
        std::vector<AssetHandle> entries;
        std::vector<AssetFolder> children;
    };

  private:
    /// What Copy took: a file or folder in Resources, or a library material.
    struct Clipboard
    {
        std::string path;
        std::uint32_t materialId        = 0;
        std::uint64_t projectGeneration = 0;
    };

    /// The asset or folder a delete confirmation is about.
    struct PendingDelete
    {
        std::string path;
        std::string name;
        std::uint32_t materialId = 0;
        bool folder              = false;
        std::vector<std::string> references;
    };

    [[nodiscard]] std::filesystem::path resourcesDirectory() const;
    [[nodiscard]] bool canEditFiles() const;
    [[nodiscard]] static bool isVirtualPath(const std::filesystem::path &relative);
    [[nodiscard]] bool isLibraryMaterial(const AssetEntry &entry) const;
    [[nodiscard]] bool canPaste(const std::filesystem::path &folder) const;
    void copyFile(const std::string &path);
    void copyMaterial(std::uint32_t materialId);
    void copySelection();
    void paste(const std::filesystem::path &folder);
    void requestNewFolder(const std::filesystem::path &parent);
    void requestDelete(PendingDelete target);
    void requestDeleteSelection();
    void performDelete(const PendingDelete &target);
    void openInFileManager(const std::filesystem::path &relative);
    void drawFolderMenu(const AssetFolder &folder);
    void drawBackgroundMenu();
    /// The "new" and "import" items that fit @p folder, ending in a separator when any.
    void drawCreateMenu(const std::filesystem::path &folder);
    void requestImport(editorassets::FolderAction action, const std::filesystem::path &folder);
    void createAudioBank();
    void requestRenameMaterial(std::uint32_t materialId, const std::string &name);
    void drawRenameMaterialPopup();
    void drawFilePopups();
    void handleFileShortcuts();

    std::optional<Clipboard> mClipboard;
    std::optional<PendingDelete> mDelete;
    /// Runs on the next update: the folder tree must not change while it is being drawn.
    std::function<void()> mPendingFileOp;
    std::string mNewFolderParent;
    std::string mNewFolderError;
    char mNewFolderName[128]{};
    bool mOpenNewFolderPopup = false;
    bool mOpenDeletePopup    = false;

    enum class PendingImport
    {
        None,
        Model,
        Texture,
        Audio,
        Font,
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

    void processPendingImports();
    void spawnSelected();
    void processPendingSpawn();
    /// Each returns the new root, or NullEntity when nothing was created.
    fr::Entity spawnPrimitive(fg::PrimitiveType type);
    fr::Entity spawnModel(const AssetEntry &entry);
    fr::Entity spawnMesh(std::uint32_t meshId, const std::string &name);
    void createMaterialAsset();
    void assignMaterialToSelection(std::uint32_t materialId);
    void assignAudioClipToSelection(const AssetEntry &entry);

    static void onImportModelDialog(void *userdata, const std::filesystem::path &path);
    static void onImportTextureDialog(void *userdata, const std::filesystem::path &path);
    static void onImportAudioDialog(void *userdata, const std::filesystem::path &path);
    static void onImportFontDialog(void *userdata, const std::filesystem::path &path);

    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<AssetLibrary> mLibrary;
    skr::Arc<fra::MeshPool> mMeshPool;

    struct PendingSpawn
    {
        AssetHandle handle;
        std::optional<EditorViewport::SurfacePoint> surface;
    };
    std::optional<PendingSpawn> mPendingSpawn;

    AssetFolder mRoot{};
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
    AssetHandle mSelected;
    AssetFolder mMatches;
    std::string mLastFilter;
    editorassets::TypeMask mLastType = 0;
    std::vector<std::string> mLastFolder;
    bool mSearchDirty = true;
    std::optional<std::string> mSelectedFolder;
    std::optional<std::string> mPendingFolder;
    std::vector<std::string> mFolderPath;
    ViewMode mViewMode = ViewMode::Grid;
    std::string mStatus;

    skr::Arc<ProjectSession> mSession;
    skr::Arc<CommandHistory> mHistory;

    /// The rename dialog: the asset, the folder and the name without its fixed suffix.
    std::string mMoveFrom;
    char mMoveFolder[256]{};
    char mMoveName[128]{};
    bool mOpenMovePopup = false;
    /// Confirmed destination, applied outside the frame so no thumbnail is drawn mid reload.
    std::optional<std::string> mPendingMove;
    std::optional<AssetItem> mPendingReveal;
    std::uint64_t mMoveGeneration = 0;

    EditorFileDialog mFileDialog;
    PendingImport mPendingImport = PendingImport::None;
    std::optional<std::filesystem::path> mPendingPath;
    /// Folder that was open, or clicked, when the import was asked for.
    std::filesystem::path mImportFolder;

    std::uint32_t mRenameMaterial = 0;
    char mRenameName[128]{};
    bool mOpenRenamePopup = false;
};
