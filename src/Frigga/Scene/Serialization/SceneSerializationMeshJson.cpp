#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneMeshDto &out)
    {
        return value.get(out);
    }

    simdjson::error_code WriteDto(const SceneMeshDto &dto, std::string &json)
    {
        return simdjson::to_json(dto, json);
    }
}
