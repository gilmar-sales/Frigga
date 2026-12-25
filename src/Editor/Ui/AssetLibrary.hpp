#pragma once

#include "Editor/Assets/AssetDatabase.hpp"
#include "Editor/Assets/ThumbnailImage.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"

#include <Frigga/Core/Layer.hpp>
#include <Frigga/Frigga.hpp>

#include <Freya/Asset/TexturePool.hpp>
#include <Freya/Core/UiModelPreview.hpp>

#include <imgui.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fg
{
    class AssetRegistry;
    class IAudioEngine;
} // namespace fg

/// One thing a component can point to. Files are addressed by path, materials by their runtime
/// id and primitives by their type.
struct AssetItem
{
    editorassets::AssetType type = editorassets::AssetType::None;
    std::string path; ///< Relative to Resources/.
    std::string name;
    std::uint32_t materialId    = 0;
    fg::PrimitiveType primitive = fg::PrimitiveType::Cube;

    [[nodiscard]] bool Empty() const { return type == editorassets::AssetType::None; }
    [[nodiscard]] bool SameAs(const AssetItem &other) const;
    /// Stable identity, for ImGui ids and caches.
    [[nodiscard]] std::string Key() const;

    [[nodiscard]] static AssetItem File(editorassets::AssetType type, std::string path);
    [[nodiscard]] static AssetItem Material(std::uint32_t materialId, std::string name);
    [[nodiscard]] static AssetItem Primitive(fg::PrimitiveType type);
};

[[nodiscard]] const char *AssetIcon(editorassets::AssetType type);
[[nodiscard]] ImVec4 AssetColor(editorassets::AssetType type);

inline constexpr const char *kAssetDragPayloadId = "FRIGGA_RESOURCE";

/// Drag and drop payload of an asset, produced by the Resources browser.
struct AssetDragPayload
{
    editorassets::AssetType kind = editorassets::AssetType::File;
    fg::PrimitiveType primitive  = fg::PrimitiveType::Cube;
    char relativePath[256]       = {};
    std::uint32_t materialId     = 0;
    std::uint32_t meshId         = 0;
};

struct AssetFieldOptions
{
    bool allowNone = true;
    /// Keeps only models that carry animation clips.
    bool onlyAnimated = false;
    /// Keeps only models without a skeleton.
    bool onlyStatic = false;
};

/// The editor's view over the project's assets: the on-disk catalog, thumbnails, the asset
/// picker window and the asset field that components use to reference an asset.
class AssetLibrary: public fg::Layer
{
  public:
    AssetLibrary(skr::Arc<fg::AssetRegistry> assets,
                 skr::Arc<fg::PrimitiveMeshFactory> primitives,
                 skr::Arc<fg::IAudioEngine> audio, skr::Arc<fra::Renderer> renderer,
                 skr::Arc<fra::TexturePool> texturePool,
                 skr::Arc<skr::ServiceProvider> services);
    ~AssetLibrary() override;

    AssetLibrary(const AssetLibrary &)            = delete;
    AssetLibrary &operator=(const AssetLibrary &) = delete;

    void onUpdate() override;
    void onDettach() override;
    void onGuiEnd() override;

    [[nodiscard]] editorassets::AssetDatabase &Database() { return mDatabase; }
    // A catalog reload discards the audio workflow's in-memory bank definition.
    void SetBankDirty(bool dirty) { mBankDirty = dirty; }
    [[nodiscard]] bool HasUnsavedBank() const { return mBankDirty; }

    /// Project folder that owns the current Resources/, or empty when no project is open.
    [[nodiscard]] std::filesystem::path ProjectRoot() const;

    /// Every asset of the given types, including primitives and materials.
    [[nodiscard]] std::vector<AssetItem> Items(editorassets::TypeMask types) const;
    /// The item that owns a runtime id, for showing what a component points to.
    [[nodiscard]] AssetItem MaterialItem(std::uint32_t materialId) const;
    [[nodiscard]] AssetItem MeshItem(std::uint32_t meshId) const;
    [[nodiscard]] AssetItem TextureItem(std::uint32_t textureId) const;
    [[nodiscard]] AssetItem FromPayload(const AssetDragPayload &payload) const;

