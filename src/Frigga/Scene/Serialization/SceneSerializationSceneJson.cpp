#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneDocument &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "version")      return ReadValue(member, out.version);
            if(key == "editorCamera") return ReadValue(member, out.editorCamera);
            if(key == "layers")       return ReadValue(member, out.layers);
            if(key == "entities")     return ReadValue(member, out.entities);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const SceneDocument &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("version", dto.version));
        SIMDJSON_TRY(writer.Member("editorCamera", dto.editorCamera));
        if(dto.layers) SIMDJSON_TRY(writer.Member("layers", dto.layers));
        SIMDJSON_TRY(writer.Member("entities", dto.entities));
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadJson(const simdjson::padded_string &json, SceneDocument &document)
    {
        od::parser parser;
        od::document parsed;
        SIMDJSON_TRY(parser.iterate(json).get(parsed));
        od::value root;
        SIMDJSON_TRY(parsed.get_value().get(root));
        return ReadDto(root, document);
    }

    simdjson::error_code WriteJson(const SceneDocument &document, std::string &json)
    {
        return WriteDto(document, json);
    }
}
