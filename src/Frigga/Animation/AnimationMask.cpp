#include <Frigga/Animation/AnimationMask.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include <simdjson.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <system_error>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        void AppendJsonString(std::string &out, std::string_view value)
        {
            out.push_back('"');
            for(const char ch : value)
            {
                if(ch == '"' || ch == '\\')
                {
                    out.push_back('\\');
                    out.push_back(ch);
                }
                else if(static_cast<unsigned char>(ch) < 0x20)
                {
                    out += std::format("\\u{:04x}", static_cast<unsigned>(ch));
                }
                else
                {
                    out.push_back(ch);
                }
            }
            out.push_back('"');
        }

        [[nodiscard]] float SanitizeWeight(float weight)
        {
            return std::isfinite(weight) ? std::clamp(weight, 0.0f, 1.0f) : 0.0f;
        }

        bool Fail(std::string *error, std::string message)
        {
            if(error)
            {
                *error = std::move(message);
            }
            return false;
        }
    } // namespace

    std::filesystem::path
    AnimationMaskSidecarRelativePath(const std::filesystem::path &modelRelativePath)
    {
        const std::filesystem::path relative(modelRelativePath.generic_string());
        return relative.parent_path() /
               (relative.stem().string() + std::string(kAnimationMaskSidecarSuffix));
    }

    bool LoadAnimationMaskSidecar(const std::filesystem::path &absolutePath, AnimationMaskMap &out,
                                  std::string *error)
    {
        out.clear();

        simdjson::dom::parser parser;
        simdjson::dom::object root;
        if(parser.load(absolutePath.string()).get_object().get(root) != simdjson::SUCCESS)
        {
            return Fail(error, "Invalid animation mask JSON: " + absolutePath.string());
        }

        std::uint64_t version = 0;
        if(root["version"].get_uint64().get(version) != simdjson::SUCCESS ||
           version == 0 || version > FormatVersion::AnimationMaskSidecar)
        {
            return Fail(error, "Unsupported animation mask version: " + absolutePath.string());
        }

        simdjson::dom::element masksElement;
        if(root["masks"].get(masksElement) == simdjson::NO_SUCH_FIELD)
        {
            return true;
        }
        simdjson::dom::object masks;
        if(masksElement.get_object().get(masks) != simdjson::SUCCESS)
        {
            return Fail(error, "'masks' must be an object: " + absolutePath.string());
        }

        AnimationMaskMap loaded;
        for(const auto [maskName, maskValue] : masks)
        {
            simdjson::dom::object joints;
            if(maskValue.get_object().get(joints) != simdjson::SUCCESS)
            {
                return Fail(error, std::format("Mask '{}' must be an object: {}", maskName,
                                               absolutePath.string()));
            }
            auto &weights = loaded[std::string(maskName)];
            for(const auto [jointName, jointValue] : joints)
            {
                double weight = 0.0; // get_double also accepts integers
                if(jointValue.get_double().get(weight) != simdjson::SUCCESS)
                {
                    return Fail(error, std::format("Weight of '{}' in mask '{}' must be a number: {}",
                                                   jointName, maskName, absolutePath.string()));
                }
                weights[std::string(jointName)] = SanitizeWeight(static_cast<float>(weight));
            }
        }
        out = std::move(loaded);
        return true;
    }

    bool SaveAnimationMaskSidecar(const std::filesystem::path &absolutePath,
                                  const AnimationMaskMap &masks, std::string *error)
    {
        std::error_code ec;
        if(!absolutePath.parent_path().empty())
        {
            std::filesystem::create_directories(absolutePath.parent_path(), ec);
            if(ec)
            {
                return Fail(error, "Unable to create animation mask directory: " + ec.message());
            }
        }

        std::string out =
            std::format("{{\n  \"version\": {},\n  \"masks\": {{", FormatVersion::AnimationMaskSidecar);
        bool firstMask = true;
        for(const auto &[maskName, weights] : masks)
        {
            out += firstMask ? "\n    " : ",\n    ";
            firstMask = false;
            AppendJsonString(out, maskName);
            out += ": {";
            bool firstJoint = true;
            for(const auto &[jointName, rawWeight] : weights)
            {
                const float weight = SanitizeWeight(rawWeight);
                if(weight <= 0.0f)
                {
                    continue;
                }
                out += firstJoint ? "\n      " : ",\n      ";
                firstJoint = false;
                AppendJsonString(out, jointName);
                out += std::format(": {}", weight);
            }
            out += firstJoint ? "}" : "\n    }";
        }
        out += firstMask ? "}\n}\n" : "\n  }\n}\n";

        auto temporary = absolutePath;
        temporary += ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file.write(out.data(), static_cast<std::streamsize>(out.size()));
            file.close();
            if(!file)
            {
                std::filesystem::remove(temporary, ec);
                return Fail(error, "Unable to write animation masks: " + absolutePath.string());
            }
        }
        std::filesystem::rename(temporary, absolutePath, ec);
        if(ec)
        {
            const auto message = ec.message();
            std::filesystem::remove(temporary, ec);
            return Fail(error, "Unable to replace animation masks: " + message);
        }
        return true;
    }

    fra::BoneMask BuildBoneMask(const AnimationMaskWeights &weights, const fra::Skeleton &skeleton)
    {
        auto mask = fra::BoneMask::Filled(skeleton.JointCount(), 0.0f);
        for(std::uint32_t joint = 0; joint < skeleton.JointCount(); ++joint)
        {
            if(const auto it = weights.find(skeleton.names[joint]); it != weights.end())
            {
                mask.weights[joint] = SanitizeWeight(it->second);
            }
        }
        return mask;
    }

    void SetAnimationMaskWeight(AnimationMaskWeights &weights, const fra::Skeleton &skeleton,
                                std::uint32_t joint, float weight, bool withChildren)
    {
        const auto count = skeleton.JointCount();
        if(joint >= count)
        {
            return;
        }
        weight = SanitizeWeight(weight);

        // Joint order is not hierarchical (a parent may come after its child): walk up instead.
        const auto affected = [&](std::uint32_t candidate) {
            for(std::uint32_t steps = 0; steps < count; ++steps)
            {
                if(candidate == joint)
                {
                    return true;
                }
                const auto parent =
                    candidate < skeleton.parents.size() ? skeleton.parents[candidate] : -1;
                if(!withChildren || parent < 0 || static_cast<std::uint32_t>(parent) >= count)
                {
                    return false;
                }
                candidate = static_cast<std::uint32_t>(parent);
            }
            return false;
        };

        for(std::uint32_t i = 0; i < count; ++i)
        {
            if(!affected(i))
            {
                continue;
            }
            if(weight > 0.0f)
            {
                weights[skeleton.names[i]] = weight;
            }
            else
            {
                weights.erase(skeleton.names[i]);
            }
        }
    }

} // namespace FRIGGA_NAMESPACE
