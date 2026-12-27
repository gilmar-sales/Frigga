#include "SceneSerializationJson.hpp"
#include "SceneSerializerInternal.hpp"

#include <cstdint>
#include <format>
#include <string>
#include <unordered_map>
#include <utility>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    namespace
    {
        using KeyIndex = std::unordered_map<std::string, std::int64_t>;

        /// Index of the table entry whose serialized form is @p key. Appends @p value on first
        /// sight, so the table keeps first-seen order.
        template<typename T>
        std::int64_t Intern(std::string key, T value, std::vector<T> &table, KeyIndex &index)
        {
            const auto [it, inserted] =
                index.try_emplace(std::move(key), static_cast<std::int64_t>(table.size()));
            if(inserted)
            {
                table.push_back(std::move(value));
            }
            return it->second;
        }

        /// Checks that an entity's ref is usable. An absent ref is valid.
        bool CheckRef(std::string_view field, const std::string &entity, bool hasInline,
                      const std::optional<std::int64_t> &ref, std::size_t tableSize,
                      std::string &error)
        {
            if(!ref)
            {
                return true;
            }
            if(hasInline)
            {
                error = std::format("Entity '{}' has both {} and {}Ref", entity, field, field);
                return false;
            }
            if(*ref < 0 || static_cast<std::uint64_t>(*ref) >= tableSize)
            {
                error =
                    std::format("Entity '{}' has {}Ref {} outside the shared table of {} entries",
                                entity, field, *ref, tableSize);
                return false;
            }
            return true;
        }
    } // namespace

    void InternShared(SceneDocument &document)
    {
        SceneSharedDto shared;
        KeyIndex materialIds;
        KeyIndex rigidBodyIds;
        KeyIndex userComponentIds;

        for(auto &entity: document.entities)
        {
            // Keys are the serialized values. A value that fails to serialize stays inline.
            if(entity.material && !entity.materialRef)
            {
                std::string key;
                if(WriteDto(*entity.material, key) == simdjson::SUCCESS)
                {
                    entity.materialRef = Intern(std::move(key), std::move(*entity.material),
                                                shared.materials, materialIds);
                    entity.material.reset();
                }
            }
            if(entity.rigidBody && !entity.rigidBodyRef)
            {
                std::string key;
                if(WriteDto(*entity.rigidBody, key) == simdjson::SUCCESS)
                {
                    entity.rigidBodyRef = Intern(std::move(key), std::move(*entity.rigidBody),
                                                 shared.rigidBodies, rigidBodyIds);
                    entity.rigidBody.reset();
                }
            }
            if(entity.userComponents && !entity.userComponentsRef)
            {
                std::string key;
                if(AppendValue(key, *entity.userComponents) == simdjson::SUCCESS)
                {
                    entity.userComponentsRef =
                        Intern(std::move(key),
                               SceneUserComponentListDto{std::move(*entity.userComponents)},
                               shared.userComponents, userComponentIds);
                    entity.userComponents.reset();
                }
            }
        }

        if(shared.materials.empty() && shared.rigidBodies.empty() && shared.userComponents.empty())
        {
            document.shared.reset();
            return;
        }
        document.shared = std::move(shared);
    }

    bool ExpandShared(SceneDocument &document, std::string &error)
    {
        static const SceneSharedDto kEmpty{};
        const auto &shared = document.shared ? *document.shared : kEmpty;

        for(auto &entity: document.entities)
        {
            if(!CheckRef("material", entity.name, entity.material.has_value(), entity.materialRef,
                         shared.materials.size(), error))
            {
                return false;
            }
            if(entity.materialRef)
            {
                entity.material = shared.materials[static_cast<std::size_t>(*entity.materialRef)];
                entity.materialRef.reset();
            }

            if(!CheckRef("rigidBody", entity.name, entity.rigidBody.has_value(),
                         entity.rigidBodyRef, shared.rigidBodies.size(), error))
            {
                return false;
            }
            if(entity.rigidBodyRef)
            {
                entity.rigidBody =
                    shared.rigidBodies[static_cast<std::size_t>(*entity.rigidBodyRef)];
                entity.rigidBodyRef.reset();
            }

            if(!CheckRef("userComponents", entity.name, entity.userComponents.has_value(),
                         entity.userComponentsRef, shared.userComponents.size(), error))
            {
                return false;
            }
            if(entity.userComponentsRef)
            {
                entity.userComponents =
                    shared.userComponents[static_cast<std::size_t>(*entity.userComponentsRef)]
                        .components;
                entity.userComponentsRef.reset();
            }
        }

        document.shared.reset();
        return true;
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
