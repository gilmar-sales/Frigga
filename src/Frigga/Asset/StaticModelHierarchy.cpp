#include "StaticModelHierarchy.hpp"
#include "ModelNodes.hpp"
#include <Freya/Asset/MeshPool.hpp>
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

        std::uint32_t UploadMesh(fra::MeshPool &pool, const aiMesh &mesh)
        {
            std::vector<fra::Vertex> vertices(mesh.mNumVertices);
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
            return FromHandle(pool.CreateMesh(vertices, indices));
        }
    } // namespace

    void AppendStaticHierarchy(ModelAsset &asset, fra::MeshPool &pool, const std::string &path)
    {
        if(asset.submeshes.empty()) return;
        Assimp::Importer importer;
        const auto *scene = importer.ReadFile(path, flags);
        if(!scene || !scene->mRootNode || !scene->mNumMeshes) return;

        // PreTransformVertices merges primitives by material. Recover the material slots
        // in the same depth-first order as MeshPool, without creating duplicate materials.
        std::vector<std::uint32_t> materials(scene->mNumMaterials,
                                             asset.submeshes.front().materialId);
        if(asset.submeshes.size() > 1)
        {
            Assimp::Importer bakedImporter;
            const auto *baked =
                bakedImporter.ReadFile(path, flags | aiProcess_PreTransformVertices);
            if(!baked || !baked->mRootNode || baked->mNumMaterials != scene->mNumMaterials) return;
            std::size_t slot   = 0;
            const auto resolve = [&](auto &&self, const aiNode &node) -> void {
                for(unsigned i = 0; i < node.mNumMeshes; ++i)
                {
                    if(slot < asset.submeshes.size())
                        materials[baked->mMeshes[node.mMeshes[i]]->mMaterialIndex] =
                            asset.submeshes[slot].materialId;
                    ++slot;
                }
                for(unsigned i = 0; i < node.mNumChildren; ++i) self(self, *node.mChildren[i]);
            };
            resolve(resolve, *baked->mRootNode);
            if(slot != asset.submeshes.size()) return;
        }

        // Keep baked indices stable for existing scenes. Instances share local geometry.
        const auto base = static_cast<std::uint32_t>(asset.submeshes.size());
        for(unsigned i = 0; i < scene->mNumMeshes; ++i)
        {
            const auto &mesh = *scene->mMeshes[i];
            asset.submeshes.push_back({UploadMesh(pool, mesh), materials[mesh.mMaterialIndex]});
        }
        asset.nodes = detail::ReadModelNodes(*scene->mRootNode, base);
    }
} // namespace fg
