#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct ShaderGraph;

bool CompileShaderGraph(const ShaderGraph &graph, const std::filesystem::path &shaderSources,
                        std::vector<std::uint32_t> &spirv, std::string &error);
