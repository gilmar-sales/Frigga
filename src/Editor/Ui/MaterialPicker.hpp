#pragma once

#include <Frigga/Frigga.hpp>

#include <Freya/Asset/TexturePool.hpp>
#include <Freya/Core/UiModelPreview.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fg
{
    class AssetRegistry;
    class PrimitiveMeshFactory;
} // namespace fg

/// Shared material chooser: an ImGui window with a grid of sphere thumbnails, one per material.
/// Components that store a material id call Open() with a callback; the window closes after a pick.
///
/// Thumbnails are offscreen renders: a single fra::UiModelPreview draws a sphere with each
/// material in turn, and the result is copied into a pool-owned texture (CaptureSnapshot) and
/// bound to ImGui through TexturePool::GetView. Thumbnails are rebuilt on each Open().
class MaterialPicker: public fg::Layer
{
  public:
    using PickCallback = std::function<void(std::uint32_t materialId)>;

    MaterialPicker(skr::Arc<fg::AssetRegistry> assets,
                   skr::Arc<fg::PrimitiveMeshFactory> primitives,
                   skr::Arc<fra::Renderer> renderer, skr::Arc<fra::TexturePool> texturePool,
                   skr::Arc<skr::ServiceProvider> services);
    ~MaterialPicker() override;

    MaterialPicker(const MaterialPicker &)            = delete;
    MaterialPicker &operator=(const MaterialPicker &) = delete;

    void onGuiEnd() override;

    /// Opens the window. `currentMaterialId` is outlined in the grid. `onPick` runs once on
    /// selection, and the window then closes.
    void Open(std::string title, std::uint32_t currentMaterialId, PickCallback onPick);

    [[nodiscard]] bool IsOpen() const { return mOpen; }

  private:
    struct Thumbnail
    {
        fra::TextureHandle snapshot;   ///< pool-owned LDR copy of the preview
        void *descriptorSet = nullptr; ///< VkDescriptorSet bound to the snapshot
    };

    void ensurePreviewSetup();
    void releaseThumbnails();
    void updateThumbnails(const std::vector<std::uint32_t> &materialIds);
    void drawThumbnail(ImDrawList *drawList, ImVec2 origin, float size, std::uint32_t materialId);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fra::Renderer> mRenderer;
    skr::Arc<fra::TexturePool> mTexturePool;
    skr::Arc<skr::ServiceProvider> mServices;

    std::unique_ptr<fra::UiModelPreview> mPreview;
    std::uint32_t mSphereInstance = 0;
    bool mSphereReady             = false;

    /// Material currently being rendered into the preview, and how many GUI frames ago that
    /// was. The capture waits two frames so the preview has recorded the new material.
    std::uint32_t mPendingMaterialId = 0;
    bool mHasPending                 = false;
    std::uint32_t mPendingAge        = 0;

    std::unordered_map<std::uint32_t, Thumbnail> mThumbnails;

    bool mOpen = false;
    std::string mTitle;
    std::uint32_t mCurrentMaterialId = 0;
    PickCallback mOnPick;
    char mFilter[128] {};
};
