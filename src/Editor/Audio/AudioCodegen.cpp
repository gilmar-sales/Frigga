#include "AudioCodegen.hpp"

#include "Frigga/Audio/AudioBankIO.hpp"
#include "Frigga/Audio/AudioMixerDefinition.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace editoraudio
{
    namespace
    {
        // ASCII base letter of U+00C0..U+017F; '_' separates words.
        constexpr std::string_view kFolded = "AAAAAAACEEEEIIIIDNOOOOO_OUUUUYTs"
                                             "aaaaaaaceeeeiiiidnooooo_ouuuuyty"
                                             "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGg"
                                             "GgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
                                             "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSs"
                                             "SsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";

        /// Keywords, and macros common enough to break a header that declares them.
        bool isReserved(std::string_view name)
        {
            static const std::set<std::string_view> reserved{"alignas",
                                                             "alignof",
                                                             "and",
                                                             "and_eq",
                                                             "asm",
                                                             "auto",
                                                             "bitand",
                                                             "bitor",
                                                             "bool",
                                                             "break",
                                                             "case",
                                                             "catch",
                                                             "char",
                                                             "char8_t",
                                                             "char16_t",
                                                             "char32_t",
                                                             "class",
                                                             "compl",
                                                             "concept",
                                                             "const",
                                                             "consteval",
                                                             "constexpr",
                                                             "constinit",
                                                             "const_cast",
                                                             "continue",
                                                             "contract_assert",
                                                             "co_await",
                                                             "co_return",
                                                             "co_yield",
                                                             "decltype",
                                                             "default",
                                                             "delete",
                                                             "do",
                                                             "double",
                                                             "dynamic_cast",
                                                             "else",
                                                             "enum",
                                                             "explicit",
                                                             "export",
                                                             "extern",
                                                             "false",
                                                             "float",
                                                             "for",
                                                             "friend",
                                                             "goto",
                                                             "if",
                                                             "inline",
                                                             "int",
                                                             "long",
                                                             "mutable",
                                                             "namespace",
                                                             "new",
                                                             "noexcept",
                                                             "not",
                                                             "not_eq",
                                                             "nullptr",
                                                             "operator",
                                                             "or",
                                                             "or_eq",
                                                             "private",
                                                             "protected",
                                                             "public",
                                                             "register",
                                                             "reinterpret_cast",
                                                             "requires",
                                                             "return",
                                                             "short",
                                                             "signed",
                                                             "sizeof",
                                                             "static",
                                                             "static_assert",
                                                             "static_cast",
                                                             "struct",
                                                             "switch",
                                                             "template",
                                                             "this",
                                                             "thread_local",
                                                             "throw",
                                                             "true",
                                                             "try",
                                                             "typedef",
                                                             "typeid",
                                                             "typename",
                                                             "union",
                                                             "unsigned",
                                                             "using",
                                                             "virtual",
                                                             "void",
                                                             "volatile",
                                                             "wchar_t",
                                                             "while",
                                                             "xor",
                                                             "xor_eq",
                                                             "NULL",
                                                             "EOF",
                                                             "TRUE",
                                                             "FALSE",
                                                             "IN",
                                                             "OUT",
                                                             "DELETE",
                                                             "ERROR",
                                                             "assert",
                                                             "errno",
                                                             "min",
                                                             "max",
                                                             "near",
                                                             "far",
                                                             "small",
                                                             "interface",
                                                             "stdin",
                                                             "stdout",
                                                             "stderr"};
            return reserved.contains(name);
        }

        std::uint32_t nextCodepoint(std::string_view text, std::size_t &at)
        {
            const auto lead = static_cast<unsigned char>(text[at++]);
            if(lead < 0x80)
            {
                return lead;
            }
            const int extra     = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
            std::uint32_t value = lead & (0x3F >> extra);
            for(int i = 0; i < extra && at < text.size(); ++i)
            {
                value = (value << 6) | (static_cast<unsigned char>(text[at++]) & 0x3F);
            }
            return value;
        }

        std::string withoutScheme(std::string_view path, std::string_view scheme)
        {
            return std::string(path.starts_with(scheme) ? path.substr(scheme.size()) : path);
        }

        std::vector<std::string> split(std::string_view path)
        {
            std::vector<std::string> parts;
            for(std::size_t start = 0; start <= path.size();)
            {
                const auto end  = std::min(path.find('/', start), path.size());
                const auto part = path.substr(start, end - start);
                if(!part.empty())
                {
                    parts.emplace_back(part);
                }
                start = end + 1;
            }
            return parts;
        }

        std::string literal(std::string_view text)
        {
            std::string out = "\"";
            for(const char c: text)
            {
                if(c == '"' || c == '\\')
                {
                    out += '\\';
                    out += c;
                }
                else if(static_cast<unsigned char>(c) < 0x20)
                {
                    out += std::format("\\{:03o}", static_cast<unsigned char>(c));
                }
                else
                {
                    out += c;
                }
            }
            return out + '"';
        }

        std::string unique(const std::string &wanted, std::set<std::string> &used)
        {
            std::string name = wanted;
            for(int i = 2; !used.insert(name).second; ++i)
            {
                name = wanted + (wanted.ends_with('_') ? "" : "_") + std::to_string(i);
            }
            return name;
        }

        struct Folder
        {
            std::map<std::string, Folder> folders;
            std::vector<std::pair<std::string, std::string>> events; ///< Name, path.
        };

        void writeFolder(std::ostringstream &out, const Folder &folder, const std::string &indent,
                         std::set<std::string> used)
        {
            for(const auto &[name, child]: folder.folders)
            {
                used.insert(name);
            }
            for(const auto &[name, path]: folder.events)
            {
                out << indent << "inline constexpr ::fg::AudioEventRef " << unique(name, used)
                    << "{" << literal(path) << "};\n";
            }
            for(const auto &[name, child]: folder.folders)
            {
                out << indent << "namespace " << name << "\n" << indent << "{\n";
                writeFolder(out, child, indent + "    ", {});
                out << indent << "} // namespace " << name << "\n";
            }
        }

        void sortUnique(std::vector<std::string> &values)
        {
            std::ranges::sort(values);
            const auto [first, last] = std::ranges::unique(values);
            values.erase(first, last);
            std::erase(values, std::string{});
        }

        void writeNames(std::ostringstream &out, std::string_view space,
                        const std::vector<std::string> &values, std::string_view scheme)
        {
            if(values.empty())
            {
                return;
            }
            out << "\n    namespace " << space << "\n    {\n";
            std::set<std::string> used;
            for(const auto &value: values)
            {
                // Flat, with '_' between levels: a bus and its children would otherwise clash.
                std::string name;
                for(const auto &part: split(withoutScheme(value, scheme)))
                {
                    const auto id = MakeIdentifier(part);
                    name += name.empty() ? id : (name.ends_with('_') ? "" : "_") + id;
                }
                out << "        inline constexpr ::std::string_view "
                    << unique(name.empty() ? "Unnamed" : name, used) << "{" << literal(value)
                    << "};\n";
            }
            out << "    } // namespace " << space << "\n";
        }
    } // namespace

    std::string MakeIdentifier(std::string_view name)
    {
        std::string out;
        bool wordStart = true;
        const auto add = [&](char c) {
            out += wordStart ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
            wordStart = false;
        };
        for(std::size_t at = 0; at < name.size();)
        {
            const auto cp = nextCodepoint(name, at);
            if(cp < 0x80)
            {
                if(std::isalnum(static_cast<int>(cp)))
                {
                    add(static_cast<char>(cp));
                }
                else
                {
                    wordStart = true;
                }
            }
            else if(cp >= 0xC0 && cp < 0xC0 + kFolded.size())
            {
                const char folded = kFolded[cp - 0xC0];
                if(folded == '_')
                {
                    wordStart = true;
                }
                else
                {
                    add(folded);
                }
            }
            else if(cp < 0x300 || cp > 0x36F) // Combining accents vanish with their letter kept.
            {
                for(const char c: std::format("u{:04X}", cp))
                {
                    add(c);
                }
            }
        }
        if(out.empty())
        {
            return "Unnamed";
        }
        if(std::isdigit(static_cast<unsigned char>(out.front())))
        {
            out.insert(out.begin(), '_');
        }
        if(isReserved(out))
        {
            out += '_';
        }
        return out;
    }

    std::string GenerateAudioHeader(AudioCodeInput input)
    {
        sortUnique(input.events);
        sortUnique(input.buses);
        sortUnique(input.parameters);
        sortUnique(input.snapshots);

        Folder root;
        for(const auto &path: input.events)
        {
            auto parts = split(withoutScheme(path, "event:/"));
            if(parts.empty())
            {
                continue;
            }
            Folder *folder = &root;
            for(std::size_t i = 0; i + 1 < parts.size(); ++i)
            {
                auto name = MakeIdentifier(parts[i]);
                // Audio::Bus, Audio::Param and Audio::Snapshot belong to the mixer.
                if(folder == &root && (name == "Bus" || name == "Param" || name == "Snapshot"))
                {
                    name += "Events";
                }
                folder = &folder->folders[name];
            }
            folder->events.emplace_back(MakeIdentifier(parts.back()), path);
        }

        std::ostringstream out;
        out << "// Generated by the Frigga Editor from the audio banks and the mixer. Do not "
               "edit.\n"
               "#pragma once\n\n"
               "#include <Frigga/Audio/AudioEventRef.hpp>\n\n"
               "#include <string_view>\n\n"
               "namespace Audio\n{\n";
        writeFolder(out, root, "    ", {"Bus", "Param", "Snapshot"});
        writeNames(out, "Bus", input.buses, "bus:/");
        writeNames(out, "Param", input.parameters, {});
        writeNames(out, "Snapshot", input.snapshots, {});
        out << "} // namespace Audio\n";
        return out.str();
    }

    CodegenResult WriteAudioHeader(const std::filesystem::path &projectRoot,
                                   const std::filesystem::path &resourcesRoot, std::string *error)
    {
        AudioCodeInput input;
        std::error_code ec;
        const auto banks = resourcesRoot / "Audio" / "Banks";
        for(std::filesystem::directory_iterator it(banks, ec), end; !ec && it != end;
            it.increment(ec))
        {
            if(!it->path().filename().string().ends_with(".audiobank.json"))
            {
                continue;
            }
            fg::AudioBankDefinition bank;
            if(!fg::LoadAudioBankFile(it->path(), bank, error))
            {
                return CodegenResult::Failed;
            }
            for(const auto &event: bank.events)
            {
                input.events.push_back(event.path);
            }
        }

        fg::AudioMixerDefinition mixer = fg::DefaultAudioMixer();
        const auto mixerFile           = resourcesRoot / fg::kAudioMixerRelativePath;
        if(std::filesystem::is_regular_file(mixerFile, ec) &&
           !fg::LoadAudioMixerFile(mixerFile, mixer, error))
        {
            return CodegenResult::Failed;
        }
        for(const auto &bus: mixer.buses)
        {
            input.buses.push_back(bus.path);
        }
        for(const auto &parameter: mixer.parameters)
        {
            input.parameters.push_back(parameter.name);
        }
        for(const auto &snapshot: mixer.snapshots)
        {
            input.snapshots.push_back(snapshot.name);
        }

        const auto text   = GenerateAudioHeader(std::move(input));
        const auto target = projectRoot / kAudioHeaderRelativePath;
        if(std::ifstream current(target, std::ios::binary); current)
        {
            std::ostringstream buffer;
            buffer << current.rdbuf();
            if(buffer.str() == text)
            {
                return CodegenResult::Unchanged;
            }
        }
        std::filesystem::create_directories(target.parent_path(), ec);
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        out << text;
        if(!out.flush())
        {
            if(error)
            {
                *error = "Failed to write " + target.string();
            }
            return CodegenResult::Failed;
        }
        return CodegenResult::Written;
    }
} // namespace editoraudio
