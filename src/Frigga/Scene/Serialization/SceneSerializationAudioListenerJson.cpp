#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneAudioListenerDto &out)
    {
        return value.get(out);
    }

    simdjson::error_code WriteDto(const SceneAudioListenerDto &dto, std::string &json)
    {
        return simdjson::to_json(dto, json);
    }
}
