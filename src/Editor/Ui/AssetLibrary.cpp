#include "AssetLibrary.hpp"

#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Frigga/Asset/AssetRegistry.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"
#include "Frigga/Gui/Backends/imgui_impl_vulkan.h"
#include "Frigga/Gui/ImGuiVulkanLifetime.hpp"

#include <Freyr/Diagnostics/Profiling.hpp>
#include <algorithm>
#include <bit>
#include <cfloat>
#include <cstdio>
#include <format>
#include <system_error>
#include <utility>

using editorassets::AssetType;
using editorassets::MaskOf;

namespace
{
    constexpr float kCellSize             = 96.0f;
    constexpr float kFieldThumbnail       = 48.0f;
    constexpr int kUploadsPerFrame        = 4;
    constexpr std::size_t kMaxThumbnails  = 600;
    constexpr std::size_t kKeptThumbnails = 400;
    /// GUI frames between setting up the preview and capturing it: the preview records in the
    /// frame stage before ScreenUi, so the capture waits for a recorded frame.
    constexpr int kCaptureDelayFrames = 2;

    void HashCombine(std::uint64_t &seed, std::uint64_t value)
    {
        seed ^= value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
    }

    std::uint64_t HashMaterial(const fg::MaterialCreateInfo &info)
    {
        std::uint64_t seed = 1;
        for(const auto *slot: {&info.albedo, &info.normal, &info.roughness, &info.emissive,
                               &info.metalness, &info.occlusion})
        {
            HashCombine(seed, fg::FromTextureSlot(*slot).value_or(0));
        }
        for(const float value:
            {info.albedoFactor.x, info.albedoFactor.y, info.albedoFactor.z, info.albedoFactor.w,
             info.roughnessFactor, info.EffectiveMetalnessFactor(),
             info.EffectiveEmissiveFactor().x, info.EffectiveEmissiveFactor().y,
             info.EffectiveEmissiveFactor().z, info.aoFactor, info.alphaCutoff,
             info.clearcoat, info.clearcoatRoughness, info.transmission, info.ior})
        {
            HashCombine(seed, std::bit_cast<std::uint32_t>(value));
        }
        HashCombine(seed, static_cast<std::uint64_t>(info.alphaMode));
        HashCombine(seed, static_cast<std::uint64_t>(fra::ToUnderlying(info.flags)));
        return seed;
    }

    bool HasWorkerThumbnail(AssetType type)
    {
        return type == AssetType::Model || type == AssetType::Texture ||
               type == AssetType::AudioClip;
    }

    std::string Describe(const AssetItem &item, const editorassets::AssetInfo *info)
    {
        std::string text = item.path.empty() ? item.name : item.path;
        if(info == nullptr)
        {
            return text;
        }
        if(info->width > 0)
        {
            text += std::format("\n{} x {}", info->width, info->height);
        }
        if(info->triangles > 0)
        {
            text += std::format("\n{} triangles, {} materials", info->triangles, info->materials);
        }
        if(info->joints > 0 || !info->clips.empty())
        {
            text += std::format("\n{} joints, {} clips", info->joints, info->clips.size());
        }
        if(info->durationSec > 0.0f)
        {
            text += std::format("\n{:.2f} s", info->durationSec);
        }
        return text;
    }
} // namespace

AssetItem AssetItem::Primitive(fg::PrimitiveType type)
{
    return {.type      = AssetType::Primitive,
            .name      = fg::PrimitiveMeshFactory::GetDisplayName(type),
            .primitive = type};
}

const char *AssetIcon(AssetType type)
{
    switch(type)
    {
    case AssetType::Primitive:
        return ICON_FG_SHAPES;
    case AssetType::Model:
        return ICON_FG_CUBE;
    case AssetType::Texture:
        return ICON_FG_IMAGE;
    case AssetType::Material:
        return ICON_FG_LAYERS;
    case AssetType::Prefab:
        return ICON_FG_PREFAB;
    case AssetType::Bank:
        return ICON_FG_MUSIC;
    case AssetType::AudioClip:
        return ICON_FG_VOLUME_UP;
    case AssetType::Mixer:
        return ICON_FG_SETTINGS_ADJUST;
    default:
        return ICON_FG_DOCUMENT;
    }
}

