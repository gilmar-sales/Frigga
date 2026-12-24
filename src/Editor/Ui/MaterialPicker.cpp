#include "MaterialPicker.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Frigga/Asset/AssetRegistry.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/Gui/Backends/imgui_impl_vulkan.h"
#include "Frigga/Gui/ImGuiVulkanLifetime.hpp"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdint>
#include <string_view>
#include <vector>

namespace
{
    constexpr float kCellSize  = 104.0f;
    constexpr float kCellPad   = 8.0f;
    constexpr float kLabelBar  = 22.0f;
    /// Offscreen preview / snapshot resolution. Square, a bit above the on-screen cell size.
    constexpr std::uint32_t kThumbPx = 128;
    /// GUI frames between setting a material on the preview and capturing it. The preview
    /// records in the frame stage before ScreenUi, so the capture waits for a recorded frame.
    constexpr std::uint32_t kCaptureDelayFrames = 2;

    bool ContainsInsensitive(std::string_view text, std::string_view needle)
    {
        if(needle.empty())
        {
            return true;
        }
        const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
        const auto hay   = [&] {
            std::string s(text);
            std::transform(s.begin(), s.end(), s.begin(), lower);
            return s;
        }();
        std::string pin(needle);
        std::transform(pin.begin(), pin.end(), pin.begin(), lower);
        return hay.find(pin) != std::string::npos;
    }

    ImTextureID ToImTextureId(void *descriptorSet)
    {
        return static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(descriptorSet));
    }
} // namespace

MaterialPicker::MaterialPicker(skr::Arc<fg::AssetRegistry> assets,
                               skr::Arc<fg::PrimitiveMeshFactory> primitives,
                               skr::Arc<fra::Renderer> renderer,
                               skr::Arc<fra::TexturePool> texturePool,
                               skr::Arc<skr::ServiceProvider> services)
    : fg::Layer("MaterialPicker"), mAssets(std::move(assets)), mPrimitives(std::move(primitives)),
      mRenderer(std::move(renderer)), mTexturePool(std::move(texturePool)),
      mServices(std::move(services))
{
}

MaterialPicker::~MaterialPicker()
{
    if(mPreview && mRenderer)
    {
        mRenderer->RemoveModelPreview(mPreview.get());
    }
    releaseThumbnails();
    mPreview.reset();
}

void MaterialPicker::ensurePreviewSetup()
{
    if(mPreview)
    {
        return;
    }

    mPreview = std::make_unique<fra::UiModelPreview>(
        mServices, *mTexturePool, fra::UVec2 {kThumbPx, kThumbPx});
    mRenderer->AddModelPreview(mPreview.get());

    // One sphere, re-assigned a material per thumbnail.
    fra::Scene::Instance sphere {};
    sphere.mesh     = fg::AsMeshHandle(mPrimitives->GetMesh(fg::PrimitiveType::Sphere));
    sphere.material = fg::AsMaterialHandle(mPrimitives->GetDefaultMaterial());
    mSphereInstance = mPreview->PreviewScene().Add(sphere);
    mSphereReady    = true;

    // The preview starts with no lights: add a key and a soft fill.
    auto &lights = mPreview->Lights();
    lights.AddLight(fra::MakeDirectionalLight(fra::Normalize(fra::Vec3(-0.45f, -0.55f, -0.7f)),
                                              fra::Vec3(1.0f), 2.2f));
    lights.AddLight(fra::MakeDirectionalLight(fra::Normalize(fra::Vec3(0.6f, 0.2f, 0.5f)),
                                              fra::Vec3(0.6f, 0.7f, 1.0f), 0.35f));

    // Static framing: no mouse orbit, no auto-rotate.
    auto orbit          = mPreview->Orbit();
    orbit.enabled       = false;
    orbit.autoRotate    = false;
    orbit.target        = fra::Vec3(0.0f);
    orbit.distance      = 2.4f;
    orbit.yawDeg        = 0.0f;
    orbit.pitchDeg      = -10.0f;
    mPreview->SetOrbit(orbit);
    mPreview->SetActive(false);
}

void MaterialPicker::releaseThumbnails()
{
    for(auto &[materialId, thumb]: mThumbnails)
    {
        if(thumb.descriptorSet != nullptr)
        {
            fg::ImGuiVulkanLifetime::DeferRemoveTexture(
                static_cast<VkDescriptorSet>(thumb.descriptorSet));
        }
        if(thumb.snapshot.IsValid())
        {
            mTexturePool->Destroy(thumb.snapshot);
        }
    }
    mThumbnails.clear();
    mHasPending = false;
    mPendingAge = 0;
}

