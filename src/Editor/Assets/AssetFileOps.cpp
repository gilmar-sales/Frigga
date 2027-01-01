#include "AssetFileOps.hpp"

#include "AssetDatabase.hpp"
#include "AssetMove.hpp"
#include "AssetReferences.hpp"

#include <algorithm>
#include <cctype>
#include <system_error>

namespace editorassets
{
    namespace
    {
        namespace fs = std::filesystem;

        std::string Lower(std::string text)
        {
            std::ranges::transform(text, text.begin(), [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
            return text;
        }

        bool IsValidName(std::string_view name)
        {
            return !name.empty() && !name.starts_with('.') && !name.ends_with('.') &&
                   !name.ends_with(' ') &&
                   name.find_first_of("/\\\"#:*?<>|") == std::string_view::npos &&
                   std::ranges::none_of(name, [](unsigned char c) { return c < 32; });
        }

        /// Why @p relative must not be touched, or an empty string. The empty path, Resources/
        /// itself, is only fine as a destination.
        std::string CheckPath(const fs::path &resources, const fs::path &relative)
        {
            std::error_code ec;
            if(relative.has_root_path() || fs::is_symlink(resources, ec))
            {
                return "Use a path inside Resources.";
            }
            auto current = resources;
            for(const auto &part: relative)
            {
                if(!IsValidName(part.string()))
                {
                    return "Invalid name: " + part.string();
                }
                current /= part;
                if(fs::is_symlink(current, ec))
                {
                    return "Cannot go through a symbolic link.";
                }
            }
            if(!relative.empty())
            {
                const auto first = Lower(relative.begin()->string());
                for(const auto *reserved:
                    {"primitives", "materials", "modules", "shaders", "projecttemplate"})
                {
                    if(first == reserved)
                    {
                        return relative.begin()->string() + "/ is reserved by the engine.";
                    }
                }
            }
            return {};
        }

        /// Files the engine falls back to by name, or a folder holding one of them.
        bool IsEngineFile(const std::string &path)
        {
            for(const std::string_view fixed:
                {"Fonts/OpenSans.ttf", "Textures/default_gray.png",
                 "Textures/default_roughness.png", "Environments/studio_small_09_4k.hdr"})
            {
                if(fixed == path || fixed.starts_with(path + '/'))
                {
                    return true;
                }
            }
            return false;
        }

        /// "rock.png", then "rock_copy.png", "rock_copy_2.png", ...
        fs::path FreePath(const fs::path &directory, const std::string &name, bool folder)
        {
            const auto suffix = folder ? std::string{} : AssetSuffix(name);
            const auto stem   = name.substr(0, name.size() - suffix.size());
            auto candidate    = directory / name;
            for(int n = 1; fs::exists(candidate); ++n)
            {
                candidate =
                    directory / (stem + "_copy" + (n > 1 ? "_" + std::to_string(n) : "") + suffix);
            }
            return candidate;
        }
    } // namespace

    std::uint32_t FolderActions(const fs::path &folder)
    {
        constexpr std::uint32_t everything =
            NewMaterial | NewPrefab | ImportModel | ImportTexture | ImportAudio | ImportFont;
        if(folder.empty())
        {
            return everything;
        }
        const auto first = Lower(folder.begin()->string());
        if(first == "materials")
        {
            return NewMaterial;
        }
        if(first == "prefabs")
        {
            return NewPrefab;
        }
        if(first == "models")
        {
            return ImportModel;
        }
        if(first == "textures" || first == "environments")
        {
            return ImportTexture;
        }
        if(first == "fonts")
        {
            return ImportFont;
        }
        if(first == "audio")
        {
            const auto path = Lower(folder.generic_string());
            const bool banks =
                path == "audio" || path == "audio/banks" || path.starts_with("audio/banks/");
            return banks ? ImportAudio | NewAudioBank : std::uint32_t{ImportAudio};
        }
        if(first == "primitives" || first == "shaders" || first == "modules" ||
           first == "projecttemplate")
        {
            return 0;
        }
        return everything;
    }

    std::string ImportFolder(const fs::path &folder, FolderAction action)
    {
        const auto path = Lower(folder.generic_string());
        // Audio/ itself and Audio/Banks hold no loose clips.
        const bool noClips = action == ImportAudio && (path == "audio" || path == "audio/banks" ||
                                                       path.starts_with("audio/banks/"));
        if(!folder.empty() && !noClips && (FolderActions(folder) & action) != 0)
        {
            return folder.generic_string();
        }
        switch(action)
        {
        case ImportModel:
            return "Models";
        case ImportTexture:
            return "Textures";
        case ImportAudio:
            return "Audio/Clips";
        case ImportFont:
            return "Fonts";
        case NewPrefab:
            return "Prefabs";
        case NewAudioBank:
            return "Audio/Banks";
        case NewMaterial:
            return "Materials";
        }
        return {};
    }

    std::optional<std::string> ImportFile(const fs::path &resources, const fs::path &source,
                                          std::string_view folder, std::string &error)
    try
    {
        if(!fs::is_regular_file(source))
        {
            error = "Not found: " + source.string();
            return std::nullopt;
        }
        const auto inside =
            fs::weakly_canonical(source).lexically_relative(fs::weakly_canonical(resources));
        if(!inside.empty() && *inside.begin() != "..")
        {
            return inside.generic_string();
        }
        const fs::path destination(folder);
        error = CheckPath(resources, destination);
        if(!error.empty())
        {
            return std::nullopt;
        }
        const auto directory = resources / destination;
        fs::create_directories(directory);
        const auto target = FreePath(directory, source.filename().string(), false);
        fs::copy_file(source, target);
        if(ClassifyFile(source) == AssetType::Model)
        {
            const auto origin = fs::absolute(source).lexically_normal();
            for(const auto &file: ModelDependencies(origin))
            {
                const auto relative = file.lexically_relative(origin.parent_path());
                if(relative.empty() || *relative.begin() == "..")
                {
                    continue;
                }
                fs::create_directories((directory / relative).parent_path());
                fs::copy_file(file, directory / relative, fs::copy_options::skip_existing);
            }
        }
        return target.lexically_relative(resources).generic_string();
    }
    catch(const std::exception &failure)
    {
        error = failure.what();
        return std::nullopt;
    }

    std::string FreeBankPath(const fs::path &resources)
    {
        std::string path = "Audio/Banks/NewBank.audiobank.json";
        std::error_code ec;
        for(int n = 2; fs::exists(resources / path, ec); ++n)
        {
            path = "Audio/Banks/NewBank" + std::to_string(n) + ".audiobank.json";
        }
        return path;
    }

    std::optional<std::string> CreateFolder(const fs::path &resources, std::string_view parent,
                                            std::string_view name, std::string &error)
    {
        if(!IsValidName(name))
        {
            error = "Enter a name without / \\ \" # : * ? < > | or a leading dot.";
            return std::nullopt;
        }
        const auto relative = fs::path(parent) / name;
        error               = CheckPath(resources, relative);
        if(!error.empty())
        {
            return std::nullopt;
        }
        std::error_code ec;
        if(fs::exists(resources / relative, ec))
        {
            error = "Already exists: " + relative.generic_string();
            return std::nullopt;
        }
        fs::create_directories(resources / relative, ec);
        if(ec)
        {
            error = ec.message();
            return std::nullopt;
        }
        return relative.generic_string();
    }

    std::optional<std::string> CopyAsset(const fs::path &resources, std::string_view from,
                                         std::string_view folder, std::string &error)
    try
    {
        const fs::path source(from);
        const fs::path destination(folder);
        error = source.empty() ? "Nothing to copy." : CheckPath(resources, source);
        if(error.empty())
        {
            error = CheckPath(resources, destination);
        }
        if(!error.empty())
        {
            return std::nullopt;
        }
        const auto origin   = resources / source;
        const bool isFolder = fs::is_directory(origin);
        if(!isFolder && !fs::is_regular_file(origin))
        {
            error = "Not found: " + std::string(from);
            return std::nullopt;
        }
        if(isFolder && std::ranges::mismatch(source, destination).in1 == source.end())
        {
            error = "Cannot paste a folder into itself.";
            return std::nullopt;
        }
        if(!isFolder && ClassifyFile(source) == AssetType::Bank && destination != "Audio/Banks")
        {
            error = "Audio banks stay in Audio/Banks.";
            return std::nullopt;
        }

        std::vector<fs::path> dependencies;
        const bool isModel = !isFolder && ClassifyFile(source) == AssetType::Model;
        if(isModel && destination != source.parent_path())
        {
            dependencies = ModelDependencies(origin);
            for(const auto &file: dependencies)
            {
                const auto relative = file.lexically_relative(origin.parent_path());
                if(relative.empty() || *relative.begin() == "..")
                {
                    error = "This model reads files outside its folder, so it cannot be copied "
                            "to another one.";
                    return std::nullopt;
                }
            }
        }

        const auto directory = resources / destination;
        fs::create_directories(directory);
        const auto target = FreePath(directory, source.filename().string(), isFolder);
        if(isFolder)
        {
            std::error_code ec;
            fs::copy(origin, target, fs::copy_options::recursive | fs::copy_options::skip_symlinks,
                     ec);
            if(ec)
            {
                error = ec.message();
                fs::remove_all(target, ec);
                return std::nullopt;
            }
        }
        else
        {
            fs::copy_file(origin, target);
            // A scene copied to another folder needs the terrain sidecars it names there.
            if(destination != source.parent_path())
            {
                for(const auto &sidecar: SceneSidecars(origin))
                {
                    fs::copy_file(sidecar, directory / sidecar.filename(),
                                  fs::copy_options::skip_existing);
                }
            }
        }

        const auto result = target.lexically_relative(resources);
        if(isModel)
        {
            for(const auto &file: dependencies)
            {
                const auto to = directory / file.lexically_relative(origin.parent_path());
                fs::create_directories(to.parent_path());
                fs::copy_file(file, to, fs::copy_options::skip_existing);
            }
            const auto olds = ModelSidecars(source);
            const auto news = ModelSidecars(result);
            for(std::size_t i = 0; i < olds.size(); ++i)
            {
                if(fs::exists(resources / olds[i]))
                {
                    fs::copy_file(resources / olds[i], resources / news[i],
                                  fs::copy_options::skip_existing);
                }
            }
        }
        return result.generic_string();
    }
    catch(const std::exception &failure)
    {
        error = failure.what();
        return std::nullopt;
    }

    bool DeleteAsset(const fs::path &resources, std::string_view path, std::string &error)
    try
    {
        const fs::path relative(path);
        error = relative.empty() ? "Resources cannot be deleted." : CheckPath(resources, relative);
        if(error.empty() && IsEngineFile(relative.generic_string()))
        {
            error = "The engine uses this by its path.";
        }
        if(!error.empty())
        {
            return false;
        }
        const auto target = resources / relative;
        if(!fs::exists(target))
        {
            error = "Not found: " + std::string(path);
            return false;
        }
        if(!fs::is_directory(target) && relative.extension() == ".fgterrain" &&
           SidecarNamedByOthers(target))
        {
            error = "Terrain data belongs to its scene: delete the scene instead.";
            return false;
        }
        // Terrain sidecars that only this scene names go with it.
        std::vector<fs::path> orphans;
        for(const auto &sidecar: SceneSidecars(target))
        {
            if(!SidecarNamedByOthers(sidecar, target))
            {
                orphans.push_back(sidecar);
            }
        }
        if(!fs::is_directory(target) && ClassifyFile(relative) == AssetType::Model &&
           !HasSiblingModel(target))
        {
            for(const auto &sidecar: ModelSidecars(relative))
            {
                fs::remove(resources / sidecar);
            }
        }
        fs::remove_all(target);
        for(const auto &sidecar: orphans)
        {
            std::error_code ec;
            fs::remove(sidecar, ec);
        }
        return true;
    }
    catch(const std::exception &failure)
    {
        error = failure.what();
        return false;
    }

    std::vector<std::string> FindFolderReferences(const fs::path &projectRoot,
                                                  std::string_view folder)
    {
        std::vector<std::string> found;
        const auto prefix = std::string(folder) + '/';
        for(const auto &file: ReferencingFiles(projectRoot))
        {
            const auto text = ReadText(file);
            for(const auto *start: {"\"", "\"model:", "\"Resources/"})
            {
                if(text.find(start + prefix) != std::string::npos)
                {
                    found.push_back(file.lexically_relative(projectRoot).generic_string());
                    break;
                }
            }
        }
        std::ranges::sort(found);
        return found;
    }

    std::string FileUri(const fs::path &absolute)
    {
        const auto path = absolute.lexically_normal().generic_u8string();
        std::string uri = "file://";
        if(!path.starts_with(u8'/'))
        {
            uri += '/'; // Windows: file:///C:/...
        }
        for(const auto unit: path)
        {
            const auto c = static_cast<unsigned char>(unit);
            if(std::isalnum(c) ||
               std::string_view("-._~/:").find(static_cast<char>(c)) != std::string_view::npos)
            {
                uri += static_cast<char>(c);
                continue;
            }
            constexpr std::string_view digits = "0123456789ABCDEF";
            uri += '%';
            uri += digits[c >> 4];
            uri += digits[c & 15];
        }
        return uri;
    }
} // namespace editorassets
