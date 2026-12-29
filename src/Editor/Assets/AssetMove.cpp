#include "AssetMove.hpp"

#include "AssetDatabase.hpp"
#include "AssetReferences.hpp"

#include <Frigga/Audio/AudioMixerDefinition.hpp>
#include <Frigga/Animation/AnimationMask.hpp>
#include <Frigga/Animation/ClipEventSidecar.hpp>
#include <Frigga/Asset/AssetManifest.hpp>

#include <assimp/Importer.hpp>
#include <assimp/scene.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <system_error>

namespace editorassets
{
    namespace
    {
        namespace fs = std::filesystem;

        // Stage writes on the same filesystem. Keep originals until every rename succeeds.
        class MoveTransaction
        {
          public:
            explicit MoveTransaction(const fs::path &folder): mFolder(folder)
            {
                fs::create_directories(mFolder.parent_path());
                if(!fs::create_directory(mFolder))
                {
                    throw std::runtime_error("Check the previous move in " + folder.string());
                }
            }

            ~MoveTransaction()
            {
                std::error_code ec;
                if(!mCommitted)
                {
                    for(auto it = mUndo.rbegin(); it != mUndo.rend(); ++it)
                    {
                        if(it->second.empty())
                        {
                            fs::remove(it->first, ec);
                        }
                        else
                        {
                            fs::rename(it->first, it->second, ec);
                        }
                        if(ec)
                        {
                            return; // Keep the backups for recovery.
                        }
                    }
                }
                fs::remove_all(mFolder, ec);
            }

            void Move(const fs::path &from, const fs::path &to, bool copy = false)
            {
                if(fs::is_symlink(from) || fs::is_symlink(to) || fs::exists(to))
                {
                    throw std::runtime_error("Cannot safely move to " + to.string());
                }
                mUndo.emplace_back(to, copy ? fs::path{} : from);
                std::error_code ec;
                if(copy)
                {
                    fs::copy_file(from, to, ec);
                }
                else
                {
                    fs::rename(from, to, ec);
                }
                if(ec)
                {
                    mUndo.pop_back();
                    throw fs::filesystem_error("Move failed", from, to, ec);
                }
            }

            void Replace(const fs::path &original, const fs::path &replacement)
            {
                fs::permissions(replacement, fs::status(original).permissions());
                Move(original, mFolder / std::to_string(mUndo.size()));
                Move(replacement, original);
            }

            void Commit()
            {
                mCommitted = true;
            }

          private:
            fs::path mFolder;
            std::vector<std::pair<fs::path, fs::path>> mUndo;
            bool mCommitted = false;
        };

