#include "SceneFileOps.hpp"

#include "AssetReferences.hpp"

#include <cctype>
#include <system_error>
#include <vector>

namespace editorassets
{
    namespace
    {
        namespace fs = std::filesystem;

        fs::path NavMeshOf(fs::path scene)
        {
            return scene.replace_extension(".navmesh");
        }

        bool CheckScene(const fs::path &scene, std::string &error)
        {
            std::error_code ec;
            if(scene.extension() != ".json" || !fs::is_regular_file(scene, ec))
            {
                error = "Scene not found: " + scene.filename().string();
                return false;
            }
            return true;
        }
    } // namespace

    std::string SceneFileStem(std::string_view name)
    {
        std::string stem;
        stem.reserve(name.size());
        for(const char ch: name)
        {
            if(std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-')
            {
                stem.push_back(ch);
            }
            else if(ch == ' ' && !stem.empty() && stem.back() != '_')
            {
                stem.push_back('_');
            }
        }
        while(!stem.empty() && stem.back() == '_')
        {
            stem.pop_back();
        }
        return stem;
    }

    std::optional<fs::path> DuplicateScene(const fs::path &scene, std::string &error)
    {
        error.clear();
        if(!CheckScene(scene, error))
        {
            return std::nullopt;
        }

        const auto stem = scene.stem().string() + "_copy";
        auto copy       = scene.parent_path() / (stem + ".json");
        for(int n = 2; fs::exists(copy); ++n)
        {
            copy = scene.parent_path() / (stem + "_" + std::to_string(n) + ".json");
        }

        std::error_code ec;
        if(!fs::copy_file(scene, copy, ec))
        {
            error = "Could not duplicate the scene: " + ec.message();
            return std::nullopt;
        }
        // The bake is a cache: without it the copy only bakes again.
        if(fs::exists(NavMeshOf(scene), ec))
        {
            fs::copy_file(NavMeshOf(scene), NavMeshOf(copy), fs::copy_options::overwrite_existing,
                          ec);
        }
        return copy;
    }

    std::optional<fs::path> RenameScene(const fs::path &scene, std::string_view name,
                                        std::string &error)
    {
        error.clear();
        if(!CheckScene(scene, error))
        {
            return std::nullopt;
        }
        const auto stem = SceneFileStem(name);
        if(stem.empty())
        {
            error = "Enter a valid scene name";
            return std::nullopt;
        }

        const auto target = scene.parent_path() / (stem + ".json");
        if(target == scene)
        {
            return scene;
        }
        std::error_code ec;
        // Equivalent files are a change of letter case on a case-insensitive file system.
        if(fs::exists(target, ec) && !fs::equivalent(scene, target, ec))
        {
            error = "Scene already exists: " + target.filename().string();
            return std::nullopt;
        }
        fs::rename(scene, target, ec);
        if(ec)
        {
            error = "Could not rename the scene: " + ec.message();
            return std::nullopt;
        }
        // Terrain sidecars keep their names: the scene JSON names them.
        if(fs::exists(NavMeshOf(scene), ec))
        {
            fs::rename(NavMeshOf(scene), NavMeshOf(target), ec);
        }
        return target;
    }

    bool DeleteScene(const fs::path &scene, std::string &error)
    {
        error.clear();
        if(!CheckScene(scene, error))
        {
            return false;
        }

        std::vector<fs::path> orphans;
        for(const auto &sidecar: SceneSidecars(scene))
        {
            if(!SidecarNamedByOthers(sidecar, scene))
            {
                orphans.push_back(sidecar);
            }
        }

        std::error_code ec;
        if(!fs::remove(scene, ec))
        {
            error = "Could not delete the scene: " + ec.message();
            return false;
        }
        fs::remove(NavMeshOf(scene), ec);
        for(const auto &sidecar: orphans)
        {
            fs::remove(sidecar, ec);
        }
        return true;
    }
} // namespace editorassets
