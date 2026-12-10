#include "SceneSerializerInternal.hpp"


#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    /// simdjson static reflection rejects missing required vector fields and
    /// optional<vector> next to sibling ints is unreliable here — patch JSON.
    [[nodiscard]] std::string MigrateRigidBodyCenterOffset(std::string json)
    {
        constexpr std::string_view kRigidBody = "\"rigidBody\"";
        constexpr std::string_view kCenterOffset = "\"centerOffset\"";
        constexpr std::string_view kInject = ",\"centerOffset\":[0.0,0.0,0.0]";

        std::size_t searchFrom = 0;
        while(searchFrom < json.size())
        {
            const auto rb = json.find(kRigidBody, searchFrom);
            if(rb == std::string::npos)
            {
                break;
            }
            const auto brace = json.find('{', rb);
            if(brace == std::string::npos)
            {
                break;
            }

            int         depth = 0;
            std::size_t end   = brace;
            for(; end < json.size(); ++end)
            {
                if(json[end] == '{')
                {
                    ++depth;
                }
                else if(json[end] == '}')
                {
                    --depth;
                    if(depth == 0)
                    {
                        break;
                    }
                }
            }
            if(end >= json.size())
            {
                break;
            }

            const auto object = std::string_view(json).substr(brace, end - brace + 1);
            if(object.find(kCenterOffset) == std::string_view::npos)
            {
                json.insert(end, kInject);
                searchFrom = end + kInject.size() + 1;
            }
            else
            {
                searchFrom = end + 1;
            }
        }
        return json;
    }

    /// Pre-v7 billboardText used `fontSource` (Resources path). Rename the key to
    /// `fontId` so the DTO only carries the stable id field; ResolveBillboardFontId
    /// still accepts a path value and maps it to FontAsset.assetId.
    [[nodiscard]] std::string MigrateBillboardTextFontSource(std::string json)
    {
        constexpr std::string_view kFrom = "\"fontSource\":";
        constexpr std::string_view kTo   = "\"fontId\":";
        std::size_t pos = 0;
        while((pos = json.find(kFrom, pos)) != std::string::npos)
        {
            json.replace(pos, kFrom.size(), kTo);
            pos += kTo.size();
        }
        return json;
    }

    /// Pre-v8 entities stored the Frigga HierarchyComponent link as `parent`; v8 mirrors
    /// Freyr's fr::ChildOf. Only SceneEntityDto ever had a `parent` key.
    [[nodiscard]] std::string MigrateParentToChildOf(std::string json)
    {
        constexpr std::string_view kFrom = "\"parent\":";
        constexpr std::string_view kTo   = "\"childOf\":";
        std::size_t pos = 0;
        while((pos = json.find(kFrom, pos)) != std::string::npos)
        {
            json.replace(pos, kFrom.size(), kTo);
            pos += kTo.size();
        }
        return json;
    }

    [[nodiscard]] std::string MigrateSceneJson(std::string json)
    {
        return MigrateParentToChildOf(
            MigrateBillboardTextFontSource(MigrateRigidBodyCenterOffset(std::move(json))));
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
