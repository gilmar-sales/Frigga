#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, PrefabDocument &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "version")  return ReadValue(member, out.version);
            if(key == "entities") return ReadValue(member, out.entities);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const PrefabDocument &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("version", dto.version));
        SIMDJSON_TRY(writer.Member("entities", dto.entities));
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadJson(const simdjson::padded_string &json, PrefabDocument &document)
    {
        od::parser parser;
        od::document parsed;
        SIMDJSON_TRY(parser.iterate(json).get(parsed));
        od::value root;
        SIMDJSON_TRY(parsed.get_value().get(root));
        SIMDJSON_TRY(ReadDto(root, document));
        if(document.version < kMappedFactorsSceneVersion)
        {
            for(auto &entity: document.entities)
            {
                if(entity.material)
                    DropUnmappedFactors(*entity.material);
            }
        }
        return simdjson::SUCCESS;
    }

    simdjson::error_code WriteJson(const PrefabDocument &document, std::string &json)
    {
        return WriteDto(document, json);
    }
}
