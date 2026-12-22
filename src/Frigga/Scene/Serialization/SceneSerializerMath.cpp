#include "SceneSerializerInternal.hpp"


#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    bool ReadVec3(const std::vector<float> &values, fra::Vec3 &out)
    {
        if(values.size() == 3)
        {
            out = {values[0], values[1], values[2]};
            return true;
        }
        // simdjson may append into pre-seeded vectors (legacy snapshots / defaults).
        if(values.size() >= 6 && values.size() % 3 == 0)
        {
            const auto base = values.size() - 3;
            out = {values[base], values[base + 1], values[base + 2]};
            return true;
        }
        return false;
    }

    bool ReadQuat(const std::vector<float> &values, fra::Quat &out)
    {
        if(values.size() == 4)
        {
            // Files store wxyz; fra::Quat takes xyzw.
            out = fra::Quat(values[1], values[2], values[3], values[0]);
            return true;
        }
        if(values.size() >= 8 && values.size() % 4 == 0)
        {
            const auto base = values.size() - 4;
            out = fra::Quat(values[base + 1], values[base + 2], values[base + 3],
                            values[base]);
            return true;
        }
        return false;
    }

    bool ReadVec4(const std::vector<float> &values, fra::Vec4 &out)
    {
        if(values.size() == 4)
        {
            out = {values[0], values[1], values[2], values[3]};
            return true;
        }
        if(values.size() >= 8 && values.size() % 4 == 0)
        {
            const auto base = values.size() - 4;
            out = {values[base], values[base + 1], values[base + 2], values[base + 3]};
            return true;
        }
        return false;
    }

    bool ReadVec2(const std::vector<float> &values, fra::Vec2 &out)
    {
        if(values.size() == 2)
        {
            out = {values[0], values[1]};
            return true;
        }
        if(values.size() >= 4 && values.size() % 2 == 0)
        {
            const auto base = values.size() - 2;
            out = {values[base], values[base + 1]};
            return true;
        }
        return false;
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
