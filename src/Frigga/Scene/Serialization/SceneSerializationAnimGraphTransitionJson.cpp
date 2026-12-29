#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, AnimGraphConditionDef &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "kind")      return ReadValue(member, out.kind);
            if(key == "param")     return ReadValue(member, out.param);
            if(key == "threshold") return ReadValue(member, out.threshold);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const AnimGraphConditionDef &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("kind", dto.kind));
        SIMDJSON_TRY(writer.Member("param", dto.param));
        SIMDJSON_TRY(writer.Member("threshold", dto.threshold));
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadDto(od::value &value, AnimGraphTransitionDef &out)
    {
        // Scene v19 and older: one condition, written on the transition itself.
        AnimGraphConditionDef legacy;
        bool hasLegacy     = false;
        bool hasConditions = false;
        SIMDJSON_TRY(ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "from")          return ReadValue(member, out.from);
            if(key == "to")            return ReadValue(member, out.to);
            if(key == "conditions")
            {
                hasConditions = true;
                return ReadValue(member, out.conditions);
            }
            if(key == "hasExitTime")   return ReadValue(member, out.hasExitTime);
            if(key == "exitTime")      return ReadValue(member, out.exitTime);
            if(key == "blendDuration") return ReadValue(member, out.blendDuration);
            if(key == "conditionKind")
            {
                hasLegacy = true;
                return ReadValue(member, legacy.kind);
            }
            if(key == "param")
            {
                hasLegacy = true;
                return ReadValue(member, legacy.param);
            }
            if(key == "threshold")
            {
                hasLegacy = true;
                return ReadValue(member, legacy.threshold);
            }
            return simdjson::error_code(simdjson::SUCCESS);
        }));
        if(hasLegacy && !hasConditions)
        {
            out.conditions = {std::move(legacy)};
        }
        return simdjson::SUCCESS;
    }

    simdjson::error_code WriteDto(const AnimGraphTransitionDef &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("from", dto.from));
        SIMDJSON_TRY(writer.Member("to", dto.to));
        SIMDJSON_TRY(writer.Member("conditions", dto.conditions));
        SIMDJSON_TRY(writer.Member("hasExitTime", dto.hasExitTime));
        SIMDJSON_TRY(writer.Member("exitTime", dto.exitTime));
        SIMDJSON_TRY(writer.Member("blendDuration", dto.blendDuration));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
