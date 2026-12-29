#include "ShaderGraph.hpp"

#include <Frigga/Asset/MaterialParameterCollection.hpp>
#include <simdjson.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <type_traits>
#include <utility>

namespace
{
    constexpr std::uint64_t GraphVersion = 1;
    namespace fs                         = std::filesystem;

    bool Fail(std::string &error, std::string message)
    {
        error = std::move(message);
        return false;
    }

    template<class T, std::size_t N>
    bool ReadArray(simdjson::simdjson_result<simdjson::dom::element> field, std::array<T, N> &out)
    {
        simdjson::dom::array values;
        if(field.get_array().get(values) || values.size() != N)
        {
            return false;
        }

        std::size_t index = 0;
        for(auto entry: values)
        {
            if constexpr(std::is_same_v<T, float>)
            {
                double value = 0;
                if(entry.get_double().get(value) || !std::isfinite(value) ||
                   std::abs(value) > std::numeric_limits<float>::max())
                {
                    return false;
                }
                out[index++] = static_cast<float>(value);
            }
            else
            {
                std::int64_t value = 0;
                if(entry.get_int64().get(value) || value < -1 || value >= ShaderGraph::MaxNodes)
                {
                    return false;
                }
                out[index++] = static_cast<int>(value);
            }
        }
        return true;
    }
} // namespace

int ShaderGraph::InputCount(Op op)
{
    switch(op)
    {
    case Op::Add:
    case Op::Multiply:
        return 2;
    case Op::Mix:
        return 3;
    case Op::OneMinus:
    case Op::Checker:
        return 1;
    default:
        return 0;
    }
}

std::vector<int> ShaderGraph::Order() const
{
    std::vector<int> order;
    std::vector<bool> placed(nodes.size());
    const auto ready = [&](int source) {
        return source < 0 || (source < static_cast<int>(nodes.size()) && placed[source]);
    };
    for(bool progressed = true; progressed;)
    {
        progressed = false;
        for(std::size_t index = 0; index < nodes.size(); ++index)
        {
            if(!placed[index] && std::ranges::all_of(nodes[index].inputs, ready))
            {
                placed[index] = progressed = true;
                order.push_back(static_cast<int>(index));
            }
        }
    }
    return order;
}

bool ShaderGraph::Connect(int node, int input, int source)
{
    const int count = static_cast<int>(nodes.size());
    if(node < 0 || node >= count || input < 0 || input >= InputCount(nodes[node].op) ||
       source < -1 || source >= count)
    {
        return false;
    }
    const int previous        = nodes[node].inputs[input];
    nodes[node].inputs[input] = source;
    if(Order().size() != nodes.size())
    {
        nodes[node].inputs[input] = previous;
        return false;
    }
    return true;
}

void ShaderGraph::Remove(int node)
{
    if(node < 0 || node >= static_cast<int>(nodes.size()))
    {
        return;
    }
    nodes.erase(nodes.begin() + node);
    const auto remap = [node](int &source) {
        if(source == node)
        {
            source = -1;
        }
        else if(source > node)
        {
            --source;
        }
    };
    for(auto &other: nodes)
    {
        std::ranges::for_each(other.inputs, remap);
    }
    std::ranges::for_each(outputs, remap);
}

int ShaderGraph::AddParameter(bool color)
{
    if(parameters.size() >= MaxParameters)
    {
        return -1;
    }
    std::string name;
    for(int number = 1;; ++number)
    {
        name = (color ? "Color " : "Scalar ") + std::to_string(number);
        if(std::ranges::find(parameters, name, &Parameter::name) == parameters.end())
        {
            break;
        }
    }
    int slot = 0;
    while(std::ranges::find(parameters, slot, &Parameter::slot) != parameters.end())
    {
        ++slot;
    }
    parameters.push_back({
        std::move(name), color, {1.f, 1.f, 1.f},
          slot
    });
    return static_cast<int>(parameters.size()) - 1;
}

void ShaderGraph::RemoveParameter(int parameter)
{
    if(parameter < 0 || parameter >= static_cast<int>(parameters.size()))
    {
        return;
    }
    const auto removed = parameters[parameter];
    parameters.erase(parameters.begin() + parameter);
    for(auto &node: nodes)
    {
        if(node.op != Op::Parameter)
        {
            continue;
        }
        if(node.parameter == parameter)
        {
            node.op        = removed.color ? Op::Color : Op::Scalar;
            node.value     = removed.value;
            node.parameter = -1;
        }
        else if(node.parameter > parameter)
        {
            --node.parameter;
        }
    }
}

void ShaderGraph::Layout()
{
    constexpr float column = 220.f;
    constexpr float row    = 128.f;
    std::vector<int> depth(nodes.size());
    std::vector<int> used(nodes.size() + 1);
    int columns = 0;
    for(int index: Order())
    {
        for(int source: nodes[index].inputs)
        {
            if(source >= 0)
            {
                depth[index] = std::max(depth[index], depth[source] + 1);
            }
        }
        nodes[index].position = {column * depth[index], row * used[depth[index]]++};
        columns               = std::max(columns, depth[index] + 1);
    }
    outputPosition = {column * columns, 0.f};
}

