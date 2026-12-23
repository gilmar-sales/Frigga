#include <Frigga/Scene/Prefab.hpp>

#include "Frigga/Asset/AssetRegistry.hpp"
#include "Frigga/Scene/SceneSerializer.hpp"

#include <cctype>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>

namespace FRIGGA_NAMESPACE
{
    bool Prefab::IsPrefabExtension(std::string_view extension)
    {
        return AssetRegistry::IsPrefabExtension(extension);
    }

    std::filesystem::path Prefab::DefaultDirectory(const AssetRegistry &assets)
    {
        return assets.ResourcesRoot() / "Prefabs";
    }

    std::filesystem::path Prefab::SanitizeFileStem(std::string_view name)
    {
        std::string stem;
        stem.reserve(name.size());
        for(const unsigned char ch : name)
        {
            if(std::isalnum(ch) || ch == '_' || ch == '-')
            {
                stem.push_back(static_cast<char>(ch));
            }
            else if(ch == ' ' || ch == '.')
            {
                if(!stem.empty() && stem.back() != '_')
                {
                    stem.push_back('_');
                }
            }
        }
        while(!stem.empty() && stem.back() == '_')
        {
            stem.pop_back();
        }
        if(stem.empty())
        {
            stem = "Prefab";
        }
        return stem;
    }

    std::filesystem::path Prefab::UniqueAssetPath(const std::filesystem::path &directory,
                                                  std::string_view stem)
    {
        const auto sanitized = SanitizeFileStem(stem).string();
        auto candidate       = directory / (sanitized + ".prefab");
        std::error_code ec;
        for(int suffix = 2; std::filesystem::exists(candidate, ec); ++suffix)
        {
            candidate = directory / std::format("{}_{}.prefab", sanitized, suffix);
        }
        return candidate;
    }

    bool Prefab::Serialize(Scene &scene, fr::Entity root, std::string &outJson)
    {
        return SceneSerializer::SerializePrefab(scene, root, outJson);
    }

    bool Prefab::Instantiate(Scene &scene, std::string_view json, fr::Entity parent,
                             fr::Entity &outRoot)
    {
        return SceneSerializer::InstantiatePrefab(scene, json, parent, outRoot);
    }

    bool Prefab::Save(AssetRegistry &assets, Scene &scene, fr::Entity root,
                      const std::filesystem::path &path)
    {
        const auto address = assets.ResolvePrefabAddress(path);
        if(!address.Valid())
        {
            assets.ReportPrefabFailure("Prefab::Save", path, "endereco", "caminho invalido");
            return false;
        }

        std::string json;
        if(!Serialize(scene, root, json))
        {
            return false;
        }

        std::error_code ec;
        std::filesystem::create_directories(address.file.parent_path(), ec);

        std::string previous;
        if(std::ifstream existing(address.file, std::ios::binary); existing)
        {
            previous.assign(std::istreambuf_iterator<char>(existing), {});
        }

        std::ofstream file(address.file, std::ios::binary | std::ios::trunc);
        if(!file)
        {
            assets.ReportPrefabFailure("Prefab::Save", path, "escrita",
                                       "nao foi possivel abrir o arquivo");
            return false;
        }

        file << json;
        if(!json.empty() && json.back() != '\n')
        {
            file << '\n';
        }
        if(!file)
        {
            assets.ReportPrefabFailure("Prefab::Save", path, "escrita",
                                       "falha ao gravar o arquivo");
            return false;
        }

        assets.InvalidatePrefab(path);
        if(!previous.empty())
        {
            SceneSerializer::PropagatePrefab(scene, address.key, previous, json, root);
        }
        return true;
    }

    bool Prefab::Load(AssetRegistry &assets, Scene &scene, const std::filesystem::path &path,
                      fr::Entity parent, fr::Entity &outRoot)
    {
        outRoot = fr::NullEntity;

        const auto address = assets.ResolvePrefabAddress(path);
        std::string error;
        const auto json = assets.TryLoadPrefabJson(address, error);
        if(!json)
        {
            const char *stage = "leitura";
            if(!address.Valid())
            {
                stage = "endereco";
            }
            else if(error == "arquivo ausente")
            {
                stage = "arquivo";
            }
            assets.ReportPrefabFailure("Prefab::Load", path, stage, error);
            return false;
        }

        if(!SceneSerializer::InstantiatePrefab(scene, *json, parent, outRoot, address.key))
        {
            outRoot = fr::NullEntity;
            assets.ReportPrefabFailure("Prefab::Load", path, "criacao",
                                       "instanciacao recusada (detalhes no log da cena)");
            return false;
        }
        return true;
    }

    void FriKeepPrefabSymbols()
    {
        volatile auto serialize          = &Prefab::Serialize;
        volatile auto instantiate        = &Prefab::Instantiate;
        volatile auto save               = &Prefab::Save;
        volatile auto load               = &Prefab::Load;
        volatile auto isPrefabExtension  = &Prefab::IsPrefabExtension;
        volatile auto defaultDirectory   = &Prefab::DefaultDirectory;
        volatile auto sanitizeFileStem   = &Prefab::SanitizeFileStem;
        volatile auto uniqueAssetPath    = &Prefab::UniqueAssetPath;
        volatile auto instantiatePrefab  = &SceneSerializer::InstantiatePrefab;
        volatile auto serializePrefab    = &SceneSerializer::SerializePrefab;
        (void)serialize;
        (void)instantiate;
        (void)save;
        (void)load;
        (void)isPrefabExtension;
        (void)defaultDirectory;
        (void)sanitizeFileStem;
        (void)uniqueAssetPath;
        (void)instantiatePrefab;
        (void)serializePrefab;
    }
} // namespace FRIGGA_NAMESPACE