void MaterialPicker::updateThumbnails(const std::vector<std::uint32_t> &materialIds)
{
    if(!mSphereReady)
    {
        return;
    }

    // Finish the material in flight once the preview has recorded it.
    if(mHasPending)
    {
        if(++mPendingAge < kCaptureDelayFrames)
        {
            return;
        }

        Thumbnail thumb {};
        thumb.snapshot = mPreview->CaptureSnapshot(*mTexturePool, fra::UVec2 {kThumbPx, kThumbPx});
        // Only bind a snapshot the pool can still vouch for, with both a view and a sampler.
        // ImGui_ImplVulkan_AddTexture dereferences the sampler, so a null one crashes the editor;
        // such a thumbnail stays a placeholder instead.
        if(thumb.snapshot.IsValid() && mTexturePool->Contains(thumb.snapshot))
        {
            if(const auto view = mTexturePool->GetView(thumb.snapshot);
               view && view->imageView != nullptr && view->sampler != nullptr)
            {
                thumb.descriptorSet = ImGui_ImplVulkan_AddTexture(
                    static_cast<VkSampler>(view->sampler),
                    static_cast<VkImageView>(view->imageView),
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        }
        mThumbnails[mPendingMaterialId] = thumb;
        mHasPending                     = false;
    }

    // Start at most one material per frame, in grid order.
    for(const auto materialId: materialIds)
    {
        if(mThumbnails.contains(materialId))
        {
            continue;
        }
        mPreview->PreviewScene().Get(mSphereInstance)->material =
            fg::AsMaterialHandle(materialId);
        mPendingMaterialId = materialId;
        mHasPending        = true;
        mPendingAge        = 0;
        break;
    }
}

void MaterialPicker::drawThumbnail(ImDrawList *drawList, ImVec2 origin, float size,
                                   std::uint32_t materialId)
{
    // Background doubles as the placeholder while the thumbnail is still being rendered.
    const ImVec2 imageMax(origin.x + size, origin.y + size);
    drawList->AddRectFilled(origin, imageMax, Carbon::U32(Carbon::Color().layer01));

    const auto it = mThumbnails.find(materialId);
    if(it != mThumbnails.end() && it->second.descriptorSet != nullptr)
    {
        drawList->AddImageRounded(ToImTextureId(it->second.descriptorSet), origin, imageMax,
                                  ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                                  IM_COL32(255, 255, 255, 255), 6.0f);
    }
}

void MaterialPicker::Open(std::string title, std::uint32_t currentMaterialId, PickCallback onPick)
{
    mTitle             = std::move(title);
    mCurrentMaterialId = currentMaterialId;
    mOnPick            = std::move(onPick);
    mOpen              = true;

    // Re-render on every open so edits made while the picker was closed show up. Descriptor
    // frees are deferred (ImGuiVulkanLifetime), and the pool is large enough for the churn.
    releaseThumbnails();
    ensurePreviewSetup();
}

void MaterialPicker::onGuiEnd()
{
    if(!mOpen)
    {
        if(mPreview)
        {
            mPreview->SetActive(false);
        }
        return;
    }

    ensurePreviewSetup();
    mPreview->SetActive(true);

    ImGui::SetNextWindowSize(ImVec2(560.0f, 480.0f), ImGuiCond_FirstUseEver);
    bool open = mOpen;
    if(ImGui::Begin("Choose Material##MaterialPicker", &open))
    {
        ImGui::TextUnformatted(mTitle.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##filter", "Search materials...", mFilter, sizeof(mFilter));

        // Build the visible list: the default material first, then the library.
        struct Item
        {
            std::uint32_t materialId;
            std::string name;
        };
        std::vector<Item> items;
        const auto defaultMaterial = mPrimitives->GetDefaultMaterial();
        items.push_back({defaultMaterial, "Default Material"});
        if(mAssets)
        {
            for(const auto &asset: mAssets->GetMaterials())
            {
                if(asset.materialId != defaultMaterial)
                {
                    items.push_back({asset.materialId, asset.name});
                }
            }
        }
        items.erase(std::remove_if(items.begin(), items.end(),
                                   [this](const Item &item) {
                                       return !ContainsInsensitive(item.name, mFilter);
                                   }),
                    items.end());

        std::vector<std::uint32_t> ids;
        ids.reserve(items.size());
        for(const auto &item: items)
        {
            ids.push_back(item.materialId);
        }
        updateThumbnails(ids);

        ImGui::Spacing();
        ImGui::TextDisabled("%zu material(s)", items.size());
        ImGui::Separator();

        const float available = ImGui::GetContentRegionAvail().x;
        const float stride    = kCellSize + kCellPad;
        const int columns     = std::max(1, static_cast<int>(available / stride));
        ImDrawList *drawList  = ImGui::GetWindowDrawList();

        if(ImGui::BeginChild("##grid", ImVec2(0.0f, 0.0f)))
        {
            for(std::size_t index = 0; index < items.size(); ++index)
            {
                const auto &item = items[index];
                const int column = static_cast<int>(index % static_cast<std::size_t>(columns));
                if(column > 0)
                {
                    ImGui::SameLine(0.0f, kCellPad);
                }
                ImGui::PushID(static_cast<int>(item.materialId));

                const ImVec2 origin = ImGui::GetCursorScreenPos();
                const ImVec2 size(kCellSize, kCellSize + kLabelBar);
                ImGui::InvisibleButton("##cell", size);
                const bool hovered = ImGui::IsItemHovered();
                const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                const bool current = item.materialId == mCurrentMaterialId;

                drawThumbnail(drawList, origin, kCellSize, item.materialId);
                const ImVec2 max(origin.x + size.x, origin.y + size.y);

                // Name strip, clipped to the cell so long names do not spill into the neighbour.
                drawList->PushClipRect(ImVec2(origin.x, max.y - kLabelBar), max, true);
                drawList->AddText(ImVec2(origin.x + 6.0f, max.y - kLabelBar + 4.0f),
                                  IM_COL32(230, 230, 230, 255), item.name.c_str());
                drawList->PopClipRect();

                if(current)
                {
                    drawList->AddRect(origin, max, Carbon::U32(Carbon::Color().interactive), 0.0f, 0, 2.5f);
                }
                else if(hovered)
                {
                    drawList->AddRect(origin, max, Carbon::U32(Carbon::Color().borderStrong), 0.0f, 0, 2.0f);
                }
                if(hovered)
                {
                    ImGui::SetTooltip("%s", item.name.c_str());
                }

                ImGui::PopID();

                if(clicked)
                {
                    auto callback = mOnPick;
                    mOpen         = false;
                    mOnPick       = nullptr;
                    if(callback)
                    {
                        callback(item.materialId);
                    }
                    break;
                }
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();

    if(!open)
    {
        mOpen   = false;
        mOnPick = nullptr;
        mPreview->SetActive(false);
    }
}
