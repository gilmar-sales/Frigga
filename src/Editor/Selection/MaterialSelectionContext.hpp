#pragma once

#include <cstdint>
#include <optional>
#include <utility>

class MaterialSelectionContext
{
  public:
    static constexpr std::uint32_t Invalid = 0;

    [[nodiscard]] bool HasSelection() const
    {
        return mSelected != Invalid;
    }

    [[nodiscard]] std::uint32_t Get() const
    {
        return mSelected;
    }

    void Select(std::uint32_t materialId)
    {
        mSelected = materialId;
    }

    void Clear()
    {
        mSelected = Invalid;
        mOpenInShading.reset();
    }

    void RequestOpenInShading(std::uint32_t materialId)
    {
        mOpenInShading = materialId;
    }

    [[nodiscard]] std::optional<std::uint32_t> ConsumeOpenInShading()
    {
        return std::exchange(mOpenInShading, std::nullopt);
    }

  private:
    std::uint32_t mSelected = Invalid;
    std::optional<std::uint32_t> mOpenInShading;
};
