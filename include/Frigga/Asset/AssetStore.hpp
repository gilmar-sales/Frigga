#pragma once

#include <Frigga/Macro.hpp>

#include <cassert>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /// Catalog storage for one asset kind: a vector plus a primary path -> index map.
    ///
    /// Entries are only appended (Insert) or overwritten in place (Replace) until Clear, so an
    /// index stays valid across inserts. Element pointers follow vector growth exactly as the
    /// plain vector did; callers must not keep them across catalog mutations.
    ///
    /// Internal to AssetRegistry: it is a header-only template and needs no export macro.
    template<typename T>
    class AssetStore
    {
      public:
        [[nodiscard]] const std::vector<T> &Items() const noexcept
        {
            return mItems;
        }

        [[nodiscard]] std::size_t Size() const noexcept
        {
            return mItems.size();
        }

        [[nodiscard]] bool Empty() const noexcept
        {
            return mItems.empty();
        }

        [[nodiscard]] bool Contains(std::string_view key) const
        {
            return mIndexByKey.contains(key);
        }

        [[nodiscard]] std::optional<std::size_t> IndexOf(std::string_view key) const
        {
            const auto it = mIndexByKey.find(key);
            if(it == mIndexByKey.end())
            {
                return std::nullopt;
            }
            return it->second;
        }

        [[nodiscard]] const T *Find(std::string_view key) const
        {
            const auto it = mIndexByKey.find(key);
            return it == mIndexByKey.end() ? nullptr : &mItems[it->second];
        }

        /// Null when @p index is out of range. Handle resolution checks generation separately.
        [[nodiscard]] const T *TryAt(std::size_t index) const
        {
            return index < mItems.size() ? &mItems[index] : nullptr;
        }

        /// Precondition: @p index < Size().
        [[nodiscard]] const T &At(std::size_t index) const
        {
            assert(index < mItems.size());
            return mItems[index];
        }

        /// Precondition: @p index < Size(). Edits in place; the key and index do not change.
        [[nodiscard]] T &Mutable(std::size_t index)
        {
            assert(index < mItems.size());
            return mItems[index];
        }

        /// Appends @p value under @p key and returns its index. Precondition: @p key is absent
        /// (callers check Contains first).
        std::size_t Insert(std::string key, T value)
        {
            assert(!mIndexByKey.contains(key) && "AssetStore::Insert: key already present");
            const auto index = mItems.size();
            // Push first: if the vector throws, no index points past the end.
            mItems.push_back(std::move(value));
            mIndexByKey.emplace(std::move(key), index);
            return index;
        }

        /// Overwrites the entry at @p index in place. Precondition: @p index < Size().
        void Replace(std::size_t index, T value)
        {
            assert(index < mItems.size());
            mItems[index] = std::move(value);
        }

        void Clear()
        {
            mItems.clear();
            mIndexByKey.clear();
        }

      private:
        // Transparent hash so string_view keys look up without building a std::string.
        struct KeyHash
        {
            using is_transparent = void;

            [[nodiscard]] std::size_t operator()(std::string_view key) const noexcept
            {
                return std::hash<std::string_view> {}(key);
            }
        };

        std::vector<T> mItems;
        std::unordered_map<std::string, std::size_t, KeyHash, std::equal_to<>> mIndexByKey;
    };
} // namespace FRIGGA_NAMESPACE
