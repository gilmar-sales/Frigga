#include "AssetDatabase.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>

namespace editorassets
{
    namespace
    {
        std::string Lower(std::string_view text)
        {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
            return out;
        }

        bool IsOneOf(std::string_view value, std::initializer_list<std::string_view> options)
        {
            return std::ranges::find(options, value) != options.end();
        }

        /// Files the engine writes next to assets. They are part of an asset, not assets.
        bool IsHiddenFile(std::string_view lowerName)
        {
            return lowerName.starts_with('.') || lowerName.ends_with(".spv") ||
                   lowerName.ends_with(".mtl") || lowerName.ends_with(".anim-events.json") ||
                   lowerName.ends_with(".anim-masks.json");
        }

        /// Engine pack folders, plus Materials/ whose library.json the registry owns.
        bool IsHiddenRootFolder(std::string_view name)
        {
            return IsOneOf(name, {"Modules", "Shaders", "ProjectTemplate", "Materials"});
        }

        constexpr std::pair<std::string_view, AssetType> kTypeAliases[] = {
            {"model", AssetType::Model},       {"mesh", AssetType::Model},
            {"texture", AssetType::Texture},   {"material", AssetType::Material},
            {"prefab", AssetType::Prefab},     {"bank", AssetType::Bank},
            {"audio", AssetType::AudioClip},   {"clip", AssetType::AudioClip},
            {"font", AssetType::Font},         {"primitive", AssetType::Primitive},
        };
    } // namespace

    const char *TypeName(AssetType type)
    {
        switch(type)
        {
        case AssetType::Primitive:
            return "Primitive";
        case AssetType::Model:
            return "Model";
        case AssetType::Texture:
            return "Texture";
        case AssetType::Material:
            return "Material";
        case AssetType::Prefab:
            return "Prefab";
        case AssetType::Bank:
            return "Bank";
        case AssetType::AudioClip:
            return "Audio Clip";
        case AssetType::Font:
            return "Font";
        case AssetType::File:
            return "File";
        case AssetType::None:
            return "None";
        }
        return "File";
    }

    AssetType ClassifyFile(const std::filesystem::path &path)
    {
        const auto name = Lower(path.filename().string());
        if(name.ends_with(".audiobank.json"))
        {
            return AssetType::Bank;
        }
        const auto ext = Lower(path.extension().string());
        if(IsOneOf(ext, {".gltf", ".glb", ".fbx", ".obj", ".dae", ".3ds", ".blend"}))
        {
            return AssetType::Model;
        }
        if(IsOneOf(ext, {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".hdr", ".webp"}))
        {
            return AssetType::Texture;
        }
        if(ext == ".prefab")
        {
            return AssetType::Prefab;
        }
        if(IsOneOf(ext, {".wav", ".ogg", ".mp3", ".flac"}))
        {
            return AssetType::AudioClip;
        }
        if(IsOneOf(ext, {".ttf", ".otf"}))
        {
            return AssetType::Font;
        }
        return AssetType::File;
    }

    SearchQuery SearchQuery::Parse(std::string_view text)
    {
        SearchQuery query;
        TypeMask typed = 0;
        const auto lower = Lower(text);
        for(std::size_t begin = 0; begin < lower.size();)
        {
            auto end = lower.find(' ', begin);
            if(end == std::string::npos)
            {
                end = lower.size();
            }
            const auto word = std::string_view(lower).substr(begin, end - begin);
            begin           = end + 1;
            if(word.empty())
            {
                continue;
            }
            if(!word.starts_with("t:"))
            {
                query.words.emplace_back(word);
                continue;
            }
            // A half typed type ("t:tex") matches by prefix; an unknown one matches nothing.
            const auto wanted = word.substr(2);
            bool known        = wanted.empty();
            for(const auto &[alias, type]: kTypeAliases)
            {
                if(!wanted.empty() && alias.starts_with(wanted))
                {
                    typed |= MaskOf(type);
                    known = true;
                }
            }
            if(!known)
            {
                typed |= MaskOf(AssetType::None);
            }
        }
        if(typed != 0)
        {
            query.types = typed;
        }
        return query;
    }

    bool SearchQuery::Matches(AssetType type, std::string_view name, std::string_view path) const
    {
        if((types & MaskOf(type)) == 0)
        {
            return false;
        }
        if(words.empty())
        {
            return true;
        }
        const auto haystack = Lower(name) + '\n' + Lower(path);
        return std::ranges::all_of(words, [&](const std::string &word) {
            return haystack.find(word) != std::string::npos;
        });
    }