    /// Draws the item's thumbnail, or its type icon while there is none. Generation is queued
    /// on first use, so only draw what is visible.
    void DrawThumbnail(ImDrawList *drawList, ImVec2 min, float size, const AssetItem &item);
    /// Metadata gathered while building the thumbnail; null until that has happened.
    [[nodiscard]] const editorassets::AssetInfo *Info(const AssetItem &item);

    /// Thumbnail, name and the pick / use selected / browse / clear actions, with drag and drop.
    /// Returns true on the frame the user chose something, stored in @p picked (empty when
    /// cleared). The caller applies it, loading the asset if needed.
    bool Field(const char *label, editorassets::TypeMask types, const AssetItem &current,
               AssetItem &picked, const AssetFieldOptions &options = {});

    /// The item selected in the Resources browser, used by "use selected".
    void SetBrowserSelection(const AssetItem &item) { mBrowserSelection = item; }
    /// Set when a field asks the browser to show an item.
    [[nodiscard]] std::optional<AssetItem> TakeRevealRequest();

  private:
    struct Entry
    {
        std::uint64_t version = 0; ///< Of the source the picture was made from.
        std::uint64_t wanted  = 0;
        bool queued           = false;
        fra::TextureHandle texture;
        void *descriptorSet = nullptr;
        ImVec2 extent {1.0f, 1.0f}; ///< Fraction of the square the picture covers.
        editorassets::AssetInfo info;
        bool hasInfo  = false;
        int lastDrawn = 0;
    };

    struct Job
    {
        std::string key;
        std::uint64_t version = 0;
        editorassets::AssetType type {};
        std::filesystem::path file;
        std::filesystem::path cacheFile; ///< Empty disables the disk cache.
    };

    struct Result
    {
        std::string key;
        std::uint64_t version = 0;
        editorassets::Thumbnail thumbnail;
    };

    /// A material or primitive waiting to be rendered by the preview.
    struct RenderJob
    {
        std::string key;
        std::uint64_t version = 0;
        std::uint32_t meshId  = 0;
        std::uint32_t materialId = 0;
    };

    struct PickerState
    {
        bool open          = false;
        bool appearing     = false;
        ImGuiID field      = 0;
        editorassets::TypeMask types = 0;
        AssetFieldOptions options;
        AssetItem current;
        std::string title;
        char filter[128] {};
    };

    struct PendingPick
    {
        ImGuiID field = 0;
        AssetItem item;
        int frame = 0;
    };

    void workerLoop(const std::stop_token &stop);
    Entry &request(const AssetItem &item);
    [[nodiscard]] std::uint64_t versionOf(const AssetItem &item) const;
    void uploadResults();
    void pumpRenderJobs();
    void ensurePreview();
    void store(Entry &entry, fra::TextureHandle texture, ImVec2 extent);
    void release(Entry &entry);
    void releaseAll();
    void releaseGpu();
    void evict();
    void drawPicker();
    void choose(const AssetItem &item);
    [[nodiscard]] bool passesOptions(const AssetItem &item, const AssetFieldOptions &options);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::IAudioEngine> mAudio;
    skr::Arc<fra::Renderer> mRenderer;
    skr::Arc<fra::TexturePool> mTexturePool;
    skr::Arc<skr::ServiceProvider> mServices;

    editorassets::AssetDatabase mDatabase;
    std::unordered_map<std::string, Entry> mEntries;
    bool mBankDirty = false;
    std::uint64_t mCatalogGeneration = 0;

    std::unique_ptr<fra::UiModelPreview> mPreview;
    std::uint32_t mPreviewInstance = 0;
    std::deque<RenderJob> mRenderJobs;
    std::optional<RenderJob> mRendering;
    int mRenderAge = 0;

    std::mutex mMutex;
    std::condition_variable_any mWake;
    std::deque<Job> mJobs;
    std::deque<Result> mResults;

    PickerState mPicker;
    std::optional<PendingPick> mPicked;
    std::optional<AssetItem> mBrowserSelection;
    std::optional<AssetItem> mReveal;

    /// Last: joined before anything it uses is destroyed.
    std::jthread mWorker;
};
