#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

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
        None,
    };

    [[nodiscard]] const char *TypeName(AssetType type);
    /// Type of a file, decided by its name alone.
    [[nodiscard]] AssetType ClassifyFile(const std::filesystem::path &path);

    /// A set of AssetType values.
    using TypeMask = std::uint32_t;
    [[nodiscard]] constexpr TypeMask MaskOf(AssetType type)
    {
        return TypeMask {1} << static_cast<std::uint8_t>(type);
    }
    inline constexpr TypeMask kAllTypes = ~TypeMask {0};

    struct AssetRecord
    {
        AssetType type = AssetType::File;
        std::string path; ///< Relative to Resources/, with forward slashes.
        std::string name; ///< Display name.
        std::uintmax_t size = 0;
        std::int64_t modified = 0;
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
        [[nodiscard]] bool Empty() const { return words.empty() && types == kAllTypes; }
    };

    class AssetDatabase
    {
      public:
        /// Scans @p resourcesRoot. Cheap to call every frame: it rescans only when the root
        /// changes, after Invalidate(), or when a directory's write time moved (checked at most
        /// once a second). Returns true after a rescan.
        bool Refresh(const std::filesystem::path &resourcesRoot);
        void Invalidate() { mDirty = true; }

        [[nodiscard]] const std::filesystem::path &Root() const { return mRoot; }
        /// Sorted by path.
        [[nodiscard]] const std::vector<AssetRecord> &Records() const { return mRecords; }
        /// Sorted relative paths of every listed directory, including empty ones.
        [[nodiscard]] const std::vector<std::string> &Folders() const { return mFolders; }
        /// Increases on every rescan.
        [[nodiscard]] std::uint64_t Revision() const { return mRevision; }

        [[nodiscard]] const AssetRecord *Find(std::string_view path) const;

      private:
        struct DirectoryStamp
        {
            std::filesystem::path path;
            std::filesystem::file_time_type modified;
        };

        void scan(const std::filesystem::path &directory, const std::string &relative);

        std::filesystem::path mRoot;
        std::vector<AssetRecord> mRecords;
        std::vector<std::string> mFolders;
        std::vector<DirectoryStamp> mStamps;
        std::chrono::steady_clock::time_point mNextCheck {};
        std::uint64_t mRevision = 0;
        bool mDirty             = true;
    };

    /// Saved scenes, prefabs and material libraries of the project that mention @p assetPath
    /// (relative to Resources/). Returns paths relative to @p projectRoot.
    [[nodiscard]] std::vector<std::string> FindReferences(const std::filesystem::path &projectRoot,
                                                          std::string_view assetPath);
} // namespace editorassets
