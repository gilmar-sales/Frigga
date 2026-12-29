#include "Editor/Shading/ShaderGraph.hpp"
#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <fstream>
#include <limits>

namespace
{
    class ShaderGraphSpec: public testing::Test
    {
      protected:
        const std::filesystem::path path = frigga_test::UniqueTempPath("shader-graph.json");
        std::string error;

        void TearDown() override
        {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    };

    TEST_F(ShaderGraphSpec, RoundTripsAndReplacesExistingDocument)
    {
        ShaderGraph graph;
        graph.nodes = {
            {ShaderGraph::Op::Color, {0.25f, 0.5f, std::numeric_limits<float>::max()}},
            {ShaderGraph::Op::OneMinus, {}, {0, -1, -1}}
        };
        graph.outputs = {0, 1, -1, -1};
        ASSERT_TRUE(graph.Save(path, error)) << error;

        graph.outputs[2] = 1;
        ASSERT_TRUE(graph.Save(path, error)) << error;

        ShaderGraph loaded;
        ASSERT_TRUE(loaded.Load(path, error)) << error;
        ASSERT_EQ(loaded.nodes.size(), graph.nodes.size());
        EXPECT_EQ(loaded.nodes[0].value, graph.nodes[0].value);
        EXPECT_EQ(loaded.nodes[1].op, graph.nodes[1].op);
        EXPECT_EQ(loaded.nodes[1].inputs, graph.nodes[1].inputs);
        EXPECT_EQ(loaded.outputs, graph.outputs);
    }

    TEST_F(ShaderGraphSpec, RejectsInvalidNodeInputsAndOutputs)
    {
        ShaderGraph graph;
        graph.nodes = {{ShaderGraph::Op::UV}, {ShaderGraph::Op::Checker}};
        EXPECT_FALSE(graph.Validate(error));

        graph.nodes[1].inputs = {1, -1, -1};
        EXPECT_FALSE(graph.Validate(error));

        graph.nodes[1].inputs = {0, 0, -1};
        EXPECT_FALSE(graph.Validate(error));

        graph.nodes[1].inputs = {0, -1, -1};
        graph.outputs[0]      = 2;
        EXPECT_FALSE(graph.Validate(error));

        graph.outputs[0]        = 1;
        graph.nodes[1].value[0] = std::numeric_limits<float>::infinity();
        EXPECT_FALSE(graph.Validate(error));
    }

    TEST_F(ShaderGraphSpec, KeepsCurrentGraphOnLoadFailure)
    {
        {
            std::ofstream file(path);
            file << R"({"version":1,"outputs":[0,-1,-1,-1],"nodes":[)"
                    R"({"op":4294967296,"value":[1,1,1],"inputs":[-1,-1,-1]}]})";
        }

        ShaderGraph graph;
        graph.nodes      = {{ShaderGraph::Op::Emission}};
        graph.outputs[3] = 0;
        EXPECT_FALSE(graph.Load(path, error));
        ASSERT_EQ(graph.nodes.size(), 1u);
        EXPECT_EQ(graph.nodes[0].op, ShaderGraph::Op::Emission);
        EXPECT_EQ(graph.outputs[3], 0);
    }

    TEST_F(ShaderGraphSpec, ConnectsInAnyOrderAndRefusesCycles)
    {
        ShaderGraph graph;
        graph.nodes = {
            {ShaderGraph::Op::OneMinus}, {ShaderGraph::Op::OneMinus}, {ShaderGraph::Op::UV}};
        EXPECT_TRUE(graph.Connect(0, 0, 1));
        EXPECT_TRUE(graph.Connect(1, 0, 2));
        EXPECT_FALSE(graph.Connect(1, 0, 0));
        EXPECT_EQ(graph.nodes[1].inputs[0], 2);
        EXPECT_EQ(graph.Order(), (std::vector<int>{2, 1, 0}));
        EXPECT_TRUE(graph.Validate(error)) << error;

        graph.outputs[0] = 0;
        graph.Remove(1);
        EXPECT_EQ(graph.nodes[0].inputs[0], -1);
        EXPECT_EQ(graph.outputs[0], 0);
    }

    TEST_F(ShaderGraphSpec, LaysOutDocumentsWithoutPositions)
    {
        {
            std::ofstream file(path);
            file << R"({"version":1,"outputs":[1,-1,-1,-1],"nodes":[)"
                    R"({"op":4,"value":[1,1,1],"inputs":[-1,-1,-1]},)"
                    R"({"op":11,"value":[8,1,1],"inputs":[0,-1,-1]}]})";
        }
        ShaderGraph graph;
        ASSERT_TRUE(graph.Load(path, error)) << error;
        EXPECT_LT(graph.nodes[0].position[0], graph.nodes[1].position[0]);
        EXPECT_LT(graph.nodes[1].position[0], graph.outputPosition[0]);

        graph.nodes[0].position = {-32.f, 48.f};
        ASSERT_TRUE(graph.Save(path, error)) << error;
        ShaderGraph loaded;
        ASSERT_TRUE(loaded.Load(path, error)) << error;
        EXPECT_EQ(loaded.nodes[0].position, graph.nodes[0].position);
        EXPECT_EQ(loaded.outputPosition, graph.outputPosition);
    }

    TEST_F(ShaderGraphSpec, KeepsBlackboardParametersAndTheirReaders)
    {
        ShaderGraph graph;
        EXPECT_EQ(graph.AddParameter(true), 0);
        EXPECT_EQ(graph.AddParameter(false), 1);
        graph.parameters[0].name  = "Tint \"A\"";
        graph.parameters[1].value = {0.25f, 0.f, 0.f};
        graph.nodes               = {{ShaderGraph::Op::Parameter}, {ShaderGraph::Op::Parameter}};
        graph.nodes[0].parameter  = 0;
        EXPECT_FALSE(graph.Validate(error));
        graph.nodes[1].parameter = 1;
        ASSERT_TRUE(graph.Save(path, error)) << error;

        ShaderGraph loaded;
        ASSERT_TRUE(loaded.Load(path, error)) << error;
        ASSERT_EQ(loaded.parameters.size(), 2u);
        EXPECT_EQ(loaded.parameters[0].name, graph.parameters[0].name);
        EXPECT_EQ(loaded.nodes[1].parameter, 1);

        loaded.parameters[1].name = loaded.parameters[0].name;
        EXPECT_FALSE(loaded.Validate(error));

        graph.RemoveParameter(0);
        EXPECT_EQ(graph.parameters[0].slot, 1);
        EXPECT_EQ(graph.nodes[0].op, ShaderGraph::Op::Color);
        EXPECT_EQ(graph.nodes[1].parameter, 0);
        EXPECT_TRUE(graph.Validate(error)) << error;
    }

    TEST_F(ShaderGraphSpec, LimitsBlackboardParameters)
    {
        ShaderGraph graph;
        for(int i = 0; i < ShaderGraph::MaxParameters; ++i)
        {
            EXPECT_EQ(graph.AddParameter(false), i);
        }
        EXPECT_EQ(graph.AddParameter(false), -1);
        EXPECT_TRUE(graph.Validate(error)) << error;
    }

    TEST_F(ShaderGraphSpec, ReusesTheFreedParameterSlot)
    {
        ShaderGraph graph;
        graph.AddParameter(false);
        graph.AddParameter(false);
        graph.RemoveParameter(0);
        EXPECT_EQ(graph.AddParameter(true), 1);
        EXPECT_EQ(graph.parameters[1].slot, 0);
        graph.parameters[1].slot = 1;
        EXPECT_FALSE(graph.Validate(error));
    }
} // namespace
