#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct ShaderGraph
{
    enum class Op : std::uint32_t
    {
        BaseColor,
        Roughness,
        Metalness,
        Emission,
        UV,
        Color,
        Scalar,
        Add,
        Multiply,
        Mix,
        OneMinus,
        Checker,
        Parameter,
        Global
    };

    struct Node
    {
        Op op = Op::Color;
        std::array<float, 3> value{1.f, 1.f, 1.f};
        std::array<int, 3> inputs{-1, -1, -1};
        // Canvas position in pixels at 100% display scale.
        std::array<float, 2> position{};
        // Blackboard index for Op::Parameter, global slot for Op::Global.
        int parameter = -1;
    };

    /// A named Blackboard value. Scalars use the first channel.
    struct Parameter
    {
        std::string name;
        bool color = false;
        std::array<float, 3> value{1.f, 1.f, 1.f};
        // Index into the material's custom values. Stays put when other parameters go.
        int slot = 0;
    };

    static constexpr int MaxNodes      = 64;
    static constexpr int MaxParameters = 8;
    std::vector<Parameter> parameters;
    std::vector<Node> nodes;
    // Source node indices for base color, roughness, metalness and emission. -1 keeps stock PBR.
    std::array<int, 4> outputs{-1, -1, -1, -1};

    std::array<float, 2> outputPosition{440.f, 0.f};

    static int InputCount(Op op);
    /// Node indices with every source ahead of its consumers. Shorter than nodes on a cycle.
    std::vector<int> Order() const;
    /// Sets an input, or clears it with -1. Refuses links that would close a cycle.
    bool Connect(int node, int input, int source);
    void Remove(int node);
    /// Adds a parameter under an unused name. Returns its index, or -1 when full.
    int AddParameter(bool color);
    /// Nodes reading the parameter keep its value as constants.
    void RemoveParameter(int parameter);
    /// Places the nodes in columns by dependency depth.
    void Layout();
    bool Validate(std::string &error) const;
    bool Save(const std::filesystem::path &path, std::string &error) const;
    bool Load(const std::filesystem::path &path, std::string &error);
};
