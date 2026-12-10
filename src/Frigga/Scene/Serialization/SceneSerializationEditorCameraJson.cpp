#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneEditorCameraDto &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "transform")  return ReadValue(member, out.transform);
            if(key == "fovDegrees") return ReadValue(member, out.fovDegrees);
            if(key == "nearPlane")  return ReadValue(member, out.nearPlane);
            if(key == "farPlane")   return ReadValue(member, out.farPlane);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const SceneEditorCameraDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("transform", dto.transform));
        SIMDJSON_TRY(writer.Member("fovDegrees", dto.fovDegrees));
        SIMDJSON_TRY(writer.Member("nearPlane", dto.nearPlane));
        SIMDJSON_TRY(writer.Member("farPlane", dto.farPlane));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
