#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneUserComponentDto &out)
    {
        bool hasTypeId = false;
        SIMDJSON_TRY(ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "typeId")
            {
                hasTypeId = true;
                return ReadValue(member, out.typeId);
            }
            if(key == "properties") return ReadValue(member, out.properties);
            return simdjson::error_code(simdjson::SUCCESS);
        }));
        return hasTypeId ? simdjson::SUCCESS : simdjson::NO_SUCH_FIELD;
    }

    simdjson::error_code WriteDto(const SceneUserComponentDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("typeId", dto.typeId));
        SIMDJSON_TRY(writer.Member("properties", dto.properties));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
