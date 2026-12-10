#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, AnimGraphStateDef &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "name")        return ReadValue(member, out.name);
            if(key == "kind")        return ReadValue(member, out.kind);
            if(key == "clip")        return ReadValue(member, out.clip);
            if(key == "loop")        return ReadValue(member, out.loop);
            if(key == "playbackSpeed") return ReadValue(member, out.playbackSpeed);
            if(key == "blendParam")  return ReadValue(member, out.blendParam);
            if(key == "blendParamY") return ReadValue(member, out.blendParamY);
            if(key == "syncPhase")   return ReadValue(member, out.syncPhase);
            if(key == "blendSamples") return ReadValue(member, out.blendSamples);
            if(key == "editorX")     return ReadValue(member, out.editorX);
            if(key == "editorY")     return ReadValue(member, out.editorY);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const AnimGraphStateDef &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("name", dto.name));
        SIMDJSON_TRY(writer.Member("kind", dto.kind));
        SIMDJSON_TRY(writer.Member("clip", dto.clip));
        SIMDJSON_TRY(writer.Member("loop", dto.loop));
        SIMDJSON_TRY(writer.Member("playbackSpeed", dto.playbackSpeed));
        SIMDJSON_TRY(writer.Member("blendParam", dto.blendParam));
        SIMDJSON_TRY(writer.Member("blendParamY", dto.blendParamY));
        SIMDJSON_TRY(writer.Member("syncPhase", dto.syncPhase));
        SIMDJSON_TRY(writer.Member("blendSamples", dto.blendSamples));
        SIMDJSON_TRY(writer.Member("editorX", dto.editorX));
        SIMDJSON_TRY(writer.Member("editorY", dto.editorY));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