    bool AssetDatabase::Refresh(const std::filesystem::path &resourcesRoot)
    {
        const auto now = std::chrono::steady_clock::now();
        if(resourcesRoot != mRoot)
        {
            mRoot  = resourcesRoot;
            mDirty = true;
        }
        if(!mDirty && now >= mNextCheck)
        {
            mNextCheck = now + std::chrono::seconds(1);
            mDirty     = std::ranges::any_of(mStamps, [](const DirectoryStamp &stamp) {
                std::error_code ec;
                return std::filesystem::last_write_time(stamp.path, ec) != stamp.modified;
            });
        }
        if(!mDirty)
        {
            return false;
        }

        mRecords.clear();
        mFolders.clear();
        mStamps.clear();
        scan(mRoot, {});
        std::ranges::sort(mRecords, {}, &AssetRecord::path);
        std::ranges::sort(mFolders);
        mNextCheck = now + std::chrono::seconds(1);
        mDirty     = false;
        ++mRevision;
        return true;
    }

    void AssetDatabase::scan(const std::filesystem::path &directory, const std::string &relative)
    {
        std::error_code ec;
        // Recorded before listing, so a change made during the scan triggers another one.
        mStamps.push_back({directory, std::filesystem::last_write_time(directory, ec)});
        for(std::filesystem::directory_iterator it(directory, ec), end; it != end;
            it.increment(ec))
        {
            const auto name = it->path().filename().string();
            const auto path = relative.empty() ? name : relative + '/' + name;
            if(it->is_directory(ec))
            {
                if(name.starts_with('.') || (relative.empty() && IsHiddenRootFolder(name)))
                {
                    continue;
                }
                mFolders.push_back(path);
                scan(it->path(), path);
                continue;
            }
            if(!it->is_regular_file(ec) || IsHiddenFile(Lower(name)))
            {
                continue;
            }

            AssetRecord record {.type = ClassifyFile(it->path()), .path = path, .name = name};
            if(record.type == AssetType::Prefab)
            {
                record.name = it->path().stem().string();
            }
            std::error_code statError;
            record.size = it->file_size(statError);
            if(statError)
            {
                record.size = 0;
            }
            record.modified = it->last_write_time(statError).time_since_epoch().count();
            mRecords.push_back(std::move(record));
        }
    }

    const AssetRecord *AssetDatabase::Find(std::string_view path) const
    {
        const auto it = std::ranges::lower_bound(mRecords, path, {}, &AssetRecord::path);
        return it != mRecords.end() && it->path == path ? &*it : nullptr;
    }

    std::vector<std::string> FindReferences(const std::filesystem::path &projectRoot,
                                            std::string_view assetPath)
    {
        std::vector<std::string> found;
        if(projectRoot.empty() || assetPath.empty())
        {
            return found;
        }

        // A reference is the whole path inside a JSON string, optionally after a "scheme:"
        // prefix and before a "#index" suffix (model owned materials).
        const auto mentions = [assetPath](const std::string &text) {
            for(auto at = text.find(assetPath); at != std::string::npos;
                at      = text.find(assetPath, at + 1))
            {
                const auto after = at + assetPath.size();
                const bool opens = at > 0 && (text[at - 1] == '"' || text[at - 1] == ':');
                const bool closes =
                    after < text.size() && (text[after] == '"' || text[after] == '#');
                if(opens && closes)
                {
                    return true;
                }
            }
            return false;
        };

        for(const auto *folder: {"Scenes", "Resources"})
        {
            std::error_code ec;
            for(std::filesystem::recursive_directory_iterator it(projectRoot / folder, ec), end;
                !ec && it != end; it.increment(ec))
            {
                const auto name = Lower(it->path().filename().string());
                if(!it->is_regular_file(ec) || IsHiddenFile(name) ||
                   (!name.ends_with(".json") && !name.ends_with(".prefab")))
                {
                    continue;
                }
                std::ifstream input(it->path(), std::ios::binary);
                const std::string text {std::istreambuf_iterator<char>(input), {}};
                if(mentions(text))
                {
                    found.push_back(
                        it->path().lexically_relative(projectRoot).generic_string());
                }
            }
        }
        std::ranges::sort(found);
        return found;
    }
} // namespace editorassets
