#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, AnimGraphDefinition &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "entry")       return ReadValue(member, out.entry);
            if(key == "params")      return ReadValue(member, out.params);
            if(key == "states")      return ReadValue(member, out.states);
            if(key == "transitions") return ReadValue(member, out.transitions);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const AnimGraphDefinition &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("entry", dto.entry));
        SIMDJSON_TRY(writer.Member("params", dto.params));
        SIMDJSON_TRY(writer.Member("states", dto.states));
        SIMDJSON_TRY(writer.Member("transitions", dto.transitions));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
