#pragma once

#include "SceneSerializationData.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

/// Explicit field-by-field JSON layer for scene/prefab/clipboard documents.
///
/// Flat DTOs (strings, scalars, optionals and scalar collections) use simdjson static reflection,
/// each in its own `SceneSerialization<Name>Json.cpp`, so the reflection instantiations stay out
/// of every other translation unit. DTOs that hold nested user-defined types are read and written
/// manually through the helpers below and never reflect over the nested object graph.
namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    namespace od = simdjson::ondemand;

    // ---- Flat DTOs (reflection, one translation unit each) --------------------------------
#define FG_DECLARE_DTO_JSON(Type)                                                                  \
    simdjson::error_code ReadDto(od::value &value, Type &out);                                     \
    simdjson::error_code WriteDto(const Type &dto, std::string &json)

    FG_DECLARE_DTO_JSON(SceneTransformDto);
    FG_DECLARE_DTO_JSON(SceneMeshDto);
    FG_DECLARE_DTO_JSON(SceneMaterialDto);
    FG_DECLARE_DTO_JSON(SceneCameraDto);
    FG_DECLARE_DTO_JSON(SceneLightDto);
    FG_DECLARE_DTO_JSON(SceneRigidBodyDto);
    FG_DECLARE_DTO_JSON(SceneBillboardDto);
    FG_DECLARE_DTO_JSON(SceneParticleEmitterDto);
    FG_DECLARE_DTO_JSON(SceneHealthBarDto);
    FG_DECLARE_DTO_JSON(SceneBillboardTextDto);
    FG_DECLARE_DTO_JSON(ScenePostProcessDto);
    FG_DECLARE_DTO_JSON(SceneAudioSourceDto);
    FG_DECLARE_DTO_JSON(SceneAudioListenerDto);
    FG_DECLARE_DTO_JSON(SceneAudioZoneDto);
    FG_DECLARE_DTO_JSON(SceneNavMeshSurfaceDto);
    FG_DECLARE_DTO_JSON(SceneNavAgentDto);
    FG_DECLARE_DTO_JSON(SceneNavFollowDto);
    FG_DECLARE_DTO_JSON(SceneNavPatrolDto);
    FG_DECLARE_DTO_JSON(ScenePhysicsJointDto);
    FG_DECLARE_DTO_JSON(ScenePropertyDto);
    FG_DECLARE_DTO_JSON(SceneLayerDto);
    FG_DECLARE_DTO_JSON(AnimGraphParamDef);
    FG_DECLARE_DTO_JSON(AnimGraphBlendSampleDef);

    // ---- Nested DTOs (explicit field-by-field, one translation unit each) -------------------
    FG_DECLARE_DTO_JSON(AnimGraphConditionDef);
    FG_DECLARE_DTO_JSON(AnimGraphTransitionDef);
    FG_DECLARE_DTO_JSON(AnimGraphStateDef);
    FG_DECLARE_DTO_JSON(AnimGraphDefinition);
    FG_DECLARE_DTO_JSON(SceneAnimatorDto);
    FG_DECLARE_DTO_JSON(SceneUserComponentDto);
    FG_DECLARE_DTO_JSON(SceneUserComponentListDto);
    FG_DECLARE_DTO_JSON(SceneSharedDto);
    FG_DECLARE_DTO_JSON(SceneTerrainDto);
    FG_DECLARE_DTO_JSON(SceneEntityDto);
    FG_DECLARE_DTO_JSON(SceneEditorCameraDto);
    FG_DECLARE_DTO_JSON(SceneDocument);
    FG_DECLARE_DTO_JSON(PrefabDocument);
    FG_DECLARE_DTO_JSON(ComponentClipboardDocument);
    FG_DECLARE_DTO_JSON(SceneMaterialLibraryEntryDto);
    FG_DECLARE_DTO_JSON(SceneMaterialLibraryDto);