bool ShaderGraph::Validate(std::string &error) const
{
    error.clear();
    if(nodes.size() > MaxNodes)
    {
        return Fail(error, "Shader graph exceeds the node limit");
    }

    for(std::size_t index = 0; index < nodes.size(); ++index)
    {
        const auto &node = nodes[index];
        const auto label = "Shader graph node " + std::to_string(index + 1);
        if(node.op > Op::Global)
        {
            return Fail(error, label + " has an unknown operation");
        }
        for(float value: node.value)
        {
            if(!std::isfinite(value))
            {
                return Fail(error, label + " has a non-finite value");
            }
        }

        if(node.op == Op::Parameter &&
           (node.parameter < 0 || node.parameter >= static_cast<int>(parameters.size())))
        {
            return Fail(error, label + " reads a missing parameter");
        }

        if(node.op == Op::Global &&
           (node.parameter < 0 || node.parameter >= fg::MaterialParameterCollection::MaxParameters))
        {
            return Fail(error, label + " reads an invalid global slot");
        }

        const auto required = static_cast<std::size_t>(InputCount(node.op));
        for(std::size_t input = 0; input < node.inputs.size(); ++input)
        {
            const int source = node.inputs[input];
            const bool valid = input < required
                                   ? source >= 0 && source < static_cast<int>(nodes.size())
                                   : source == -1;
            if(!valid)
            {
                return Fail(error, label + " has an invalid input " + std::to_string(input + 1));
            }
        }
    }

    if(parameters.size() > MaxParameters)
    {
        return Fail(error, "Shader graph exceeds the parameter limit");
    }
    for(auto it = parameters.begin(); it != parameters.end(); ++it)
    {
        if(it->name.empty() ||
           std::ranges::find(parameters.begin(), it, it->name, &Parameter::name) != it)
        {
            return Fail(error, "Parameter names must be unique and not empty");
        }
        if(it->slot < 0 || it->slot >= MaxParameters ||
           std::ranges::find(parameters.begin(), it, it->slot, &Parameter::slot) != it)
        {
            return Fail(error, "Parameter " + it->name + " has an invalid slot");
        }
        if(!std::ranges::all_of(it->value, [](float v) { return std::isfinite(v); }))
        {
            return Fail(error, "Parameter " + it->name + " has a non-finite value");
        }
    }

    if(Order().size() != nodes.size())
    {
        return Fail(error, "Shader graph has a cycle");
    }
    if(!std::ranges::all_of(outputPosition, [](float v) { return std::isfinite(v); }) ||
       !std::ranges::all_of(nodes, [](const Node &node) {
           return std::isfinite(node.position[0]) && std::isfinite(node.position[1]);
       }))
    {
        return Fail(error, "Shader graph has a non-finite position");
    }

    for(int source: outputs)
    {
        if(source < -1 || source >= static_cast<int>(nodes.size()))
        {
            return Fail(error, "Shader graph has an invalid output source");
        }
    }
    return true;
}

