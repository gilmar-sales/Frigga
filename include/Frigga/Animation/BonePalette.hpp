#pragma once

#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>

#include <Freyr/Freyr.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{

    /**
     * @brief Owns the ranges of Freya's shared bone-matrix palette.
     *
     * Each skinned AnimatorComponent needs `jointCount` consecutive matrices. The palette has a
     * fixed capacity, so ranges must be given back when their animator goes away (entity
     * destroyed, Stop restoring the edit scene, animator removed or switched to another model);
     * otherwise every Play/Stop round trip and every runtime spawn leaks a range until new
     * animators land past the end of the buffer and their meshes stop rendering.
     *
     * Usage per frame (single thread): `BeginFrame()`, then for every live animator either
     * `Retain()` its current range or `Acquire()` a new one, then `EndFrame()` frees every range
     * nobody retained or acquired.
     */
    class FRI_API BonePalette
    {
      public:
        /// Mirrors Freya's BoneMatrixResources::kDefaultCapacity (not exposed publicly).
        static constexpr std::uint32_t kDefaultCapacity = 32768;

        explicit BonePalette(std::uint32_t capacity = kDefaultCapacity);

        void BeginFrame();

        /// Keeps the range at @p offset when it is still owned by @p owner with @p count joints.
        /// Returns false when the caller must Acquire a new range (never owned, owned by another
        /// entity — e.g. a cloned AnimatorComponent — or a different size).
        bool Retain(std::uint32_t offset, std::uint32_t count, fr::Entity owner);

        /// Allocates @p count consecutive matrices for @p owner. nullopt when the palette is full.
        [[nodiscard]] std::optional<std::uint32_t> Acquire(std::uint32_t count, fr::Entity owner);

        /// Frees every range not retained/acquired since BeginFrame. Returns how many were freed.
        std::size_t EndFrame();

        [[nodiscard]] std::uint32_t Capacity() const
        {
            return mCapacity;
        }

        /// Matrices currently owned by live ranges.
        [[nodiscard]] std::uint32_t UsedCount() const
        {
            return mUsed;
        }

        [[nodiscard]] std::size_t RangeCount() const
        {
            return mRanges.size();
        }

      private:
        struct Range
        {
            std::uint32_t count = 0;
            fr::Entity owner    = fr::NullEntity;
            std::uint64_t frame = 0;
        };

        void release(std::uint32_t offset, std::uint32_t count);

        std::uint32_t mCapacity = kDefaultCapacity;
        std::uint32_t mTop      = 0;
        std::uint32_t mUsed     = 0;
        std::uint64_t mFrame    = 0;
        /// Allocated ranges by offset.
        std::unordered_map<std::uint32_t, Range> mRanges;
        /// Free blocks below mTop by offset (coalesced).
        std::map<std::uint32_t, std::uint32_t> mFree;
    };

} // namespace FRIGGA_NAMESPACE