#undef FG_DECLARE_DTO_JSON

    // ---- Generic value helpers ---------------------------------------------------------------
    template <typename T>
    simdjson::error_code ReadValue(od::value &value, T &out);
    template <typename T>
    simdjson::error_code ReadValue(od::value &value, std::optional<T> &out);
    template <typename T>
    simdjson::error_code ReadValue(od::value &value, std::vector<T> &out);

    template <typename T>
    simdjson::error_code AppendValue(std::string &json, const T &value);
    template <typename T>
    simdjson::error_code AppendValue(std::string &json, const std::optional<T> &value);
    template <typename T>
    simdjson::error_code AppendValue(std::string &json, const std::vector<T> &value);

    template <typename T>
    concept HasDtoJson = requires(od::value &value, T &out, const T &in, std::string &json) {
        ReadDto(value, out);
        WriteDto(in, json);
    };

    template <typename T>
    simdjson::error_code ReadValue(od::value &value, T &out)
    {
        if constexpr(HasDtoJson<T>)
        {
            return ReadDto(value, out);
        }
        else
        {
            return value.get(out);
        }
    }

    template <typename T>
    simdjson::error_code ReadValue(od::value &value, std::optional<T> &out)
    {
        bool isNull = false;
        SIMDJSON_TRY(value.is_null().get(isNull));
        if(isNull)
        {
            out.reset();
            return simdjson::SUCCESS;
        }

        T item {};
        SIMDJSON_TRY(ReadValue(value, item));
        out = std::move(item);
        return simdjson::SUCCESS;
    }

    template <typename T>
    simdjson::error_code ReadValue(od::value &value, std::vector<T> &out)
    {
        od::array array;
        SIMDJSON_TRY(value.get_array().get(array));

        out.clear();
        for(auto element : array)
        {
            od::value item;
            SIMDJSON_TRY(std::move(element).get(item));

            T parsed {};
            SIMDJSON_TRY(ReadValue(item, parsed));
            out.push_back(std::move(parsed));
        }
        return simdjson::SUCCESS;
    }

    template <typename T>
    simdjson::error_code AppendValue(std::string &json, const T &value)
    {
        std::string piece;
        if constexpr(HasDtoJson<T>)
        {
            SIMDJSON_TRY(WriteDto(value, piece));
        }
        else
        {
            SIMDJSON_TRY(simdjson::to_json(value, piece));
        }
        json += piece;
        return simdjson::SUCCESS;
    }

    template <typename T>
    simdjson::error_code AppendValue(std::string &json, const std::optional<T> &value)
    {
        if(!value)
        {
            json += "null";
            return simdjson::SUCCESS;
        }
        return AppendValue(json, *value);
    }

    template <typename T>
    simdjson::error_code AppendValue(std::string &json, const std::vector<T> &value)
    {
        if constexpr(HasDtoJson<T>)
        {
            json += '[';
            bool first = true;
            for(const auto &item : value)
            {
                if(!first)
                {
                    json += ',';
                }
                first = false;
                SIMDJSON_TRY(AppendValue(json, item));
            }
            json += ']';
            return simdjson::SUCCESS;
        }
        else
        {
            std::string piece;
            SIMDJSON_TRY(simdjson::to_json(value, piece));
            json += piece;
            return simdjson::SUCCESS;
        }
    }

    // ---- Object helpers ------------------------------------------------------------------------

    /// Calls `fn(key, value)` for every member of the JSON object `value`. Unknown keys are the
    /// caller's to ignore. `fn` returns a simdjson::error_code.
    template <typename Fn>
    simdjson::error_code ForEachMember(od::value &value, Fn &&fn)
    {
        od::object object;
        SIMDJSON_TRY(value.get_object().get(object));

        for(auto fieldResult : object)
        {
            od::field field;
            SIMDJSON_TRY(std::move(fieldResult).get(field));

            std::string_view key;
            SIMDJSON_TRY(field.unescaped_key().get(key));

            od::value member = std::move(field).value();
            SIMDJSON_TRY(fn(key, member));
        }
        return simdjson::SUCCESS;
    }

    /// Appends `"key":<value>` members to an object being written by hand.
    class ObjectWriter
    {
      public:
        explicit ObjectWriter(std::string &json) : mJson(json)
        {
            mJson += '{';
        }

        template <typename T>
        simdjson::error_code Member(std::string_view key, const T &value)
        {
            BeginMember(key);
            return AppendValue(mJson, value);
        }

        /// An empty optional omits the key entirely. Readers treat a missing key as nullopt, so
        /// no `"key":null` is written.
        template <typename T>
        simdjson::error_code Member(std::string_view key, const std::optional<T> &value)
        {
            if(!value)
            {
                return simdjson::SUCCESS;
            }
            BeginMember(key);
            return AppendValue(mJson, *value);
        }

        void Close()
        {
            mJson += '}';
        }

      private:
        void BeginMember(std::string_view key)
        {
            if(!mFirst)
            {
                mJson += ',';
            }
            mFirst = false;
            mJson += '"';
            mJson += key;
            mJson += "\":";
        }

        std::string &mJson;
        bool         mFirst = true;
    };
}
