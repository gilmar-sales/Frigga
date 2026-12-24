#pragma once
#include <Frigga/Asset/AssetRegistry.hpp>

#include <Freya/Asset/MeshPool.hpp>
#include <Freya/Asset/Vertex.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fg
{
    /// Local-space meshes and nodes of a static model, read off the GPU thread.
    struct StaticHierarchy
    {
        struct Mesh
        {
            std::vector<fra::Vertex> vertices;
            std::vector<std::vector<std::uint32_t>> lodIndices;
            /// Baked submesh whose material this mesh uses.
            std::size_t materialSubmesh = 0;
        };
        std::vector<Mesh> meshes;
        std::vector<fra::ModelNode> nodes;
    };

    /// CPU only. @p submeshCount is the number of baked submeshes, which come first in the model.
    [[nodiscard]] StaticHierarchy ReadStaticHierarchy(const std::string &path,
                                                      std::size_t submeshCount);
    /// Blocks until the GPU has the meshes. Any thread. The result is parallel to
    /// StaticHierarchy::meshes.
    [[nodiscard]] std::vector<fra::MeshHandle> UploadStaticHierarchy(
        const StaticHierarchy &hierarchy, fra::MeshPool &pool);
}
