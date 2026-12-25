#pragma once

#include <Frigga/Export.hpp>

#include <filesystem>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /// Composite manifest key. Stored as two strings so lookups by
    /// (type, path) views avoid building a concatenated temporary.
    struct FRI_API ManifestKey
    {
        std::string type;
        std::string path;
    };

    struct FRI_API ManifestKeyView
    {
        std::string_view type;
        std::string_view path;
    };

    struct FRI_API ManifestKeyHash
    {
        using is_transparent = void;

        [[nodiscard]] std::size_t operator()(const ManifestKey &key) const noexcept;
        [[nodiscard]] std::size_t operator()(ManifestKeyView view) const noexcept;
    };

    struct FRI_API ManifestKeyEqual
    {
        using is_transparent = void;

        [[nodiscard]] bool operator()(const ManifestKey &left,
                                      const ManifestKey &right) const noexcept;
        [[nodiscard]] bool operator()(const ManifestKey &left,
                                      ManifestKeyView right) const noexcept;
        [[nodiscard]] bool operator()(ManifestKeyView left,
                                      const ManifestKey &right) const noexcept;
    };

    class FRI_API AssetManifest
    {
      public:
        static constexpr int CurrentVersion = 2;
        static constexpr std::string_view FileName = ".frigga-assets.json";

        struct FRI_API ImportRecord
        {
            std::string relativePath;
            std::string type;
            std::string guid;
            std::uint64_t sourceSize = 0;
            std::uint64_t sourceHash = 0;
            std::int64_t sourceTimestamp = 0;
            std::string settings;
            std::vector<std::string> dependencies;
        };

        struct FRI_API ValidationResult
        {
            std::vector<std::string> missing;
            std::vector<std::string> orphaned;
            std::vector<std::string> changed;

            [[nodiscard]] bool IsValid() const
            {
                return missing.empty() && orphaned.empty();
            }
        };

        bool Load(const std::filesystem::path &resourcesRoot, std::string *error = nullptr);
        bool Save(const std::filesystem::path &resourcesRoot, std::string *error = nullptr) const;

        [[nodiscard]] std::string GetOrCreate(std::string_view relativePath,
                                              std::string_view type);
        [[nodiscard]] std::string RecordImport(const std::filesystem::path &relativePath,
                                               std::string_view type,
                                               const std::filesystem::path &sourcePath,
                                               std::string settings = {},
                                               std::vector<std::string> dependencies = {});
        [[nodiscard]] const ImportRecord *Find(std::string_view relativePath,
                                               std::string_view type) const;
        [[nodiscard]] ValidationResult Validate(
            const std::filesystem::path &resourcesRoot) const;
        [[nodiscard]] std::vector<ImportRecord> Records() const;
        [[nodiscard]] const std::filesystem::path &Root() const
        {
            return mRoot;
        }

        /// Moves every record of @p from to @p to, keeping its guid, so ids stored in scenes
        /// survive a rename. Returns false when nothing was recorded for @p from.
        bool Rename(std::string_view from, std::string_view to);

        void Clear();

      private:
        /// A guid for a new entry that no other entry holds: a renamed asset keeps the guid
        /// seeded by its old path, which a new file at that path would otherwise repeat.
        [[nodiscard]] std::string newGuid(std::string_view type, std::string_view path) const;

        std::filesystem::path mRoot;
        std::unordered_map<ManifestKey, ImportRecord, ManifestKeyHash, ManifestKeyEqual> mEntries;
    };
} // namespace FRIGGA_NAMESPACE
