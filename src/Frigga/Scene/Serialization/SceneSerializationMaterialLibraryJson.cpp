#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneMaterialLibraryEntryDto &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "name")     return ReadValue(member, out.name);
            if(key == "guid")     return ReadValue(member, out.guid);
            if(key == "modelSource") return ReadValue(member, out.modelSource);
            if(key == "parentGuid") return ReadValue(member, out.parentGuid);
            if(key == "overrides") return ReadValue(member, out.overrides);
            if(key == "material") return ReadValue(member, out.material);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const SceneMaterialLibraryEntryDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("name", dto.name));
        SIMDJSON_TRY(writer.Member("guid", dto.guid));
        SIMDJSON_TRY(writer.Member("material", dto.material));
        if(!dto.modelSource.empty())
        {
            SIMDJSON_TRY(writer.Member("modelSource", dto.modelSource));
        }
        if(!dto.parentGuid.empty())
        {
            SIMDJSON_TRY(writer.Member("parentGuid", dto.parentGuid));
            SIMDJSON_TRY(writer.Member("overrides", dto.overrides));
        }
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadDto(od::value &value, SceneMaterialLibraryDto &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "version")   return ReadValue(member, out.version);
            if(key == "materials") return ReadValue(member, out.materials);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const SceneMaterialLibraryDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("version", dto.version));
        SIMDJSON_TRY(writer.Member("materials", dto.materials));
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadJson(const simdjson::padded_string &json,
                                  SceneMaterialLibraryDto &document)
    {
        od::parser parser;
        od::document parsed;
        SIMDJSON_TRY(parser.iterate(json).get(parsed));
        od::value root;
        SIMDJSON_TRY(parsed.get_value().get(root));
        return ReadDto(root, document);
    }

    simdjson::error_code WriteJson(const SceneMaterialLibraryDto &document, std::string &json)
    {
        return WriteDto(document, json);
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
