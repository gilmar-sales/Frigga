#include <Frigga/Animation/ClipEventSidecar.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include "ModelMeshPoints.hpp"
#include "StaticModelHierarchy.hpp"
#include "Frigga/Physics/MeshColliderHull.hpp"

#include "Frigga/Audio/AudioBankIO.hpp"
#include "Frigga/Audio/AudioMixerDefinition.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <system_error>
#include <utility>

namespace FRIGGA_NAMESPACE
{
    const AssetRegistry::CatalogTag AssetRegistry::Catalog {};

    namespace
    {
        // Shared by all registries in this engine instance. Reusing a generation after
        // overflow would let an old handle resolve into a different project.
        std::uint32_t NextCatalogGeneration()
        {
            static std::atomic<std::uint32_t> next{1};
            const auto value = next.fetch_add(1, std::memory_order_relaxed);
            if(value == 0)
            {
                std::terminate();
            }
            return value;
        }

        /// Random 128-bit identity as 32 hex digits. Generated once per listed material and
        /// persisted from then on.
        std::string NewMaterialGuid()
        {
            static thread_local std::mt19937_64 rng {std::random_device {}()};
            std::uniform_int_distribution<std::uint64_t> dist;
            return std::format("{:016x}{:016x}", dist(rng), dist(rng));
        }

