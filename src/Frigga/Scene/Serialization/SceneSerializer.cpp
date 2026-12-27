#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Scene/SceneSidecar.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"
#include "SceneBlueprint.hpp"
#include "SceneSerializerTerrain.hpp"
#include "TerrainSidecar.hpp"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <system_error>
#include <unordered_set>

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    namespace
    {
        namespace fs = std::filesystem;

        /// The document as pretty JSON. Logs and returns false on a write error.
        bool Render(const skr::Arc<skr::Logger<Scene>> &logger, const SceneDocument &document,
                    std::string &outJson)
        {
            std::string minified;
            if(const auto error = WriteJson(document, minified); error)
            {
                logger->LogError("Failed to serialize scene: {}",
                                        simdjson::error_message(error));
                return false;
            }
            outJson = PrettifyJson(minified);
            return true;
        }

        /// True when @p target already holds exactly @p data.
        bool HoldsExactly(const fs::path &target, std::string_view data)
        {
            std::error_code ec;
            if(fs::file_size(target, ec) != data.size() || ec)
            {
                return false;
            }
            std::ifstream input(target, std::ios::binary);
            const std::string existing(std::istreambuf_iterator<char>(input), {});
            return input && existing == data;
        }

        /// Writes @p data to a temporary file beside @p target, then renames it over the target.
        /// A failure leaves the previous @p target untouched.
        bool WriteAtomically(const skr::Arc<skr::Logger<Scene>> &logger, const fs::path &target,
                             std::string_view data)
        {
            auto temporary = target;
            temporary += ".tmp";
            {
                std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
                if(!file)
                {
                    logger->LogError("Failed to open scene file for writing: {}",
                                            temporary.string());
                    return false;
                }
                file.write(data.data(), static_cast<std::streamsize>(data.size()));
                file.close();
                if(!file)
                {
                    logger->LogError("Failed to write scene file: {}", temporary.string());
                    std::error_code ec;
                    fs::remove(temporary, ec);
                    return false;
                }
            }
            std::error_code ec;
            fs::rename(temporary, target, ec);
            if(ec)
            {
                logger->LogError("Failed to replace scene file {}: {}", target.string(),
                                        ec.message());
                fs::remove(temporary, ec);
                return false;
            }
            return true;
        }

        std::string ReadText(const fs::path &file)
        {
            std::ifstream input(file, std::ios::binary);
            return {std::istreambuf_iterator<char>(input), {}};
        }

        /// Deletes the sidecars of a scene that no JSON file of @p folder names any more. The
        /// candidates are the "<stem>.<16 hex>.fgterrain" files there and the ones the previous
        /// version of the scene named: a renamed scene keeps its old sidecar name. Called only
        /// after the scene JSON is in place. A failure is logged, since the save has succeeded.
        void RemoveUnreferencedSidecars(const skr::Arc<skr::Logger<Scene>> &logger,
                                        const fs::path &folder, std::string_view stem,
                                        const std::vector<std::string> &previous)
        {
            std::set<std::string> referenced;
            std::set<std::string> candidates(previous.begin(), previous.end());
            std::error_code scanEc;
            for(fs::directory_iterator it(folder, scanEc), end; !scanEc && it != end;
                it.increment(scanEc))
            {
                std::error_code entryEc;
                if(!it->is_regular_file(entryEc) || entryEc)
                {
                    continue;
                }
                const auto name = it->path().filename().string();
                if(it->path().extension() == ".json")
                {
                    for(auto &sidecar : SceneSidecarReferences(ReadText(it->path())))
                    {
                        referenced.insert(std::move(sidecar));
                    }
                }
                else if(IsSceneSidecarFileName(name, stem))
                {
                    candidates.insert(name);
                }
            }
            if(scanEc)
            {
                logger->LogWarning("Cannot scan {} for unused terrain files: {}", folder.string(),
                                   scanEc.message());
                return;
            }

            for(const auto &name : candidates)
            {
                const auto candidate = folder / name;
                std::error_code ec;
                if(referenced.contains(name) || !fs::is_regular_file(candidate, ec))
                {
                    continue;
                }
                fs::remove(candidate, ec);
                if(ec)
                {
                    logger->LogWarning("Cannot remove unused terrain file {}: {}",
                                       candidate.string(), ec.message());
                }
            }
        }
    } // namespace

    void SceneSerializer::BuildDocument(Scene &scene, bool keepRuntimeMaterialIds,
                                        bool detachTerrain, SceneDocument &document,
                                        std::vector<const TerrainComponent *> *terrains)
    {
        document.version = kSceneVersion;

        const auto &editorCamera = scene.GetEditorCamera();
        document.editorCamera    = SceneEditorCameraDto {
               .transform  = ToDto(editorCamera.transform),
               .fovDegrees = editorCamera.fovDegrees,
               .nearPlane  = editorCamera.nearPlane,
               .farPlane   = editorCamera.farPlane,
        };

        auto &layers = document.layers.emplace();
        for(const auto &layer : scene.GetLayers())
        {
            layers.push_back(
                {.name = layer.name, .visible = layer.visible, .locked = layer.locked});
        }

        auto registry = scene.mEcsRegistry;

        // Parents before children, siblings in Freyr's child order, so loading re-attaches
        // children (registry.SetParent appends) in the same order.
        std::vector<fr::Entity> named;
        registry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) { named.push_back(entity); });
        const std::unordered_set<fr::Entity> namedSet(named.begin(), named.end());

        std::vector<fr::Entity> serializedEntities;
        serializedEntities.reserve(named.size());
        for(const auto entity : named)
        {
            if(!namedSet.contains(registry->GetParent(entity)))
            {
                serializedEntities.push_back(entity);
                registry->ForEachDescendant(
                    entity, [&](fr::Entity e) { return namedSet.contains(e); },
                    [&](fr::Entity e) { serializedEntities.push_back(e); });
            }
        }

        for(const auto entity : serializedEntities)
        {
            registry->TryGetComponents<NameComponent>(entity, [&](NameComponent &name) {
                document.entities.push_back(FillEntityDto(
                    *registry, scene.mPrimitives, scene.mAssets, scene.mLogger,
                    scene.mUserComponents, entity, name.name, keepRuntimeMaterialIds,
                    !detachTerrain));
                if(terrains)
                {
                    const TerrainComponent *live = nullptr;
                    registry->TryGetComponents<TerrainComponent>(
                        entity, [&](TerrainComponent &terrain) { live = &terrain; });
                    terrains->push_back(live);
                }
            });
        }

        AssignChildOfIndices(*registry, serializedEntities, document.entities);
        AssignEntityRefIndices(serializedEntities, document.entities);
    }

    bool SceneSerializer::Serialize(Scene &scene, std::string &outJson, bool keepRuntimeMaterialIds)
    {
        SceneDocument document {};
        BuildDocument(scene, keepRuntimeMaterialIds, false, document, nullptr);
        // Inline values, so the string stands on its own (Play/Stop, MCP scene_inspect).
        return Render(scene.mLogger, document, outJson);
    }

    bool SceneSerializer::Save(Scene &scene, const std::filesystem::path &path)
    {
        SceneDocument document {};
        std::vector<const TerrainComponent *> terrains;
        BuildDocument(scene, false, true, document, &terrains);

        const auto folder = path.parent_path().empty() ? fs::path(".") : path.parent_path();
        const auto stem   = path.stem().string();

        // The terrain payloads go first. The JSON that names them is replaced only once they
        // are all in place, so a failure here leaves the previous scene and sidecar intact.
        for(std::size_t i = 0; i < terrains.size(); ++i)
        {
            auto &dto = document.entities[i].terrain;
            if(!terrains[i] || !dto)
            {
                continue;
            }
            const auto bytes = EncodeTerrainSidecar(terrains[i]->data, terrains[i]->foliage);
            if(bytes.empty())
            {
                scene.mLogger->LogError("Failed to encode the terrain of '{}'",
                                        document.entities[i].name);
                return false;
            }
            const std::string_view payload(reinterpret_cast<const char *>(bytes.data()),
                                           bytes.size());
            const auto name = SceneSidecarFileName(stem, bytes);
            const auto target = folder / name;
            if(!HoldsExactly(target, payload) && !WriteAtomically(scene.mLogger, target, payload))
            {
                return false;
            }
            dto->file = name;
        }

        // The sidecars the file named before this save; a renamed scene may name an old stem.
        std::vector<std::string> previous;
        std::error_code existsEc;
        if(fs::is_regular_file(path, existsEc))
        {
            previous = SceneSidecarReferences(ReadText(path));
        }

        InternShared(document);
        std::string json;
        if(!Render(scene.mLogger, document, json))
        {
            return false;
        }
        if(!json.empty() && json.back() != '\n')
        {
            json += '\n';
        }
        if(!WriteAtomically(scene.mLogger, path, json))
        {
            return false;
        }

        RemoveUnreferencedSidecars(scene.mLogger, folder, stem, previous);
        scene.mLogger->LogInformation("Saved scene to {}", path.string());
        return true;
    }

    void SceneSerializer::Replace(Scene &scene, SceneBlueprint blueprint,
                                  std::filesystem::path path)
    {
        scene.ClearEntities();
        scene.mPath = std::move(path);
        Instantiate(scene, std::move(blueprint));
        scene.FlushEcs();
        scene.ClearRenderIsolation();
    }

    bool SceneSerializer::Load(Scene &scene, const std::filesystem::path &path)
    {
        simdjson::padded_string json;
        if(const auto error = simdjson::padded_string::load(path.string()).get(json); error)
        {
            scene.mLogger->LogError("Failed to read scene '{}': {}", path.string(),
                                    simdjson::error_message(error));
            return false;
        }

        // The scene's folder is where its terrain sidecar lives.
        const auto folder = path.parent_path().empty() ? fs::path(".") : path.parent_path();
        if(!DeserializeAt(scene, std::string_view(json.data(), json.size()), folder))
        {
            return false;
        }

        scene.mLogger->LogInformation("Loaded scene from {}", path.string());
        return true;
    }

} // namespace FRIGGA_NAMESPACE
