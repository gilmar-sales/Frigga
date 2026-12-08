#include <Frigga/Scene/PrefabCache.hpp>

#include <fstream>
#include <iterator>
#include <utility>

namespace FRIGGA_NAMESPACE
{
    skr::Arc<const std::string> PrefabCache::GetOrLoad(const std::string &key,
                                                       const std::filesystem::path &path)
    {
        {
            std::lock_guard lock(mMutex);
            if(const auto it = mEntries.find(key); it != mEntries.end())
            {
                return it->second;
            }
        }

        std::ifstream file(path, std::ios::binary);
        if(!file)
        {
            return nullptr;
        }

        auto loaded = skr::MakeArc<std::string>(std::istreambuf_iterator<char>(file),
                                                std::istreambuf_iterator<char>());
        if(!file.good() && !file.eof())
        {
            return nullptr;
        }

        skr::Arc<const std::string> stored = std::move(loaded);

        std::lock_guard lock(mMutex);
        if(const auto it = mEntries.find(key); it != mEntries.end())
        {
            return it->second;
        }

        mEntries.emplace(key, stored);
        ++mDiskLoadCount;
        return stored;
    }

    void PrefabCache::Invalidate(std::string_view key)
    {
        std::lock_guard lock(mMutex);
        mEntries.erase(std::string(key));
    }

    void PrefabCache::Clear()
    {
        std::lock_guard lock(mMutex);
        mEntries.clear();
    }

    bool PrefabCache::Contains(std::string_view key) const
    {
        std::lock_guard lock(mMutex);
        return mEntries.contains(std::string(key));
    }

    std::size_t PrefabCache::Size() const
    {
        std::lock_guard lock(mMutex);
        return mEntries.size();
    }

    std::uint64_t PrefabCache::DiskLoadCount() const
    {
        std::lock_guard lock(mMutex);
        return mDiskLoadCount;
    }
} // namespace FRIGGA_NAMESPACE
