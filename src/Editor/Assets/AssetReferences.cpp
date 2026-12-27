#include "AssetReferences.hpp"

#include <Frigga/Scene/SceneSidecar.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

namespace editorassets
{
    std::string ReadText(const std::filesystem::path &file)
    {
        std::ifstream input(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(input), {}};
    }

    std::vector<std::filesystem::path> ReferencingFiles(const std::filesystem::path &projectRoot,
                                                        bool requireComplete)
    {
        std::vector<std::filesystem::path> files;
        for(const auto *folder: {"Scenes", "Resources"})
        {
            std::error_code ec;
            const auto directory = projectRoot / folder;
            if(!std::filesystem::exists(directory, ec) && !ec)
            {
                continue;
            }
            if(requireComplete && std::filesystem::is_symlink(directory))
            {
                throw std::runtime_error("Cannot update a linked directory: " + directory.string());
            }
            for(std::filesystem::recursive_directory_iterator it(directory, ec), end;
                !ec && it != end; it.increment(ec))
            {
                const auto name = it->path().filename().string();
                auto ext        = it->path().extension().string();
                std::ranges::transform(ext, ext.begin(),
                                       [](unsigned char c) { return std::tolower(c); });
                // The asset manifest is hidden and has its own rename.
                const bool regular = it->is_regular_file(ec);
                if(ec)
                {
                    break;
                }
                if(regular && !name.starts_with('.') && (ext == ".json" || ext == ".prefab"))
                {
                    files.push_back(it->path());
                }
            }
            if(requireComplete && ec)
            {
                throw std::filesystem::filesystem_error("Cannot scan references", directory, ec);
            }
        }
        return files;
    }

    bool IsSceneJson(const std::filesystem::path &path)
    {
        auto ext = path.extension().string();
        std::ranges::transform(ext, ext.begin(),
                               [](unsigned char c) { return std::tolower(c); });
        return ext == ".json";
    }

    std::vector<std::filesystem::path> SceneSidecars(const std::filesystem::path &scene)
    {
        std::vector<std::filesystem::path> found;
        std::error_code ec;
        if(!IsSceneJson(scene) || !std::filesystem::is_regular_file(scene, ec))
        {
            return found;
        }
        for(const auto &name: fg::SceneSidecarReferences(ReadText(scene)))
        {
            const auto candidate = scene.parent_path() / name;
            if(std::filesystem::is_regular_file(candidate, ec) &&
               std::ranges::find(found, candidate) == found.end())
            {
                found.push_back(candidate);
            }
        }
        return found;
    }

    bool SidecarNamedByOthers(const std::filesystem::path &sidecar,
                              const std::filesystem::path &except)
    {
        const auto name = sidecar.filename().string();
        std::error_code ec;
        std::filesystem::directory_iterator it(sidecar.parent_path(), ec);
        const std::filesystem::directory_iterator end;
        if(ec)
        {
            return true;
        }
        for(; it != end; it.increment(ec))
        {
            const auto &other = it->path();
            std::error_code entryEc;
            if(ec)
            {
                return true;
            }
            if(other.filename() == except.filename() || !IsSceneJson(other) ||
               !it->is_regular_file(entryEc) || entryEc)
            {
                continue;
            }
            const auto names = fg::SceneSidecarReferences(ReadText(other));
            if(std::ranges::find(names, name) != names.end())
            {
                return true;
            }
        }
        return false;
    }

    bool RewriteReferences(std::string &text, std::string_view from, std::string_view to)
    {
        if(from.empty())
        {
            return false;
        }

        const std::string_view view(text);
        std::string out;
        std::size_t copied = 0;
        // Scan complete string values so we preserve formatting, numeric precision and keys.
        for(auto open = view.find('"'); open != view.npos;)
        {
            const auto start = open + 1;
            auto close       = start;
            while(close < view.size() && view[close] != '"')
            {
                close += view[close] == '\\' ? 2 : 1;
            }
            if(close >= view.size())
            {
                return false;
            }
            auto value      = view.substr(open + 1, close - open - 1);
            open            = view.find('"', close + 1);
            const auto next = view.find_first_not_of(" \r\n\t", close + 1);
            if(next != view.npos && view[next] == ':')
            {
                continue;
            }
            std::string normalized;
            if(value.contains('\\'))
            {
                for(std::size_t i = 0; i < value.size(); ++i)
                {
                    if(value[i] == '\\' && i + 1 < value.size() &&
                       (value[i + 1] == '/' || value[i + 1] == '\\'))
                    {
                        normalized += '/';
                        ++i;
                    }
                    else
                    {
                        normalized += value[i];
                    }
                }
                value = normalized;
            }
            auto path = value;
            if(path.starts_with("model:"))
            {
                path.remove_prefix(6);
            }
            for(const std::string_view root: {"Resources/", "./Resources/"})
            {
                if(path.starts_with(root))
                {
                    path.remove_prefix(root.size());
                    break;
                }
            }
            if(!path.starts_with(from) || (path.size() != from.size() && path[from.size()] != '#'))
            {
                continue;
            }
            out.append(view.substr(copied, start - copied));
            out.append(value.substr(0, value.size() - path.size()));
            out.append(to);
            out.append(path.substr(from.size()));
            copied = close;
        }
        if(copied == 0)
        {
            return false;
        }
        out.append(view.substr(copied));
        text = std::move(out);
        return true;
    }
} // namespace editorassets