bool ShaderGraph::Save(const fs::path &path, std::string &error) const
{
    if(!Validate(error))
    {
        return false;
    }

    simdjson::builder::string_builder builder;
    builder.start_object();
    builder.append_key_value("version", GraphVersion);
    builder.append_comma();
    builder.append_key_value("outputs", outputs);
    builder.append_raw(",\"parameters\":[");
    for(std::size_t index = 0; index < parameters.size(); ++index)
    {
        if(index != 0)
        {
            builder.append_comma();
        }
        const auto &parameter = parameters[index];
        builder.start_object();
        builder.append_key_value("name", parameter.name);
        builder.append_comma();
        builder.append_key_value("color", parameter.color);
        builder.append_comma();
        builder.append_key_value("slot", parameter.slot);
        builder.append_comma();
        builder.append_raw("\"value\":[");
        for(std::size_t channel = 0; channel < parameter.value.size(); ++channel)
        {
            if(channel != 0)
            {
                builder.append_comma();
            }
            builder.append(static_cast<double>(parameter.value[channel]));
        }
        builder.end_array();
        builder.end_object();
    }
    builder.end_array();
    builder.append_raw(",\"outputPosition\":[");
    builder.append(static_cast<double>(outputPosition[0]));
    builder.append_comma();
    builder.append(static_cast<double>(outputPosition[1]));
    builder.append_raw("],\"nodes\":[");
    for(std::size_t index = 0; index < nodes.size(); ++index)
    {
        if(index != 0)
        {
            builder.append_comma();
        }
        const auto &node = nodes[index];
        builder.start_object();
        builder.append_key_value("op", static_cast<std::uint32_t>(node.op));
        builder.append_comma();
        builder.append_raw("\"value\":[");
        for(std::size_t channel = 0; channel < node.value.size(); ++channel)
        {
            if(channel != 0)
            {
                builder.append_comma();
            }
            builder.append(static_cast<double>(node.value[channel]));
        }
        builder.end_array();
        builder.append_comma();
        builder.append_key_value("inputs", node.inputs);
        builder.append_comma();
        builder.append_key_value("parameter", node.parameter);
        builder.append_raw(",\"position\":[");
        builder.append(static_cast<double>(node.position[0]));
        builder.append_comma();
        builder.append(static_cast<double>(node.position[1]));
        builder.end_array();
        builder.end_object();
    }
    builder.end_array();
    builder.end_object();

    std::string_view json;
    if(builder.view().get(json))
    {
        return Fail(error, "Unable to serialize shader graph");
    }

    // Reserve a private staging directory beside the target for concurrent saves.
    std::random_device random;
    const auto staging = path.parent_path() / (".shader-graph-" + std::to_string(random()) + "-" +
                                               std::to_string(random()));
    std::error_code ec;
    if(!fs::create_directory(staging, ec))
    {
        return Fail(error, "Unable to create shader graph staging directory: " + ec.message());
    }

    const auto temporary = staging / "graph.json";
    std::ofstream file(temporary, std::ios::binary);
    file.write(json.data(), static_cast<std::streamsize>(json.size()));
    file.close();
    if(file)
    {
        fs::rename(temporary, path, ec);
        if(ec)
        {
            error = "Unable to replace shader graph: " + ec.message();
        }
    }
    else
    {
        error = "Unable to write shader graph: " + path.string();
    }

    fs::remove_all(staging, ec);
    return error.empty();
}

bool ShaderGraph::Load(const fs::path &path, std::string &error)
{
    std::ifstream file(path, std::ios::binary);
    if(!file)
    {
        return Fail(error, "Unable to open shader graph: " + path.string());
    }

    const std::string json(std::istreambuf_iterator<char>(file), {});
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if(const auto status = parser.parse(json).get(root); status)
    {
        return Fail(error,
                    std::string("Unable to read shader graph: ") + simdjson::error_message(status));
    }

    std::uint64_t version = 0;
    if(root["version"].get_uint64().get(version) || version != GraphVersion)
    {
        return Fail(error, "Unsupported shader graph version");
    }

    ShaderGraph loaded;
    simdjson::dom::array nodes;
    if(root["nodes"].get_array().get(nodes) || nodes.size() > MaxNodes ||
       !ReadArray(root["outputs"], loaded.outputs))
    {
        return Fail(error, "Invalid shader graph nodes or outputs");
    }

    // Documents written before the canvas carry no positions.
    bool placed = ReadArray(root["outputPosition"], loaded.outputPosition);
    loaded.nodes.reserve(nodes.size());

    // Optional: documents written before the Blackboard have none.
    simdjson::dom::array parameters;
    if(!root["parameters"].get_array().get(parameters))
    {
        for(auto entry: parameters)
        {
            Parameter parameter;
            std::string_view name;
            if(loaded.parameters.size() >= MaxParameters || entry["name"].get_string().get(name) ||
               entry["color"].get_bool().get(parameter.color) ||
               !ReadArray(entry["value"], parameter.value))
            {
                return Fail(error, "Invalid shader graph parameter");
            }
            parameter.name    = name;
            std::int64_t slot = static_cast<std::int64_t>(loaded.parameters.size());
            if(!entry["slot"].get_int64().get(slot) && (slot < 0 || slot >= MaxParameters))
            {
                return Fail(error, "Invalid shader graph parameter slot");
            }
            parameter.slot = static_cast<int>(slot);
            loaded.parameters.push_back(std::move(parameter));
        }
    }
    for(auto entry: nodes)
    {
        Node node;
        std::uint64_t op = 0;
        if(entry["op"].get_uint64().get(op) || op > static_cast<std::uint64_t>(Op::Global) ||
           !ReadArray(entry["value"], node.value) || !ReadArray(entry["inputs"], node.inputs))
        {
            return Fail(error,
                        "Invalid shader graph node " + std::to_string(loaded.nodes.size() + 1));
        }
        node.op                = static_cast<Op>(op);
        std::int64_t parameter = -1;
        if(!entry["parameter"].get_int64().get(parameter) && parameter >= 0 &&
           parameter < fg::MaterialParameterCollection::MaxParameters)
        {
            node.parameter = static_cast<int>(parameter);
        }
        placed &= ReadArray(entry["position"], node.position);
        loaded.nodes.push_back(node);
    }

    if(!loaded.Validate(error))
    {
        return false;
    }
    if(!placed)
    {
        loaded.Layout();
    }
    *this = std::move(loaded);
    return true;
}
