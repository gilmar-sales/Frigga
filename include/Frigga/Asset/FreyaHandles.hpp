#pragma once

#include <Frigga/Asset/MaterialCreateInfo.hpp>

#include <Freya/Freya.hpp>

#include <cstdint>
#include <optional>

namespace FRIGGA_NAMESPACE
{
    /// Frigga stores asset references as 32-bit catalog ids (components, scene
    /// runtime state, the registry). Freya 0.67 handles carry a generation, so
    /// an id cannot be rebuilt from a bare index. These helpers map each id to
    /// the full handle that was interned for it.
    ///
    /// Ids are monotonic per kind and never reused, so an id that outlived its
    /// asset resolves to the stale handle and Freya rejects it (Contains is
    /// false) instead of aliasing a newer asset. Id 0 is null.

    [[nodiscard]] fra::MeshHandle AsMeshHandle(std::uint32_t id);
    [[nodiscard]] fra::MaterialHandle AsMaterialHandle(std::uint32_t id);
    [[nodiscard]] fra::TextureHandle AsTextureHandle(std::uint32_t id);

    /// Interns a handle and returns its catalog id; 0 for a null handle.
    [[nodiscard]] std::uint32_t FromHandle(fra::MeshHandle handle);
    [[nodiscard]] std::uint32_t FromHandle(fra::MaterialHandle handle);
    [[nodiscard]] std::uint32_t FromHandle(fra::TextureHandle handle);

    /// Optional texture slot. An id that does not resolve is treated as empty.
    [[nodiscard]] std::optional<fra::TextureHandle> AsTextureSlot(
        std::optional<std::uint32_t> id);

    [[nodiscard]] std::optional<std::uint32_t> FromTextureSlot(
        std::optional<fra::TextureHandle> handle);

    /// Headless catalog materials (no MaterialPool). Their values live in a process-wide store
    /// so scene and library I/O round-trip them exactly as with a real pool. Ids are never 0,
    /// and id 1 is reserved for the default material.
    [[nodiscard]] std::uint32_t CatalogCreateMaterial(const fg::MaterialCreateInfo &info);
    void CatalogRegisterMaterial(std::uint32_t id, const fg::MaterialCreateInfo &info);
    void CatalogUpdateMaterial(std::uint32_t id, const fg::MaterialCreateInfo &info);
    [[nodiscard]] bool CatalogTryGetMaterial(std::uint32_t id, fg::MaterialCreateInfo &out);
} // namespace FRIGGA_NAMESPACE