ImVec4 AssetColor(AssetType type)
{
    switch(type)
    {
    case AssetType::Primitive:
        return {0.55f, 0.78f, 1.00f, 1.0f};
    case AssetType::Model:
        return {0.45f, 0.85f, 0.75f, 1.0f};
    case AssetType::Texture:
        return {0.95f, 0.72f, 0.40f, 1.0f};
    case AssetType::Material:
        return {0.78f, 0.55f, 0.95f, 1.0f};
    case AssetType::Prefab:
        return {0.95f, 0.62f, 0.35f, 1.0f};
    case AssetType::Bank:
    case AssetType::AudioClip:
    case AssetType::Mixer:
        return {0.47f, 0.78f, 0.90f, 1.0f};
    case AssetType::Font:
        return {0.60f, 0.85f, 0.50f, 1.0f};
    default:
        return {0.75f, 0.75f, 0.78f, 1.0f};
    }
}

AssetLibrary::AssetLibrary(skr::Arc<fg::AssetRegistry> assets,
                           skr::Arc<fg::PrimitiveMeshFactory> primitives,
                           skr::Arc<fg::IAudioEngine> audio, skr::Arc<fra::Renderer> renderer,
                           skr::Arc<fra::TexturePool> texturePool,
                           skr::Arc<skr::ServiceProvider> services)
    : fg::Layer("AssetLibrary"), mAssets(std::move(assets)), mPrimitives(std::move(primitives)),
      mAudio(std::move(audio)), mRenderer(std::move(renderer)),
      mTexturePool(std::move(texturePool)), mServices(std::move(services)),
      mWorker([this](const std::stop_token &stop) { workerLoop(stop); })
{
}

AssetLibrary::~AssetLibrary()
{
    mWorker.request_stop();
    mWorker.join();
    releaseGpu();
}

void AssetLibrary::onDettach()
{
    // While the renderer and the ImGui backend are certainly still alive.
    releaseGpu();
}

void AssetLibrary::releaseGpu()
{
    releaseAll();
    if(mPreview && mRenderer)
    {
        mRenderer->RemoveModelPreview(mPreview.get());
    }
    mPreview.reset();
}

void AssetLibrary::workerLoop(const std::stop_token &stop)
{
    while(!stop.stop_requested())
    {
        Job job;
        {
            std::unique_lock lock(mMutex);
            if(!mWake.wait(lock, stop, [this] { return !mJobs.empty(); }))
            {
                return;
            }
            job = std::move(mJobs.front());
            mJobs.pop_front();
        }

        std::optional<editorassets::Thumbnail> thumbnail;
        // A broken or hostile file costs its thumbnail, not the editor.
        try
        {
            if(!job.cacheFile.empty())
            {
                thumbnail = editorassets::LoadThumbnail(job.cacheFile);
            }
            if(!thumbnail)
            {
                if(job.type == AssetType::Texture)
                {
                    thumbnail = editorassets::MakeImageThumbnail(job.file);
                }
                else if(job.type == AssetType::Model)
                {
                    thumbnail = editorassets::MakeModelThumbnail(job.file);
                }
                else if(mAudio)
                {
                    if(const auto wave = mAudio->DecodeWaveform(job.file, 512))
                    {
                        thumbnail =
                            editorassets::MakeWaveformThumbnail(wave->peaks, wave->durationSec);
                    }
                }
                if(thumbnail && !job.cacheFile.empty())
                {
                    (void)editorassets::SaveThumbnail(job.cacheFile, *thumbnail);
                }
            }
        }
        catch(const std::exception &)
        {
            thumbnail.reset();
        }

        std::lock_guard lock(mMutex);
        mResults.push_back({job.key, job.version, std::move(job.file),
                            thumbnail ? std::move(*thumbnail) : editorassets::Thumbnail{}});
    }
}

std::filesystem::path AssetLibrary::ProjectRoot() const
{
    const auto parent = mAssets->ResourcesRoot().parent_path();
    std::error_code ec;
    if(parent.empty() || !std::filesystem::is_regular_file(parent / "frigga.project", ec))
    {
        return {};
    }
    return parent;
}

