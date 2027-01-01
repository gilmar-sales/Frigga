#include "ModuleContents.hpp"

#include <Frigga/ECS/EcsLayout.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>

namespace
{
    bool IsIdentifier(char ch)
    {
        return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_';
    }

    std::string_view Trim(std::string_view text)
    {
        while(!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
        {
            text.remove_prefix(1);
        }
        while(!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
        {
            text.remove_suffix(1);
        }
        return text;
    }

    /// Two copies of a source with the same length and positions.
    struct MaskedSource
    {
        std::string code; ///< Comments blanked.
        std::string mask; ///< Comments and literal contents blanked: safe to search and match.
    };

    MaskedSource Mask(std::string_view source)
    {
        MaskedSource out{std::string(source), std::string(source)};
        const auto blank = [](std::string &text, std::size_t from, std::size_t to) {
            for(std::size_t i = from; i < to && i < text.size(); ++i)
            {
                if(text[i] != '\n')
                {
                    text[i] = ' ';
                }
            }
        };

        std::size_t i = 0;
        while(i < source.size())
        {
            if(source.substr(i, 2) == "//" || source.substr(i, 2) == "/*")
            {
                const bool line = source[i + 1] == '/';
                auto end        = line ? source.find('\n', i) : source.find("*/", i + 2);
                end = end == std::string_view::npos ? source.size() : end + (line ? 0 : 2);
                blank(out.code, i, end);
                blank(out.mask, i, end);
                i = end;
            }
            // A quote after an identifier character is a digit separator (1'000).
            else if(source[i] == '"' ||
                    (source[i] == '\'' && (i == 0 || !IsIdentifier(source[i - 1]))))
            {
                const char quote = source[i];
                std::size_t end  = i + 1;
                while(end < source.size() && source[end] != quote && source[end] != '\n')
                {
                    end += source[end] == '\\' ? 2 : 1;
                }
                blank(out.mask, i + 1, end);
                i = end + 1;
            }
            else
            {
                ++i;
            }
        }
        return out;
    }

    /// Position of the bracket closing the one at @p open, or npos.
    std::size_t FindClose(std::string_view mask, std::size_t open, char openCh, char closeCh)
    {
        int depth = 0;
        for(std::size_t i = open; i < mask.size(); ++i)
        {
            if(mask[i] == openCh)
            {
                ++depth;
            }
            else if(mask[i] == closeCh && --depth == 0)
            {
                return i;
            }
        }
        return std::string_view::npos;
    }

    std::size_t SkipSpaces(std::string_view text, std::size_t i)
    {
        while(i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
        {
            ++i;
        }
        return i;
    }

    std::vector<std::string_view> SplitArguments(std::string_view code, std::string_view mask)
    {
        std::vector<std::string_view> out;
        int depth         = 0;
        std::size_t start = 0;
        for(std::size_t i = 0; i < mask.size(); ++i)
        {
            const char ch = mask[i];
            if(ch == '(' || ch == '{' || ch == '[' || ch == '<')
            {
                ++depth;
            }
            else if(ch == ')' || ch == '}' || ch == ']' || ch == '>')
            {
                --depth;
            }
            else if(ch == ',' && depth == 0)
            {
                out.push_back(Trim(code.substr(start, i - start)));
                start = i + 1;
            }
        }
        if(const auto last = Trim(code.substr(start)); !last.empty())
        {
            out.push_back(last);
        }
        return out;
    }

    /// The text of a string literal argument; any other expression is returned as written.
    std::string Unquote(std::string_view argument)
    {
        if(argument.size() >= 2 && argument.front() == '"' && argument.back() == '"')
        {
            argument = argument.substr(1, argument.size() - 2);
        }
        return std::string(argument);
    }

    template<typename T>
    void AddUnique(std::vector<T> &list, T value)
    {
        if(std::ranges::find(list, value) == list.end())
        {
            list.push_back(std::move(value));
        }
    }

    void ParseBody(std::string_view code, std::string_view mask, ModuleContents &contents)
    {
        for(auto dot = mask.find('.'); dot != std::string_view::npos; dot = mask.find('.', dot + 1))
        {
            const auto nameStart = SkipSpaces(mask, dot + 1);
            std::size_t nameEnd  = nameStart;
            while(nameEnd < mask.size() && IsIdentifier(mask[nameEnd]))
            {
                ++nameEnd;
            }
            const auto call = mask.substr(nameStart, nameEnd - nameStart);

            const auto angle = SkipSpaces(mask, nameEnd);
            if(angle >= mask.size() || mask[angle] != '<')
            {
                continue;
            }
            const auto angleEnd = FindClose(mask, angle, '<', '>');
            if(angleEnd == std::string_view::npos)
            {
                continue;
            }
            const auto paren = SkipSpaces(mask, angleEnd + 1);
            if(paren >= mask.size() || mask[paren] != '(')
            {
                continue;
            }
            const auto parenEnd = FindClose(mask, paren, '(', ')');
            if(parenEnd == std::string_view::npos)
            {
                continue;
            }

            const std::string type(Trim(code.substr(angle + 1, angleEnd - angle - 1)));
            const auto arguments = SplitArguments(code.substr(paren + 1, parenEnd - paren - 1),
                                                  mask.substr(paren + 1, parenEnd - paren - 1));

            if(call == "Component")
            {
                // (typeId, displayName, ...), or only a detach policy.
                std::string displayName;
                if(arguments.size() > 1 && arguments[1].starts_with('"'))
                {
                    displayName = Unquote(arguments[1]);
                }
                AddUnique(contents.components, ModuleComponentInfo{type, displayName});
            }
            else if(call == "System")
            {
                auto pipeline = arguments.empty() ? std::string(fg::kDefaultEcsPipelineName)
                                                  : Unquote(arguments[0]);
                AddUnique(contents.systems, ModuleSystemInfo{type, std::move(pipeline)});
            }
            else if(call == "Singleton" || call == "Scoped" || call == "Transient")
            {
                AddUnique(contents.services, ModuleServiceInfo{type, std::string(call)});
            }
        }
    }

    bool IsCppFile(const std::filesystem::path &path)
    {
        const auto extension = path.extension();
        return extension == ".cpp" || extension == ".hpp" || extension == ".h" ||
               extension == ".cc";
    }
} // namespace

void ParseModuleRegistrations(std::string_view source, ModuleContents &contents)
{
    constexpr std::string_view kMacro = "FRI_MODULE";

    const auto masked           = Mask(source);
    const std::string_view code = masked.code;
    const std::string_view mask = masked.mask;

    for(auto at = mask.find(kMacro); at != std::string_view::npos; at = mask.find(kMacro, at + 1))
    {
        // Skips longer names such as FRI_MODULE_API.
        const auto paren = SkipSpaces(mask, at + kMacro.size());
        if((at > 0 && IsIdentifier(mask[at - 1])) || paren >= mask.size() || mask[paren] != '(')
        {
            continue;
        }
        const auto parenEnd = FindClose(mask, paren, '(', ')');
        if(parenEnd == std::string_view::npos)
        {
            continue;
        }
        const auto brace = SkipSpaces(mask, parenEnd + 1);
        if(brace >= mask.size() || mask[brace] != '{')
        {
            continue;
        }
        const auto braceEnd = FindClose(mask, brace, '{', '}');
        if(braceEnd == std::string_view::npos)
        {
            continue;
        }
        ParseBody(code.substr(brace, braceEnd - brace), mask.substr(brace, braceEnd - brace),
                  contents);
    }
}

ModuleContents ScanModuleContents(const std::filesystem::path &moduleRoot)
{
    namespace fs = std::filesystem;

    ModuleContents contents;
    std::error_code ec;
    std::vector<fs::path> files;
    for(fs::recursive_directory_iterator it(moduleRoot, ec), end; !ec && it != end;
        it.increment(ec))
    {
        const auto name = it->path().filename();
        if(it->is_directory(ec) && (name == "build" || name == "tests"))
        {
            it.disable_recursion_pending();
        }
        else if(it->is_regular_file(ec) && IsCppFile(it->path()))
        {
            files.push_back(it->path());
        }
    }
    std::ranges::sort(files);

    for(const auto &file: files)
    {
        contents.sources.push_back(file.lexically_relative(moduleRoot).generic_string());
        std::ifstream stream(file, std::ios::binary);
        std::ostringstream buffer;
        buffer << stream.rdbuf();
        ParseModuleRegistrations(buffer.str(), contents);
    }
    return contents;
}
