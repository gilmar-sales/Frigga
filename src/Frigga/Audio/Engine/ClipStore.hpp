#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE::mix
{

    /// A decoded clip: interleaved float frames at the engine's rate.
    struct Samples
    {
        std::vector<float> data;
        std::uint32_t      channels = 0;

        [[nodiscard]] std::uint64_t Frames() const
        {
            return channels == 0 ? 0 : data.size() / channels;
        }
    };

    struct ClipInfo
    {
        double        seconds  = 0.0;
        std::uint32_t channels = 0;
    };

    /// Keeps triggers off the disk: each clip is probed once, and recently used ones stay
    /// decoded within a budget. Main thread.
    class ClipStore
    {
      public:
        [[nodiscard]] std::optional<ClipInfo> Probe(const std::filesystem::path &path);
        /// Null when the file cannot be decoded. Voices keep their samples alive on their own.
        [[nodiscard]] std::shared_ptr<const Samples> Load(const std::filesystem::path &path,
                                                          std::uint32_t sampleRate);
        /// The files may have changed.
        void Clear();

      private:
        struct Entry
        {
            std::shared_ptr<const Samples> samples;
            std::uint64_t                  lastUse = 0;
        };

        static constexpr std::size_t kBudgetBytes = 64u << 20;

        std::unordered_map<std::string, ClipInfo> mInfo;
        std::unordered_map<std::string, Entry>    mSamples;
        std::size_t                               mBytes = 0;
        std::uint64_t                             mUse   = 0;
    };

    /// miniaudio takes UTF-8 paths.
    [[nodiscard]] std::string PathForMiniaudio(const std::filesystem::path &path);

} // namespace FRIGGA_NAMESPACE::mix
