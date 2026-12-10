#include "SceneSerializationData.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadJson(const simdjson::padded_string &json, PrefabDocument &document)
    {
        return simdjson::from(json).get(document);
    }

    simdjson::error_code WriteJson(const PrefabDocument &document, std::string &json)
    {
        return simdjson::to_json(document, json);
    }
}
