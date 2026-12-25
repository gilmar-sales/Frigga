#pragma once

#include <Frigga/Asset/AssetFwd.hpp>

#include <cstdint>

namespace FRIGGA_NAMESPACE
{
    /// Non-owning reference to one loaded asset. Never persist it or use it as a GPU id.
    /// An empty handle denotes failure. Resolve through the originating registry to check liveness.
    template<typename T>
    class RegistryHandle
    {
      public:
        constexpr RegistryHandle() = default;
        [[nodiscard]] explicit constexpr operator bool() const
        {
            return mGeneration != 0;
        }
        constexpr bool operator==(const RegistryHandle &) const = default;

      private:
        friend class AssetRegistry;

        constexpr RegistryHandle(std::uint32_t index, std::uint32_t generation)
            : mIndex(index), mGeneration(generation)
        {
        }

        std::uint32_t mIndex      = 0;
        std::uint32_t mGeneration = 0;
    };

    static_assert(sizeof(RegistryHandle<ModelAsset>) == 8);
} // namespace FRIGGA_NAMESPACE
