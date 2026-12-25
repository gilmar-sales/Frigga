#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, SceneEntityDto &out)
    {
        bool hasName = false;
        SIMDJSON_TRY(ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "name")
            {
                hasName = true;
                return ReadValue(member, out.name);
            }
            if(key == "transform")      return ReadValue(member, out.transform);
            if(key == "terrainHeights") return ReadValue(member, out.terrainHeights);
            if(key == "terrain") return ReadValue(member, out.terrain);
            if(key == "mesh")           return ReadValue(member, out.mesh);
            if(key == "material")       return ReadValue(member, out.material);
            if(key == "camera")         return ReadValue(member, out.camera);
            if(key == "light")          return ReadValue(member, out.light);
            if(key == "rigidBody")      return ReadValue(member, out.rigidBody);
            if(key == "animator")       return ReadValue(member, out.animator);
            if(key == "audioSource")    return ReadValue(member, out.audioSource);
            if(key == "audioListener")  return ReadValue(member, out.audioListener);
            if(key == "navMeshSurface") return ReadValue(member, out.navMeshSurface);
            if(key == "navAgent") return ReadValue(member, out.navAgent);
            if(key == "navFollow") return ReadValue(member, out.navFollow);
            if(key == "navPatrol") return ReadValue(member, out.navPatrol);
            if(key == "physicsJoint") return ReadValue(member, out.physicsJoint);
            if(key == "billboard")      return ReadValue(member, out.billboard);
            if(key == "particles")      return ReadValue(member, out.particles);
            if(key == "healthBar")      return ReadValue(member, out.healthBar);
            if(key == "billboardText")  return ReadValue(member, out.billboardText);
            if(key == "postProcess")    return ReadValue(member, out.postProcess);
            if(key == "userComponents") return ReadValue(member, out.userComponents);
            if(key == "prefabSource")   return ReadValue(member, out.prefabSource);
            if(key == "editorLayer")    return ReadValue(member, out.editorLayer);
            if(key == "childOf")        return ReadValue(member, out.childOf);
            return simdjson::error_code(simdjson::SUCCESS);
        }));
        return hasName ? simdjson::SUCCESS : simdjson::NO_SUCH_FIELD;
    }

    simdjson::error_code WriteDto(const SceneEntityDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("name", dto.name));
        SIMDJSON_TRY(writer.Member("transform", dto.transform));
        if(dto.terrain) SIMDJSON_TRY(writer.Member("terrain", dto.terrain));
        SIMDJSON_TRY(writer.Member("mesh", dto.mesh));
        SIMDJSON_TRY(writer.Member("material", dto.material));
        SIMDJSON_TRY(writer.Member("camera", dto.camera));
        SIMDJSON_TRY(writer.Member("light", dto.light));
        SIMDJSON_TRY(writer.Member("rigidBody", dto.rigidBody));
        SIMDJSON_TRY(writer.Member("animator", dto.animator));
        SIMDJSON_TRY(writer.Member("audioSource", dto.audioSource));
        SIMDJSON_TRY(writer.Member("audioListener", dto.audioListener));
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
        SIMDJSON_TRY(writer.Member("userComponents", dto.userComponents));
        SIMDJSON_TRY(writer.Member("prefabSource", dto.prefabSource));
        if(dto.editorLayer) SIMDJSON_TRY(writer.Member("editorLayer", dto.editorLayer));
        SIMDJSON_TRY(writer.Member("childOf", dto.childOf));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