void AssetLibrary::onUpdate()
{
    SyncCatalog();
}

void AssetLibrary::SyncCatalog()
{
    const auto root  = mAssets->ResourcesRoot();
    const bool moved = root != mDatabase.Root();
    const bool reset = moved || mCatalogGeneration != mAssets->CatalogGeneration();
    mDatabase.Refresh(root);
    if(reset)
    {
        mCatalogGeneration = mAssets->CatalogGeneration();
        if(moved)
        {
            releaseAll();
        }
        mRenderJobs.clear();
        mRendering.reset();
        mPicker.open = false;
        mPicked.reset();
        mBrowserSelection = {};
        mReveal.reset();
        mBankDirty = false;
    }

    const auto &materials = mAssets->GetMaterials();
    const auto defaultId  = mPrimitives->GetDefaultMaterial();
    const auto existing   = mDatabase.ByType(AssetType::Material);
    bool changed =
        reset || existing.empty() || mDatabase.Resolve(existing.front())->materialId != defaultId;
    std::size_t count = 1;
    for(const auto &material: materials)
    {
        if(material.materialId == defaultId) continue;
        if(!changed)
        {
            const auto *old =
                count < existing.size() ? mDatabase.Resolve(existing[count]) : nullptr;
            changed = !old || old->materialId != material.materialId || old->name != material.name;
        }
        ++count;
    }
    if(changed || count != existing.size())
    {
        std::vector<AssetItem> records;
        for(int i = 0; i < static_cast<int>(fg::PrimitiveType::Count); ++i)
        {
            records.push_back(AssetItem::Primitive(static_cast<fg::PrimitiveType>(i)));
        }
        records.push_back(AssetItem::Material(defaultId, "Default Material"));
        for(const auto &material: materials)
        {
            if(material.materialId != defaultId)
                records.push_back(AssetItem::Material(material.materialId, material.name));
        }
        mDatabase.SetVirtual(std::move(records), reset);
    }
    if(mSeenRevision != mDatabase.Revision())
    {
        mSeenRevision = mDatabase.Revision();
        for(auto it = mEntries.begin(); it != mEntries.end();)
        {
            if(!mDatabase.Resolve(it->first))
            {
                release(it->second);
                it = mEntries.erase(it);
            }
            else
                ++it;
        }
    }
}

AssetItem AssetLibrary::MaterialItem(std::uint32_t materialId) const
{
    const auto handle = mDatabase.HandleOf(AssetItem::Material(materialId, {}));
    if(const auto *record = mDatabase.Resolve(handle))
    {
        return *record;
    }
    // A material may have been created since the last catalog sync.
    if(materialId == mPrimitives->GetDefaultMaterial())
    {
        return AssetItem::Material(materialId, "Default Material");
    }
    for(const auto &material: mAssets->GetMaterials())
    {
        if(material.materialId == materialId)
        {
            return AssetItem::Material(materialId, material.name);
        }
    }
    return AssetItem::Material(materialId, std::format("Material {}", materialId));
}

AssetItem AssetLibrary::MeshItem(std::uint32_t meshId) const
{
    fg::PrimitiveType primitive = fg::PrimitiveType::Cube;
    if(mPrimitives->TryFindPrimitive(meshId, primitive))
    {
        return AssetItem::Primitive(primitive);
    }
    const fg::ModelAsset *model = nullptr;
    std::uint32_t submesh       = 0;
    if(mAssets->TryFindModelByMeshId(meshId, model, submesh))
    {
        auto item = AssetItem::File(AssetType::Model, model->relativePath);
        if(model->submeshes.size() > 1)
        {
            item.name += std::format(" [{}]", submesh);
        }
        return item;
    }
    return {};
}

AssetItem AssetLibrary::TextureItem(std::uint32_t textureId) const
{
    std::string path;
    if(mAssets->TryGetTexturePath(textureId, path))
    {
        return AssetItem::File(AssetType::Texture, std::move(path));
    }
    return {};
}

