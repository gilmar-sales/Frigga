#pragma once

#include <Frigga/Export.hpp>

#include <Skirnir/Common/Arc.hpp>

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{

    /// Thread-safe cache of prefab JSON, keyed by a caller-supplied cache key.
    /// Owned by `AssetRegistry` (one per resources root), so it is reached through
    /// the registry's DI instance rather than a process-wide singleton. Entries are
    /// created on first GetOrLoad; nothing is preloaded.
    class FRI_API PrefabCache
    {
      public:
        PrefabCache() = default;

        /// Returns the cached JSON for @p key, reading @p path from disk on a miss.
        /// Returns nullptr if the file cannot be read.
        [[nodiscard]] skr::Arc<const std::string> GetOrLoad(const std::string &key,
                                                            const std::filesystem::path &path);

        /// Same as GetOrLoad, but on failure writes a human-readable reason to @p error
        /// (missing file or read error). @p path must already be the physical file.
        [[nodiscard]] skr::Arc<const std::string> GetOrLoad(const std::string &key,
                                                            const std::filesystem::path &path,
                                                            std::string &error);

        void Invalidate(std::string_view key);
        void Clear();

        [[nodiscard]] bool Contains(std::string_view key) const;
        [[nodiscard]] std::size_t Size() const;
        /// Number of successful disk reads (test/diagnostic).
        [[nodiscard]] std::uint64_t DiskLoadCount() const;

      private:
        mutable std::mutex mMutex;
        std::unordered_map<std::string, skr::Arc<const std::string>> mEntries;
        std::uint64_t mDiskLoadCount = 0;
    };

} // namespace FRIGGA_NAMESPACE
