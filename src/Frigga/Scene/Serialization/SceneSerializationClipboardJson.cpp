#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, ComponentClipboardDocument &out)
    {
        bool hasKind = false;
        SIMDJSON_TRY(ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "kind")
            {
                hasKind = true;
                return ReadValue(member, out.kind);
            }
            if(key == "version")       return ReadValue(member, out.version);
            if(key == "userTypeId")    return ReadValue(member, out.userTypeId);
            if(key == "transform")     return ReadValue(member, out.transform);
            if(key == "camera")        return ReadValue(member, out.camera);
            if(key == "light")         return ReadValue(member, out.light);
            if(key == "mesh")          return ReadValue(member, out.mesh);
            if(key == "material")      return ReadValue(member, out.material);
            if(key == "rigidBody")     return ReadValue(member, out.rigidBody);
            if(key == "animator")      return ReadValue(member, out.animator);
            if(key == "audioSource")   return ReadValue(member, out.audioSource);
            if(key == "audioListener") return ReadValue(member, out.audioListener);
            if(key == "audioZone") return ReadValue(member, out.audioZone);
            if(key == "navMeshSurface") return ReadValue(member, out.navMeshSurface);
            if(key == "navAgent") return ReadValue(member, out.navAgent);
            if(key == "navFollow") return ReadValue(member, out.navFollow);
            if(key == "navPatrol") return ReadValue(member, out.navPatrol);
            if(key == "physicsJoint") return ReadValue(member, out.physicsJoint);
            if(key == "billboard")     return ReadValue(member, out.billboard);
            if(key == "particles")     return ReadValue(member, out.particles);
            if(key == "healthBar")     return ReadValue(member, out.healthBar);
            if(key == "billboardText") return ReadValue(member, out.billboardText);
            if(key == "postProcess")   return ReadValue(member, out.postProcess);
            if(key == "userComponent") return ReadValue(member, out.userComponent);
            return simdjson::error_code(simdjson::SUCCESS);
        }));
        return hasKind ? simdjson::SUCCESS : simdjson::NO_SUCH_FIELD;
    }

    simdjson::error_code WriteDto(const ComponentClipboardDocument &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("version", dto.version));
        SIMDJSON_TRY(writer.Member("kind", dto.kind));
        SIMDJSON_TRY(writer.Member("userTypeId", dto.userTypeId));
        SIMDJSON_TRY(writer.Member("transform", dto.transform));
        SIMDJSON_TRY(writer.Member("camera", dto.camera));
        SIMDJSON_TRY(writer.Member("light", dto.light));
        SIMDJSON_TRY(writer.Member("mesh", dto.mesh));
        SIMDJSON_TRY(writer.Member("material", dto.material));
        SIMDJSON_TRY(writer.Member("rigidBody", dto.rigidBody));
        SIMDJSON_TRY(writer.Member("animator", dto.animator));
        SIMDJSON_TRY(writer.Member("audioSource", dto.audioSource));
        SIMDJSON_TRY(writer.Member("audioListener", dto.audioListener));
        SIMDJSON_TRY(writer.Member("audioZone", dto.audioZone));
        SIMDJSON_TRY(writer.Member("navMeshSurface", dto.navMeshSurface));
        SIMDJSON_TRY(writer.Member("navAgent", dto.navAgent));
        SIMDJSON_TRY(writer.Member("navFollow", dto.navFollow));
        SIMDJSON_TRY(writer.Member("navPatrol", dto.navPatrol));
        SIMDJSON_TRY(writer.Member("physicsJoint", dto.physicsJoint));
        SIMDJSON_TRY(writer.Member("billboard", dto.billboard));
        SIMDJSON_TRY(writer.Member("particles", dto.particles));
        SIMDJSON_TRY(writer.Member("healthBar", dto.healthBar));
        SIMDJSON_TRY(writer.Member("billboardText", dto.billboardText));
        SIMDJSON_TRY(writer.Member("postProcess", dto.postProcess));
        SIMDJSON_TRY(writer.Member("userComponent", dto.userComponent));
        writer.Close();
        return simdjson::SUCCESS;
    }

    simdjson::error_code ReadJson(const simdjson::padded_string &json,
                                  ComponentClipboardDocument    &document)
    {
        od::parser parser;
        od::document parsed;
        SIMDJSON_TRY(parser.iterate(json).get(parsed));
        od::value root;
        SIMDJSON_TRY(parsed.get_value().get(root));
        SIMDJSON_TRY(ReadDto(root, document));
        if(document.version < 2 && document.material)
        {
            DropUnmappedFactors(*document.material);
        }
        return simdjson::SUCCESS;
    }

    simdjson::error_code WriteJson(const ComponentClipboardDocument &document, std::string &json)
    {
        return WriteDto(document, json);
    }
}
