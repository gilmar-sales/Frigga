#include "StaticModelHierarchy.hpp"
#include "ModelNodes.hpp"
#include <Freya/Asset/MeshPool.hpp>
#include <Freya/Asset/MeshLod.hpp>
#include <Freya/Asset/Vertex.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

namespace fg
{
    namespace
    {
        // Match Freya's static import, but keep positions in mesh space.
        constexpr unsigned flags = aiProcess_CalcTangentSpace | aiProcess_Triangulate |
                                   aiProcess_SortByPType | aiProcess_GenNormals |
                                   aiProcess_GenUVCoords | aiProcess_JoinIdenticalVertices |
                                   aiProcess_GlobalScale | aiProcess_ValidateDataStructure;

        StaticHierarchy::Mesh ReadMesh(const aiMesh &mesh)
        {
            StaticHierarchy::Mesh out;
            auto &vertices = out.vertices;
            vertices.resize(mesh.mNumVertices);
            for(unsigned i = 0; i < mesh.mNumVertices; ++i)
            {
                const auto &p = mesh.mVertices[i];
                const auto n  = mesh.HasNormals() ? mesh.mNormals[i] : aiVector3D(0, 1, 0);
                const auto t =
                    mesh.HasTangentsAndBitangents() ? mesh.mTangents[i] : aiVector3D(1, 0, 0);
                const auto uv = mesh.HasTextureCoords(0) ? mesh.mTextureCoords[0][i] : aiVector3D();
                const auto c = mesh.HasVertexColors(0) ? mesh.mColors[0][i] : aiColor4D(1, 1, 1, 1);
                vertices[i]  = fra::Vertex{
                    .position = {p.x, p.y, p.z},
                    .color    = {c.r, c.g, c.b},
                    .normal   = {n.x, n.y, n.z},
                    .tangent  = {t.x, t.y, t.z},
                    .texCoord = {uv.x, uv.y}
                };
            }
            std::vector<std::uint32_t> indices;
            for(unsigned i = 0; i < mesh.mNumFaces; ++i)
            {
                const auto &face = mesh.mFaces[i];
                indices.insert(indices.end(), face.mIndices, face.mIndices + face.mNumIndices);
            }
            // Same LODs as MeshPool::CreateMesh would build, but off the GPU thread.
            out.lodIndices = fra::BuildMeshLodIndexSets(vertices, indices);
            return out;
        }
    } // namespace

    StaticHierarchy ReadStaticHierarchy(const std::string &path, std::size_t submeshCount)
    {
        if(submeshCount == 0) return {};
        Assimp::Importer importer;
        const auto *scene = importer.ReadFile(path, flags);
        if(!scene || !scene->mRootNode || !scene->mNumMeshes) return {};

        // PreTransformVertices merges primitives by material. Recover the material slots
        // in the same depth-first order as MeshPool, without creating duplicate materials.
        std::vector<std::size_t> submeshOfMaterial(scene->mNumMaterials, 0);
        if(submeshCount > 1)
        {
            Assimp::Importer bakedImporter;
            const auto *baked =
                bakedImporter.ReadFile(path, flags | aiProcess_PreTransformVertices);
            if(!baked || !baked->mRootNode || baked->mNumMaterials != scene->mNumMaterials)
                return {};
            std::size_t slot   = 0;
            const auto resolve = [&](auto &&self, const aiNode &node) -> void {
                for(unsigned i = 0; i < node.mNumMeshes; ++i)
                {
                    if(slot < submeshCount)
                        submeshOfMaterial[baked->mMeshes[node.mMeshes[i]]->mMaterialIndex] = slot;
                    ++slot;
                }
                for(unsigned i = 0; i < node.mNumChildren; ++i) self(self, *node.mChildren[i]);
            };
            resolve(resolve, *baked->mRootNode);
            if(slot != submeshCount) return {};
        }

        // Keep baked indices stable for existing scenes. Instances share local geometry.
        StaticHierarchy hierarchy;
        hierarchy.meshes.reserve(scene->mNumMeshes);
        for(unsigned i = 0; i < scene->mNumMeshes; ++i)
        {
            const auto &mesh     = *scene->mMeshes[i];
            auto &out            = hierarchy.meshes.emplace_back(ReadMesh(mesh));
            out.materialSubmesh  = submeshOfMaterial[mesh.mMaterialIndex];
        }
        hierarchy.nodes =
            detail::ReadModelNodes(*scene->mRootNode, static_cast<std::uint32_t>(submeshCount));
        return hierarchy;
    }

    std::vector<fra::MeshHandle> UploadStaticHierarchy(const StaticHierarchy &hierarchy,
                                                       fra::MeshPool &pool)
    {
        std::vector<fra::MeshHandle> handles;
        handles.reserve(hierarchy.meshes.size());
        for(const auto &mesh: hierarchy.meshes)
        {
            handles.push_back(pool.CreateMesh(mesh.vertices, mesh.lodIndices));
        }
        return handles;
    }
} // namespace fg