        [[nodiscard]] bool EqualsInsensitive(std::string_view value, std::string_view expected)
        {
            if(value.size() != expected.size())
            {
                return false;
            }

            for(std::size_t i = 0; i < value.size(); ++i)
            {
                if(std::tolower(static_cast<unsigned char>(value[i])) !=
                   static_cast<unsigned char>(expected[i]))
                {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] bool EndsWithInsensitive(std::string_view value, std::string_view suffix)
        {
            if(value.size() < suffix.size())
            {
                return false;
            }
            return EqualsInsensitive(value.substr(value.size() - suffix.size()), suffix);
        }

        std::filesystem::path GenericRelative(const std::filesystem::path &path)
        {
            return path.generic_string();
        }

        void ApplyAnimationMasks(ModelAsset &asset, AnimationMaskMap masks)
        {
            asset.masks = std::move(masks);
            asset.boneMasks.clear();
            for(const auto &[name, weights] : asset.masks)
            {
                asset.boneMasks.emplace(name, BuildBoneMask(weights, asset.skeleton));
            }
        }

        void BakeModelClips(ModelAsset &asset, float bakeHz)
        {
            asset.bakedClips.clear();
            if(!asset.skinned || asset.skeleton.JointCount() == 0 || asset.clips.empty())
            {
                return;
            }

            const float hz = std::max(bakeHz, 1.0f);
            asset.bakedClips.reserve(asset.clips.size());
            for(const auto &clip: asset.clips)
            {
                asset.bakedClips.push_back(fra::BakeClip(asset.skeleton, clip, hz));
            }
        }

        void HashCombine(std::uint64_t &seed, std::uint64_t value)
        {
            seed ^= value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
        }

        void HashFloat(std::uint64_t &seed, float value)
        {
            std::uint32_t bits = 0;
            static_assert(sizeof(bits) == sizeof(value));
            std::memcpy(&bits, &value, sizeof(bits));
            HashCombine(seed, bits);
        }

        void HashTextureSlot(std::uint64_t &seed, const std::optional<fra::TextureHandle> &slot)
        {
            // Hash the full handle: a reused slot has a new generation and must not dedupe.
            if(slot && slot->IsValid())
            {
                HashCombine(seed, slot->Index());
                HashCombine(seed, slot->Generation());
            }
            else
            {
                HashCombine(seed, 0u);
            }
        }

        std::uint64_t HashMaterialCreateInfo(const fg::MaterialCreateInfo &info)
        {
            std::uint64_t seed = 0xcbf29ce484222325ull;
            HashTextureSlot(seed, info.albedo);
            HashTextureSlot(seed, info.normal);
            HashTextureSlot(seed, info.roughness);
            HashTextureSlot(seed, info.emissive);
            HashTextureSlot(seed, info.metalness);
            HashTextureSlot(seed, info.occlusion);
            HashFloat(seed, info.albedoFactor.x);
            HashFloat(seed, info.albedoFactor.y);
            HashFloat(seed, info.albedoFactor.z);
            HashFloat(seed, info.albedoFactor.w);
            HashFloat(seed, info.roughnessFactor);
            HashCombine(seed, info.metalnessFactor.has_value());
            HashFloat(seed, info.metalnessFactor.value_or(0.f));
            HashCombine(seed, info.emissiveFactor.has_value());
            const auto emissive = info.emissiveFactor.value_or(fra::Vec3 {});
            HashFloat(seed, emissive.x);
            HashFloat(seed, emissive.y);
            HashFloat(seed, emissive.z);
            HashFloat(seed, info.aoFactor);
            HashFloat(seed, info.alphaCutoff);
            HashFloat(seed, info.clearcoat);
            HashFloat(seed, info.clearcoatRoughness);
            HashFloat(seed, info.transmission);
            HashFloat(seed, info.ior);
            HashCombine(seed, static_cast<std::uint64_t>(info.alphaMode));
            HashCombine(seed, static_cast<std::uint64_t>(fra::ToUnderlying(info.flags)));
            HashCombine(seed, info.techniqueId);
            for(const auto &value: info.custom)
            {
                HashFloat(seed, value.x);
                HashFloat(seed, value.y);
                HashFloat(seed, value.z);
                HashFloat(seed, value.w);
            }
            return seed;
        }
    } // namespace

    struct AssetImport::Impl
    {
        std::uint64_t generation = 0;
        std::string key;
        std::filesystem::path file;
        bool model    = false;
        bool collider = false;
        bool ran      = false;
        skr::Arc<fra::MeshPool> meshPool;
        skr::Arc<fra::TexturePool> texturePool;
        skr::Arc<skr::Logger<AssetRegistry>> logger;

        std::optional<fra::TextureHandle> texture;

        std::filesystem::path clipEventFile;
        std::filesystem::path maskFile;
        /// Everything but the submeshes, which the commit catalogs from the uploads below.
        ModelAsset asset;
        std::vector<fra::ModelSubmesh> submeshes;
        /// Meshes of a static hierarchy and the entry of `submeshes` whose material they use.
        std::vector<std::pair<fra::MeshHandle, std::size_t>> hierarchyMeshes;
        std::vector<std::vector<fra::Vec3>> colliderPoints;

        ~Impl()
        {
            if(texture && texturePool)
            {
                texturePool->Destroy(*texture);
            }
        }

        void loadSkinned(fra::PreparedSkinnedModel prepared)
        {
            const auto &description = prepared.Description();
            asset.skinned           = true;
            asset.skeleton          = description.skeleton;
            asset.clips             = description.clips;

            // Authored clip events survive model reimports via sidecar.
            std::error_code ec;
            if(std::filesystem::is_regular_file(clipEventFile, ec) && !ec)
            {
                ClipEventMap overrides;
                std::string error;
                if(LoadClipEventSidecar(clipEventFile, overrides, &error))
                {
                    ApplyClipEventOverrides(asset.clips, overrides);
                }
                else if(logger)
                {
                    logger->LogWarning("Ignoring malformed clip event sidecar '{}': {}",
                                       clipEventFile.string(), error);
                }
            }
            if(std::filesystem::is_regular_file(maskFile, ec) && !ec)
            {
                AnimationMaskMap masks;
                std::string error;
                if(LoadAnimationMaskSidecar(maskFile, masks, &error))
                {
                    ApplyAnimationMasks(asset, std::move(masks));
                }
                else if(logger)
                {
                    logger->LogWarning("Ignoring animation masks: {}", error);
                }
            }
            BakeModelClips(asset, 30.0f);

            auto uploaded = meshPool->CommitSkinnedModel(std::move(prepared));
            submeshes     = std::move(uploaded.submeshes);
            asset.nodes   = std::move(uploaded.nodes);
        }

        void loadStatic()
        {
            auto prepared       = meshPool->PrepareModelFromFile(file.string());
            const auto expected = prepared.SubmeshCount();
            submeshes           = meshPool->CommitModel(std::move(prepared));
            if(submeshes.empty() || submeshes.size() != expected)
            {
                return;
            }
            auto hierarchy     = ReadStaticHierarchy(file.string(), expected);
            const auto handles = UploadStaticHierarchy(hierarchy, *meshPool);
            for(std::size_t i = 0; i < handles.size(); ++i)
            {
                hierarchyMeshes.emplace_back(handles[i], hierarchy.meshes[i].materialSubmesh);
            }
            asset.nodes = std::move(hierarchy.nodes);
        }
    };

    AssetImport::AssetImport()                                        = default;
    AssetImport::~AssetImport()                                       = default;
    AssetImport::AssetImport(AssetImport &&other) noexcept            = default;
    AssetImport &AssetImport::operator=(AssetImport &&other) noexcept = default;

    bool AssetImport::IsValid() const
    {
        return mImpl != nullptr;
    }

    void AssetImport::Run()
    {
        if(!mImpl || mImpl->ran)
        {
            return;
        }
        auto &import = *mImpl;
        import.ran   = true;
        const auto file = import.file.string();
        if(!import.model)
        {
            if(import.texturePool)
            {
                import.texture = import.texturePool->CreateTextureFromFile(file);
            }
            return;
        }
        if(!import.meshPool)
        {
            return;
        }

        // Probe the skeleton first. Committing a static file through the skinned path would
        // create GPU meshes and materials that are then thrown away.
        if(auto skinned = fra::PrepareSkinnedModelFromFile(file);
           skinned.IsValid() && skinned.Description().skeleton.JointCount() > 0 &&
           !skinned.Description().submeshes.empty())
        {
            import.loadSkinned(std::move(skinned));
        }
        else
        {
            import.loadStatic();
        }
        if(import.collider)
        {
            import.colliderPoints = detail::ReadModelMeshPoints(
                file, import.asset.skinned,
                import.submeshes.size() + import.hierarchyMeshes.size());
        }
    }

    const fra::BakedClip *ModelAsset::FindBakedClip(std::string_view clipName) const
    {
        if(clipName.empty())
        {
            return bakedClips.empty() ? nullptr : &bakedClips.front();
        }

        for(std::size_t i = 0; i < clips.size() && i < bakedClips.size(); ++i)
        {
            if(clips[i].name == clipName)
            {
                return &bakedClips[i];
            }
        }

        for(std::size_t i = 0; i < clips.size() && i < bakedClips.size(); ++i)
        {
            if(clips[i].name.find(clipName) != std::string::npos)
            {
                return &bakedClips[i];
            }
        }

        return bakedClips.empty() ? nullptr : &bakedClips.front();
    }

    const fra::BakedClip *ModelAsset::BakedClipFor(const fra::AnimationClip &clip) const
    {
        for(std::size_t i = 0; i < clips.size() && i < bakedClips.size(); ++i)
        {
            if(&clips[i] == &clip)
            {
                return &bakedClips[i];
            }
        }
        return nullptr;
    }

    AssetRegistry::AssetRegistry(const skr::Arc<fra::MeshPool> &meshPool,
                                 const skr::Arc<fra::TexturePool> &texturePool,
                                 const skr::Arc<fra::MaterialPool> &materialPool,
                                 const skr::Arc<skr::Logger<AssetRegistry>> &logger)
        : mMeshPool(meshPool), mTexturePool(texturePool), mMaterialPool(materialPool),
          mLogger(logger), mCatalogGeneration(NextCatalogGeneration())
    {
        WarmFonts();
    }

    AssetRegistry::AssetRegistry(CatalogTag): mCatalogGeneration(NextCatalogGeneration()) {}

    AssetRegistry::~AssetRegistry()
    {
        FlushManifest();
    }

    std::filesystem::path AssetRegistry::EngineResourcesRoot()
    {
        return {"Resources"};
    }

    std::filesystem::path AssetRegistry::ResourcesRoot() const
    {
        return mResourcesRoot;
    }

    void AssetRegistry::SetResourcesRoot(std::filesystem::path root)
    {
        if(root.empty())
        {
            root = EngineResourcesRoot();
        }
        if(root != mResourcesRoot)
        {
            const bool hadFonts = !mFonts.Empty();
            ClearCatalog();
            mResourcesRoot  = std::move(root);
            mManifestLoaded = false;
            if(hadFonts)
            {
                WarmFonts();
            }
        }
        else
        {
            FlushManifest();
            mCatalogGeneration = NextCatalogGeneration();
            mManifestLoaded    = false;
        }
        MaterialParameterCollection parameters;
        std::string error;
        // A project without the file has no globals; a broken one reads as empty.
        (void)parameters.Load(MaterialParameterCollection::File(mResourcesRoot), error);
        SetMaterialParameters(std::move(parameters));
        if(mAudioEngine)
        {
            mAudioEngine->SetClipRoot(mResourcesRoot);
            applyAudioMixer();
        }
        mPrefabCache.Clear();
    }

    void AssetRegistry::SetMaterialParameters(MaterialParameterCollection parameters)
    {
        mMaterialParameters = std::move(parameters);
        ResetMaterialParameters();
    }

    void AssetRegistry::ResetMaterialParameters()
    {
        for(int slot = 0; slot < MaterialParameterCollection::MaxParameters; ++slot)
        {
            fra::Vec3 value{};
            if(const auto *parameter = mMaterialParameters.FindSlot(slot))
            {
                const auto &v = parameter->value;
                value = parameter->color ? fra::Vec3{v[0], v[1], v[2]} : fra::Vec3{v[0], v[0], v[0]};
            }
            writeMaterialParameter(slot, value);
        }
    }

    void AssetRegistry::writeMaterialParameter(int slot, fra::Vec3 value)
    {
        mMaterialValues[slot] = value;
        if(mMaterialPool)
        {
            mMaterialPool->SetGlobalParam(static_cast<std::uint32_t>(slot),
                                          {value.x, value.y, value.z, 0.f});
        }
    }

    bool AssetRegistry::SetMaterialParameter(std::string_view name, fra::Vec3 value)
    {
        const auto *parameter = mMaterialParameters.Find(name);
        if(!parameter)
        {
            return false;
        }
        writeMaterialParameter(parameter->slot,
                               parameter->color ? value : fra::Vec3{value.x, value.x, value.x});
        return true;
    }

    std::optional<fra::Vec3> AssetRegistry::MaterialParameterValue(std::string_view name) const
    {
        const auto *parameter = mMaterialParameters.Find(name);
        if(!parameter)
        {
            return std::nullopt;
        }
        return mMaterialValues[parameter->slot];
    }

    void AssetRegistry::ResetResourcesRoot()
    {
        SetResourcesRoot({});
    }

    void AssetRegistry::ClearCatalog()
    {
        DestroyDynamicMaterials();
        mCatalogGeneration = NextCatalogGeneration();
        FlushManifest();
        if(mAudioEngine)
        {
            for(const auto &bank : mBanks.Items())
            {
                (void)mAudioEngine->UnloadBank(ToAbsoluteResourcePath(bank.relativePath));
            }
        }
        mModels.Clear();
        mTextures.Clear();
        mMaterials.clear();
        mFonts.Clear();
        mBanks.Clear();
        mAudioClips.Clear();
        mRigidMeshIds.clear();
        mFontIndexById.clear();
        mTexturePathById.clear();
        mMaterialIds.clear();
        mMaterialIdByGuid.clear();
        mMaterialGuidById.clear();
        mMaterialEdits.clear();
        mMaterialLinks.clear();
        mModelMaterialCopies.clear();
        mEventPathsDirty = true;
        mSkinnedDirty    = true;
        {
            std::lock_guard lock(mMaterialCacheMutex);
            mSharedMaterialByHash.clear();
            mSharedMaterialIds.clear();
        }
        mPrefabCache.Clear();
    }

    AssetRegistry::PrefabAddress AssetRegistry::ResolvePrefabAddress(
        const std::filesystem::path &path) const
    {
        const auto escapes = [](const std::string &text) {
            return text == ".." || text.starts_with("../");
        };

        if(path.empty())
        {
            return {};
        }

        if(path.is_absolute())
        {
            auto relative = MakeRelativeToResources(path);
            if(!relative.empty())
            {
                return {relative.generic_string(), path};
            }
            // External absolute path: keep its own key, distinct from any resources key.
            return {path.lexically_normal().generic_string(), path};
        }

        auto normalized   = path.lexically_normal();
        const auto root   = ResourcesRoot().lexically_normal();
        // The default root is relative ("Resources"). Editor helpers hand back
        // ToAbsoluteResourcePath() results that already carry that prefix: strip it
        // instead of resolving "Resources/Resources/...".
        if(!root.empty() && !root.is_absolute())
        {
            const auto underRoot = normalized.lexically_relative(root);
            const auto text      = underRoot.generic_string();
            if(!text.empty() && text != "." && !escapes(text))
            {
                normalized = underRoot;
            }
        }

        const auto key = normalized.generic_string();
        if(key.empty() || key == "." || escapes(key))
        {
            return {};
        }
        // Relative input is always taken from the resources root, never from the CWD.
        return {key, ResourcesRoot() / normalized};
    }

    std::string AssetRegistry::PrefabCacheKey(const std::filesystem::path &path) const
    {
        const auto address = ResolvePrefabAddress(path);
        if(address.Valid())
        {
            return address.key;
        }
        return path.lexically_normal().generic_string();
    }

    skr::Arc<const std::string> AssetRegistry::LoadPrefabJson(const std::filesystem::path &path)
    {
        std::string ignored;
        return TryLoadPrefabJson(ResolvePrefabAddress(path), ignored);
    }

    skr::Arc<const std::string> AssetRegistry::TryLoadPrefabJson(const PrefabAddress &address,
                                                                 std::string &error)
    {
        if(!address.Valid())
        {
            error = "caminho vazio ou fora da raiz de recursos";
            return nullptr;
        }
        return mPrefabCache.GetOrLoad(address.key, address.file, error);
    }

    void AssetRegistry::InvalidatePrefab(const std::filesystem::path &path)
    {
        // Same resolution as reads: an absolute and a relative spelling of one file
        // share a key, so both invalidate the same entry.
        mPrefabCache.Invalidate(PrefabCacheKey(path));
    }

    void AssetRegistry::ReportPrefabFailure(std::string_view operation,
                                            const std::filesystem::path &path,
                                            std::string_view stage, std::string_view detail)
    {
        const auto address = ResolvePrefabAddress(path);
        const auto subject = address.Valid() ? address.key : path.generic_string();
        const auto signature =
            std::format("{}|{}|{}", mCatalogGeneration, stage, subject);
        {
            std::lock_guard lock(mPrefabLogMutex);
            if(mPrefabLogSeen.size() >= 512)
            {
                mPrefabLogSeen.clear();
            }
            if(!mPrefabLogSeen.insert(signature).second)
            {
                return;
            }
        }
        if(!mLogger)
        {
            return;
        }
        mLogger->LogWarning(
            "{} falhou (etapa: {}, detalhe: {}): entrada='{}' raiz='{}' arquivo='{}' chave='{}'",
            operation, stage, detail, path.generic_string(), ResourcesRoot().generic_string(),
            address.file.generic_string(), subject);
    }

    std::string AssetRegistry::assetIdFor(const std::filesystem::path &relativePath,
                                          std::string_view type)
    {
        const auto root = ResourcesRoot();
        if(!mManifestLoaded || mManifest.Root() != root)
        {
            std::string error;
            if(!mManifest.Load(root, &error) && mLogger)
            {
                mLogger->LogWarning("Unable to load asset manifest '{}': {}", root.string(), error);
            }
            mManifestLoaded = true;
        }
        const auto key = normalizeRelativeKey(relativePath);
        const auto id  = mManifest.RecordImport(key, type, ResourcesRoot() / key);
        mManifestDirty = true;
        return id;
    }

    void AssetRegistry::FlushManifest()
    {
        if(!mManifestDirty)
        {
            return;
        }
        const auto root = mManifest.Root().empty() ? ResourcesRoot() : mManifest.Root();
        std::string error;
        if(!mManifest.Save(root, &error))
        {
            if(mLogger)
            {
                mLogger->LogWarning("Unable to save asset manifest '{}': {}", root.string(), error);
            }
            return;
        }
        mManifestDirty = false;
    }

    void AssetRegistry::SetAudioEngine(const skr::Arc<IAudioEngine> &audioEngine)
    {
        mAudioEngine = audioEngine;
        if(mAudioEngine == nullptr)
        {
            return;
        }
        mAudioEngine->SetClipRoot(mResourcesRoot);
        applyAudioMixer();

        for(std::size_t i = 0; i < mBanks.Size(); ++i)
        {
            auto &bank = mBanks.Mutable(i);
            std::vector<std::string> events;
            const auto absolute = ToAbsoluteResourcePath(bank.relativePath);
            if(mAudioEngine->LoadBank(absolute, events))
            {
                bank.eventPaths = std::move(events);
            }
        }

        mEventPathsDirty = true;
    }

    void AssetRegistry::applyAudioMixer()
    {
        const auto path = ResourcesRoot() / kAudioMixerRelativePath;
        std::error_code ec;
        if(std::filesystem::is_regular_file(path, ec))
        {
            AudioMixerDefinition mixer;
            std::string error;
            if(LoadAudioMixerFile(path, mixer, &error) && mAudioEngine->SetMixer(mixer, &error))
            {
                return;
            }
            if(mLogger)
            {
                mLogger->LogError("Unable to load audio mixer '{}': {}", path.string(), error);
            }
        }
        (void)mAudioEngine->SetMixer(DefaultAudioMixer());
    }

    void AssetRegistry::LoadAllBanks()
    {
        for(const auto &bank: DiscoverBankFiles())
        {
            (void)LoadBank(bank);
        }
    }

    std::filesystem::path AssetRegistry::ToAbsoluteResourcePath(
        const std::filesystem::path &relativePath) const
    {
        return ResourcesRoot() / relativePath;
    }

    std::filesystem::path AssetRegistry::MakeRelativeToResources(
        const std::filesystem::path &path) const
    {
        // The canonical root only changes via SetResourcesRoot: cache it per
        // thread instead of re-canonicalizing on every call.
        thread_local std::filesystem::path cachedSource;
        thread_local std::filesystem::path cachedRoot;
        const auto current = ResourcesRoot();
        if(current != cachedSource)
        {
            std::error_code ec;
            cachedRoot = std::filesystem::weakly_canonical(current, ec);
            if(ec)
            {
                cachedRoot.clear();
            }
            cachedSource = current;
        }
        if(cachedRoot.empty())
        {
            return {};
        }

        std::error_code ec;
        const auto absolute = std::filesystem::weakly_canonical(path, ec);
        if(ec)
        {
            return {};
        }

        const auto relative = std::filesystem::relative(absolute, cachedRoot, ec);
        if(ec || relative.empty())
        {
            return {};
        }
        // Single generic_string(): path::native() is wchar_t on Windows MinGW.
        const std::string generic   = relative.generic_string();
        const std::string_view view = generic;
        if(view == ".." || view.starts_with("../"))
        {
            return {};
        }

        return std::filesystem::path{generic};
    }

    std::string AssetRegistry::normalizeRelativeKey(const std::filesystem::path &relative)
    {
        return relative.generic_string();
    }

    bool AssetRegistry::IsModelExtension(std::string_view extension)
    {
        return EqualsInsensitive(extension, ".gltf") || EqualsInsensitive(extension, ".glb") ||
               EqualsInsensitive(extension, ".fbx") || EqualsInsensitive(extension, ".obj") ||
               EqualsInsensitive(extension, ".dae") || EqualsInsensitive(extension, ".3ds") ||
               EqualsInsensitive(extension, ".blend");
    }

    bool AssetRegistry::IsTextureExtension(std::string_view extension)
    {
        return EqualsInsensitive(extension, ".png") || EqualsInsensitive(extension, ".jpg") ||
               EqualsInsensitive(extension, ".jpeg") || EqualsInsensitive(extension, ".tga") ||
               EqualsInsensitive(extension, ".bmp") || EqualsInsensitive(extension, ".hdr") ||
               EqualsInsensitive(extension, ".webp");
    }

    bool AssetRegistry::IsFontExtension(std::string_view extension)
    {
        return EqualsInsensitive(extension, ".ttf") || EqualsInsensitive(extension, ".otf");
    }

    bool AssetRegistry::IsPrefabExtension(std::string_view extension)
    {
        return EqualsInsensitive(extension, ".prefab");
    }

    bool AssetRegistry::IsBankExtension(std::string_view extension)
    {
        // Prefer IsBankFilename: path.extension() for *.audiobank.json is ".json".
        return EqualsInsensitive(extension, ".audiobank.json");
    }

    bool AssetRegistry::IsBankFilename(std::string_view filename)
    {
        return EndsWithInsensitive(filename, ".audiobank.json");
    }

    bool AssetRegistry::IsAudioClipExtension(std::string_view extension)
    {
        return EqualsInsensitive(extension, ".wav") || EqualsInsensitive(extension, ".ogg") ||
               EqualsInsensitive(extension, ".mp3") || EqualsInsensitive(extension, ".flac");
    }

    std::filesystem::path AssetRegistry::copyIntoResources(const std::filesystem::path &sourcePath,
                                                           std::string_view subdir) const
    {
        const auto relativeUnderResources = MakeRelativeToResources(sourcePath);
        if(!relativeUnderResources.empty())
        {
            return relativeUnderResources;
        }

        const auto destDir = ResourcesRoot() / subdir;
        std::error_code ec;
        std::filesystem::create_directories(destDir, ec);

        auto filename = sourcePath.filename();
        if(filename.empty())
        {
            filename = "asset";
        }

        auto destination = destDir / filename;
        std::error_code existsEc;
        // Single existence probe: only enter the numbered-suffix loop when the
        // target name is actually taken.
        if(std::filesystem::exists(destination, existsEc) && !existsEc &&
           !std::filesystem::equivalent(sourcePath, destination, ec))
        {
            const auto stem = destination.stem().string();
            const auto ext  = destination.extension().string();
            for(int i = 1; i < 1000; ++i)
            {
                const auto candidate = destDir / std::format("{} ({}){}", stem, i, ext);
                if(!std::filesystem::exists(candidate, existsEc) || existsEc)
                {
                    destination = candidate;
                    break;
                }
            }
        }

        std::filesystem::copy_file(sourcePath, destination,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        if(ec)
        {
            if(mLogger)
            {
                mLogger->LogError("Failed to copy '{}' to '{}': {}", sourcePath.string(),
                                  destination.string(), ec.message());
            }
            return {};
        }

        // Companion .mtl for Wavefront OBJ (best-effort).
        if(EqualsInsensitive(sourcePath.extension().string(), ".obj"))
        {
            auto mtlSource = sourcePath;
            mtlSource.replace_extension(".mtl");
            if(std::filesystem::is_regular_file(mtlSource))
            {
                auto mtlDest = destination;
                mtlDest.replace_extension(".mtl");
                std::filesystem::copy_file(mtlSource, mtlDest,
                                           std::filesystem::copy_options::overwrite_existing, ec);
            }
        }

        return GenericRelative(std::filesystem::path{subdir} / destination.filename());
    }

    AssetImport AssetRegistry::makeImport(const std::filesystem::path &absolutePath,
                                          std::string key, bool model, bool collider) const
    {
        AssetImport import;
        import.mImpl       = std::make_unique<AssetImport::Impl>();
        auto &impl         = *import.mImpl;
        impl.generation    = mCatalogGeneration;
        impl.file          = absolutePath;
        impl.model         = model;
        impl.collider      = collider;
        impl.meshPool      = mMeshPool;
        impl.texturePool   = mTexturePool;
        impl.logger        = mLogger;
        impl.clipEventFile = ToAbsoluteResourcePath(ClipEventSidecarPath(key));
        impl.maskFile      = ToAbsoluteResourcePath(AnimationMaskSidecarRelativePath(key));
        impl.key           = std::move(key);
        return import;
    }

    AssetImport AssetRegistry::BeginModelImport(const std::filesystem::path &relativePath,
                                                bool collider) const
    {
        auto key        = normalizeRelativeKey(relativePath);
        const auto file = ToAbsoluteResourcePath(key);
        std::error_code ec;
        if(mModels.Contains(key) || !std::filesystem::is_regular_file(file, ec))
        {
            return {};
        }
        return makeImport(file, std::move(key), true, collider);
    }

    AssetImport AssetRegistry::BeginTextureImport(const std::filesystem::path &relativePath) const
    {
        auto key        = normalizeRelativeKey(relativePath);
        const auto file = ToAbsoluteResourcePath(key);
        std::error_code ec;
        if(mTextures.Contains(key) || !std::filesystem::is_regular_file(file, ec))
        {
            return {};
        }
        return makeImport(file, std::move(key), false, false);
    }

    bool AssetRegistry::CommitImport(AssetImport &&import)
    {
        // Taken over, so it is released here whatever happens.
        const auto impl = std::move(import.mImpl);
        if(!impl || !impl->ran || impl->generation != mCatalogGeneration)
        {
            return false;
        }
        return impl->model ? commitModel(*impl) : commitTexture(*impl);
    }

    bool AssetRegistry::commitModel(AssetImport::Impl &import)
    {
        const auto &key = import.key;
        if(mModels.Contains(key))
        {
            return true; // Loaded by someone else meanwhile.
        }

        const std::filesystem::path relativePath(key);
        const auto baseLabel = relativePath.stem().string();
        ModelAsset asset     = std::move(import.asset);
        asset.assetId        = assetIdFor(key, "model");
        asset.relativePath   = key;
        asset.label          = relativePath.filename().string();

        if(mMeshPool == nullptr)
        {
            asset.submeshes.push_back(
                ModelSubmeshAsset{.meshId = ++mCatalogMeshSeq, .materialId = 0});
        }
        else
        {
            const auto &parts = import.submeshes;
            for(std::size_t i = 0; i < parts.size(); ++i)
            {
                const auto meshId     = FromHandle(parts[i].mesh);
                const auto materialId = FromHandle(parts[i].material);
                const bool rigid      = asset.skinned && !parts[i].skinned;
                asset.submeshes.push_back(ModelSubmeshAsset{
                    .meshId     = meshId,
                    .materialId = materialId,
                    .rigid      = rigid,
                });
                if(rigid)
                {
                    mRigidMeshIds.insert(meshId);
                }
                if(materialId != 0)
                {
                    const auto matName = parts.size() == 1
                                             ? std::format("{} Material", baseLabel)
                                             : std::format("{} Material {}", baseLabel, i);
                    catalogMaterialIfNew(materialId, matName);
                    // Model-owned: the guid is derived from the model file, so a scene can
                    // re-resolve this material once the model is loaded again.
                    SetMaterialGuid(materialId, std::format("model:{}#{}", key, i));
                }
            }
            for(const auto &[mesh, material]: import.hierarchyMeshes)
            {
                asset.submeshes.push_back(
                    {FromHandle(mesh), asset.submeshes[material].materialId});
            }

            if(asset.submeshes.empty())
            {
                if(mLogger)
                {
                    mLogger->LogError("Failed to import model '{}'", import.file.string());
                }
                return false;
            }

            std::vector<std::uint32_t> meshIds;
            meshIds.reserve(asset.submeshes.size());
            for(const auto &submesh: asset.submeshes)
            {
                meshIds.push_back(submesh.meshId);
            }
            RegisterMeshHulls(
                std::move(meshIds),
                [path = import.file.string(), skinned = asset.skinned,
                 count = asset.submeshes.size(), logger = mLogger,
                 ready = std::move(import.colliderPoints)]() mutable {
                    if(ready.size() == count)
                    {
                        return std::move(ready);
                    }
                    auto points = detail::ReadModelMeshPoints(path, skinned, count);
                    if(points.empty() && logger)
                    {
                        logger->LogWarning("Cannot read collider geometry of '{}'; "
                                           "its Mesh colliders use a unit cube",
                                           path);
                    }
                    return points;
                });
        }

        const auto index = mModels.Insert(key, std::move(asset));
        mSkinnedDirty    = true;

        if(mLogger)
        {
            const auto &stored = mModels.At(index);
            if(stored.skinned)
            {
                mLogger->LogInformation(
                    "Imported skinned model '{}' ({} submeshes, {} joints, {} clips)", key,
                    stored.submeshes.size(), stored.skeleton.JointCount(), stored.clips.size());
            }
            else
            {
                mLogger->LogInformation("Imported model '{}' ({} submeshes)", key,
                                        stored.submeshes.size());
            }
        }
        return true;
    }

    std::optional<ModelAsset> AssetRegistry::loadModelAbsolute(
        const std::filesystem::path &absolutePath, const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(!mModels.Contains(key))
        {
            auto import = makeImport(absolutePath, key, true, false);
            import.Run();
            if(!CommitImport(std::move(import)))
            {
                return std::nullopt;
            }
        }
        return mModels.At(mModels.IndexOf(key).value());
    }

    bool AssetRegistry::commitTexture(AssetImport::Impl &import)
    {
        const auto &key = import.key;
        if(mTextures.Contains(key))
        {
            return true; // Loaded by someone else meanwhile.
        }

        TextureAsset asset{.assetId      = assetIdFor(key, "texture"),
                           .relativePath = key,
                           .label        = std::filesystem::path(key).filename().string()};

        if(mTexturePool == nullptr)
        {
            asset.textureId = FromHandle(fra::TextureHandle(++mCatalogTextureSeq, 1));
        }
        else
        {
            const auto loaded = std::exchange(import.texture, std::nullopt);
            if(!loaded)
            {
                if(mLogger)
                {
                    mLogger->LogError("Failed to import texture '{}'", import.file.string());
                }
                return false;
            }
            asset.textureId = FromHandle(*loaded);
        }

        if(mLogger)
        {
            mLogger->LogInformation("Imported texture '{}' (id {})", key, asset.textureId);
        }

        mTexturePathById[asset.textureId] = key;
        mTextures.Insert(key, std::move(asset));
        return true;
    }

    std::optional<TextureAsset> AssetRegistry::loadTextureAbsolute(
        const std::filesystem::path &absolutePath, const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(!mTextures.Contains(key))
        {
            auto import = makeImport(absolutePath, key, false, false);
            import.Run();
            if(!CommitImport(std::move(import)))
            {
                return std::nullopt;
            }
        }
        return mTextures.At(mTextures.IndexOf(key).value());
    }

    std::optional<ModelAsset> AssetRegistry::ImportModel(const std::filesystem::path &sourcePath)
    {
        if(!std::filesystem::is_regular_file(sourcePath))
        {
            if(mLogger)
            {
                mLogger->LogError("Model path is not a file: {}", sourcePath.string());
            }
            return std::nullopt;
        }

        if(!IsModelExtension(sourcePath.extension().string()))
        {
            if(mLogger)
            {
                mLogger->LogWarning("Unrecognized model extension '{}'",
                                    sourcePath.extension().string());
            }
        }

        const auto relative = copyIntoResources(sourcePath, "Models");
        if(relative.empty())
        {
            return std::nullopt;
        }

        return loadModelAbsolute(ToAbsoluteResourcePath(relative), relative);
    }

    std::optional<TextureAsset> AssetRegistry::ImportTexture(
        const std::filesystem::path &sourcePath)
    {
        if(!std::filesystem::is_regular_file(sourcePath))
        {
            if(mLogger)
            {
                mLogger->LogError("Texture path is not a file: {}", sourcePath.string());
            }
            return std::nullopt;
        }

        if(!IsTextureExtension(sourcePath.extension().string()))
        {
            if(mLogger)
            {
                mLogger->LogWarning("Unrecognized texture extension '{}'",
                                    sourcePath.extension().string());
            }
        }

        const auto relative = copyIntoResources(sourcePath, "Textures");
        if(relative.empty())
        {
            return std::nullopt;
        }

        return loadTextureAbsolute(ToAbsoluteResourcePath(relative), relative);
    }

    template<typename T, typename Load>
    RegistryHandle<T> AssetRegistry::acquire(const std::filesystem::path &path,
                                             const AssetStore<T> &store, Load load)
    {
        const auto key = normalizeRelativeKey(path);
        auto index     = store.IndexOf(key);
        if(!index)
        {
            if(!load(key))
            {
                return {};
            }
            index = store.IndexOf(key);
        }
        if(!index || *index > std::numeric_limits<std::uint32_t>::max())
        {
            return {};
        }
        return {static_cast<std::uint32_t>(*index), static_cast<std::uint32_t>(mCatalogGeneration)};
    }

    const ModelAsset *AssetRegistry::Resolve(RegistryHandle<ModelAsset> handle) const
    {
        return handle.mGeneration == mCatalogGeneration ? mModels.TryAt(handle.mIndex) : nullptr;
    }

    RegistryHandle<ModelAsset> AssetRegistry::AcquireModel(
        const std::filesystem::path &relativePath)
    {
        return acquire<ModelAsset>(relativePath, mModels, [this](const auto &key) {
            auto import = BeginModelImport(key);
            if(!import.IsValid())
            {
                if(mLogger)
                {
                    mLogger->LogError("Model resource not found: {}",
                                      ToAbsoluteResourcePath(key).string());
                }
                return false;
            }
            import.Run();
            return CommitImport(std::move(import));
        });
    }

    std::optional<ModelAsset> AssetRegistry::LoadModel(const std::filesystem::path &relativePath)
    {
        const auto *asset = Resolve(AcquireModel(relativePath));
        return asset ? std::optional(*asset) : std::nullopt;
    }

    const TextureAsset *AssetRegistry::Resolve(RegistryHandle<TextureAsset> handle) const
    {
        return handle.mGeneration == mCatalogGeneration ? mTextures.TryAt(handle.mIndex) : nullptr;
    }

    RegistryHandle<TextureAsset> AssetRegistry::AcquireTexture(
        const std::filesystem::path &relativePath)
    {
        return acquire<TextureAsset>(relativePath, mTextures, [this](const auto &key) {
            auto import = BeginTextureImport(key);
            if(!import.IsValid())
            {
                if(mLogger)
                {
                    mLogger->LogError("Texture resource not found: {}",
                                      ToAbsoluteResourcePath(key).string());
                }
                return false;
            }
            import.Run();
            return CommitImport(std::move(import));
        });
    }

    std::optional<TextureAsset> AssetRegistry::LoadTexture(
        const std::filesystem::path &relativePath)
    {
        const auto *asset = Resolve(AcquireTexture(relativePath));
        return asset ? std::optional(*asset) : std::nullopt;
    }

    const BankAsset *AssetRegistry::Resolve(RegistryHandle<BankAsset> handle) const
    {
        return handle.mGeneration == mCatalogGeneration ? mBanks.TryAt(handle.mIndex) : nullptr;
    }

    RegistryHandle<BankAsset> AssetRegistry::AcquireBank(const std::filesystem::path &relativePath)
    {
        return acquire<BankAsset>(relativePath, mBanks,
                                  [this](const auto &key) { return LoadBank(key); });
    }

    const AudioClipAsset *AssetRegistry::Resolve(RegistryHandle<AudioClipAsset> handle) const
    {
        return handle.mGeneration == mCatalogGeneration ? mAudioClips.TryAt(handle.mIndex)
                                                        : nullptr;
    }

    RegistryHandle<AudioClipAsset> AssetRegistry::AcquireAudioClip(
        const std::filesystem::path &relativePath)
    {
        return acquire<AudioClipAsset>(relativePath, mAudioClips,
                                       [this](const auto &key) { return LoadAudioClip(key); });
    }

    const FontAsset *AssetRegistry::Resolve(RegistryHandle<FontAsset> handle) const
    {
        return handle.mGeneration == mCatalogGeneration ? mFonts.TryAt(handle.mIndex) : nullptr;
    }

    RegistryHandle<FontAsset> AssetRegistry::AcquireFont(const std::filesystem::path &relativePath)
    {
        return acquire<FontAsset>(relativePath, mFonts,
                                  [this](const auto &key) { return LoadFont(key); });
    }

    bool AssetRegistry::loadFontAbsolute(const std::filesystem::path &absolutePath,
                                         const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(mFonts.Contains(key))
        {
            return true;
        }

        if(mTexturePool == nullptr)
        {
            return false;
        }

        auto atlas = fra::FontAtlas::Create(*mTexturePool, absolutePath.string());
        if(!atlas.Valid())
        {
            if(mLogger)
            {
                mLogger->LogError("Failed to load font '{}'", absolutePath.string());
            }
            return false;
        }

        FontAsset asset{.assetId      = assetIdFor(key, "font"),
                        .relativePath = key,
                        .label        = relativePath.filename().string(),
                        .atlas        = std::make_unique<fra::FontAtlas>(std::move(atlas))};

        mFontIndexById.emplace(asset.assetId, mFonts.Size());
        mFonts.Insert(key, std::move(asset));

        if(mLogger)
        {
            mLogger->LogInformation("Loaded font '{}'", key);
        }

        return true;
    }

    bool AssetRegistry::LoadFont(const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(mFonts.Contains(key))
        {
            return true;
        }

        const auto absolute = ToAbsoluteResourcePath(key);
        if(!std::filesystem::is_regular_file(absolute))
        {
            if(mLogger)
            {
                mLogger->LogWarning("Font resource not found: {}", absolute.string());
            }
            return false;
        }

        if(!IsFontExtension(absolute.extension().string()) && mLogger)
        {
            mLogger->LogWarning("Unrecognized font extension '{}'", absolute.extension().string());
        }

        return loadFontAbsolute(absolute, key);
    }

    void AssetRegistry::WarmFonts()
    {
        if(mTexturePool == nullptr)
        {
            return;
        }

        // Default billboard-text font shipped with the engine Resources tree.
        (void)LoadFont("Fonts/OpenSans.ttf");

        const auto fontsDir = ResourcesRoot() / "Fonts";
        std::error_code ec;
        if(!std::filesystem::is_directory(fontsDir, ec))
        {
            return;
        }

        for(const auto &entry: std::filesystem::directory_iterator(fontsDir, ec))
        {
            if(ec || !entry.is_regular_file())
            {
                continue;
            }
            if(!IsFontExtension(entry.path().extension().string()))
            {
                continue;
            }
            const auto relative = MakeRelativeToResources(entry.path());
            if(!relative.empty())
            {
                (void)LoadFont(relative);
            }
        }
    }

    const fra::FontAtlas *AssetRegistry::FindFont(std::string_view relativePath) const
    {
        const auto *asset = mFonts.Find(normalizeRelativeKey(relativePath));
        if(!asset || !asset->atlas || !asset->atlas->Valid())
        {
            return nullptr;
        }
        return asset->atlas.get();
    }

    const FontAsset *AssetRegistry::FindFontAsset(std::string_view fontId) const
    {
        if(fontId.empty())
        {
            return nullptr;
        }
        const auto it = mFontIndexById.find(std::string(fontId));
        if(it == mFontIndexById.end())
        {
            return nullptr;
        }
        return &mFonts.At(it->second);
    }

    const fra::FontAtlas *AssetRegistry::FindFontById(std::string_view fontId) const
    {
        const auto *asset = FindFontAsset(fontId);
        if(!asset || !asset->atlas || !asset->atlas->Valid())
        {
            return nullptr;
        }
        return asset->atlas.get();
    }

    bool AssetRegistry::TryGetFontId(std::string_view relativePath, std::string &outId) const
    {
        const auto *asset = mFonts.Find(normalizeRelativeKey(relativePath));
        if(!asset)
        {
            return false;
        }
        outId = asset->assetId;
        return !outId.empty();
    }

    std::string AssetRegistry::DefaultBillboardFontId() const
    {
        std::string id;
        if(TryGetFontId("Fonts/OpenSans.ttf", id))
        {
            return id;
        }
        for(const auto &font: mFonts.Items())
        {
            if(font.atlas && font.atlas->Valid() && !font.assetId.empty())
            {
                return font.assetId;
            }
        }
        return {};
    }

    std::optional<BankAsset> AssetRegistry::loadBankAbsolute(
        const std::filesystem::path &absolutePath, const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(const auto *existing = mBanks.Find(key))
        {
            return *existing;
        }

        BankAsset asset{.assetId      = assetIdFor(key, "audio-bank"),
                        .relativePath = key,
                        .label        = relativePath.filename().string()};

        {
            std::string parseError;
            if(!LoadAudioBankFile(absolutePath, asset.definition, &parseError) && mLogger)
            {
                mLogger->LogWarning("Unable to read audio bank '{}': {}", absolutePath.string(),
                                    parseError);
            }
        }

        if(mAudioEngine != nullptr)
        {
            std::vector<std::string> events;
            if(!mAudioEngine->LoadBank(absolutePath, events))
            {
                if(mLogger)
                {
                    mLogger->LogError("Failed to load audio bank '{}'", absolutePath.string());
                }
                return std::nullopt;
            }
            asset.eventPaths = std::move(events);
        }

        const auto index = mBanks.Insert(key, std::move(asset));
        mEventPathsDirty = true;

        if(mLogger)
        {
            const auto &stored = mBanks.At(index);
            mLogger->LogInformation("Loaded bank '{}' ({} events)", key, stored.eventPaths.size());
        }

        return mBanks.At(index);
    }

    std::optional<AudioClipAsset> AssetRegistry::loadAudioClipAbsolute(
        const std::filesystem::path &absolutePath, const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(const auto *existing = mAudioClips.Find(key))
        {
            return *existing;
        }

        AudioClipAsset asset{.assetId      = assetIdFor(key, "audio-clip"),
                             .relativePath = key,
                             .label        = relativePath.filename().string()};

        if(mAudioEngine != nullptr)
        {
            if(const auto waveform = mAudioEngine->DecodeWaveform(absolutePath))
            {
                asset.durationSec = waveform->durationSec;
            }
        }

        const auto index = mAudioClips.Insert(key, std::move(asset));

        if(mLogger)
        {
            mLogger->LogInformation("Loaded audio clip '{}'", key);
        }

        return mAudioClips.At(index);
    }

    std::optional<BankAsset> AssetRegistry::ImportBank(const std::filesystem::path &sourcePath)
    {
        if(!std::filesystem::is_regular_file(sourcePath))
        {
            if(mLogger)
            {
                mLogger->LogError("Bank path is not a file: {}", sourcePath.string());
            }
            return std::nullopt;
        }

        const auto relative = copyIntoResources(sourcePath, "Audio/Banks");
        if(relative.empty())
        {
            return std::nullopt;
        }

        return loadBankAbsolute(ToAbsoluteResourcePath(relative), relative);
    }

    std::optional<BankAsset> AssetRegistry::LoadBank(const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(const auto *existing = mBanks.Find(key))
        {
            return *existing;
        }

        const auto absolute = ToAbsoluteResourcePath(key);
        if(!std::filesystem::is_regular_file(absolute))
        {
            if(mLogger)
            {
                mLogger->LogError("Bank resource not found: {}", absolute.string());
            }
            return std::nullopt;
        }

        return loadBankAbsolute(absolute, key);
    }

    std::optional<BankAsset> AssetRegistry::ReloadBank(std::string_view relativePath)
    {
        const auto key      = normalizeRelativeKey(relativePath);
        const auto absolute = ToAbsoluteResourcePath(key);
        if(!std::filesystem::is_regular_file(absolute))
        {
            if(mLogger)
            {
                mLogger->LogError("Bank resource not found: {}", absolute.string());
            }
            return std::nullopt;
        }

        BankAsset asset{.assetId      = assetIdFor(key, "audio-bank"),
                        .relativePath = key,
                        .label        = std::filesystem::path(key).filename().string()};

        std::string parseError;
        if(!LoadAudioBankFile(absolute, asset.definition, &parseError))
        {
            if(mLogger)
            {
                mLogger->LogError("Failed to read audio bank '{}': {}", absolute.string(),
                                  parseError);
            }
            return std::nullopt;
        }

        if(mAudioEngine != nullptr)
        {
            // Force a re-parse: LoadBank short-circuits on an already-loaded key.
            (void)mAudioEngine->UnloadBank(absolute);
            std::vector<std::string> events;
            if(!mAudioEngine->LoadBank(absolute, events))
            {
                if(mLogger)
                {
                    mLogger->LogError("Failed to load audio bank '{}'", absolute.string());
                }
                return std::nullopt;
            }
            asset.eventPaths = std::move(events);
        }

        std::size_t index = 0;
        if(const auto existing = mBanks.IndexOf(key))
        {
            index = *existing;
            mBanks.Replace(index, std::move(asset));
        }
        else
        {
            index = mBanks.Insert(key, std::move(asset));
        }
        mEventPathsDirty = true;

        if(mLogger)
        {
            const auto &stored = mBanks.At(index);
            mLogger->LogInformation("Reloaded bank '{}' ({} events)", key,
                                    stored.eventPaths.size());
        }
        return mBanks.At(index);
    }

    bool AssetRegistry::SaveBank(std::string_view relativePath,
                                 const AudioBankDefinition &definition, std::string *error)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(key.empty() || !IsBankFilename(key))
        {
            if(error)
            {
                *error = "Bank path must end with .audiobank.json: " + key;
            }
            return false;
        }

        if(!SaveAudioBankFile(ToAbsoluteResourcePath(key), definition, error))
        {
            return false;
        }

        if(!ReloadBank(key))
        {
            if(error)
            {
                *error = "Saved bank but failed to reload it: " + key;
            }
            return false;
        }
        return true;
    }

    std::vector<std::filesystem::path> AssetRegistry::DiscoverBankFiles() const
    {
        std::vector<std::filesystem::path> banks;
        const auto bankDir = ResourcesRoot() / "Audio" / "Banks";
        std::error_code ec;
        if(!std::filesystem::is_directory(bankDir, ec))
        {
            return banks;
        }

        for(const auto &entry: std::filesystem::directory_iterator(bankDir, ec))
        {
            if(ec)
            {
                break;
            }
            if(!entry.is_regular_file(ec))
            {
                continue;
            }
            const auto filename = entry.path().filename().string();
            if(!IsBankFilename(filename))
            {
                continue;
            }
            banks.push_back(std::filesystem::path("Audio") / "Banks" / filename);
        }

        std::ranges::sort(banks);
        return banks;
    }

    std::optional<AudioClipAsset> AssetRegistry::ImportAudioClip(
        const std::filesystem::path &sourcePath)
    {
        if(!std::filesystem::is_regular_file(sourcePath))
        {
            if(mLogger)
            {
                mLogger->LogError("Audio clip path is not a file: {}", sourcePath.string());
            }
            return std::nullopt;
        }

        const auto relative = copyIntoResources(sourcePath, "Audio/Clips");
        if(relative.empty())
        {
            return std::nullopt;
        }

        return loadAudioClipAbsolute(ToAbsoluteResourcePath(relative), relative);
    }

    std::optional<AudioClipAsset> AssetRegistry::LoadAudioClip(
        const std::filesystem::path &relativePath)
    {
        const auto key = normalizeRelativeKey(relativePath);
        if(const auto *existing = mAudioClips.Find(key))
        {
            return *existing;
        }

        const auto absolute = ToAbsoluteResourcePath(key);
        if(!std::filesystem::is_regular_file(absolute))
        {
            if(mLogger)
            {
                mLogger->LogError("Audio clip resource not found: {}", absolute.string());
            }
            return std::nullopt;
        }

        return loadAudioClipAbsolute(absolute, key);
    }

    const BankAsset *AssetRegistry::FindBank(std::string_view relativePath) const
    {
        return mBanks.Find(normalizeRelativeKey(relativePath));
    }

    const AudioClipAsset *AssetRegistry::FindAudioClip(std::string_view relativePath) const
    {
        return mAudioClips.Find(normalizeRelativeKey(relativePath));
    }

    std::vector<std::string> AssetRegistry::GetAllEventPaths() const
    {
        if(mEventPathsDirty)
        {
            mEventPathsCache.clear();
            for(const auto &bank: mBanks.Items())
            {
                mEventPathsCache.insert(mEventPathsCache.end(), bank.eventPaths.begin(),
                                        bank.eventPaths.end());
            }
            std::ranges::sort(mEventPathsCache);
            mEventPathsCache.erase(std::unique(mEventPathsCache.begin(), mEventPathsCache.end()),
                                   mEventPathsCache.end());
            mEventPathsDirty = false;
        }
        return mEventPathsCache;
    }

    std::uint32_t AssetRegistry::CreateMaterial(const fg::MaterialCreateInfo &createInfo,
                                                std::string name, bool listInBrowser)
    {
        std::uint32_t materialId = 0;
        if(mMaterialPool == nullptr)
        {
            materialId = CatalogCreateMaterial(createInfo);
        }
        else
        {
            auto builder = fra::MaterialBuilder(mMaterialPool);
            ApplyMaterialCreateInfo(builder, createInfo);
            materialId = FromHandle(builder.Build());
            CatalogRegisterMaterial(materialId, createInfo);
        }

        if(listInBrowser)
        {
            if(name.empty())
            {
                name = std::format("Material {}", materialId);
            }
            mMaterials.push_back(MaterialAsset{.name = std::move(name), .materialId = materialId});
            mMaterialIds.insert(materialId);
            SetMaterialGuid(materialId, NewMaterialGuid());
        }
        return materialId;
    }

    void AssetRegistry::forgetSharedMaterialLocked(std::uint32_t materialId)
    {
        mSharedMaterialIds.erase(materialId);
        for(auto it = mSharedMaterialByHash.begin(); it != mSharedMaterialByHash.end();)
        {
            if(it->second == materialId)
            {
                it = mSharedMaterialByHash.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    std::uint32_t AssetRegistry::GetOrCreateSharedMaterial(
        const fg::MaterialCreateInfo &createInfo)
    {
        const auto hash = HashMaterialCreateInfo(createInfo);

        std::lock_guard lock(mMaterialCacheMutex);
        if(const auto it = mSharedMaterialByHash.find(hash); it != mSharedMaterialByHash.end())
        {
            return it->second;
        }

        const auto materialId = CreateMaterial(createInfo, {}, false);
        mSharedMaterialByHash.emplace(hash, materialId);
        mSharedMaterialIds.insert(materialId);
        return materialId;
    }

    bool AssetRegistry::IsSharedMaterial(std::uint32_t materialId) const
    {
        std::lock_guard lock(mMaterialCacheMutex);
        return mSharedMaterialIds.contains(materialId);
    }

    std::uint32_t AssetRegistry::DuplicateMaterial(std::uint32_t materialId, std::string name)
    {
        const auto guid = GetMaterialGuid(materialId);
        if(guid.starts_with("model:"))
        {
            const auto it     = mMaterialEdits.find(guid);
            const auto fields = it == mMaterialEdits.end() ? 0u : it->second.fields;
            return copyModelMaterial(materialId, guid, {GetMaterialCreateInfo(materialId), fields},
                                     std::move(name));
        }
        if(const auto it = mModelMaterialCopies.find(materialId); it != mModelMaterialCopies.end())
        {
            const auto source = it->second.sourceGuid;
            return copyModelMaterial(materialId, source,
                                     {GetMaterialCreateInfo(materialId), it->second.fields},
                                     std::move(name));
        }
        return CreateMaterial(GetMaterialCreateInfo(materialId), std::move(name));
    }

    std::string AssetRegistry::MaterialModelSource(std::uint32_t id) const
    {
        const auto it = mModelMaterialCopies.find(id);
        return it == mModelMaterialCopies.end() ? std::string{} : it->second.sourceGuid;
    }

    std::uint32_t AssetRegistry::copyModelMaterial(std::uint32_t source,
                                                   const std::string &sourceGuid,
                                                   const MaterialEdit &edit, std::string name)
    {
        std::uint32_t id = 0;
        if(source && mMaterialPool)
        {
            // Build allocates a new handle from the live pool data, including embedded maps.
            auto builder = fra::MaterialBuilder::Edit(mMaterialPool, AsMaterialHandle(source));
            ApplyMaterialFields(builder, edit.values, edit.fields);
            id = FromHandle(builder.Build());
            if(!id)
            {
                return 0;
            }
            CatalogRegisterMaterial(id, edit.values);
            catalogMaterialIfNew(id, std::move(name));
            SetMaterialGuid(id, NewMaterialGuid());
        }
        else
        {
            id = CreateMaterial(edit.values, std::move(name));
        }
        mModelMaterialCopies.emplace(id, ModelMaterialCopy{sourceGuid, edit.fields});
        return id;
    }

    std::uint32_t AssetRegistry::RestoreModelMaterialCopy(const std::string &sourceGuid,
                                                          const MaterialEdit &edit,
                                                          std::string name)
    {
        const auto separator = sourceGuid.rfind('#');
        if(!sourceGuid.starts_with("model:") || separator == std::string::npos || separator <= 6)
        {
            return 0;
        }
        const std::filesystem::path path = sourceGuid.substr(6, separator - 6);
        const auto index                 = std::string_view(sourceGuid).substr(separator + 1);
        if(index.empty() || index.find_first_not_of("0123456789") != std::string_view::npos ||
           path.has_root_path() ||
           std::ranges::find(path, std::filesystem::path("..")) != path.end() ||
           !IsModelExtension(path.extension().string()))
        {
            return 0;
        }
        if(mMaterialPool && !FindMaterialByGuid(sourceGuid))
        {
            (void)AcquireModel(path);
        }
        return copyModelMaterial(FindMaterialByGuid(sourceGuid), sourceGuid, edit, std::move(name));
    }

    void AssetRegistry::UpdateMaterial(std::uint32_t materialId,
                                       const fg::MaterialCreateInfo &createInfo)
    {
        {
            std::lock_guard lock(mMaterialCacheMutex);
            forgetSharedMaterialLocked(materialId);
        }

        // Writes only what changed, which keeps the maps cloned from a model material.
        if(mDynamicMaterials.contains(materialId))
        {
            const auto previous = GetMaterialCreateInfo(materialId);
            const auto changed  = ChangedMaterialFields(previous, createInfo);
            if(changed != 0)
            {
                CatalogRegisterMaterial(materialId, createInfo);
                if(mMaterialPool)
                {
                    auto builder =
                        fra::MaterialBuilder::Edit(mMaterialPool, AsMaterialHandle(materialId));
                    ApplyMaterialFields(builder, createInfo,
                                        DependentMaterialFields(previous, createInfo, changed));
                    (void)builder.Apply();
                }
            }
            return;
        }

        // A model material only takes what changed: writing every field would replace the
        // imported textures, which Frigga cannot read back, with empty slots.
        if(const auto guid = GetMaterialGuid(materialId); guid.starts_with("model:"))
        {
            const auto changed =
                ChangedMaterialFields(GetMaterialCreateInfo(materialId), createInfo);
            if(changed != 0)
            {
                auto &edit = mMaterialEdits[guid];
                edit.fields |= changed;
                CopyMaterialFields(createInfo, changed, edit.values);
                applyMaterialEdit(materialId, edit);
            }
            return;
        }

        if(const auto it = mModelMaterialCopies.find(materialId); it != mModelMaterialCopies.end())
        {
            const auto changed =
                ChangedMaterialFields(GetMaterialCreateInfo(materialId), createInfo);
            it->second.fields |= changed;
            applyMaterialEdit(materialId, {createInfo, changed});
            return;
        }
        if(const auto parent = MaterialParent(materialId))
        {
            const auto changed =
                ChangedMaterialFields(GetMaterialCreateInfo(materialId), createInfo);
            const auto different = ChangedMaterialFields(GetMaterialCreateInfo(parent), createInfo);
            auto &link           = mMaterialLinks.at(materialId);
            link.fields          = (link.fields & ~changed) | (different & changed);
        }
        CatalogRegisterMaterial(materialId, createInfo);
        refreshMaterialChildren(materialId);
        if(mMaterialPool == nullptr)
        {
            return;
        }
        auto builder = fra::MaterialBuilder::Edit(mMaterialPool, AsMaterialHandle(materialId));
        ApplyMaterialCreateInfo(builder, createInfo);
        (void)builder.Apply();
    }

    void AssetRegistry::applyMaterialEdit(std::uint32_t materialId, const MaterialEdit &edit)
    {
        auto info = GetMaterialCreateInfo(materialId);
        CopyMaterialFields(edit.values, edit.fields, info);
        CatalogRegisterMaterial(materialId, info);
        if(mMaterialPool == nullptr)
        {
            return;
        }
        auto builder = fra::MaterialBuilder::Edit(mMaterialPool, AsMaterialHandle(materialId));
        ApplyMaterialFields(builder, edit.values, edit.fields);
        (void)builder.Apply();
    }

    const std::map<std::string, MaterialEdit> &AssetRegistry::GetMaterialEdits() const
    {
        return mMaterialEdits;
    }

    void AssetRegistry::SetMaterialEdit(const std::string &guid, const MaterialEdit &edit)
    {
        mMaterialEdits[guid] = edit;
        if(const auto materialId = FindMaterialByGuid(guid); materialId != 0)
        {
            applyMaterialEdit(materialId, edit);
        }
    }

    bool AssetRegistry::RemoveMaterial(std::uint32_t materialId)
    {
        if(GetMaterialGuid(materialId).starts_with("model:") ||
           std::erase_if(mMaterials, [materialId](const MaterialAsset &material) {
               return material.materialId == materialId;
           }) == 0)
        {
            return false;
        }
        // Children become independent snapshots when their parent is removed.
        std::erase_if(mMaterialLinks, [materialId](const auto &link) {
            return link.first == materialId || link.second.parent == materialId;
        });
        mModelMaterialCopies.erase(materialId);
        mMaterialIds.erase(materialId);
        SetMaterialGuid(materialId, {});
        return true;
    }

    bool AssetRegistry::RenameMaterial(std::uint32_t materialId, std::string name)
    {
        const auto material = std::ranges::find(mMaterials, materialId, &MaterialAsset::materialId);
        if(name.empty() || material == mMaterials.end() ||
           GetMaterialGuid(materialId).starts_with("model:"))
        {
            return false;
        }
        material->name = std::move(name);
        return true;
    }

    std::string AssetRegistry::GetMaterialGuid(std::uint32_t materialId) const
    {
        const auto it = mMaterialGuidById.find(materialId);
        return it == mMaterialGuidById.end() ? std::string {} : it->second;
    }

    std::uint32_t AssetRegistry::FindMaterialByGuid(std::string_view guid) const
    {
        const auto it = mMaterialIdByGuid.find(std::string(guid));
        return it == mMaterialIdByGuid.end() ? 0u : it->second;
    }

    void AssetRegistry::SetMaterialGuid(std::uint32_t materialId, std::string guid)
    {
        if(const auto old = mMaterialGuidById.find(materialId); old != mMaterialGuidById.end())
        {
            mMaterialIdByGuid.erase(old->second);
            mMaterialGuidById.erase(old);
        }
        if(guid.empty())
        {
            return;
        }
        if(const auto other = mMaterialIdByGuid.find(guid); other != mMaterialIdByGuid.end())
        {
            mMaterialGuidById.erase(other->second);
        }
        mMaterialIdByGuid[guid]     = materialId;
        mMaterialGuidById[materialId] = guid;
        // A model that loads after the material library picks up the saved changes here.
        if(const auto it = mMaterialEdits.find(guid); it != mMaterialEdits.end())
        {
            applyMaterialEdit(materialId, it->second);
        }
    }

    fg::MaterialCreateInfo AssetRegistry::GetMaterialCreateInfo(std::uint32_t materialId) const
    {
        // Freya's MaterialBuilder is write-only, so the catalog mirror is the source of truth.
        fg::MaterialCreateInfo info {};
        (void)CatalogTryGetMaterial(materialId, info);
        return info;
    }

    void AssetRegistry::catalogMaterialIfNew(std::uint32_t materialId, std::string name)
    {
        if(materialId == 0 || !mMaterialIds.insert(materialId).second)
        {
            return;
        }
        mMaterials.push_back(MaterialAsset{.name = std::move(name), .materialId = materialId});
    }

    bool AssetRegistry::IsRigidMesh(std::uint32_t meshId) const
    {
        return mRigidMeshIds.contains(meshId);
    }

    bool AssetRegistry::TryFindModelByMeshId(std::uint32_t meshId, const ModelAsset *&outModel,
                                             std::uint32_t &outSubmeshIndex) const
    {
        for(const auto &model: mModels.Items())
        {
            for(std::size_t i = 0; i < model.submeshes.size(); ++i)
            {
                if(model.submeshes[i].meshId == meshId)
                {
                    outModel        = &model;
                    outSubmeshIndex = static_cast<std::uint32_t>(i);
                    return true;
                }
            }
        }
        outModel = nullptr;
        return false;
    }

    bool AssetRegistry::TryGetMeshId(std::string_view relativePath, std::uint32_t submeshIndex,
                                     std::uint32_t &outMeshId)
    {
        const auto *model = Resolve(AcquireModel(relativePath));
        if(!model || submeshIndex >= model->submeshes.size())
        {
            return false;
        }
        outMeshId = model->submeshes[submeshIndex].meshId;
        return true;
    }

    bool AssetRegistry::TryGetTexturePath(std::uint32_t textureId,
                                          std::string &outRelativePath) const
    {
        const auto it = mTexturePathById.find(textureId);
        if(it == mTexturePathById.end())
        {
            return false;
        }
        outRelativePath = it->second;
        return true;
    }

    bool AssetRegistry::TryGetTextureId(std::string_view relativePath, std::uint32_t &outTextureId)
    {
        const auto *texture = Resolve(AcquireTexture(relativePath));
        if(!texture)
        {
            return false;
        }
        outTextureId = texture->textureId;
        return true;
    }

    const ModelAsset *AssetRegistry::FindModel(std::string_view relativePath) const
    {
        return mModels.Find(normalizeRelativeKey(relativePath));
    }

    std::filesystem::path AssetRegistry::ClipEventSidecarPath(std::string_view modelRelativePath)
    {
        return ClipEventSidecarRelativePath(
            std::filesystem::path(normalizeRelativeKey(modelRelativePath)));
    }

    bool AssetRegistry::SetClipEvents(std::string_view modelRelativePath, std::string_view clipName,
                                      std::vector<fra::AnimationEvent> events, std::string *error)
    {
        const auto key   = normalizeRelativeKey(modelRelativePath);
        const auto index = mModels.IndexOf(key);
        if(!index)
        {
            if(error)
            {
                *error = "Unknown model: " + key;
            }
            return false;
        }

        ModelAsset &model = mModels.Mutable(*index);
        auto clipIt       = std::ranges::find_if(
            model.clips, [&](const fra::AnimationClip &clip) { return clip.name == clipName; });
        if(clipIt == model.clips.end())
        {
            if(error)
            {
                *error = "Unknown clip '" + std::string(clipName) + "' on model " + key;
            }
            return false;
        }

        NormalizeClipEvents(events, clipIt->duration);
        clipIt->events = events;

        // Merge into the sidecar so other clips keep their authored events and
        // stale entries for removed clips are pruned.
        ClipEventMap sidecar;
        const auto sidecarAbsolute = ToAbsoluteResourcePath(ClipEventSidecarPath(key));
        {
            std::string loadError;
            (void)LoadClipEventSidecar(sidecarAbsolute, sidecar, &loadError);
        }
        sidecar[std::string(clipName)] = events;
        std::erase_if(sidecar, [&](const auto &entry) {
            if(entry.first == clipName)
            {
                return false;
            }
            return std::ranges::none_of(model.clips, [&](const fra::AnimationClip &clip) {
                return clip.name == entry.first;
            });
        });

        if(!SaveClipEventSidecar(sidecarAbsolute, sidecar, error))
        {
            return false;
        }
        return true;
    }

    bool AssetRegistry::SetAnimationMasks(std::string_view modelRelativePath,
                                          AnimationMaskMap masks)
    {
        const auto index = mModels.IndexOf(normalizeRelativeKey(modelRelativePath));
        if(!index)
        {
            return false;
        }
        ApplyAnimationMasks(mModels.Mutable(*index), std::move(masks));
        return true;
    }

    bool AssetRegistry::SaveAnimationMasks(std::string_view modelRelativePath, std::string *error)
    {
        const auto key   = normalizeRelativeKey(modelRelativePath);
        const auto index = mModels.IndexOf(key);
        if(!index)
        {
            if(error)
            {
                *error = "Unknown model: " + key;
            }
            return false;
        }

        // A file we could not read was ignored at load; replacing it would lose its masks.
        const auto absolute = ToAbsoluteResourcePath(AnimationMaskSidecarRelativePath(key));
        std::error_code ec;
        if(std::filesystem::exists(absolute, ec))
        {
            AnimationMaskMap existing;
            if(!LoadAnimationMaskSidecar(absolute, existing, error))
            {
                return false;
            }
        }
        return SaveAnimationMaskSidecar(absolute, mModels.At(*index).masks, error);
    }

    std::vector<const ModelAsset *> AssetRegistry::GetSkinnedModelsWithClips() const
    {
        if(mSkinnedDirty)
        {
            mSkinnedCache.clear();
            for(const auto &model: mModels.Items())
            {
                if(model.skinned && !model.clips.empty())
                {
                    mSkinnedCache.push_back(&model);
                }
            }
            mSkinnedDirty = false;
        }
        return mSkinnedCache;
    }

} // namespace FRIGGA_NAMESPACE
