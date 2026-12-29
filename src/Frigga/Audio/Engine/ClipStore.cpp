#include "ClipStore.hpp"

#include "Miniaudio.hpp"

#include <algorithm>

namespace FRIGGA_NAMESPACE::mix
{

    std::string PathForMiniaudio(const std::filesystem::path &path)
    {
        const auto u8 = path.u8string();
        return std::string(u8.begin(), u8.end());
    }

    std::optional<ClipInfo> ClipStore::Probe(const std::filesystem::path &path)
    {
        const std::string key = PathForMiniaudio(path);
        if(const auto it = mInfo.find(key); it != mInfo.end())
        {
            return it->second;
        }

        ma_decoder decoder {};
        if(ma_decoder_init_file(key.c_str(), nullptr, &decoder) != MA_SUCCESS)
        {
            // Failures are not remembered: the file may appear later.
            return std::nullopt;
        }
        ClipInfo  info {.channels = decoder.outputChannels};
        ma_uint64 frames = 0;
        if(ma_decoder_get_length_in_pcm_frames(&decoder, &frames) == MA_SUCCESS &&
           decoder.outputSampleRate > 0)
        {
            info.seconds = static_cast<double>(frames) / decoder.outputSampleRate;
        }
        ma_decoder_uninit(&decoder);
        mInfo.emplace(key, info);
        return info;
    }

    std::shared_ptr<const Samples> ClipStore::Load(const std::filesystem::path &path,
                                                   std::uint32_t                sampleRate)
    {
        const std::string key = PathForMiniaudio(path);
        if(const auto it = mSamples.find(key); it != mSamples.end())
        {
            it->second.lastUse = ++mUse;
            return it->second.samples;
        }

        ma_decoder_config config  = ma_decoder_config_init(ma_format_f32, 0, sampleRate);
        ma_uint64         frames  = 0;
        void             *decoded = nullptr;
        if(ma_decode_file(key.c_str(), &config, &frames, &decoded) != MA_SUCCESS)
        {
            return nullptr;
        }
        auto samples      = std::make_shared<Samples>();
        samples->channels = config.channels;
        const auto *first = static_cast<const float *>(decoded);
        samples->data.assign(first, first + frames * config.channels);
        ma_free(decoded, nullptr);

        const std::size_t bytes = samples->data.size() * sizeof(float);
        if(bytes <= kBudgetBytes)
        {
            while(mBytes + bytes > kBudgetBytes && !mSamples.empty())
            {
                const auto oldest = std::ranges::min_element(
                    mSamples, {}, [](const auto &entry) { return entry.second.lastUse; });
                mBytes -= oldest->second.samples->data.size() * sizeof(float);
                mSamples.erase(oldest);
            }
            mBytes += bytes;
            mSamples.emplace(key, Entry {.samples = samples, .lastUse = ++mUse});
        }
        return samples;
    }

    void ClipStore::Clear()
    {
        mInfo.clear();
        mSamples.clear();
        mBytes = 0;
    }

} // namespace FRIGGA_NAMESPACE::mix