        std::string Lower(std::string text)
        {
            std::ranges::transform(text, text.begin(), [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
            return text;
        }

        std::string PercentDecode(std::string_view text)
        {
            std::string out;
            for(std::size_t i = 0; i < text.size(); ++i)
            {
                if(text[i] == '%' && i + 2 < text.size() &&
                   std::isxdigit(static_cast<unsigned char>(text[i + 1])) &&
                   std::isxdigit(static_cast<unsigned char>(text[i + 2])))
                {
                    const std::string hex(text.substr(i + 1, 2));
                    out.push_back(static_cast<char>(std::strtol(hex.c_str(), nullptr, 16)));
                    i += 2;
                    continue;
                }
                out.push_back(text[i]);
            }
            return out;
        }

        /// Adds @p reference, relative to @p directory, when that file exists. Exporters often
        /// store the path of their own machine, so the bare file name is tried too.
        void AddDependency(std::vector<fs::path> &out, const fs::path &directory,
                           std::string reference)
        {
            std::ranges::replace(reference, '\\', '/');
            if(reference.empty() || reference.starts_with('*') || reference.starts_with("data:"))
            {
                return;
            }
            const fs::path path(reference);
            for(const auto &candidate: {directory / path, directory / path.filename()})
            {
                std::error_code ec;
                if(!fs::is_regular_file(candidate, ec))
                {
                    continue;
                }
                const auto normal = candidate.lexically_normal();
                if(std::ranges::find(out, normal) == out.end())
                {
                    out.push_back(normal);
                }
                return;
            }
        }

        /// The "uri" strings of a .gltf, or of the JSON chunk of a .glb.
        void GltfDependencies(std::vector<fs::path> &out, const fs::path &model)
        {
            // A GLB starts with a 12-byte header followed by the JSON chunk. Avoid
            // searching vertex buffers and embedded images for URI strings.
            std::string text;
            if(Lower(model.extension().string()) == ".glb")
            {
                std::ifstream input(model, std::ios::binary);
                std::uint32_t header[5]{};
                if(!input.read(reinterpret_cast<char *>(header), sizeof(header)) ||
                   header[0] != 0x46546C67 || header[4] != 0x4E4F534A ||
                   header[3] + sizeof(header) > fs::file_size(model))
                {
                    return;
                }
                text.resize(header[3]);
                input.read(text.data(), header[3]);
            }
            else
            {
                text = ReadText(model);
            }
            for(auto at = text.find("\"uri\""); at != std::string::npos;
                at      = text.find("\"uri\"", at + 1))
            {
                const auto open = text.find('"', text.find(':', at + 5));
                if(open == std::string::npos)
                {
                    break;
                }
                const auto close = text.find('"', open + 1);
                if(close == std::string::npos)
                {
                    break;
                }
                AddDependency(
                    out, model.parent_path(),
                    PercentDecode(std::string_view(text).substr(open + 1, close - open - 1)));
            }
        }

        /// Calls @p visit with the words after the keyword of every line that @p wanted takes.
        template<typename Wanted, typename Visit>
        void ForEachStatement(const std::string &text, Wanted wanted, Visit visit)
        {
            for(std::size_t begin = 0; begin < text.size();)
            {
                auto end  = text.find('\n', begin);
                end       = end == std::string::npos ? text.size() : end;
                auto line = text.substr(begin, end - begin);
                begin     = end + 1;
                while(!line.empty() && std::isspace(static_cast<unsigned char>(line.back())))
                {
                    line.pop_back();
                }
                line.erase(0, line.find_first_not_of(" \t"));
                const auto space = line.find_first_of(" \t");
                if(space == std::string::npos || !wanted(Lower(line.substr(0, space))))
                {
                    continue;
                }
                visit(line.substr(line.find_first_not_of(" \t", space)));
            }
        }

        void ObjDependencies(std::vector<fs::path> &out, const fs::path &model)
        {
            std::vector<fs::path> libraries;
            ForEachStatement(
                ReadText(model), [](const std::string &key) { return key == "mtllib"; },
                [&](const std::string &name) {
                    AddDependency(libraries, model.parent_path(), name);
                });
            for(const auto &library: libraries)
            {
                out.push_back(library);
                ForEachStatement(
                    ReadText(library),
                    [](const std::string &key) {
                        return key.starts_with("map_") || key == "bump" || key == "disp" ||
                               key == "norm";
                    },
                    [&](const std::string &value) {
                        // Options ("-bm 1") come before the file name.
                        const auto name = value.starts_with('-')
                                              ? value.substr(value.find_last_of(" \t") + 1)
                                              : value;
                        AddDependency(out, library.parent_path(), name);
                    });
            }
        }

        bool IsInside(const fs::path &relative)
        {
            if(relative.empty() || relative.has_root_path())
            {
                return false;
            }
            return std::ranges::none_of(relative, [](const fs::path &part) {
                const auto name = part.string();
                return name.empty() || name.starts_with('.') || name.ends_with(' ') ||
                       name.ends_with('.') ||
                       std::ranges::any_of(name, [](unsigned char c) { return c < 32; });
            });
        }

        std::vector<std::string> SourceMentions(const fs::path &projectRoot, std::string_view from)
        {
            std::vector<std::string> found;
            std::error_code ec;
            for(fs::recursive_directory_iterator it(projectRoot, ec), end; !ec && it != end;
                it.increment(ec))
            {
                const auto name = it->path().filename().string();
                if(it->is_directory(ec))
                {
                    if(name.starts_with('.') || name.starts_with("build") || name == "Sdk")
                    {
                        it.disable_recursion_pending();
                    }
                    continue;
                }
                const auto ext = Lower(it->path().extension().string());
                if((ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".cppm") &&
                   ReadText(it->path()).find(from) != std::string::npos)
                {
                    found.push_back(it->path().lexically_relative(projectRoot).generic_string());
                }
            }
            std::ranges::sort(found);
            return found;
        }
    } // namespace

    std::string AssetSuffix(std::string_view path)
    {
        const fs::path file(path);
        const auto name                 = file.filename().string();
        constexpr std::string_view bank = ".audiobank.json";
        if(Lower(name).ends_with(bank))
        {
            return name.substr(name.size() - bank.size());
        }
        return file.extension().string();
    }

    std::vector<fs::path> ModelDependencies(const fs::path &model)
    {
        std::vector<fs::path> out;
        const auto ext = Lower(model.extension().string());
        if(ext == ".gltf" || ext == ".glb")
        {
            GltfDependencies(out, model);
            return out;
        }
        if(ext == ".obj")
        {
            ObjDependencies(out, model);
            return out;
        }

        Assimp::Importer importer;
        const aiScene *scene = importer.ReadFile(model.string(), 0);
        if(scene == nullptr)
        {
            return out;
        }
        for(unsigned m = 0; m < scene->mNumMaterials; ++m)
        {
            const aiMaterial *material = scene->mMaterials[m];
            for(int type = aiTextureType_DIFFUSE; type <= AI_TEXTURE_TYPE_MAX; ++type)
            {
                const auto kind = static_cast<aiTextureType>(type);
                for(unsigned i = 0; i < material->GetTextureCount(kind); ++i)
                {
                    aiString path;
                    if(material->GetTexture(kind, i, &path) == aiReturn_SUCCESS)
                    {
                        AddDependency(out, model.parent_path(), path.C_Str());
                    }
                }
            }
        }
        return out;
    }

    std::vector<fs::path> ModelSidecars(const fs::path &relative)
    {
        return {fg::ClipEventSidecarRelativePath(relative),
                fg::AnimationMaskSidecarRelativePath(relative)};
    }

    /// Sidecars are named after the stem, so "a.glb" and "a.fbx" share them.
    bool HasSiblingModel(const fs::path &model)
    {
        std::error_code ec;
        for(const auto &entry: fs::directory_iterator(model.parent_path(), ec))
        {
            if(entry.path().filename() != model.filename() &&
               entry.path().stem() == model.stem() &&
               ClassifyFile(entry.path()) == AssetType::Model)
            {
                return true;
            }
        }
        return false;
    }

    std::string CheckMove(const fs::path &projectRoot, std::string_view from, std::string_view to)
    try
    {
        const auto resources = projectRoot / "Resources";
        const fs::path source(from);
        const fs::path target(to);
        std::error_code ec;

        if(fs::is_symlink(resources, ec) || !IsInside(source) ||
           !fs::is_regular_file(resources / source, ec))
        {
            return "Asset not found: " + std::string(from);
        }
        if(from == to)
        {
            return "That is already its path.";
        }
        if(source.extension() == ".fgterrain")
        {
            return "Terrain data moves with its scene.";
        }
        if(!IsInside(target) || to.find_first_of("\\\"#:") != std::string_view::npos ||
           target.lexically_normal().generic_string() != to)
        {
            return "Use a path inside Resources, without \\ \" # : or names starting with a dot.";
        }
        const auto suffix = AssetSuffix(from);
        if(AssetSuffix(to) != suffix || target.filename().string().size() == suffix.size())
        {
            return "Keep the name ending in \"" + suffix + "\".";
        }
        const auto first = target.begin()->string();
        for(const auto *reserved:
            {"Primitives", "Materials", "Modules", "Shaders", "ProjectTemplate"})
        {
            if(Lower(first) == Lower(reserved))
            {
                return std::string(reserved) + "/ is reserved by the engine.";
            }
        }
        const auto name = Lower(target.filename().string());
        if(name.ends_with(".anim-events.json") || name.ends_with(".anim-masks.json"))
        {
            return "This name is reserved for animation data.";
        }
        if(ClassifyFile(source) != ClassifyFile(target) ||
           (ClassifyFile(source) == AssetType::Bank && target.parent_path() != "Audio/Banks"))
        {
            return "Keep audio banks in Audio/Banks and preserve the asset type.";
        }
        for(const auto &path: {source, target})
        {
            auto current = resources;
            for(const auto &part: path)
            {
                current /= part;
                if(fs::is_symlink(current, ec))
                {
                    return "Cannot move through a symbolic link.";
                }
            }
        }
        if(fs::exists(resources / target, ec))
        {
            return "Already exists: " + std::string(to);
        }
        // A scene moved to another folder takes the terrain sidecars it names.
        if(IsSceneJson(resources / source) && source.parent_path() != target.parent_path())
        {
            for(const auto &sidecar: SceneSidecars(resources / source))
            {
                const auto landing = resources / target.parent_path() / sidecar.filename();
                if(fs::exists(landing, ec))
                {
                    return "Already exists: " + landing.lexically_relative(resources).generic_string();
                }
            }
        }

        // Paths the engine falls back to by name.
        for(const auto *fixed:
            {"Fonts/OpenSans.ttf", "Textures/default_gray.png", "Textures/default_roughness.png",
             "Environments/studio_small_09_4k.hdr", fg::kAudioMixerRelativePath.data()})
        {
            if(from == fixed)
            {
                return "The engine uses this file by its path.";
            }
        }
        // The Editor keeps a working copy of these settings and would write the old path back.
        for(const auto *config: {"graphics.json", "frigga.project"})
        {
            std::string text = ReadText(projectRoot / config);
            if(RewriteReferences(text, from, to))
            {
                return std::string("Used by ") + config + ": change that setting first.";
            }
        }

        const bool isModel = ClassifyFile(source) == AssetType::Model;
        if(isModel)
        {
            for(const auto &sidecar: ModelSidecars(target))
            {
                if(fs::exists(resources / sidecar, ec) && sidecar != ModelSidecars(source).front() &&
                   sidecar != ModelSidecars(source).back())
                {
                    return "Already exists: " + sidecar.generic_string();
                }
            }
            if(source.parent_path() != target.parent_path() &&
               !ModelDependencies(resources / source).empty())
            {
                return "This model reads other files next to it, so it can only be renamed "
                       "inside its folder.";
            }
            return {};
        }

        const auto moved = (resources / source).lexically_normal();
        for(fs::recursive_directory_iterator it(resources, ec), end; !ec && it != end;
            it.increment(ec))
        {
            if(!it->is_regular_file(ec) || ClassifyFile(it->path()) != AssetType::Model)
            {
                continue;
            }
            const auto needed = ModelDependencies(it->path());
            if(std::ranges::find(needed, moved) != needed.end())
            {
                return "The model " + it->path().lexically_relative(resources).generic_string() +
                       " reads this file by its path.";
            }
        }
        if(ec)
        {
            return "Cannot scan model dependencies: " + ec.message();
        }
        return {};
    }
    catch(const std::exception &failure)
    {
        return failure.what();
    }

    bool MoveAsset(const fs::path &projectRoot, std::string_view from, std::string_view to,
                   MoveReport &report, std::string &error)
    {
        report = {};
        error  = CheckMove(projectRoot, from, to);
        if(!error.empty())
        {
            return false;
        }

        const auto resources = projectRoot / "Resources";
        const fs::path source(from);
        const fs::path target(to);

        const auto folder = projectRoot / ".frigga-move";
        try
        {
            fg::AssetManifest manifest;
            if(!manifest.Load(resources, &error))
            {
                return false;
            }
            MoveTransaction transaction(folder);
            const auto documents = ReferencingFiles(projectRoot, true);
            for(const auto &file: documents)
            {
                std::string text = ReadText(file);
                if(text.size() != fs::file_size(file))
                {
                    throw std::runtime_error("Cannot read " + file.string());
                }
                if(!RewriteReferences(text, from, to))
                {
                    continue;
                }
                const auto staged = folder / "document";
                std::ofstream output(staged, std::ios::binary);
                output << text;
                output.close();
                if(!output)
                {
                    throw std::runtime_error("Cannot stage " + file.string());
                }
                transaction.Replace(file, staged);
                report.updated.push_back(file.lexically_relative(projectRoot).generic_string());
            }
            if(manifest.Rename(from, to))
            {
                if(!manifest.Save(folder, &error))
                {
                    throw std::runtime_error("Cannot save asset manifest: " + error);
                }
                transaction.Replace(resources / fg::AssetManifest::FileName,
                                    folder / fg::AssetManifest::FileName);
            }

            fs::create_directories(resources / target.parent_path());
            if(ClassifyFile(source) == AssetType::Model)
            {
                const bool shared  = HasSiblingModel(resources / source);
                const auto olds    = ModelSidecars(source);
                const auto targets = ModelSidecars(target);
                for(std::size_t i = 0; i < olds.size(); ++i)
                {
                    if(olds[i] != targets[i] && fs::exists(resources / olds[i]))
                    {
                        transaction.Move(resources / olds[i], resources / targets[i], shared);
                    }
                }
            }
            if(IsSceneJson(resources / source) && source.parent_path() != target.parent_path())
            {
                for(const auto &sidecar: SceneSidecars(resources / source))
                {
                    // Copied rather than moved while another scene in the folder still names it.
                    transaction.Move(sidecar, resources / target.parent_path() / sidecar.filename(),
                                     SidecarNamedByOthers(sidecar, resources / source));
                }
            }
            transaction.Move(resources / source, resources / target);
            report.sources = SourceMentions(projectRoot, from);
            transaction.Commit();
            return true;
        }
        catch(const std::exception &failure)
        {
            report = {};
            error  = failure.what();
            std::error_code ec;
            if(fs::exists(folder, ec))
            {
                error += " Check .frigga-move for backups.";
            }
            return false;
        }
    }
} // namespace editorassets
