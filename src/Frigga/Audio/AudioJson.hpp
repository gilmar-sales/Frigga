#pragma once

// Shared by the bank and mixer serializers. Internal: not part of the SDK.

#include <Frigga/Serialization/JsonPretty.hpp>

#include <simdjson.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace FRIGGA_NAMESPACE::AudioJson
{
    inline bool Fail(std::string *error, std::string message)
    {
        if(error)
        {
            *error = std::move(message);
        }
        return false;
    }

    /// Emits minified JSON; Text() lays it out for diffs.
    class Writer
    {
      public:
        void Open(char bracket)
        {
            separate();
            mOut += bracket;
        }

        void Close(char bracket)
        {
            mOut += bracket;
        }

        void Key(std::string_view key)
        {
            Value(key);
            mOut += ':';
        }

        void Value(std::string_view text)
        {
            separate();
            mOut += '"';
            for(const char ch: text)
            {
                if(ch == '"' || ch == '\\')
                {
                    mOut += '\\';
                    mOut += ch;
                }
                else if(static_cast<unsigned char>(ch) < 0x20)
                {
                    mOut += std::format("\\u{:04x}", static_cast<int>(ch));
                }
                else
                {
                    mOut += ch;
                }
            }
            mOut += '"';
        }

        void Value(const std::string &text)
        {
            Value(std::string_view(text));
        }

        void Value(float number)
        {
            separate();
            if(!std::isfinite(number))
            {
                mOut += "0.0";
                return;
            }
            // Shortest form that reads back as the same float.
            auto text = std::format("{}", number);
            if(text.find_first_of(".e") == std::string::npos)
            {
                text += ".0";
            }
            mOut += text;
        }

        void Value(std::same_as<bool> auto flag)
        {
            separate();
            mOut += flag ? "true" : "false";
        }

        template<std::integral T>
            requires(!std::same_as<T, bool>)
        void Value(T number)
        {
            separate();
            mOut += std::to_string(number);
        }

        template<class T>
        void Field(std::string_view key, const T &value)
        {
            Key(key);
            Value(value);
        }

        /// Writes the field only when it differs from what a missing key reads as.
        template<class T>
        void Field(std::string_view key, const T &value, const std::type_identity_t<T> &fallback)
        {
            if(value != fallback)
            {
                Field(key, value);
            }
        }

        [[nodiscard]] std::string Text() const
        {
            return PrettifyJson(mOut) + "\n";
        }

      private:
        void separate()
        {
            if(!mOut.empty() && mOut.back() != '{' && mOut.back() != '[' && mOut.back() != ':')
            {
                mOut += ',';
            }
        }

        std::string mOut;
    };

    // Readers leave @p out untouched when the key is missing or has another type.

    inline void Read(const simdjson::dom::element &value, std::string &out)
    {
        std::string_view text;
        if(value.get_string().get(text) == simdjson::SUCCESS)
        {
            out.assign(text);
        }
    }

    inline void Read(const simdjson::dom::element &value, bool &out)
    {
        bool flag = false;
        if(value.get_bool().get(flag) == simdjson::SUCCESS)
        {
            out = flag;
        }
    }

    inline void Read(const simdjson::dom::element &value, float &out)
    {
        double number = 0.0;
        if(value.get_double().get(number) == simdjson::SUCCESS && std::isfinite(number))
        {
            out = static_cast<float>(number);
        }
    }

    template<std::integral T>
        requires(!std::same_as<T, bool>)
    void Read(const simdjson::dom::element &value, T &out)
    {
        double number = 0.0;
        if(value.get_double().get(number) == simdjson::SUCCESS && std::isfinite(number))
        {
            out = static_cast<T>(std::clamp(number,
                                            static_cast<double>(std::numeric_limits<T>::min()),
                                            static_cast<double>(std::numeric_limits<T>::max())));
        }
    }

    template<class T>
    void Read(const simdjson::dom::object &object, std::string_view key, T &out)
    {
        simdjson::dom::element value;
        if(object[key].get(value) == simdjson::SUCCESS)
        {
            Read(value, out);
        }
    }

    /// Calls @p visit for each object of the array at @p key, until it returns false.
    template<class Visit>
    bool ForEachObject(const simdjson::dom::object &object, std::string_view key, Visit &&visit)
    {
        simdjson::dom::array array;
        if(object[key].get_array().get(array) != simdjson::SUCCESS)
        {
            return true;
        }
        for(const auto element: array)
        {
            simdjson::dom::object item;
            if(element.get_object().get(item) == simdjson::SUCCESS && !visit(item))
            {
                return false;
            }
        }
        return true;
    }

    /// False when the key holds something that is not one of @p names (indexed by enum value).
    template<class Enum, std::size_t N>
    bool ReadEnum(const simdjson::dom::object &object, std::string_view key,
                  const std::array<std::string_view, N> &names, Enum &out, const std::string &where,
                  std::string *error)
    {
        simdjson::dom::element value;
        if(object[key].get(value) != simdjson::SUCCESS)
        {
            return true;
        }
        std::string_view text;
        if(value.get_string().get(text) != simdjson::SUCCESS)
        {
            return Fail(error, std::format("{}: '{}' must be a string", where, key));
        }
        const auto found = std::ranges::find(names, text);
        if(found == names.end())
        {
            return Fail(error, std::format("{}: unknown {} '{}'", where, key, text));
        }
        out = static_cast<Enum>(found - names.begin());
        return true;
    }

    /// Parses the root object of a versioned document. @p parser owns the result.
    inline bool ParseDocument(simdjson::dom::parser &parser, std::string_view json,
                              std::uint32_t supportedVersion, std::string_view what,
                              simdjson::dom::object &root, std::string *error)
    {
        const simdjson::padded_string padded{json};
        simdjson::dom::element document;
        if(parser.parse(padded).get(document) != simdjson::SUCCESS)
        {
            return Fail(error, std::format("invalid {} JSON", what));
        }
        if(document.get_object().get(root) != simdjson::SUCCESS)
        {
            return Fail(error, std::format("{} root must be a JSON object", what));
        }
        double version = 0.0;
        if(root["version"].get_double().get(version) == simdjson::SUCCESS &&
           version > supportedVersion)
        {
            return Fail(error, std::format("{} version {} is newer than the supported version {}",
                                           what, version, supportedVersion));
        }
        return true;
    }

    inline bool ReadFile(const std::filesystem::path &path, std::string_view what, std::string &out,
                         std::string *error)
    {
        std::ifstream file(path, std::ios::binary);
        if(!file)
        {
            return Fail(error, std::format("unable to open {}: {}", what, path.string()));
        }
        std::ostringstream buffer;
        buffer << file.rdbuf();
        out = std::move(buffer).str();
        return true;
    }

    /// Writes beside the target and renames over it, so a failure keeps the previous file.
    inline bool WriteFile(const std::filesystem::path &path, std::string_view what,
                          std::string_view text, std::string *error)
    {
        std::error_code ec;
        if(!path.parent_path().empty())
        {
            std::filesystem::create_directories(path.parent_path(), ec);
            if(ec)
            {
                return Fail(error,
                            std::format("unable to create {} directory: {}", what, ec.message()));
            }
        }

        auto temporary = path;
        temporary += ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file.write(text.data(), static_cast<std::streamsize>(text.size()));
            file.close();
            if(!file)
            {
                std::filesystem::remove(temporary, ec);
                return Fail(error, std::format("unable to write {}: {}", what, path.string()));
            }
        }
        std::filesystem::rename(temporary, path, ec);
        if(ec)
        {
            const auto message = ec.message();
            std::filesystem::remove(temporary, ec);
            return Fail(error, std::format("unable to replace {}: {}", what, message));
        }
        return true;
    }

} // namespace FRIGGA_NAMESPACE::AudioJson
