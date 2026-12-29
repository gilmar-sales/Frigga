#include "TempDir.hpp"
#include <Editor/Shading/ShaderGraph.hpp>
#include <Editor/Shading/ShaderGraphCompiler.hpp>
#include <Freya/Asset/ShaderCompiler.hpp>
#include <Frigga/Graphics/ShaderGraphSlots.hpp>

#include <gtest/gtest.h>

TEST(ShaderGraphCompilerSpec, CompilesAllOperationsWithStockMaterialInputs)
{
    if(!fra::ShaderCompiler::IsAvailable())
        GTEST_SKIP() << "Freya was built without the shader compiler";

    using Op = ShaderGraph::Op;
    ShaderGraph graph;
    graph.nodes = {
        {.op = Op::BaseColor},
        {.op = Op::Roughness},
        {.op = Op::Metalness},
        {.op = Op::Emission},
        {.op = Op::UV},
        {.op = Op::Color, .value = {0.25f, 0.5f, 0.75f}},
        {.op = Op::Scalar, .value = {0.5f}},
        {.op = Op::Checker, .value = {8.0f}, .inputs = {4, -1, -1}},
        {.op = Op::Mix, .inputs = {0, 5, 7}},
        {.op = Op::Multiply, .inputs = {1, 6, -1}},
        {.op = Op::OneMinus, .inputs = {2, -1, -1}},
        {.op = Op::Add, .inputs = {3, 5, -1}},
    };
    graph.outputs = {8, 9, 10, 11};

    std::vector<std::uint32_t> spirv;
    std::string error;
    ASSERT_TRUE(CompileShaderGraph(graph, FRIGGA_TEST_SHADER_SOURCES, spirv, error)) << error;
    ASSERT_FALSE(spirv.empty());
    EXPECT_EQ(spirv.front(), 0x07230203u);
}

TEST(ShaderGraphCompilerSpec, CompilesBlackboardParameters)
{
    if(!fra::ShaderCompiler::IsAvailable()) GTEST_SKIP();
    ShaderGraph graph;
    graph.AddParameter(true);
    graph.AddParameter(false);
    graph.nodes              = {{ShaderGraph::Op::Parameter}, {ShaderGraph::Op::Parameter}};
    graph.nodes[0].parameter = 0;
    graph.nodes[1].parameter = 1;
    graph.outputs            = {0, 1, -1, -1};
    std::vector<std::uint32_t> words;
    std::string error;
    EXPECT_TRUE(CompileShaderGraph(graph, FRIGGA_TEST_SHADER_SOURCES, words, error)) << error;
    EXPECT_FALSE(words.empty());
}

TEST(ShaderGraphCompilerSpec, PreservesLastCompiledShaderOnInvalidInput)
{
    ShaderGraph graph;
    graph.outputs[0] = 0;
    std::vector<std::uint32_t> words{123};
    std::string error;
    EXPECT_FALSE(CompileShaderGraph(graph, FRIGGA_TEST_SHADER_SOURCES, words, error));
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(words, std::vector<std::uint32_t>{123});
}

TEST(ShaderGraphCompilerSpec, SparseSlotsKeepIdsAndClearOnProjectChange)
{
    if(!fra::ShaderCompiler::IsAvailable()) GTEST_SKIP();
    const auto root       = frigga_test::UniqueTempPath("shader-slots");
    const auto shaderRoot = root / "Shaders";
    std::filesystem::create_directories(shaderRoot);
    const auto path = fg::ShaderGraphSlots::File(root, 3).concat(".frag.spv");
    std::vector<std::uint32_t> words;
    std::string error;
    ASSERT_TRUE(CompileShaderGraph({}, FRIGGA_TEST_SHADER_SOURCES, words, error)) << error;
    ASSERT_TRUE(fra::ShaderCompiler::WriteSpirv(path, words));
    const auto slots = fg::ShaderGraphSlots::Read(root, shaderRoot);
    fra::MaterialTechniqueRegistry registry;
    ASSERT_TRUE(slots.Install(registry));
    ASSERT_EQ(registry.Count(), 4u);
    EXPECT_EQ(registry.Get(1)->fragmentRelative, "DeferredCompressed/gbuffer.frag.spv");
    EXPECT_TRUE(std::filesystem::equivalent(shaderRoot / registry.Get(3)->fragmentRelative, path));
    ASSERT_TRUE(fg::ShaderGraphSlots::Read(root / "other", shaderRoot).Install(registry));
    EXPECT_EQ(registry.Count(), 1u);
    ASSERT_EQ(registry.Register("External", "custom.frag.spv"), 1u);
    EXPECT_FALSE(slots.Install(registry));
    EXPECT_EQ(registry.Get(1)->name, "External");
    std::filesystem::remove_all(root);
}

TEST(ShaderGraphCompilerSpec, CompilesGlobalParameters)
{
    if(!fra::ShaderCompiler::IsAvailable()) GTEST_SKIP();
    ShaderGraph graph;
    graph.nodes              = {{ShaderGraph::Op::Global}};
    graph.nodes[0].parameter = 31;
    graph.outputs            = {0, 0, -1, -1};
    std::vector<std::uint32_t> words;
    std::string error;
    EXPECT_TRUE(CompileShaderGraph(graph, FRIGGA_TEST_SHADER_SOURCES, words, error)) << error;

    graph.nodes[0].parameter = 32;
    EXPECT_FALSE(CompileShaderGraph(graph, FRIGGA_TEST_SHADER_SOURCES, words, error));
}