std::uint64_t AssetLibrary::versionOf(const AssetItem &item) const
{
    if(item.type == AssetType::Material)
    {
        return HashMaterial(mAssets->GetMaterialCreateInfo(item.materialId)) | 1u;
    }
    std::uint64_t seed = 1;
    HashCombine(seed, item.size);
    HashCombine(seed, static_cast<std::uint64_t>(item.modified));
    return seed | 1u;
}

AssetLibrary::Entry &AssetLibrary::request(const AssetItem &item)
{
    const auto key     = mDatabase.HandleOf(item);
    const auto *record = mDatabase.Resolve(key);
    if(!record) return mMissing;
    const auto version = versionOf(*record);
    Entry &entry       = mEntries[key];
    entry.lastDrawn    = ImGui::GetFrameCount();
    if(entry.wanted == version)
    {
        return entry;
    }
    entry.wanted  = version;
    entry.hasInfo = false;

    if(record->type == AssetType::Material || record->type == AssetType::Primitive)
    {
        RenderJob job{.key = key, .version = version};
        const bool primitive = record->type == AssetType::Primitive;
        job.meshId =
            mPrimitives->GetMesh(primitive ? record->primitive : fg::PrimitiveType::Sphere);
        job.materialId = primitive ? mPrimitives->GetDefaultMaterial() : record->materialId;
        std::erase_if(mRenderJobs, [&](const RenderJob &other) { return other.key == key; });
        mRenderJobs.push_back(std::move(job));
    }
    else if(HasWorkerThumbnail(record->type))
    {
        Job job{.key     = key,
                .version = version,
                .type    = record->type,
                .file    = mDatabase.Root() / record->path};
        if(const auto project = ProjectRoot(); !project.empty())
        {
            job.cacheFile =
                project / ".frigga" / "cache" / "thumbnails" /
                editorassets::ThumbnailCacheName(record->path, record->size, record->modified);
        }
        {
            std::lock_guard lock(mMutex);
            // Newest first: what was asked for last is what is on screen.
            mJobs.push_front(std::move(job));
        }
        mWake.notify_one();
    }
    return entry;
}

void AssetLibrary::release(Entry &entry)
{
    if(entry.descriptorSet != nullptr)
    {
        fg::ImGuiVulkanLifetime::DeferRemoveTexture(
            static_cast<VkDescriptorSet>(entry.descriptorSet));
        entry.descriptorSet = nullptr;
    }
    if(entry.texture.IsValid())
    {
        mTexturePool->Destroy(entry.texture);
        entry.texture = {};
    }
}

void AssetLibrary::releaseAll()
{
    {
        std::lock_guard lock(mMutex);
        mJobs.clear();
        mResults.clear();
    }
    mRenderJobs.clear();
    mRendering.reset();
    for(auto &[key, entry]: mEntries)
    {
        release(entry);
    }
    mEntries.clear();
}

