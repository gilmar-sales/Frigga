#include "../../../src/Frigga/Asset/ModelNodes.hpp"
#include <assimp/Importer.hpp>
#include <gtest/gtest.h>

TEST(ModelNodesSpec, PreservesEmptyGroupsAndInstancedMeshesWithLocalTransforms)
{
    constexpr char gltf[] = R"({
        "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
        "nodes":[{"name":"Group","translation":[2,0,0],"children":[1,2]},
                 {"name":"Left","translation":[-1,0,0],"mesh":0},
                 {"name":"Right","translation":[1,0,0],"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}],
        "bufferViews":[{"buffer":0,"byteLength":36}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}]
    })";
    Assimp::Importer importer;
    const auto *scene = importer.ReadFileFromMemory(gltf, sizeof(gltf) - 1, 0, "gltf");
    ASSERT_NE(scene, nullptr) << importer.GetErrorString();
    const auto nodes = fg::detail::ReadModelNodes(*scene->mRootNode, 3);
    ASSERT_EQ(nodes.size(), 3u);
    EXPECT_EQ(nodes[0].parent, -1);
    EXPECT_TRUE(nodes[0].submeshes.empty());
    EXPECT_EQ(nodes[0].restLocal[3].x, 2.0f);
    EXPECT_EQ(nodes[1].name, "Left");
    EXPECT_EQ(nodes[2].name, "Right");
    EXPECT_EQ(nodes[1].parent, 0);
    EXPECT_EQ(nodes[2].parent, 0);
    EXPECT_EQ(nodes[1].restLocal[3].x, -1.0f);
    EXPECT_EQ(nodes[2].restLocal[3].x, 1.0f);
    EXPECT_EQ(nodes[1].submeshes, std::vector<std::uint32_t>{3});
    EXPECT_EQ(nodes[2].submeshes, nodes[1].submeshes);
}
