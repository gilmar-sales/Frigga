#include <Frigga/Asset/MaterialParameterCollection.hpp>

#include <simdjson.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        bool Fail(std::string &error, std::string message)
        {
            error = std::move(message);
            return false;
        }
    } // namespace

    int MaterialParameterCollection::Add(bool color)
    {
        if(parameters.size() >= MaxParameters)
        {
            return -1;
        }
        std::string name;
        for(int number = 1;; ++number)
        {
            name = (color ? "Color " : "Scalar ") + std::to_string(number);
            if(!Find(name))
            {
                break;
            }
        }
        int slot = 0;
        while(FindSlot(slot))
        {
            ++slot;
        }
        parameters.push_back({
            std::move(name), color, {1.f, 1.f, 1.f},
              slot
        });
        return static_cast<int>(parameters.size()) - 1;
    }

    void MaterialParameterCollection::Remove(int index)
    {
        if(index >= 0 && index < static_cast<int>(parameters.size()))
        {
            parameters.erase(parameters.begin() + index);
        }
    }

    const MaterialParameterCollection::Parameter *MaterialParameterCollection::Find(
        std::string_view name) const
    {
        const auto it = std::ranges::find(parameters, name, &Parameter::name);
        return it == parameters.end() ? nullptr : &*it;
    }

    const MaterialParameterCollection::Parameter *MaterialParameterCollection::FindSlot(
        int slot) const
    {
        const auto it = std::ranges::find(parameters, slot, &Parameter::slot);
        return it == parameters.end() ? nullptr : &*it;
    }

    bool MaterialParameterCollection::Validate(std::string &error) const
    {
        error.clear();
        if(parameters.size() > MaxParameters)
        {
            return Fail(error, "Too many global parameters");
        }
        for(const auto &parameter: parameters)
        {
            if(parameter.name.empty() || Find(parameter.name) != &parameter)
            {
                return Fail(error, "Global parameter names must be unique and not empty");
            }
            if(parameter.slot < 0 || parameter.slot >= MaxParameters ||
               FindSlot(parameter.slot) != &parameter)
            {
                return Fail(error, "Global parameter " + parameter.name + " has an invalid slot");
            }
            if(!std::ranges::all_of(parameter.value, [](float v) { return std::isfinite(v); }))
            {
                return Fail(error, "Global parameter " + parameter.name + " is not finite");
            }
        }
        return true;
    }

    bool MaterialParameterCollection::Save(const std::filesystem::path &path,
                                           std::string &error) const
    {
        if(!Validate(error))
        {
            return false;
        }
        simdjson::builder::string_builder builder;
        builder.append_raw("{\"version\":1,\"parameters\":[");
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
            builder.append_raw(",\"value\":[");
            for(std::size_t channel = 0; channel < parameter.value.size(); ++channel)
            {
                if(channel != 0)
                {
                    builder.append_comma();
                }
                builder.append(static_cast<double>(parameter.value[channel]));
            }
            builder.append_raw("]}");
        }
        builder.append_raw("]}");

        std::string_view json;
        if(builder.view().get(json))
        {
            return Fail(error, "Unable to serialize the global parameters");
        }
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        auto staging = path;
        staging += ".tmp";
        std::ofstream file(staging, std::ios::binary);
        file.write(json.data(), static_cast<std::streamsize>(json.size()));
        file.close();
        if(!file)
        {
            return Fail(error, "Unable to write " + path.string());
        }
        std::filesystem::rename(staging, path, ec);
        if(ec)
        {
            return Fail(error, "Unable to replace " + path.string() + ": " + ec.message());
        }
        return true;
    }

    bool MaterialParameterCollection::Load(const std::filesystem::path &path, std::string &error)
    {
        std::ifstream file(path, std::ios::binary);
        if(!file)
        {
            return Fail(error, "Unable to open " + path.string());
        }
        const std::string json(std::istreambuf_iterator<char>(file), {});
        simdjson::dom::parser parser;
        simdjson::dom::element root;
        std::uint64_t version = 0;
        simdjson::dom::array entries;
        if(parser.parse(json).get(root) || root["version"].get_uint64().get(version) ||
           version != 1 || root["parameters"].get_array().get(entries))
        {
            return Fail(error, "Invalid or unsupported global parameters file");
        }

        MaterialParameterCollection loaded;
        for(auto entry: entries)
        {
            Parameter parameter;
            std::string_view name;
            std::int64_t slot = 0;
            simdjson::dom::array values;
            if(entry["name"].get_string().get(name) ||
               entry["color"].get_bool().get(parameter.color) ||
               entry["slot"].get_int64().get(slot) || slot < 0 || slot >= MaxParameters ||
               entry["value"].get_array().get(values) || values.size() != parameter.value.size())
            {
                return Fail(error, "Invalid global parameter");
            }
            std::size_t channel = 0;
            for(auto item: values)
            {
                double number = 0;
                if(item.get_double().get(number))
                {
                    return Fail(error, "Invalid global parameter value");
                }
                parameter.value[channel++] = static_cast<float>(number);
            }
            parameter.name = name;
            parameter.slot = static_cast<int>(slot);
            loaded.parameters.push_back(std::move(parameter));
        }
        if(!loaded.Validate(error))
        {
            return false;
        }
        *this = std::move(loaded);
        return true;
    }
} // namespace FRIGGA_NAMESPACE