void AssetLibrary::store(Entry &entry, fra::TextureHandle texture, ImVec2 extent)
{
    release(entry);
    entry.texture = texture;
    entry.extent  = extent;
    // ImGui_ImplVulkan_AddTexture dereferences the sampler, so a null one would crash.
    if(!texture.IsValid() || !mTexturePool->Contains(texture))
    {
        return;
    }
    if(const auto view = mTexturePool->GetView(texture);
       view && view->imageView != nullptr && view->sampler != nullptr)
    {
        entry.descriptorSet = ImGui_ImplVulkan_AddTexture(static_cast<VkSampler>(view->sampler),
                                                          static_cast<VkImageView>(view->imageView),
                                                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
}

void AssetLibrary::uploadResults()
{
    for(int uploaded = 0; uploaded < kUploadsPerFrame; ++uploaded)
    {
        Result result;
        {
            std::lock_guard lock(mMutex);
            if(mResults.empty())
            {
                return;
            }
            result = std::move(mResults.front());
            mResults.pop_front();
        }

        const auto it = mEntries.find(result.key);
        if(it == mEntries.end() || it->second.wanted != result.version)
        {
            continue;
        }
        const auto *record = mDatabase.Resolve(result.key);
        // An editor move retains the handle. A worker may still have opened the old path.
        if(!record || mDatabase.Root() / record->path != result.file ||
           versionOf(*record) != result.version)
        {
            it->second.wanted = 0;
            ++mInfoRevision;
            continue;
        }
        Entry &entry  = it->second;
        entry.version = result.version;
        entry.info    = std::move(result.thumbnail.info);
        entry.hasInfo = true;
        if(record->type == AssetType::Model)
        {
            ++mInfoRevision;
        }

        const auto &picture = result.thumbnail;
        if(picture.rgba.empty())
        {
            release(entry);
            continue;
        }
        const float largest = static_cast<float>(std::max(picture.width, picture.height));
        store(entry,
              mTexturePool->CreateTextureFromMemory(picture.rgba.data(), picture.width,
                                                    picture.height, 4, 1),
              ImVec2(picture.width / largest, picture.height / largest));
    }
}

void AssetLibrary::ensurePreview()
{
    if(mPreview)
    {
        return;
    }
    mPreview = std::make_unique<fra::UiModelPreview>(
        mServices, *mTexturePool,
        fra::UVec2{editorassets::kThumbnailSize, editorassets::kThumbnailSize});
    mRenderer->AddModelPreview(mPreview.get());

    // One instance, given each thumbnail's mesh and material in turn.
    fra::Scene::Instance instance{};
    instance.mesh     = fg::AsMeshHandle(mPrimitives->GetMesh(fg::PrimitiveType::Sphere));
    instance.material = fg::AsMaterialHandle(mPrimitives->GetDefaultMaterial());
    mPreviewInstance  = mPreview->PreviewScene().Add(instance);

    auto &lights = mPreview->Lights();
    lights.AddLight(fra::MakeDirectionalLight(fra::Normalize(fra::Vec3(-0.45f, -0.55f, -0.7f)),
                                              fra::Vec3(1.0f), 2.2f));
    lights.AddLight(fra::MakeDirectionalLight(fra::Normalize(fra::Vec3(0.6f, 0.2f, 0.5f)),
                                              fra::Vec3(0.6f, 0.7f, 1.0f), 0.35f));

    auto orbit       = mPreview->Orbit();
    orbit.enabled    = false;
    orbit.autoRotate = false;
    orbit.target     = fra::Vec3(0.0f);
    orbit.distance   = 2.4f;
    orbit.yawDeg     = 30.0f;
    orbit.pitchDeg   = -20.0f;
    mPreview->SetOrbit(orbit);
    mPreview->SetActive(false);
}

void AssetLibrary::pumpRenderJobs()
{
    if(mRendering)
    {
        if(++mRenderAge < kCaptureDelayFrames)
        {
            return;
        }
        const auto job = std::exchange(mRendering, std::nullopt);
        const auto it  = mEntries.find(job->key);
        if(it != mEntries.end() && it->second.wanted == job->version)
        {
            it->second.version = job->version;
            store(
                it->second,
                mPreview->CaptureSnapshot(*mTexturePool, fra::UVec2{editorassets::kThumbnailSize,
                                                                    editorassets::kThumbnailSize}),
                ImVec2(1.0f, 1.0f));
        }
    }

    if(mRenderJobs.empty())
    {
        if(mPreview)
        {
            mPreview->SetActive(false);
        }
        return;
    }
    ensurePreview();
    mRendering = std::move(mRenderJobs.front());
    mRenderJobs.pop_front();
    mRenderAge         = 0;
    auto *instance     = mPreview->PreviewScene().Get(mPreviewInstance);
    instance->mesh     = fg::AsMeshHandle(mRendering->meshId);
    instance->material = fg::AsMaterialHandle(mRendering->materialId);
    mPreview->SetActive(true);
}

void AssetLibrary::evict()
{
    if(mEntries.size() <= kMaxThumbnails)
    {
        return;
    }
    const int stale = ImGui::GetFrameCount() - 120;
    for(auto it = mEntries.begin(); it != mEntries.end() && mEntries.size() > kKeptThumbnails;)
    {
        if(it->second.lastDrawn < stale)
        {
            release(it->second);
            it = mEntries.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void AssetLibrary::DrawThumbnail(ImDrawList *drawList, ImVec2 min, float size,
                                 const AssetItem &item)
{
    const ImVec2 max(min.x + size, min.y + size);
    drawList->AddRectFilled(min, max, Carbon::U32(Carbon::Color().layer01));

    const Entry *entry = item.Empty() ? nullptr : &request(item);
    if(entry != nullptr && entry->descriptorSet != nullptr)
    {
        const ImVec2 half(size * entry->extent.x * 0.5f, size * entry->extent.y * 0.5f);
        const ImVec2 center(min.x + size * 0.5f, min.y + size * 0.5f);
        drawList->AddImage(
            static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(entry->descriptorSet)),
            ImVec2(center.x - half.x, center.y - half.y),
            ImVec2(center.x + half.x, center.y + half.y));
        return;
    }

    const char *icon      = AssetIcon(item.type);
    const float fontSize  = std::max(ImGui::GetFontSize(), size * 0.4f);
    const ImVec2 iconSize = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, icon);
    drawList->AddText(
        ImGui::GetFont(), fontSize,
        ImVec2(min.x + (size - iconSize.x) * 0.5f, min.y + (size - iconSize.y) * 0.5f),
        ImGui::GetColorU32(AssetColor(item.type)), icon);
}

const editorassets::AssetInfo *AssetLibrary::Info(const AssetItem &item)
{
    const auto it = mEntries.find(mDatabase.HandleOf(item));
    return it != mEntries.end() && it->second.hasInfo ? &it->second.info : nullptr;
}

bool AssetLibrary::passesOptions(const AssetItem &item, const AssetFieldOptions &options)
{
    if(item.type != AssetType::Model || (!options.onlyAnimated && !options.onlyStatic))
    {
        return true;
    }
    const Entry &entry = request(item);
    if(options.onlyStatic)
    {
        return !entry.hasInfo || entry.info.joints == 0;
    }
    // Hidden until the background scan has confirmed it.
    return entry.hasInfo && entry.info.joints > 0 && !entry.info.clips.empty();
}

bool AssetLibrary::Field(const char *label, editorassets::TypeMask types, const AssetItem &current,
                         AssetItem &picked, const AssetFieldOptions &options)
{
    bool changed = false;
    ImGui::PushID(label);
    const ImGuiID id = ImGui::GetID("##field");
    if(mPicked && mPicked->field == id)
    {
        if(const auto *record = mDatabase.Resolve(mPicked->item))
        {
            picked  = *record;
            changed = true;
        }
        else if(!mPicked->item)
        {
            picked  = {};
            changed = true;
        }
        mPicked.reset();
    }

    const auto openPicker = [&] {
        mPicker.open      = true;
        mPicker.appearing = true;
        mPicker.field     = id;
        mPicker.types     = types;
        mPicker.options   = options;
        mPicker.current   = mDatabase.HandleOf(current);
        mPicker.revision  = 0;
        mPicker.title     = label;
        mPicker.filter[0] = '\0';
    };
    const auto accepts = [&](const AssetItem &item) {
        return (types & MaskOf(item.type)) != 0 && passesOptions(item, options);
    };

    ImGui::TextUnformatted(label);
    ImGui::BeginGroup();
    const float size    = Carbon::Px(kFieldThumbnail);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    if(ImGui::InvisibleButton("##thumbnail", ImVec2(size, size)))
    {
        openPicker();
    }
    const bool locked = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    DrawThumbnail(ImGui::GetWindowDrawList(), origin, size, current);
    if(ImGui::IsItemHovered() && !current.Empty())
    {
        ImGui::SetTooltip("%s", Describe(current, Info(current)).c_str());
    }

    ImGui::SameLine();
    ImGui::BeginGroup();
    const std::string name =
        current.Empty() ? (current.name.empty() ? "None" : current.name) : current.name;
    if(ImGui::Button(std::format("{}##name", name).c_str(), ImVec2(-FLT_MIN, 0.0f)))
    {
        openPicker();
    }

    const auto *selected = mDatabase.Resolve(mBrowserSelection);
    ImGui::BeginDisabled(!selected || !accepts(*selected));
    if(ImGui::SmallButton(ICON_FG_ARROW_LEFT "##use"))
    {
        picked  = *selected;
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Use the asset selected in Resources");
    ImGui::SameLine();
    ImGui::BeginDisabled(current.Empty());
    if(ImGui::SmallButton(ICON_FG_LOCATION "##browse"))
    {
        mReveal = current;
    }
    ImGui::SetItemTooltip("Show in Resources");
    if(options.allowNone)
    {
        ImGui::SameLine();
        if(ImGui::SmallButton(ICON_FG_CLOSE_CIRCLE "##clear"))
        {
            picked  = {};
            changed = true;
        }
        ImGui::SetItemTooltip("Clear");
    }
    ImGui::EndDisabled();
    ImGui::EndGroup();
    ImGui::EndGroup();

    if(!locked && ImGui::BeginDragDropTarget())
    {
        const ImGuiPayload *peek = ImGui::GetDragDropPayload();
        if(peek != nullptr && peek->IsDataType(kAssetDragPayloadId) &&
           peek->DataSize == sizeof(AssetDragPayload))
        {
            const auto &drag    = *static_cast<const AssetDragPayload *>(peek->Data);
            const auto *dropped = mDatabase.Resolve(drag);
            if(dropped && accepts(*dropped) && ImGui::AcceptDragDropPayload(kAssetDragPayloadId))
            {
                picked  = *dropped;
                changed = true;
            }
        }
        ImGui::EndDragDropTarget();
    }

    ImGui::PopID();
    return changed;
}

std::optional<AssetItem> AssetLibrary::TakeRevealRequest()
{
    return std::exchange(mReveal, std::nullopt);
}

void AssetLibrary::choose(const AssetItem &item)
{
    mPicked = PendingPick{
        .field = mPicker.field, .item = mDatabase.HandleOf(item), .frame = ImGui::GetFrameCount()};
    mPicker.open = false;
}

void AssetLibrary::drawPicker()
{
    if(!mPicker.open)
    {
        return;
    }
    const bool appearing = std::exchange(mPicker.appearing, false);
    if(appearing)
    {
        ImGui::SetNextWindowFocus();
    }
    ImGui::SetNextWindowSize(ImVec2(Carbon::Px(560.0f), Carbon::Px(480.0f)),
                             ImGuiCond_FirstUseEver);
    bool open = true;
    if(ImGui::Begin("Select Asset##AssetPicker", &open, ImGuiWindowFlags_NoDocking))
    {
        ImGui::TextUnformatted(mPicker.title.c_str());
        if(appearing)
        {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool enter = ImGui::InputTextWithHint(
            "##filter", ICON_FG_SEARCH " Search (t:type filters)", mPicker.filter,
            sizeof(mPicker.filter), ImGuiInputTextFlags_EnterReturnsTrue);

        auto &items          = mPicker.filtered;
        auto &unloaded       = mPicker.unloaded;
        const bool checkInfo = mPicker.options.onlyStatic || mPicker.options.onlyAnimated;
        if(mPicker.revision != mDatabase.Revision() || mPicker.appliedFilter != mPicker.filter ||
           (checkInfo && mPicker.infoRevision != mInfoRevision) ||
           mPicker.loadedModels != mAssets->GetModels().size())
        {
            mPicker.revision      = mDatabase.Revision();
            mPicker.infoRevision  = mInfoRevision;
            mPicker.loadedModels  = mAssets->GetModels().size();
            mPicker.appliedFilter = mPicker.filter;
            const auto query      = editorassets::SearchQuery::Parse(mPicker.filter);
            items.clear();
            unloaded.clear();
            mPicker.showNone = mPicker.options.allowNone && query.Empty();
            if(mPicker.showNone) items.push_back({});
            for(auto type: {AssetType::Primitive, AssetType::Material, AssetType::Model,
                            AssetType::Texture, AssetType::Prefab, AssetType::Bank,
                            AssetType::AudioClip, AssetType::File, AssetType::Font,
                            AssetType::Mixer})
            {
                if(!(mPicker.types & MaskOf(type))) continue;
                for(auto h: mDatabase.ByType(type))
                {
                    const auto &item = *mDatabase.Resolve(h);
                    if(query.Matches(type, item.name, item.path) &&
                       passesOptions(item, mPicker.options))
                        items.push_back(h);
                }
            }
            if(mPicker.types & MaskOf(AssetType::Material))
            {
                for(auto h: mDatabase.ByType(AssetType::Model))
                {
                    if(!mAssets->FindModel(mDatabase.Resolve(h)->path)) unloaded.push_back(h);
                }
            }
        }
        const std::size_t first = mPicker.showNone ? 1 : 0;
        if(enter && items.size() > first)
        {
            choose(*mDatabase.Resolve(items[first]));
        }
        static const AssetItem none{.name = "None"};

        const float footer = unloaded.empty() ? 0.0f : ImGui::GetFrameHeightWithSpacing();
        if(ImGui::BeginChild("##grid", ImVec2(0.0f, -footer)))
        {
            const float cell   = Carbon::Px(kCellSize);
            const float pad    = Carbon::Px(8.0f);
            const float height = cell + ImGui::GetTextLineHeight() + pad;
            const int columns  = std::max(
                1, static_cast<int>((ImGui::GetContentRegionAvail().x + pad) / (cell + pad)));
            const int rows = (static_cast<int>(items.size()) + columns - 1) / columns;

            ImGuiListClipper clipper;
            clipper.Begin(rows, height + ImGui::GetStyle().ItemSpacing.y);
            while(clipper.Step())
            {
                for(int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
                {
                    for(int column = 0; column < columns; ++column)
                    {
                        const auto index = static_cast<std::size_t>(row * columns + column);
                        if(index >= items.size())
                        {
                            break;
                        }
                        const auto handle = items[index];
                        const auto &item  = handle ? *mDatabase.Resolve(handle) : none;
                        if(column > 0)
                        {
                            ImGui::SameLine(0.0f, pad);
                        }
                        ImGui::PushID(static_cast<int>(handle.generation));
                        ImGui::PushID(handle ? static_cast<int>(handle.index) : -1);
                        const ImVec2 min = ImGui::GetCursorScreenPos();
                        const ImVec2 max(min.x + cell, min.y + height);
                        const bool clicked = ImGui::InvisibleButton("##cell", ImVec2(cell, height));
                        auto *drawList     = ImGui::GetWindowDrawList();
                        DrawThumbnail(drawList, min, cell, item);
                        drawList->PushClipRect(min, max, true);
                        drawList->AddText(ImVec2(min.x, min.y + cell + pad * 0.5f),
                                          ImGui::GetColorU32(ImGuiCol_Text), item.name.c_str());
                        drawList->PopClipRect();
                        if(!item.Empty() && handle == mPicker.current)
                        {
                            drawList->AddRect(min, max, Carbon::U32(Carbon::Color().interactive),
                                              0.0f, 0, 2.0f);
                        }
                        if(ImGui::IsItemHovered())
                        {
                            drawList->AddRect(min, max, Carbon::U32(Carbon::Color().borderStrong));
                            if(!item.Empty())
                            {
                                ImGui::SetTooltip("%s", Describe(item, Info(item)).c_str());
                            }
                        }
                        if(clicked)
                        {
                            choose(item);
                        }
                        ImGui::PopID();
                        ImGui::PopID();
                    }
                }
            }
        }
        ImGui::EndChild();

        if(!unloaded.empty())
        {
            const auto text =
                std::format("Load materials of {} unloaded model(s)", unloaded.size());
            if(ImGui::Button(text.c_str()))
            {
                for(auto h: unloaded)
                {
                    (void)mDatabase.AcquireModel(h, *mAssets);
                }
            }
        }
        if(ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
           ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            open = false;
        }
    }
    ImGui::End();
    if(!open)
    {
        mPicker.open = false;
    }
}

void AssetLibrary::onGuiEnd()
{
    FREYR_TRACE("USER", "UI: asset library");
    drawPicker();
    // A pick whose field stopped being drawn (selection changed) is dropped.
    if(mPicked && ImGui::GetFrameCount() - mPicked->frame > 2)
    {
        mPicked.reset();
    }
    uploadResults();
    pumpRenderJobs();
    evict();
}
