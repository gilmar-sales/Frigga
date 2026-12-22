#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/MaterialCreateInfo.hpp"
#include <Freya/Freya.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    enum class PrimitiveType : std::uint8_t
    {
        Cube = 0,
        Sphere,
        Capsule,
        Cylinder,
        Cone,
        Plane,
        Quad,
        Count
    };

    class FRI_API PrimitiveMeshFactory
    {
      public:
        PrimitiveMeshFactory(const skr::Arc<fra::MeshPool> &meshPool,
                             const skr::Arc<fra::MaterialPool> &materialPool,
                             const skr::Arc<fra::TexturePool> &texturePool);

        /// Headless catalog that assigns stable mesh/material ids without Freya/Vulkan.
        /// Intended for unit tests (scene I/O) that must not create a GPU device.
        struct FRI_API CatalogTag
        {
        };

        // Defined in the .cpp: an inline/constexpr static of an imported class is looked up in the
        // DLL import table but never emitted by the DLL.
        static const CatalogTag Catalog;

        explicit PrimitiveMeshFactory(CatalogTag);

        [[nodiscard]] std::uint32_t GetMesh(PrimitiveType type);
        [[nodiscard]] std::uint32_t GetDefaultMaterial() const;
        [[nodiscard]] std::uint32_t CreateMaterial(
            const fg::MaterialCreateInfo &createInfo = {});
        [[nodiscard]] std::uint32_t DuplicateMaterial(std::uint32_t materialId);
        void UpdateMaterial(std::uint32_t materialId, const fg::MaterialCreateInfo &createInfo);
        [[nodiscard]] fg::MaterialCreateInfo GetMaterialCreateInfo(
            std::uint32_t materialId) const;
        [[nodiscard]] bool TryFindPrimitive(std::uint32_t meshId, PrimitiveType &outType) const;
        [[nodiscard]] static const char *GetDisplayName(PrimitiveType type);
        [[nodiscard]] static bool TryParsePrimitive(std::string_view name, PrimitiveType &outType);
        [[nodiscard]] static std::vector<fra::Vec3> GetColliderHullPoints(PrimitiveType type);
        /// Allocation-free view over cached hull points (same content as
        /// GetColliderHullPoints). Prefer this on hot paths; the span stays valid
        /// for the process lifetime.
        /// Resource paths (relative to Resources/) of the textures on the default material.
        /// The factory creates them outside the asset registry, so scene I/O uses these to
        /// persist a duplicated default material's textures.
        static constexpr std::string_view DefaultAlbedoTexturePath = "Textures/default_gray.png";
        static constexpr std::string_view DefaultRoughnessTexturePath =
            "Textures/default_roughness.png";

        [[nodiscard]] static std::span<const fra::Vec3> GetColliderHullPointsRef(
            PrimitiveType type);

      private:
        void createDefaultMaterial();

        std::uint32_t createCube();
        std::uint32_t createSphere(std::uint32_t segments, std::uint32_t rings);
        std::uint32_t createCapsule(std::uint32_t segments, std::uint32_t rings);
        std::uint32_t createCylinder(std::uint32_t segments);
        std::uint32_t createCone(std::uint32_t segments);
        std::uint32_t createPlane();
        std::uint32_t createQuad();

        skr::Arc<fra::MeshPool> mMeshPool;
        skr::Arc<fra::MaterialPool> mMaterialPool;
        skr::Arc<fra::TexturePool> mTexturePool;
        std::uint32_t mDefaultMaterial       = 0;
        std::array<std::uint32_t, static_cast<std::size_t>(PrimitiveType::Count)> mMeshes {};
        std::array<bool, static_cast<std::size_t>(PrimitiveType::Count)> mCreated {};
    };

} // namespace FRIGGA_NAMESPACE
