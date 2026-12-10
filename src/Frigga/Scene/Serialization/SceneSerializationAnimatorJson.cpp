#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneAnimatorDto &out)
    {
        bool hasModelSource = false;
        SIMDJSON_TRY(ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "modelSource")
            {
                hasModelSource = true;
                return ReadValue(member, out.modelSource);
            }
            if(key == "clipName")          return ReadValue(member, out.clipName);
            if(key == "timeSec")           return ReadValue(member, out.timeSec);
            if(key == "speed")             return ReadValue(member, out.speed);
            if(key == "playing")           return ReadValue(member, out.playing);
            if(key == "loop")              return ReadValue(member, out.loop);
            if(key == "useGpu")            return ReadValue(member, out.useGpu);
            if(key == "previewInEdit")     return ReadValue(member, out.previewInEdit);
            if(key == "useAnimGraph")      return ReadValue(member, out.useAnimGraph);
            if(key == "footstepEventPath") return ReadValue(member, out.footstepEventPath);
            if(key == "routeClipEvents")   return ReadValue(member, out.routeClipEvents);
            if(key == "animGraph")         return ReadValue(member, out.animGraph);
            return simdjson::error_code(simdjson::SUCCESS);
        }));
        return hasModelSource ? simdjson::SUCCESS : simdjson::NO_SUCH_FIELD;
    }

    simdjson::error_code WriteDto(const SceneAnimatorDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("modelSource", dto.modelSource));
        SIMDJSON_TRY(writer.Member("clipName", dto.clipName));
        SIMDJSON_TRY(writer.Member("timeSec", dto.timeSec));
        SIMDJSON_TRY(writer.Member("speed", dto.speed));
        SIMDJSON_TRY(writer.Member("playing", dto.playing));
        SIMDJSON_TRY(writer.Member("loop", dto.loop));
        SIMDJSON_TRY(writer.Member("useGpu", dto.useGpu));
        SIMDJSON_TRY(writer.Member("previewInEdit", dto.previewInEdit));
        SIMDJSON_TRY(writer.Member("useAnimGraph", dto.useAnimGraph));
        SIMDJSON_TRY(writer.Member("footstepEventPath", dto.footstepEventPath));
        SIMDJSON_TRY(writer.Member("routeClipEvents", dto.routeClipEvents));
        SIMDJSON_TRY(writer.Member("animGraph", dto.animGraph));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
