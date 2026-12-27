#include <Frigga/Scene/SceneSidecar.hpp>

#include <cstdint>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr std::string_view kExtension = ".fgterrain";
        constexpr std::size_t kHexDigits      = 16;

        /// 64-bit FNV-1a: fixed across builds and platforms, unlike std::hash.
        std::uint64_t Fnv1a(std::span<const std::byte> bytes)
        {
            std::uint64_t hash = 14695981039346656037ull;
            for(const auto byte: bytes)
            {
                hash ^= static_cast<std::uint8_t>(byte);
                hash *= 1099511628211ull;
            }
            return hash;
        }

        bool IsLowerHex(char c)
        {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        }
    } // namespace

    std::string SceneSidecarFileName(std::string_view sceneStem, std::span<const std::byte> bytes)
    {
        static constexpr char kDigits[] = "0123456789abcdef";
        const auto hash                 = Fnv1a(bytes);
        std::string name(sceneStem);
        name += '.';
        for(std::size_t i = 0; i < kHexDigits; ++i)
        {
            name += kDigits[(hash >> (4 * (kHexDigits - 1 - i))) & 0xFu];
        }
        name += kExtension;
        return name;
    }

    bool IsSceneSidecarFileName(std::string_view fileName, std::string_view sceneStem)
    {
        const auto expected = sceneStem.size() + 1 + kHexDigits + kExtension.size();
        if(sceneStem.empty() || fileName.size() != expected || !fileName.starts_with(sceneStem) ||
           fileName[sceneStem.size()] != '.' || !fileName.ends_with(kExtension))
        {
            return false;
        }
        for(std::size_t i = 0; i < kHexDigits; ++i)
        {
            if(!IsLowerHex(fileName[sceneStem.size() + 1 + i]))
            {
                return false;
            }
        }
        return true;
    }

    bool IsPlainSceneSidecarName(std::string_view fileName)
    {
        if(fileName.size() <= kExtension.size() || !fileName.ends_with(kExtension))
        {
            return false;
        }
        if(fileName.find_first_of("/\\:") != std::string_view::npos ||
           fileName.find("..") != std::string_view::npos)
        {
            return false;
        }
        return true;
    }

    std::vector<std::string> SceneSidecarReferences(std::string_view sceneJson)
    {
        // Walks the JSON strings, honouring backslash escapes, so a quote inside a string cannot
        // shift the pairing and hide a later reference.
        std::vector<std::string> names;
        std::size_t i = 0;
        while(i < sceneJson.size())
        {
            if(sceneJson[i] != '"')
            {
                ++i;
                continue;
            }
            std::size_t end = i + 1;
            while(end < sceneJson.size() && sceneJson[end] != '"')
            {
                end += sceneJson[end] == '\\' ? 2 : 1;
            }
            if(end >= sceneJson.size())
            {
                break;
            }
            const auto text = sceneJson.substr(i + 1, end - i - 1);
            if(IsPlainSceneSidecarName(text))
            {
                names.emplace_back(text);
            }
            i = end + 1;
        }
        return names;
    }
} // namespace FRIGGA_NAMESPACE
