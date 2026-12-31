#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneUserComponentListDto &out)
    {
        return ReadValue(value, out.components);
    }

    simdjson::error_code WriteDto(const SceneUserComponentListDto &dto, std::string &json)
    {
        json.clear();
        return AppendValue(json, dto.components);
    }

    simdjson::error_code ReadDto(od::value &value, SceneSharedDto &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "materials")      return ReadValue(member, out.materials);
            if(key == "rigidBodies")    return ReadValue(member, out.rigidBodies);
            if(key == "userComponents") return ReadValue(member, out.userComponents);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const SceneSharedDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        if(!dto.materials.empty()) SIMDJSON_TRY(writer.Member("materials", dto.materials));
        if(!dto.rigidBodies.empty()) SIMDJSON_TRY(writer.Member("rigidBodies", dto.rigidBodies));
        if(!dto.userComponents.empty())
            SIMDJSON_TRY(writer.Member("userComponents", dto.userComponents));
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadDto(od::value &value, SceneDocument &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "version")      return ReadValue(member, out.version);
            if(key == "editorCamera") return ReadValue(member, out.editorCamera);
            if(key == "layers")       return ReadValue(member, out.layers);
            if(key == "shared")       return ReadValue(member, out.shared);
            if(key == "entities")     return ReadValue(member, out.entities);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const SceneDocument &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("version", dto.version));
        SIMDJSON_TRY(writer.Member("editorCamera", dto.editorCamera));
        if(dto.layers) SIMDJSON_TRY(writer.Member("layers", dto.layers));
        SIMDJSON_TRY(writer.Member("shared", dto.shared));
        SIMDJSON_TRY(writer.Member("entities", dto.entities));
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadJson(const simdjson::padded_string &json, SceneDocument &document)
    {
        od::parser parser;
        od::document parsed;
        SIMDJSON_TRY(parser.iterate(json).get(parsed));
        od::value root;
        SIMDJSON_TRY(parsed.get_value().get(root));
        SIMDJSON_TRY(ReadDto(root, document));
        if(document.version < kMappedFactorsSceneVersion)
        {
            if(document.shared)
            {
                for(auto &material: document.shared->materials)
                    DropUnmappedFactors(material);
            }
            for(auto &entity: document.entities)
            {
                if(entity.material)
                    DropUnmappedFactors(*entity.material);
            }
        }
        return simdjson::SUCCESS;
    }

    simdjson::error_code WriteJson(const SceneDocument &document, std::string &json)
    {
        return WriteDto(document, json);
    }
}
