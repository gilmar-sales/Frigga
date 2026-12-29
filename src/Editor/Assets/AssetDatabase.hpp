#pragma once

#include <Frigga/Asset/RegistryHandle.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace fg
{
    enum class PrimitiveType : std::uint8_t;
}

/// Headless catalog of the project's assets, in the spirit of Unreal's Asset Registry and
/// Unity's AssetDatabase: everything on disk is listed without loading anything.
namespace editorassets
{
    enum class AssetType : std::uint8_t
    {
        Primitive,
        Model,
        Texture,
        Material,
        Prefab,
        Bank,
        AudioClip,
        File,
        Font,
        Mixer,
        None,
    };

    [[nodiscard]] const char *TypeName(AssetType type);
    /// Type of a file, decided by its name alone.
    [[nodiscard]] AssetType ClassifyFile(const std::filesystem::path &path);

    /// A set of AssetType values.
    using TypeMask = std::uint32_t;
    [[nodiscard]] constexpr TypeMask MaskOf(AssetType type)
    {
        return TypeMask{1} << static_cast<std::uint8_t>(type);
    }
    inline constexpr TypeMask kAllTypes = ~TypeMask{0};

    // Local to one database. Only persist paths or GUIDs, never slot numbers.
    struct AssetHandle
    {
        std::uint32_t index      = 0;
        std::uint32_t generation = 0;
        [[nodiscard]] explicit operator bool() const
        {
            return generation != 0;
        }
        bool operator==(const AssetHandle &) const = default;
    };
    static_assert(sizeof(AssetHandle) == 8);

    struct AssetHandleHash
    {
        std::size_t operator()(AssetHandle h) const noexcept
        {
            return std::hash<std::uint64_t>{}((std::uint64_t{h.generation} << 32) | h.index);
        }
    };

    struct AssetRecord
    {
        AssetType type = AssetType::None;
        std::string path; ///< Relative to Resources/, with forward slashes.
        std::string name; ///< Display name.
        std::uintmax_t size      = 0;
        std::int64_t modified    = 0;
        std::uint32_t materialId = 0;
        fg::PrimitiveType primitive{};
        AssetHandle handle;

        [[nodiscard]] bool Empty() const
        {
            return type == AssetType::None;
        }
        [[nodiscard]] bool SameAs(const AssetRecord &other) const;
        [[nodiscard]] static AssetRecord File(AssetType type, std::string path);
        [[nodiscard]] static AssetRecord Material(std::uint32_t id, std::string name);
        [[nodiscard]] static AssetRecord Primitive(fg::PrimitiveType type);
    };

    /// Search text in the Content Browser style: `t:texture rock wall` keeps textures whose
    /// path contains both words, ignoring case.
    struct SearchQuery
    {
        TypeMask types = kAllTypes;
        std::vector<std::string> words; ///< Lower case.

        [[nodiscard]] static SearchQuery Parse(std::string_view text);
        [[nodiscard]] bool Matches(AssetType type, std::string_view name,
                                   std::string_view path = {}) const;
        [[nodiscard]] bool Empty() const
        {
            return words.empty() && types == kAllTypes;
        }
    };

    class AssetDatabase
    {
      public:
        /// Scans @p resourcesRoot. Cheap to call every frame: it rescans only when the root
        /// changes, after Invalidate(), or when a directory's write time moved (checked at most
        /// once a second). Returns true after a rescan.
        bool Refresh(const std::filesystem::path &resourcesRoot);
        void Invalidate()
        {
            mDirty = true;
        }

        [[nodiscard]] const std::filesystem::path &Root() const
        {
            return mRoot;
        }
        /// Sorted by path.
        [[nodiscard]] auto Records() const
        {
            return mFiles | std::views::transform([this](AssetHandle h) -> const AssetRecord & {
                       return *Resolve(h);
                   });
        }

