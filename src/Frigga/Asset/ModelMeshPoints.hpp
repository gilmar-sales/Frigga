#pragma once

#include <Freya/Config.hpp>
#include <Freya/Math/Math.hpp>

#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <cstddef>
#include <string>
#include <vector>

namespace fg::detail
{
    inline std::vector<fra::Vec3> ReadMeshPoints(const aiMesh &mesh)
    {
        std::vector<fra::Vec3> points;
        points.reserve(mesh.mNumVertices);
        for(unsigned i = 0; i < mesh.mNumVertices; ++i)
        {
            points.emplace_back(mesh.mVertices[i].x, mesh.mVertices[i].y, mesh.mVertices[i].z);
        }
        return points;
    }

    /// Vertex positions of each ModelAsset submesh, re-read from the model file (the imported
    /// meshes only live on the GPU). Must follow the submesh order of AssetRegistry: Freya's
    /// depth-first node walk, then, for static models, the local meshes UploadStaticHierarchy
    /// adds. Skinned vertices are in bind pose. Empty when the file no longer matches.
    inline std::vector<std::vector<fra::Vec3>> ReadModelMeshPoints(const std::string &path,
                                                                   bool skinned,
                                                                   std::size_t submeshCount)
    {
        // Same vertex-affecting steps as Freya's import (AssimpImport.hpp).
        constexpr unsigned common = aiProcess_CalcTangentSpace | aiProcess_Triangulate |
                                    aiProcess_SortByPType | aiProcess_GenNormals |
                                    aiProcess_GenUVCoords | aiProcess_JoinIdenticalVertices |
                                    aiProcess_GlobalScale | aiProcess_ValidateDataStructure;

        std::vector<std::vector<fra::Vec3>> out;
        Assimp::Importer importer;
        importer.SetPropertyBool(AI_CONFIG_PP_PTV_KEEP_HIERARCHY, true);
        const auto *scene = importer.ReadFile(
            path, common | (skinned ? aiProcess_LimitBoneWeights : aiProcess_PreTransformVertices));
        if(!scene || !scene->mRootNode)
        {
            return {};
        }
        const auto visit = [&](auto &&self, const aiNode &node) -> void {
            for(unsigned i = 0; i < node.mNumMeshes; ++i)
                out.push_back(ReadMeshPoints(*scene->mMeshes[node.mMeshes[i]]));
            for(unsigned i = 0; i < node.mNumChildren; ++i) self(self, *node.mChildren[i]);
        };
        visit(visit, *scene->mRootNode);

        if(!skinned && out.size() < submeshCount)
        {
            Assimp::Importer localImporter;
            const auto *local = localImporter.ReadFile(path, common);
            if(!local)
            {
                return {};
            }
            for(unsigned i = 0; i < local->mNumMeshes; ++i)
                out.push_back(ReadMeshPoints(*local->mMeshes[i]));
        }
        if(out.size() != submeshCount)
        {
            return {};
        }
        return out;
    }
} // namespace fg::detail
