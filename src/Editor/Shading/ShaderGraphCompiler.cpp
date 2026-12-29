#include "ShaderGraphCompiler.hpp"

#include "ShaderGraph.hpp"

#include <Freya/Asset/ShaderCompiler.hpp>

#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <sstream>
#include <string_view>
#include <utility>

namespace
{
    std::string NodeName(int index)
    {
        return "graphNode" + std::to_string(index);
    }

    void WriteNode(std::ostream &code, const ShaderGraph &graph, int index)
    {
        using Op         = ShaderGraph::Op;
        const auto &node = graph.nodes[index];
        const auto input = [&node](int slot) { return NodeName(node.inputs[slot]); };
        code << "    vec3 " << NodeName(index) << " = ";
        switch(node.op)
        {
        case Op::BaseColor:
            code << "albedoLin";
            break;
        case Op::Roughness:
            code << "vec3(roughness)";
            break;
        case Op::Metalness:
            code << "vec3(metalness)";
            break;
        case Op::Emission:
            code << "SampleEmissive(mat, inTexCoord)";
            break;
        case Op::UV:
            code << "vec3(inTexCoord, 0.0)";
            break;
        case Op::Color:
            code << "vec3(" << node.value[0] << ", " << node.value[1] << ", " << node.value[2]
                 << ")";
            break;
        case Op::Scalar:
            code << "vec3(" << node.value[0] << ")";
            break;
        case Op::Parameter: {
            // A material that overrides the slot sets w; the others keep the graph default.
            const auto &parameter = graph.parameters[node.parameter];
            const auto &v         = parameter.value;
            const auto custom     = "mat.custom[" + std::to_string(parameter.slot) + "]";
            code << "mix(vec3(" << v[0];
            if(parameter.color) code << ", " << v[1] << ", " << v[2];
            code << "), " << custom << (parameter.color ? ".xyz" : ".xxx") << ", step(0.5, "
                 << custom << ".w))";
            break;
        }
        case Op::Global:
            code << "materialGlobals[" << node.parameter << "].xyz";
            break;
        case Op::Add:
            code << input(0) << " + " << input(1);
            break;
        case Op::Multiply:
            code << input(0) << " * " << input(1);
            break;
        case Op::Mix:
            code << "mix(" << input(0) << ", " << input(1) << ", " << input(2) << ")";
            break;
        case Op::OneMinus:
            code << "vec3(1.0) - " << input(0);
            break;
        case Op::Checker:
            code << "vec3(mod(floor(" << input(0) << ".x * " << node.value[0] << ") + floor("
                 << input(0) << ".y * " << node.value[0] << "), 2.0))";
            break;
        }
        code << ";\n";
    }

    bool ApplyGraph(const ShaderGraph &graph, std::string &source)
    {
        constexpr std::string_view albedo =
            "outAlbedo = vec4(albedoLin, float(inMaterialId & 255u) / 255.0);";
        constexpr std::string_view pbr =
            "SamplePbrMaps(mat, inTexCoord, roughness, metalness, ao);";
        constexpr std::string_view emission =
            "SampleEmissive(mat, inTexCoord) * kEmissiveIntensity";
        if(source.find(albedo) == std::string::npos || source.find(pbr) == std::string::npos ||
           source.find(emission) == std::string::npos)
            return false;

        constexpr std::string_view materialInclude = "#include \"Include/material_gpu.inc\"";
        const auto includeAt                       = source.find(materialInclude);
        if(includeAt == std::string::npos) return false;
        source.insert(includeAt + materialInclude.size(),
                      "\n#include \"Include/material_globals.inc\"");

        std::ostringstream code;
        code.imbue(std::locale::classic());
        code << std::scientific << std::setprecision(std::numeric_limits<float>::max_digits10);
        code << '\n';
        for(int index: graph.Order()) WriteNode(code, graph, index);

        // Every node reads the stock values, so apply overrides only after evaluating the graph.
        const auto &[colorNode, roughnessNode, metalnessNode, emissionNode] = graph.outputs;
        if(colorNode >= 0) code << "    albedoLin = " << NodeName(colorNode) << ";\n";
        if(roughnessNode >= 0)
            code << "    roughness = clamp(" << NodeName(roughnessNode)
                 << ".x, kMinRoughness, 1.0);\n";
        if(metalnessNode >= 0)
            code << "    metalness = clamp(" << NodeName(metalnessNode) << ".x, 0.0, 1.0);\n";
        code << "    " << albedo;

        if(emissionNode >= 0)
            source.replace(source.find(emission), emission.size(),
                           NodeName(emissionNode) + " * kEmissiveIntensity");
        const auto albedoStart   = source.find(albedo);
        const auto albedoComment = source.rfind("// A = material ID", albedoStart);
        const auto albedoLine    = source.rfind('\n', albedoStart);
        if(albedoComment != std::string::npos && source.find('\n', albedoComment) == albedoLine)
            source.erase(albedoComment, albedoStart + albedo.size() - albedoComment);
        else
            source.erase(albedoStart, albedo.size());
        source.insert(source.find(pbr) + pbr.size(), code.str());
        return true;
    }
} // namespace

bool CompileShaderGraph(const ShaderGraph &graph, const std::filesystem::path &shaderSources,
                        std::vector<std::uint32_t> &spirv, std::string &error)
{
    error.clear();
    if(!graph.Validate(error)) return false;

    const auto path = shaderSources / "DeferredCompressed/gbuffer.frag";
    std::ifstream file(path);
    if(!file)
    {
        error = "Could not open the G-buffer shader template: " + path.string();
        return false;
    }
    std::string source((std::istreambuf_iterator<char>(file)), {});
    if(!ApplyGraph(graph, source))
    {
        error = "The G-buffer shader template is missing the expected material expressions.";
        return false;
    }

    fra::ShaderCompileOptions options;
    options.stage = fra::ShaderStage::Fragment;
    options.includeDirs.push_back(shaderSources);
    fra::ShaderCompiler compiler;
    auto result = compiler.Compile(source, path.string(), options);
    if(!result)
    {
        error = std::move(result.diagnostics);
        return false;
    }

    spirv = std::move(result.spirv);
    return true;
}
