#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Scene/Scene.hpp"

#include <Freyr/Freyr.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    struct SceneBlueprint;
    class SceneLoader;
    class TerrainPrefabCache;
    namespace SceneSerializationDetail
    {
        struct SceneDocument;
    }

    class FRI_API SceneSerializer
    {
      public:
        /// @p keepRuntimeMaterialIds adds each material's live id to the JSON so a restore in
        /// the same session (Play/Stop) reuses it. Those ids are only valid in this process:
        /// never persist or expose such a document.
        static bool Serialize(Scene &scene, std::string &outJson,
                              bool keepRuntimeMaterialIds = false);
        static bool Deserialize(Scene &scene, std::string_view json);

        static bool Save(Scene &scene, const std::filesystem::path &path);
        static bool Load(Scene &scene, const std::filesystem::path &path);

        /// Project material library: the named, listed materials of the asset registry, with
        /// values and texture paths. Materials whose textures have no path (glTF submesh
        /// materials, which come back with their model) are skipped. Save overwrites the file.
        static bool SaveMaterialLibrary(Scene &scene, const std::filesystem::path &path);
        /// Adds the library's materials as unshared, listed materials. A missing file loads as
        /// an empty library. Call after the catalog is cleared, or entries are duplicated.
        static bool LoadMaterialLibrary(Scene &scene, const std::filesystem::path &path);

        /// Serialize one component from @p entity. @p kind is a built-in field name
        /// (transform, camera, light, mesh, material, rigidBody, animator, billboard,
        /// particles, healthBar, billboardText, fullscreenEffect) or user:<typeId>.
        static bool CopyComponent(const Scene &scene, fr::Entity entity, std::string_view kind,
                                  std::string &outJson);

        /// Apply a component JSON blob produced by CopyComponent onto @p entity.
        static bool PasteComponent(Scene &scene, fr::Entity entity, std::string_view json);

        /// Remove the component named by @p kind (the same names as CopyComponent) from @p entity,
        /// and flush. Returns false for an unknown kind; true when the kind is known, whether or
        /// not the entity had the component.
        static bool RemoveComponent(Scene &scene, fr::Entity entity, std::string_view kind);

        /// Serialize `root` and descendants as a prefab document (entities only).
        static bool SerializePrefab(Scene &scene, fr::Entity root, std::string &outJson);

        /// Instantiate a prefab document into the live scene without replacing it.
        /// Newly created roots are parented to `parent` when valid.
        /// When `prefabSource` is set, the root receives a PrefabComponent.
        static bool InstantiatePrefab(Scene &scene, std::string_view json, fr::Entity parent,
                                      fr::Entity &outRoot, std::string_view prefabSource = {});

        /// Brings the live instances of @p prefabSource up to date after it was saved over.
        /// Only mesh, material and rigid body of the instance root are touched, and only where
        /// the instance still matches @p previousJson: anything edited on the instance stays.
        /// @p saved (the entity the prefab was saved from) is skipped. Returns the number of
        /// instances changed.
        static std::size_t PropagatePrefab(Scene &scene, std::string_view prefabSource,
                                           std::string_view previousJson,
                                           std::string_view currentJson,
                                           fr::Entity saved = fr::NullEntity);

        /// Copy `source` and its descendants next to `source` (same parent, same local pose).
        /// Entity references inside the subtree point at the copies; references to other
        /// entities are kept. Copied cameras are neither primary nor locked. The new root gets
        /// a name that is unique among its siblings ("Enemy" -> "Enemy (1)").
        static bool DuplicateEntity(Scene &scene, fr::Entity source, fr::Entity &outRoot);

      private:
        friend class SceneLoader;
        friend class TerrainPrefabCache;

        /// Resolves the assets of a parsed document (loading the missing ones) and converts its
        /// components. The scene's entities are not touched.
        static bool Build(Scene &scene, const SceneSerializationDetail::SceneDocument &document,
                          SceneBlueprint &blueprint, std::string &error);
        /// Adds the entities to the scene and returns them in blueprint order.
        static std::vector<fr::Entity> Instantiate(Scene &scene, SceneBlueprint blueprint);
        /// Undoes the camera changes of an Instantiate that only adds to the scene.
        static void RestoreCameras(Scene &scene, const EditorCamera &editor, fr::Entity main);
        /// Swaps the scene's entities and path for the blueprint's.
        static void Replace(Scene &scene, SceneBlueprint blueprint, std::filesystem::path path);
    };

} // namespace FRIGGA_NAMESPACE
