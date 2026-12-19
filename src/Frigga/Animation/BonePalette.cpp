#include <Frigga/Animation/BonePalette.hpp>

#include <algorithm>
#include <iterator>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    BonePalette::BonePalette(std::uint32_t capacity): mCapacity(std::max(1u, capacity)) {}

    void BonePalette::BeginFrame()
    {
        ++mFrame;
    }

    bool BonePalette::Retain(std::uint32_t offset, std::uint32_t count, fr::Entity owner)
    {
        const auto it = mRanges.find(offset);
        if(it == mRanges.end() || it->second.owner != owner || it->second.count != count)
        {
            return false;
        }
        it->second.frame = mFrame;
        return true;
    }

    std::optional<std::uint32_t> BonePalette::Acquire(std::uint32_t count, fr::Entity owner)
    {
        if(count == 0 || count > mCapacity)
        {
            return std::nullopt;
        }

        std::optional<std::uint32_t> offset;
        // First fit among freed blocks keeps the palette compact.
        for(auto it = mFree.begin(); it != mFree.end(); ++it)
        {
            if(it->second < count)
            {
                continue;
            }
            offset               = it->first;
            const auto remaining = it->second - count;
            mFree.erase(it);
            if(remaining > 0)
            {
                mFree.emplace(*offset + count, remaining);
            }
            break;
        }

        if(!offset)
        {
            if(count > mCapacity - mTop)
            {
                return std::nullopt;
            }
            offset = mTop;
            mTop += count;
        }

        mRanges[*offset] = Range{.count = count, .owner = owner, .frame = mFrame};
        mUsed += count;
        return offset;
    }

    std::size_t BonePalette::EndFrame()
    {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> stale;
        for(const auto &[offset, range]: mRanges)
        {
            if(range.frame != mFrame)
            {
                stale.emplace_back(offset, range.count);
            }
        }
        for(const auto &[offset, count]: stale)
        {
            mRanges.erase(offset);
            mUsed -= count;
            release(offset, count);
        }
        return stale.size();
    }

    void BonePalette::release(std::uint32_t offset, std::uint32_t count)
    {
        auto [it, inserted] = mFree.emplace(offset, count);
        if(!inserted)
        {
            return;
        }

        // Merge with the following block.
        if(const auto next = std::next(it);
           next != mFree.end() && it->first + it->second == next->first)
        {
            it->second += next->second;
            mFree.erase(next);
        }
        // Merge with the preceding block.
        if(it != mFree.begin())
        {
            const auto prev = std::prev(it);
            if(prev->first + prev->second == it->first)
            {
                prev->second += it->second;
                mFree.erase(it);
                it = prev;
            }
        }
        // A free block touching the top shrinks the high-water mark instead.
        if(it->first + it->second == mTop)
        {
            mTop = it->first;
            mFree.erase(it);
        }
    }

} // namespace FRIGGA_NAMESPACE