        /// References are borrowed until the next catalog mutation.
        [[nodiscard]] const AssetRecord *Resolve(AssetHandle handle) const;
        [[nodiscard]] AssetHandle HandleOf(const AssetRecord &item) const;
        [[nodiscard]] std::span<const AssetHandle> ByType(AssetType type) const
        {
            return mByType[static_cast<std::size_t>(type)];
        }
        /// Called after a successful on-disk move, before the next Refresh.
        void NotifyMove(std::string_view from, std::string_view to);
        /// Replace the runtime items. Reset identities when the registry changes generation.
        void SetVirtual(std::vector<AssetRecord> records, bool reset);
        /// Main-thread bridge to loaded assets. Empty on stale handle, mismatched type,
        /// different project or failed load. A failed load is retried on the next request.
        [[nodiscard]] fg::RegistryHandle<fg::ModelAsset> AcquireModel(AssetHandle handle,
                                                                      fg::AssetRegistry &registry);
        [[nodiscard]] fg::RegistryHandle<fg::TextureAsset> AcquireTexture(
            AssetHandle handle, fg::AssetRegistry &registry);
        [[nodiscard]] fg::RegistryHandle<fg::AudioClipAsset> AcquireAudioClip(
            AssetHandle handle, fg::AssetRegistry &registry);
        [[nodiscard]] fg::RegistryHandle<fg::BankAsset> AcquireBank(AssetHandle handle,
                                                                    fg::AssetRegistry &registry);
        [[nodiscard]] fg::RegistryHandle<fg::FontAsset> AcquireFont(AssetHandle handle,
                                                                    fg::AssetRegistry &registry);

        /// Sorted relative paths of every listed directory, including empty ones.
        [[nodiscard]] const std::vector<std::string> &Folders() const
        {
            return mFolders;
        }
        /// Increases on every rescan.
        [[nodiscard]] std::uint64_t Revision() const
        {
            return mRevision;
        }

        [[nodiscard]] const AssetRecord *Find(std::string_view path) const;

      private:
        struct DirectoryStamp
        {
            std::filesystem::path path;
            std::filesystem::file_time_type modified;
        };

        void scan(const std::filesystem::path &directory, const std::string &relative,
                  std::vector<AssetRecord> &scanned);

        std::filesystem::path mRoot;
        AssetHandle insert(AssetRecord record);
        void erase(AssetHandle handle);
        template<typename T>
        fg::RegistryHandle<T> acquire(
            AssetHandle handle, AssetType expected, fg::AssetRegistry &registry,
            fg::RegistryHandle<T> (fg::AssetRegistry::*load)(const std::filesystem::path &));
        struct Slot
        {
            AssetRecord record;
            std::variant<std::monostate, fg::RegistryHandle<fg::ModelAsset>,
                         fg::RegistryHandle<fg::TextureAsset>,
                         fg::RegistryHandle<fg::AudioClipAsset>, fg::RegistryHandle<fg::BankAsset>,
                         fg::RegistryHandle<fg::FontAsset>>
                loaded;
            std::uint32_t generation = 1;
        };
        std::vector<Slot> mSlots;
        std::vector<std::uint32_t> mFree;
        std::vector<AssetHandle> mFiles;
        std::array<std::vector<AssetHandle>, static_cast<unsigned>(AssetType::None) + 1> mByType;
        std::unordered_map<std::uint32_t, AssetHandle> mMaterials;
        std::vector<std::string> mFolders;
        std::vector<DirectoryStamp> mStamps;
        std::chrono::steady_clock::time_point mNextCheck{};
        std::uint64_t mRevision = 0;
        bool mDirty             = true;
    };

    /// Saved scenes, prefabs and material libraries of the project that mention @p assetPath
    /// (relative to Resources/). Returns paths relative to @p projectRoot.
    [[nodiscard]] std::vector<std::string> FindReferences(const std::filesystem::path &projectRoot,
                                                          std::string_view assetPath);
} // namespace editorassets
