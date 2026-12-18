#pragma once

#include <Freya/Config.hpp>
#include <Freya/Asset/SkinnedModel.hpp>
#include <assimp/scene.h>
#include <glm/gtc/type_ptr.hpp>

namespace fg::detail
{
    inline std::vector<fra::ModelNode> ReadModelNodes(const aiNode &root, std::uint32_t base)
    {
        std::vector<fra::ModelNode> nodes;
        const auto visit = [&](auto &&self, const aiNode &node, std::int32_t parent) -> void {
            const auto index = static_cast<std::int32_t>(nodes.size());
            auto &out        = nodes.emplace_back();
            out.name         = node.mName.C_Str();
            out.parent       = parent;
            out.restLocal    = glm::transpose(glm::make_mat4(&node.mTransformation.a1));
            for(unsigned i = 0; i < node.mNumMeshes; ++i)
                out.submeshes.push_back(base + node.mMeshes[i]);
            for(unsigned i = 0; i < node.mNumChildren; ++i) self(self, *node.mChildren[i], index);
        };
        visit(visit, root, -1);
        return nodes;
    }
} // namespace fg::detail
