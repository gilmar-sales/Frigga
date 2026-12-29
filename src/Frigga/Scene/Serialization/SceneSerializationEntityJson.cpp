#include "SceneSerializationJson.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    // Written by hand so that an absent sidecar name, data or foliage is left out of the JSON
    // rather than written as null or an empty value.
    simdjson::error_code ReadDto(od::value &value, SceneTerrainDto &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "file")         return ReadValue(member, out.file);
            if(key == "data")         return ReadValue(member, out.data);
            if(key == "layers")       return ReadValue(member, out.layers);
            if(key == "foliageTypes") return ReadValue(member, out.foliageTypes);
            if(key == "foliage")      return ReadValue(member, out.foliage);
            if(key == "splines")      return ReadValue(member, out.splines);
            if(key == "antiTiling")   return ReadValue(member, out.antiTiling);
            if(key == "macroVariation") return ReadValue(member, out.macroVariation);
            if(key == "castShadows")  return ReadValue(member, out.castShadows);
            if(key == "collision")    return ReadValue(member, out.collision);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const SceneTerrainDto &dto, std::string &json)
    {
        json.clear();
        ObjectWriter writer(json);
        SIMDJSON_TRY(writer.Member("file", dto.file));
        if(!dto.data.empty()) SIMDJSON_TRY(writer.Member("data", dto.data));
        SIMDJSON_TRY(writer.Member("layers", dto.layers));
        SIMDJSON_TRY(writer.Member("foliageTypes", dto.foliageTypes));
        if(!dto.foliage.empty()) SIMDJSON_TRY(writer.Member("foliage", dto.foliage));
        SIMDJSON_TRY(writer.Member("splines", dto.splines));
        SIMDJSON_TRY(writer.Member("antiTiling", dto.antiTiling));
        SIMDJSON_TRY(writer.Member("macroVariation", dto.macroVariation));
        SIMDJSON_TRY(writer.Member("castShadows", dto.castShadows));
        SIMDJSON_TRY(writer.Member("collision", dto.collision));
        writer.Close();
        return simdjson::SUCCESS;
    }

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
            if(key == "materialRef")    return ReadValue(member, out.materialRef);
            if(key == "camera")         return ReadValue(member, out.camera);
            if(key == "light")          return ReadValue(member, out.light);
            if(key == "rigidBody")      return ReadValue(member, out.rigidBody);
            if(key == "rigidBodyRef")   return ReadValue(member, out.rigidBodyRef);
            if(key == "animator")       return ReadValue(member, out.animator);
            if(key == "audioSource")    return ReadValue(member, out.audioSource);
            if(key == "audioListener")  return ReadValue(member, out.audioListener);
            if(key == "navMeshSurface") return ReadValue(member, out.navMeshSurface);
            if(key == "navAgent") return ReadValue(member, out.navAgent);
            if(key == "navFollow") return ReadValue(member, out.navFollow);
            if(key == "navPatrol") return ReadValue(member, out.navPatrol);
            if(key == "physicsJoint") return ReadValue(member, out.physicsJoint);
            if(key == "character")    return ReadValue(member, out.character);
            if(key == "billboard")      return ReadValue(member, out.billboard);
            if(key == "particles")      return ReadValue(member, out.particles);
            if(key == "healthBar")      return ReadValue(member, out.healthBar);
            if(key == "billboardText")  return ReadValue(member, out.billboardText);
            if(key == "postProcess")    return ReadValue(member, out.postProcess);
            if(key == "userComponents") return ReadValue(member, out.userComponents);
            if(key == "userComponentsRef") return ReadValue(member, out.userComponentsRef);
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
        SIMDJSON_TRY(writer.Member("materialRef", dto.materialRef));
        SIMDJSON_TRY(writer.Member("camera", dto.camera));
        SIMDJSON_TRY(writer.Member("light", dto.light));
        SIMDJSON_TRY(writer.Member("rigidBody", dto.rigidBody));
        SIMDJSON_TRY(writer.Member("rigidBodyRef", dto.rigidBodyRef));
        SIMDJSON_TRY(writer.Member("animator", dto.animator));
        SIMDJSON_TRY(writer.Member("audioSource", dto.audioSource));
        SIMDJSON_TRY(writer.Member("audioListener", dto.audioListener));
        SIMDJSON_TRY(writer.Member("navMeshSurface", dto.navMeshSurface));
        SIMDJSON_TRY(writer.Member("navAgent", dto.navAgent));
        SIMDJSON_TRY(writer.Member("navFollow", dto.navFollow));
        SIMDJSON_TRY(writer.Member("navPatrol", dto.navPatrol));
        SIMDJSON_TRY(writer.Member("physicsJoint", dto.physicsJoint));
        SIMDJSON_TRY(writer.Member("character", dto.character));
        SIMDJSON_TRY(writer.Member("billboard", dto.billboard));
        SIMDJSON_TRY(writer.Member("particles", dto.particles));
        SIMDJSON_TRY(writer.Member("healthBar", dto.healthBar));
        SIMDJSON_TRY(writer.Member("billboardText", dto.billboardText));
        SIMDJSON_TRY(writer.Member("postProcess", dto.postProcess));
        SIMDJSON_TRY(writer.Member("userComponents", dto.userComponents));
        SIMDJSON_TRY(writer.Member("userComponentsRef", dto.userComponentsRef));
        SIMDJSON_TRY(writer.Member("prefabSource", dto.prefabSource));
        if(dto.editorLayer) SIMDJSON_TRY(writer.Member("editorLayer", dto.editorLayer));
        SIMDJSON_TRY(writer.Member("childOf", dto.childOf));
        writer.Close();
        return simdjson::SUCCESS;
    }
}
