#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioBankDefinition.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    enum class AudioEffectKind : std::uint8_t
    {
        LowPass,
        HighPass,
        BandPass,
        PeakEq,
        LowShelf,
        HighShelf,
        Compressor,
        Limiter,
        Delay,
        Reverb,
        Distortion,
    };

    /// One tweakable value of an effect. The editor builds its controls from this, and the
    /// engine clamps to it, so a parameter is described only once.
    struct FRI_API AudioEffectParam
    {
        std::string_view key;   ///< JSON and API name, e.g. "cutoffHz".
        std::string_view label;
        std::string_view unit;  ///< "Hz", "dB", "ms", "%" or empty.
        float            min          = 0.0f;
        float            max          = 1.0f;
        float            defaultValue = 0.0f;
        bool             logarithmic  = false;
    };

    /// Parameters of @p kind, in display order. At most kMaxAudioEffectParams.
    [[nodiscard]] FRI_API std::span<const AudioEffectParam> AudioEffectParams(AudioEffectKind kind);
    inline constexpr std::size_t kMaxAudioEffectParams = 8;

    [[nodiscard]] FRI_API std::string_view ToString(AudioEffectKind kind);

    struct FRI_API AudioEffectDef
    {
        AudioEffectKind kind = AudioEffectKind::LowPass;
        /// Unique within the bus; snapshots and code address the effect by it.
        std::string id;
        bool        bypass = false;
        float       wet    = 1.0f; ///< Dry/wet mix, 0 to 1.
        /// By AudioEffectParam::key; a missing key means the default.
        std::map<std::string, float, std::less<>> params;

        bool operator==(const AudioEffectDef &) const = default;
    };

    /// Lowers the bus while @p trigger is loud (dialogue over music).
    struct FRI_API AudioDuckDef
    {
        std::string trigger; ///< Bus path.
        float       thresholdDb = -30.0f;
        float       amountDb    = -12.0f; ///< Gain applied while ducked.
        float       attackMs    = 50.0f;
        float       releaseMs   = 400.0f;

        bool operator==(const AudioDuckDef &) const = default;
    };

    struct FRI_API AudioBusDef
    {
        std::string path;                  ///< e.g. "bus:/SFX/Weapons"
        std::string parent = "bus:/Master"; ///< Empty only for the master.
        float       volumeDb = 0.0f;
        bool        muted    = false;

        std::vector<AudioEffectDef> effects; ///< Pre-fader, in order.
        std::vector<AudioSendDef>   sends;   ///< Post-fader. At most kMaxAudioSends.
        std::vector<AudioDuckDef>   ducks;

        bool operator==(const AudioBusDef &) const = default;
    };

    inline constexpr std::size_t kMaxAudioSends = 4;

    /// A partial mixer state to blend to. Only what is listed changes.
    struct FRI_API AudioSnapshotDef
    {
        std::string name;
        float       fadeSec = 0.5f;
        std::map<std::string, float, std::less<>> busVolumeDb; ///< By bus path.
        /// By "busPath|effectId|paramKey"; the key "wet" addresses the dry/wet mix.
        std::map<std::string, float, std::less<>> effectParams;

        bool operator==(const AudioSnapshotDef &) const = default;
    };

    /// Value gameplay sets by name for blends, switches and modulations.
    struct FRI_API AudioParameterDef
    {
        std::string name;
        float       min          = 0.0f;
        float       max          = 1.0f;
        float       defaultValue = 0.0f;
        float       smoothingSec = 0.0f; ///< Time to glide to a new value.

        bool operator==(const AudioParameterDef &) const = default;
    };

    /// Project mixer: `Resources/Audio/mixer.audiomixer.json`.
    struct FRI_API AudioMixerDefinition
    {
        std::vector<AudioBusDef>       buses;
        std::vector<AudioSnapshotDef>  snapshots;
        std::vector<AudioParameterDef> parameters;
        /// Real voices mixed at once; the rest are virtual (silent, still advancing).
        std::uint32_t maxVoices = 64;

        bool operator==(const AudioMixerDefinition &) const = default;
    };

    inline constexpr std::string_view kAudioMixerRelativePath = "Audio/mixer.audiomixer.json";
    inline constexpr std::string_view kMasterBusPath          = "bus:/Master";

    /// Master with SFX, Music, UI, Voice and Ambience, plus a Reverb return.
    [[nodiscard]] FRI_API AudioMixerDefinition DefaultAudioMixer();

    /// Problems that would stop @p mixer from being built: no master, repeated or unknown buses,
    /// cycles through parents and sends, repeated effect ids. Empty when valid.
    [[nodiscard]] FRI_API std::vector<std::string> ValidateAudioMixer(
        const AudioMixerDefinition &mixer);

    [[nodiscard]] FRI_API bool ParseAudioMixer(std::string_view json, AudioMixerDefinition &out,
                                               std::string *error = nullptr);
    [[nodiscard]] FRI_API std::string SerializeAudioMixer(const AudioMixerDefinition &mixer);
    [[nodiscard]] FRI_API bool LoadAudioMixerFile(const std::filesystem::path &absolutePath,
                                                  AudioMixerDefinition &out,
                                                  std::string *error = nullptr);
    [[nodiscard]] FRI_API bool SaveAudioMixerFile(const std::filesystem::path &absolutePath,
                                                  const AudioMixerDefinition &mixer,
                                                  std::string *error = nullptr);

} // namespace FRIGGA_NAMESPACE
