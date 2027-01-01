#pragma once

#include <Frigga/Asset/MaterialParameterCollection.hpp>
#include <Frigga/Export.hpp>

#include "Frigga/Animation/AnimationMask.hpp"
#include "Frigga/Animation/ClipEventSidecar.hpp"
#include "Frigga/Asset/AssetImport.hpp"
#include "Frigga/Asset/AssetManifest.hpp"
#include "Frigga/Asset/AssetStore.hpp"
#include "Frigga/Asset/MaterialCreateInfo.hpp"
#include "Frigga/Asset/RegistryHandle.hpp"
#include "Frigga/Audio/AudioBankDefinition.hpp"
#include "Frigga/Audio/AudioTypes.hpp"
#include "Frigga/Scene/PrefabCache.hpp"

#include <Freya/Freya.hpp>
#include <Freya/Asset/FontAtlas.hpp>
#include <Freya/Asset/SkinnedModel.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    class IAudioEngine;

    struct FRI_API ModelSubmeshAsset
    {
        std::uint32_t meshId     = 0;
        std::uint32_t materialId = 0;
        /// Skinned models only. A rigid submesh (Freya `skinned == false`) is placed by its
        /// node and must not go through the skeleton palette.
        bool rigid = false;
    };

    struct FRI_API ModelAsset
    {
        std::string assetId;
        std::string relativePath;
        std::string label;
        std::vector<ModelSubmeshAsset> submeshes;
        std::vector<fra::ModelNode> nodes;
        bool skinned = false;
        fra::Skeleton skeleton {};
        std::vector<fra::AnimationClip> clips;
        /// Parallel to `clips` (same index). Filled at load for parallel AnimationSystem reads.
        std::vector<fra::BakedClip> bakedClips;
        /// Authored masks (sidecar contents) for animation layers.
        AnimationMaskMap masks;
        /// `masks` resolved against `skeleton`, for parallel AnimationSystem reads.
        std::map<std::string, fra::BoneMask, std::less<>> boneMasks;

        [[nodiscard]] const fra::BakedClip *FindBakedClip(std::string_view clipName) const;
        [[nodiscard]] const fra::BakedClip *BakedClipFor(const fra::AnimationClip &clip) const;
    };

    struct FRI_API TextureAsset
    {
        std::string assetId;
        std::string relativePath;
        std::string label;
        std::uint32_t textureId = 0;
    };

    struct FRI_API MaterialAsset
    {
        std::string name;
        std::uint32_t materialId = 0;
    };

    /// CPU-baked SDF atlas (Freya FontAtlas) for world-space billboard text.
    /// Atlas is heap-stable so FindFont pointers survive further catalog inserts.
    struct FRI_API FontAsset
    {
        std::string assetId;
        std::string relativePath;
        std::string label;
        std::unique_ptr<fra::FontAtlas> atlas;
    };

    struct FRI_API BankAsset
    {
        std::string assetId;
        std::string relativePath;
        std::string label;
        std::vector<std::string> eventPaths;
        /// Raw authored file contents, kept for the bank editor. `eventPaths`
        /// lists only events the engine accepted (existing clips); `definition`
        /// mirrors the file, including events whose clip is missing.
        AudioBankDefinition definition;
    };

    struct FRI_API AudioClipAsset
    {
        std::string assetId;
        std::string relativePath;
        std::string label;
        float       durationSec = 0.0f;
        AudioClipTrim trim {};
    };

    class FRI_API AssetRegistry
    {
      public:
        AssetRegistry(const skr::Arc<fra::MeshPool> &meshPool,
                      const skr::Arc<fra::TexturePool> &texturePool,
                      const skr::Arc<fra::MaterialPool> &materialPool,
                      const skr::Arc<skr::Logger<AssetRegistry>> &logger);

        /// Headless catalog that assigns stable ids without Freya/Vulkan.
        struct FRI_API CatalogTag
        {
        };

        // Defined in the .cpp: an inline/constexpr static of an imported class is looked up in the
        // DLL import table but never emitted by the DLL.
        static const CatalogTag Catalog;

        explicit AssetRegistry(CatalogTag);

        ~AssetRegistry();

        /// Persist pending manifest imports. Imports only mark the manifest
        /// dirty; call this (or ClearCatalog) to flush to disk.
        void FlushManifest();

        /// Copy `sourcePath` into the project Resources/Models (if needed) and load meshes.
        [[nodiscard]] std::optional<ModelAsset> ImportModel(const std::filesystem::path &sourcePath);

        /// Copy `sourcePath` into the project Resources/Textures (if needed) and load the texture.
        [[nodiscard]] std::optional<TextureAsset> ImportTexture(
            const std::filesystem::path &sourcePath);

        /// Main thread. Load once and return a typed handle without copying the catalog entry.
        /// Handles survive vector growth, but expire on ClearCatalog or SetResourcesRoot.
        [[nodiscard]] RegistryHandle<ModelAsset> AcquireModel(
            const std::filesystem::path &relativePath);
        [[nodiscard]] RegistryHandle<TextureAsset> AcquireTexture(
            const std::filesystem::path &relativePath);
        [[nodiscard]] RegistryHandle<BankAsset> AcquireBank(
            const std::filesystem::path &relativePath);
        [[nodiscard]] RegistryHandle<AudioClipAsset> AcquireAudioClip(
            const std::filesystem::path &relativePath);
        [[nodiscard]] RegistryHandle<FontAsset> AcquireFont(
            const std::filesystem::path &relativePath);

        /// O(1), no loading. A borrowed pointer is valid only until the next catalog mutation.
        /// Keep the handle across mutations and resolve again before use.
        [[nodiscard]] const ModelAsset *Resolve(RegistryHandle<ModelAsset> handle) const;
        [[nodiscard]] const TextureAsset *Resolve(RegistryHandle<TextureAsset> handle) const;
        [[nodiscard]] const BankAsset *Resolve(RegistryHandle<BankAsset> handle) const;
        [[nodiscard]] const AudioClipAsset *Resolve(RegistryHandle<AudioClipAsset> handle) const;
        [[nodiscard]] const FontAsset *Resolve(RegistryHandle<FontAsset> handle) const;

        /// Load a model already stored under Resources/ (`relativePath` e.g. Models/car.glb).
        [[nodiscard]] std::optional<ModelAsset> LoadModel(
            const std::filesystem::path &relativePath);

        /// Load a texture already stored under the project Resources/.
        [[nodiscard]] std::optional<TextureAsset> LoadTexture(
            const std::filesystem::path &relativePath);

        /// Starts loading a model or texture stored under Resources/ in steps; see AssetImport.
        /// @p collider also reads the vertices that a Mesh collider needs.
        [[nodiscard]] AssetImport BeginModelImport(const std::filesystem::path &relativePath,
                                                   bool collider = false) const;
        [[nodiscard]] AssetImport BeginTextureImport(
            const std::filesystem::path &relativePath) const;
        /// Adds an import that has Run to the catalog. False when the file could not be read.
        bool CommitImport(AssetImport &&import);

        /// Load a TTF/OTF already stored under Resources/ (typically Fonts/).
        /// No-op if already cached. Main thread only (TexturePool create).
        [[nodiscard]] bool LoadFont(const std::filesystem::path &relativePath);

        /// Warm engine/project fonts under Resources/Fonts once (static resources).
        /// Safe to call again after SetResourcesRoot / ClearCatalog.
        void WarmFonts();

        [[nodiscard]] const std::vector<FontAsset> &GetFonts() const
        {
            return mFonts.Items();
        }

        /// Heap-stable until ClearCatalog. Null if not warmed.
        [[nodiscard]] const fra::FontAtlas *FindFont(std::string_view relativePath) const;

        [[nodiscard]] const fra::FontAtlas *FindFontById(std::string_view fontId) const;
        [[nodiscard]] const FontAsset *FindFontAsset(std::string_view fontId) const;
        [[nodiscard]] bool TryGetFontId(std::string_view relativePath, std::string &outId) const;
        /// OpenSans when present; otherwise first valid catalog font (empty if none).
        [[nodiscard]] std::string DefaultBillboardFontId() const;

        [[nodiscard]] std::optional<BankAsset> ImportBank(const std::filesystem::path &sourcePath);
        [[nodiscard]] std::optional<BankAsset> LoadBank(const std::filesystem::path &relativePath);
        /// Re-read a bank file from disk (unloading and reloading it in the audio
        /// engine) and refresh the catalog in place. Use after editing a bank.
        [[nodiscard]] std::optional<BankAsset> ReloadBank(std::string_view relativePath);
        /// Write @p definition to `Resources/<relativePath>` and reload it. Creates
        /// the file and parent directory when missing. Returns false with `*error`.
        [[nodiscard]] bool SaveBank(std::string_view relativePath,
                                    const AudioBankDefinition &definition,
                                    std::string *error = nullptr);
        /// Bank files (`Audio/Banks/*.audiobank.json`) present on disk, sorted,
        /// relative to Resources/. Includes files not yet loaded in the catalog.
        [[nodiscard]] std::vector<std::filesystem::path> DiscoverBankFiles() const;
        /// LoadBank for every file DiscoverBankFiles finds: what a project needs before playing.
        void LoadAllBanks();
        [[nodiscard]] std::optional<AudioClipAsset> ImportAudioClip(
            const std::filesystem::path &sourcePath);
        [[nodiscard]] std::optional<AudioClipAsset> LoadAudioClip(
            const std::filesystem::path &relativePath);

        [[nodiscard]] const std::vector<BankAsset> &GetBanks() const
        {
            return mBanks.Items();
        }

        [[nodiscard]] const std::vector<AudioClipAsset> &GetAudioClips() const
        {
            return mAudioClips.Items();
        }

        [[nodiscard]] const BankAsset *FindBank(std::string_view relativePath) const;
        [[nodiscard]] const AudioClipAsset *FindAudioClip(std::string_view relativePath) const;

        [[nodiscard]] std::vector<std::string> GetAllEventPaths() const;

        /// Connects the engine that plays the banks. It gets the clip root and the project mixer
        /// (DefaultAudioMixer() without a mixer file), again on every SetResourcesRoot.
        void SetAudioEngine(const skr::Arc<IAudioEngine> &audioEngine);

        [[nodiscard]] std::uint32_t CreateMaterial(const fg::MaterialCreateInfo &createInfo,
                                                   std::string name = "Material",
                                                   bool listInBrowser = true);

        /// Reuses an existing GPU material when create-info content matches a prior
        /// GetOrCreateSharedMaterial call. Thread-safe.
        [[nodiscard]] std::uint32_t GetOrCreateSharedMaterial(
            const fg::MaterialCreateInfo &createInfo);

        [[nodiscard]] bool IsSharedMaterial(std::uint32_t materialId) const;

        [[nodiscard]] std::uint32_t DuplicateMaterial(std::uint32_t materialId,
                                                      std::string name = "Material");

        /// A copy of an imported material keeps its original model as a texture source.
        [[nodiscard]] std::string MaterialModelSource(std::uint32_t id) const;
        [[nodiscard]] std::uint32_t RestoreModelMaterialCopy(const std::string &sourceGuid,
                                                             const MaterialEdit &edit,
                                                             std::string name);

        /// Library instances keep a resolved material in the pool. Zero means no parent.
        [[nodiscard]] std::uint32_t CreateMaterialInstance(std::uint32_t parent, std::string name);
        [[nodiscard]] std::uint32_t MaterialParent(std::uint32_t id) const;
        [[nodiscard]] std::uint32_t MaterialOverrides(std::uint32_t id) const;
        /// Attach with an explicit override mask, or detach with parent zero and keep appearance.
        bool SetMaterialParent(std::uint32_t id, std::uint32_t parent, std::uint32_t fields);

        void UpdateMaterial(std::uint32_t materialId, const fg::MaterialCreateInfo &createInfo);

        /// Runtime copy of a material, so gameplay can change one object without touching the
        /// saved asset. Never saved or listed. Destroyed on Stop, scene switches and
        /// ClearCatalog. Returns 0 for an unknown source or a full material pool. Main thread.
        [[nodiscard]] std::uint32_t CreateDynamicMaterial(std::uint32_t source);
        /// Sets a Blackboard parameter of the instance's shader graph by name. Scalars read x.
        bool SetDynamicMaterialParameter(std::uint32_t materialId, std::string_view name,
                                         fra::Vec3 value);
        /// Assign another material to the entities using it first.
        bool DestroyDynamicMaterial(std::uint32_t materialId);
        void DestroyDynamicMaterials();
        [[nodiscard]] bool IsDynamicMaterial(std::uint32_t materialId) const
        {
            return mDynamicMaterials.contains(materialId);
        }

        [[nodiscard]] fg::MaterialCreateInfo GetMaterialCreateInfo(std::uint32_t materialId) const;

        /// Unlists a library material. Entities that use it keep the live material.
        /// Returns false for model owned and unlisted materials.
        bool RemoveMaterial(std::uint32_t materialId);

        /// Renames a library material. Returns false for an empty name and for model owned and
        /// unlisted materials.
        bool RenameMaterial(std::uint32_t materialId, std::string name);

        /// User changes to model materials, by guid, including models that are not loaded.
        [[nodiscard]] const std::map<std::string, MaterialEdit> &GetMaterialEdits() const;
        /// Records @p edit and applies it now, or when a material takes @p guid.
        void SetMaterialEdit(const std::string &guid, const MaterialEdit &edit);

        /// Stable identity of a listed or model-owned material. Scenes and the material library
        /// store the guid, so a reload resolves back to the same material. Empty when none.
        [[nodiscard]] std::string GetMaterialGuid(std::uint32_t materialId) const;
        /// Id of the material with @p guid, or 0 when no live material has it.
        [[nodiscard]] std::uint32_t FindMaterialByGuid(std::string_view guid) const;
        /// Binds @p guid to @p materialId (replacing any previous binding of either side).
        /// An empty guid removes the binding.
        void SetMaterialGuid(std::uint32_t materialId, std::string guid);

        [[nodiscard]] const std::vector<ModelAsset> &GetModels() const
        {
            return mModels.Items();
        }

        /// Borrowed until catalog mutation, or nullptr if not loaded.
        [[nodiscard]] const ModelAsset *FindModel(std::string_view relativePath) const;

        /// Loaded skinned models that expose at least one animation clip.
        [[nodiscard]] std::vector<const ModelAsset *> GetSkinnedModelsWithClips() const;

        /// Replace the authored event list of one clip and persist it to the
        /// model sidecar (`Models/<stem>.anim-events.json`). Returns false with
        /// `*error` set when the model/clip is unknown or the save fails.
        [[nodiscard]] bool SetClipEvents(std::string_view modelRelativePath,
                                         std::string_view clipName,
                                         std::vector<fra::AnimationEvent> events,
                                         std::string *error = nullptr);

        /// Sidecar path (relative to Resources/) holding authored clip events.
        [[nodiscard]] static std::filesystem::path
        ClipEventSidecarPath(std::string_view modelRelativePath);

        /// Replace the animation masks of a loaded model in memory, so poses use them at once.
        /// Call SaveAnimationMasks to persist. Returns false when the model is unknown.
        bool SetAnimationMasks(std::string_view modelRelativePath, AnimationMaskMap masks);

        /// Write the model's masks to `Models/<stem>.anim-masks.json`. Refuses to replace an
        /// existing file that cannot be parsed. Returns false with `*error` set on failure.
        [[nodiscard]] bool SaveAnimationMasks(std::string_view modelRelativePath,
                                              std::string *error = nullptr);

        [[nodiscard]] const std::vector<TextureAsset> &GetTextures() const
        {
            return mTextures.Items();
        }

        [[nodiscard]] const std::vector<MaterialAsset> &GetMaterials() const
        {
            return mMaterials;
        }

        [[nodiscard]] bool TryFindModelByMeshId(std::uint32_t meshId,
                                                 const ModelAsset *&outModel,
                                                 std::uint32_t &outSubmeshIndex) const;

        /// True when `meshId` is a rigid submesh of a skinned model. Such a mesh must not be
        /// deformed by the animator's skin palette. O(1), safe for per-entity render paths.
        [[nodiscard]] bool IsRigidMesh(std::uint32_t meshId) const;

        [[nodiscard]] bool TryGetMeshId(std::string_view relativePath, std::uint32_t submeshIndex,
                                        std::uint32_t &outMeshId);

        [[nodiscard]] bool TryGetTexturePath(std::uint32_t textureId,
                                             std::string &outRelativePath) const;

        [[nodiscard]] bool TryGetTextureId(std::string_view relativePath,
                                           std::uint32_t &outTextureId);

        [[nodiscard]] static bool IsModelExtension(std::string_view extension);
        [[nodiscard]] static bool IsTextureExtension(std::string_view extension);
        [[nodiscard]] static bool IsFontExtension(std::string_view extension);
        [[nodiscard]] static bool IsPrefabExtension(std::string_view extension);
        [[nodiscard]] static bool IsBankExtension(std::string_view extension);
        [[nodiscard]] static bool IsBankFilename(std::string_view filename);
        [[nodiscard]] static bool IsAudioClipExtension(std::string_view extension);

        /// Editor/install tree beside the binary (`Resources/` in the process CWD).
        /// Shaders, UI fonts, bundled plugins, and engine default textures live here.
        [[nodiscard]] static std::filesystem::path EngineResourcesRoot();

        /// This registry's resources root: the project `Resources/` while a project is
        /// open, otherwise `EngineResourcesRoot()`.
        [[nodiscard]] std::filesystem::path ResourcesRoot() const;
        [[nodiscard]] std::uint64_t CatalogGeneration() const
        {
            return mCatalogGeneration;
        }

        /// Point this registry's asset lookup at @p root (typically `{project}/Resources`).
        /// Empty @p root restores EngineResourcesRoot(). Changing roots clears loaded assets.
        void SetResourcesRoot(std::filesystem::path root);
        void ResetResourcesRoot();

        [[nodiscard]] std::filesystem::path ToAbsoluteResourcePath(
            const std::filesystem::path &relativePath) const;

        /// Returns path relative to Resources/, or empty if outside the tree.
        [[nodiscard]] std::filesystem::path MakeRelativeToResources(
            const std::filesystem::path &path) const;

        /// A prefab address: the logical cache key plus the physical file it names.
        /// Both are derived together so reads, writes and invalidation can't disagree.
        struct FRI_API PrefabAddress
        {
            std::string key;            ///< Resources-relative (or normalized external) key.
            std::filesystem::path file; ///< Physical file to read or write.
            [[nodiscard]] bool Valid() const { return !key.empty(); }
        };

        /// Resolves @p path against this registry's resources root. Relative paths are
        /// taken from ResourcesRoot() only (never the process CWD). Absolute paths inside
        /// the root converge to the same relative key. Returns an invalid address for
        /// empty input or relative paths that escape the root.
        [[nodiscard]] PrefabAddress ResolvePrefabAddress(const std::filesystem::path &path) const;

        /// Prefab JSON for @p path, read from disk on the first request and cached.
        /// Returns nullptr if the file cannot be read.
        [[nodiscard]] skr::Arc<const std::string> LoadPrefabJson(
            const std::filesystem::path &path);
        /// As LoadPrefabJson for an already-resolved address; on failure @p error names the
        /// reason (invalid address, missing file, or read error).
        [[nodiscard]] skr::Arc<const std::string> TryLoadPrefabJson(const PrefabAddress &address,
                                                                    std::string &error);
        /// Drops the cached prefab JSON for @p path so the next load reads the disk.
        void InvalidatePrefab(const std::filesystem::path &path);
        /// Cache key for @p path: its resources-relative path, or a normalized path outside it.
        [[nodiscard]] std::string PrefabCacheKey(const std::filesystem::path &path) const;
        /// Logs a prefab failure with operation context (root, input, resolved file, key,
        /// stage). Repeats for the same key, stage and catalog generation are suppressed.
        void ReportPrefabFailure(std::string_view operation, const std::filesystem::path &path,
                                 std::string_view stage, std::string_view detail);
        /// Read-only view of the prefab cache (diagnostics and tests).
        [[nodiscard]] const PrefabCache &Prefabs() const { return mPrefabCache; }

        /// Drops loaded model/texture/material/font catalog entries (GPU pools are unchanged).
        void ClearCatalog();

        /// Project-wide values read by shader graphs, loaded with the resources root.
        [[nodiscard]] const MaterialParameterCollection &MaterialParameters() const
        {
            return mMaterialParameters;
        }
        /// Replaces the definitions and applies their values. Does not save.
        void SetMaterialParameters(MaterialParameterCollection parameters);
        /// Changes a value until the next reset. Main thread. False for an unknown name.
        /// Scalars read x.
        bool SetMaterialParameter(std::string_view name, fra::Vec3 value);
        /// The value shaders currently read.
        [[nodiscard]] std::optional<fra::Vec3> MaterialParameterValue(std::string_view name) const;
        /// Restores every value to its definition.
        void ResetMaterialParameters();

      private:
        template<typename T, typename Load>
        RegistryHandle<T> acquire(const std::filesystem::path &path, const AssetStore<T> &store,
                                  Load load);

        [[nodiscard]] std::filesystem::path copyIntoResources(
            const std::filesystem::path &sourcePath, std::string_view subdir) const;

        [[nodiscard]] std::optional<ModelAsset> loadModelAbsolute(
            const std::filesystem::path &absolutePath,
            const std::filesystem::path &relativePath);

        [[nodiscard]] std::optional<TextureAsset> loadTextureAbsolute(
            const std::filesystem::path &absolutePath,
            const std::filesystem::path &relativePath);

        [[nodiscard]] AssetImport makeImport(const std::filesystem::path &absolutePath,
                                             std::string key, bool model, bool collider) const;
        bool commitModel(AssetImport::Impl &import);
        bool commitTexture(AssetImport::Impl &import);

        [[nodiscard]] bool loadFontAbsolute(const std::filesystem::path &absolutePath,
                                            const std::filesystem::path &relativePath);

        [[nodiscard]] std::optional<BankAsset> loadBankAbsolute(
            const std::filesystem::path &absolutePath,
            const std::filesystem::path &relativePath);

        void applyAudioMixer();
        [[nodiscard]] std::optional<AudioClipAsset> loadAudioClipAbsolute(
            const std::filesystem::path &absolutePath,
            const std::filesystem::path &relativePath);

        [[nodiscard]] static std::string normalizeRelativeKey(const std::filesystem::path &relative);

        void catalogMaterialIfNew(std::uint32_t materialId, std::string name);
        [[nodiscard]] std::string assetIdFor(const std::filesystem::path &relativePath,
                                             std::string_view type);
        void forgetSharedMaterialLocked(std::uint32_t materialId);
        skr::Arc<fra::MeshPool> mMeshPool;
        skr::Arc<fra::TexturePool> mTexturePool;
        skr::Arc<fra::MaterialPool> mMaterialPool;
        void writeMaterialParameter(int slot, fra::Vec3 value);
        MaterialParameterCollection mMaterialParameters;
        std::array<fra::Vec3, MaterialParameterCollection::MaxParameters> mMaterialValues{};
        skr::Arc<skr::Logger<AssetRegistry>> mLogger;
        skr::Arc<IAudioEngine> mAudioEngine;

        std::filesystem::path mResourcesRoot = EngineResourcesRoot();
        std::uint64_t mCatalogGeneration     = 0;
        PrefabCache           mPrefabCache;
        std::mutex mPrefabLogMutex;
        std::unordered_set<std::string> mPrefabLogSeen;

        AssetStore<ModelAsset> mModels;
        AssetStore<TextureAsset> mTextures;
        std::vector<MaterialAsset> mMaterials;
        AssetStore<FontAsset> mFonts;
        AssetStore<BankAsset> mBanks;
        AssetStore<AudioClipAsset> mAudioClips;

        std::unordered_set<std::uint32_t> mRigidMeshIds;
        // Secondary keys: font by asset id, texture by texture id.
        std::unordered_map<std::string, std::size_t> mFontIndexById;
        std::unordered_map<std::uint32_t, std::string> mTexturePathById;

        mutable std::mutex mMaterialCacheMutex;
        std::unordered_map<std::uint64_t, std::uint32_t> mSharedMaterialByHash;
        std::unordered_set<std::uint32_t> mSharedMaterialIds;

        std::uint32_t mCatalogMeshSeq     = 1000;
        std::uint32_t mCatalogTextureSeq  = 1000;
        AssetManifest mManifest;
        bool mManifestLoaded = false;
        bool mManifestDirty  = false;

        std::unordered_set<std::uint32_t> mMaterialIds;
        std::unordered_map<std::string, std::uint32_t> mMaterialIdByGuid;
        std::unordered_map<std::uint32_t, std::string> mMaterialGuidById;
        std::map<std::string, MaterialEdit> mMaterialEdits;
        struct MaterialLink
        {
            std::uint32_t parent;
            std::uint32_t fields;
        };
        std::unordered_map<std::uint32_t, MaterialLink> mMaterialLinks;
        struct GraphParameter
        {
            std::string name;
            std::uint32_t slot = 0;
            bool color = false;
        };
        const std::vector<GraphParameter> &graphParameters(std::uint32_t technique);
        std::unordered_set<std::uint32_t> mDynamicMaterials;
        /// Blackboard names by technique, read from the compiled graph documents.
        std::unordered_map<std::uint32_t, std::vector<GraphParameter>> mGraphParameters;
        struct ModelMaterialCopy
        {
            std::string sourceGuid;
            std::uint32_t fields;
        };
        std::unordered_map<std::uint32_t, ModelMaterialCopy> mModelMaterialCopies;
        std::uint32_t copyModelMaterial(std::uint32_t source, const std::string &sourceGuid,
                                        const MaterialEdit &edit, std::string name);
        void refreshMaterialChildren(std::uint32_t parent);
        void applyMaterialEdit(std::uint32_t materialId, const MaterialEdit &edit);

        mutable std::vector<std::string> mEventPathsCache;
        mutable bool mEventPathsDirty = true;
        mutable std::vector<const ModelAsset *> mSkinnedCache;
        mutable bool mSkinnedDirty = true;
    };

} // namespace FRIGGA_NAMESPACE
