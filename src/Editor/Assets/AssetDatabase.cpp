#include "AssetDatabase.hpp"

#include "AssetReferences.hpp"

#include <algorithm>
#include <cctype>
#include <system_error>
#include <unordered_set>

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
            {"model",     AssetType::Model    },
            {"mesh",      AssetType::Model    },
            {"texture",   AssetType::Texture  },
            {"material",  AssetType::Material },
            {"prefab",    AssetType::Prefab   },
            {"bank",      AssetType::Bank     },
            {"audio",     AssetType::AudioClip},
            {"clip",      AssetType::AudioClip},
            {"font",      AssetType::Font     },
            {"mixer",     AssetType::Mixer    },
            {"primitive", AssetType::Primitive},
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
        case AssetType::Mixer:
            return "Audio Mixer";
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
        if(name.ends_with(".audiomixer.json"))
        {
            return AssetType::Mixer;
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
        TypeMask typed   = 0;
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

    bool AssetRecord::SameAs(const AssetRecord &other) const
    {
        if(type != other.type)
        {
            return false;
        }
        switch(type)
        {
        case AssetType::Material:
            return materialId == other.materialId;
        case AssetType::Primitive:
            return primitive == other.primitive;
        default:
            return path == other.path;
        }
    }

    AssetRecord AssetRecord::File(AssetType type, std::string path)
    {
        const std::filesystem::path file(path);
        auto name = type == AssetType::Prefab ? file.stem().string() : file.filename().string();
        return {.type = type, .path = std::move(path), .name = std::move(name)};
    }

    AssetRecord AssetRecord::Material(std::uint32_t materialId, std::string name)
    {
        return {.type = AssetType::Material, .name = std::move(name), .materialId = materialId};
    }

    bool AssetDatabase::Refresh(const std::filesystem::path &resourcesRoot)
    {
        const auto now = std::chrono::steady_clock::now();
        if(resourcesRoot != mRoot)
        {
            for(auto h: mFiles)
            {
                erase(h);
            }
            mFiles.clear();
            SetVirtual({}, true);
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

        std::vector<AssetRecord> scanned;
        mFolders.clear();
        mStamps.clear();
        scan(mRoot, {}, scanned);
        std::ranges::sort(scanned, {}, &AssetRecord::path);
        // Merge sorted paths. Inserting a file earlier in the list must not change
        // existing handles, and removed slots must reject delayed thumbnail results.
        for(std::size_t i = 0; i < mByType.size(); ++i)
        {
            const auto type = static_cast<AssetType>(i);
            if(type != AssetType::Primitive && type != AssetType::Material)
            {
                mByType[i].clear();
            }
        }
        std::vector<AssetHandle> files;
        files.reserve(scanned.size());
        auto old = mFiles.begin();
        for(auto &record: scanned)
        {
            while(old != mFiles.end() && Resolve(*old)->path < record.path)
            {
                erase(*old++);
            }
            const auto type = record.type;
            if(old != mFiles.end() && Resolve(*old)->path == record.path)
            {
                record.handle = *old++;
                files.push_back(record.handle);
                mSlots[record.handle.index].record = std::move(record);
            }
            else
            {
                files.push_back(insert(std::move(record)));
            }
            mByType[static_cast<unsigned>(type)].push_back(files.back());
        }
        while(old != mFiles.end())
        {
            erase(*old++);
        }
        mFiles.swap(files);
        std::ranges::sort(mFolders);
        mNextCheck = now + std::chrono::seconds(1);
        mDirty     = false;
        ++mRevision;
        return true;
    }

    void AssetDatabase::scan(const std::filesystem::path &directory, const std::string &relative,
                             std::vector<AssetRecord> &scanned)
    {
        std::error_code ec;
        // Recorded before listing, so a change made during the scan triggers another one.
        mStamps.push_back({directory, std::filesystem::last_write_time(directory, ec)});
        for(std::filesystem::directory_iterator it(directory, ec), end; it != end; it.increment(ec))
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
                scan(it->path(), path, scanned);
                continue;
            }
            if(!it->is_regular_file(ec) || IsHiddenFile(Lower(name)))
            {
                continue;
            }

            AssetRecord record{.type = ClassifyFile(it->path()), .path = path, .name = name};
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
            scanned.push_back(std::move(record));
        }
    }

    AssetHandle AssetDatabase::insert(AssetRecord record)
    {
        if(mFree.empty())
        {
            mFree.push_back(static_cast<std::uint32_t>(mSlots.size()));
            mSlots.emplace_back();
        }
        const auto index = mFree.back();
        mFree.pop_back();
        auto &slot    = mSlots[index];
        record.handle = {index, slot.generation};
        slot.record   = std::move(record);
        return slot.record.handle;
    }

    void AssetDatabase::erase(AssetHandle h)
    {
        auto &slot  = mSlots[h.index];
        slot.record = {};
        slot.loaded = {};
        if(++slot.generation != 0)
        {
            mFree.push_back(h.index);
        }
    }

    const AssetRecord *AssetDatabase::Resolve(AssetHandle h) const
    {
        if(!h || h.index >= mSlots.size()) return nullptr;
        const auto &record = mSlots[h.index].record;
        return record.handle == h ? &record : nullptr;
    }

    const AssetRecord *AssetDatabase::Find(std::string_view path) const
    {
        const auto it = std::ranges::lower_bound(
            mFiles, path, {}, [this](AssetHandle h) { return std::string_view(Resolve(h)->path); });
        return it != mFiles.end() && Resolve(*it)->path == path ? Resolve(*it) : nullptr;
    }

    AssetHandle AssetDatabase::HandleOf(const AssetRecord &item) const
    {
        if(item.handle) return Resolve(item.handle) ? item.handle : AssetHandle{};
        if(item.type == AssetType::Material)
        {
            const auto it = mMaterials.find(item.materialId);
            return it == mMaterials.end() ? AssetHandle{} : it->second;
        }
        if(item.type == AssetType::Primitive)
        {
            for(auto h: ByType(item.type))
            {
                if(Resolve(h)->primitive == item.primitive) return h;
            }
            return {};
        }
        const auto *record = Find(item.path);
        return record ? record->handle : AssetHandle{};
    }

    void AssetDatabase::NotifyMove(std::string_view from, std::string_view to)
    {
        if(const auto *record = Find(from); record && !Find(to))
        {
            auto &slot       = mSlots[record->handle.index];
            slot.loaded      = {};
            slot.record.path = to;
            std::ranges::sort(mFiles, {},
                              [this](AssetHandle h) { return std::string_view(Resolve(h)->path); });
        }
        Invalidate();
    }

    void AssetDatabase::SetVirtual(std::vector<AssetRecord> records, bool reset)
    {
        // A default material can also appear in the registry. Keep one entry per ID.
        std::unordered_set<std::uint32_t> materialIds;
        std::unordered_set<fg::PrimitiveType> primitives;
        std::erase_if(records, [&](const AssetRecord &record) {
            if(record.type == AssetType::Primitive)
            {
                return !primitives.insert(record.primitive).second;
            }
            return record.type != AssetType::Material ||
                   !materialIds.insert(record.materialId).second;
        });

        // Match the old IDs before changing either index. Runtime IDs may be recycled
        // across registry generations, even when the project root stays the same.
        std::vector<AssetHandle> retained;
        std::unordered_set<AssetHandle, AssetHandleHash> keep;
        retained.reserve(records.size());
        for(const auto &record: records)
        {
            const AssetRecord identity{.type       = record.type,
                                       .materialId = record.materialId,
                                       .primitive  = record.primitive};
            retained.push_back(reset ? AssetHandle{} : HandleOf(identity));
            if(retained.back()) keep.insert(retained.back());
        }
        for(auto type: {AssetType::Material, AssetType::Primitive})
        {
            auto &group = mByType[static_cast<unsigned>(type)];
            for(auto h: group)
            {
                if(reset || !keep.contains(h)) erase(h);
            }
            group.clear();
        }
        mMaterials.clear();
        for(std::size_t i = 0; i < records.size(); ++i)
        {
            auto &record    = records[i];
            const auto type = record.type;
            const auto id   = record.materialId;
            auto h          = retained[i];
            if(h)
                mSlots[h.index].record.name = std::move(record.name);
            else
                h = insert(std::move(record));
            mByType[static_cast<unsigned>(type)].push_back(h);
            if(type == AssetType::Material) mMaterials.emplace(id, h);
        }
        ++mRevision;
    }

    std::vector<std::string> FindReferences(const std::filesystem::path &projectRoot,
                                            std::string_view assetPath)
    {
        std::vector<std::string> found;
        if(projectRoot.empty() || assetPath.empty())
        {
            return found;
        }

        for(const auto &file: ReferencingFiles(projectRoot))
        {
            std::string text = ReadText(file);
            if(RewriteReferences(text, assetPath, assetPath))
            {
                found.push_back(file.lexically_relative(projectRoot).generic_string());
            }
        }
        std::ranges::sort(found);
        return found;
    }
} // namespace editorassets
