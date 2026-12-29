#pragma once

#include "Frigga/Audio/AudioBankDefinition.hpp"
#include "Frigga/Audio/AudioMixerDefinition.hpp"
#include "Frigga/Audio/AudioTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// The editing rules behind the mixer and voice panels, without any UI.
namespace editorassets
{
    // --- Buses ------------------------------------------------------------------------------

    struct MixerStrip
    {
        std::size_t bus   = 0; ///< Index into AudioMixerDefinition::buses.
        int         depth = 0; ///< 1 for a child of the master.
    };

    /// Every bus but the master, depth first from it, siblings in definition order. Buses the
    /// hierarchy does not reach (an invalid file) come last with depth 0.
    [[nodiscard]] std::vector<MixerStrip> MixerStripOrder(const fg::AudioMixerDefinition &mixer);

    [[nodiscard]] fg::AudioBusDef *FindBus(fg::AudioMixerDefinition &mixer, std::string_view path);
    [[nodiscard]] const fg::AudioBusDef *FindBus(const fg::AudioMixerDefinition &mixer,
                                                 std::string_view path);

    /// True when @p bus may feed @p target, as its parent or through a send, without a cycle.
    [[nodiscard]] bool CanRouteBus(const fg::AudioMixerDefinition &mixer, std::string_view bus,
                                   std::string_view target);

    /// Adds a bus with a free name under @p parent and returns its path.
    std::string AddBus(fg::AudioMixerDefinition &mixer, std::string_view parent);

    /// Renames a bus and every reference to it in the mixer. False (nothing changes) for the
    /// master, an unknown bus or a name that is taken or not a bus path.
    bool RenameBus(fg::AudioMixerDefinition &mixer, std::string_view from, std::string_view to);

    /// What DeleteBus would change besides removing the bus, one sentence each.
    [[nodiscard]] std::vector<std::string> DescribeBusDeletion(
        const fg::AudioMixerDefinition &mixer, std::string_view path);

    /// Removes a bus, gives its children its parent and drops what referred to it.
    bool DeleteBus(fg::AudioMixerDefinition &mixer, std::string_view path);

    /// Events of @p bank that play on, or send to, @p busPath.
    [[nodiscard]] std::vector<std::string> EventsUsingBus(const fg::AudioBankDefinition &bank,
                                                          std::string_view busPath);

    // --- Effects ----------------------------------------------------------------------------

    /// Appends an effect with a free id and returns the id.
    std::string AddEffect(fg::AudioBusDef &bus, fg::AudioEffectKind kind);

    /// Removes an effect and the snapshot values that addressed it.
    bool RemoveEffect(fg::AudioMixerDefinition &mixer, std::string_view busPath,
                      std::string_view effectId);

    /// Moves the effect at @p from so that it ends up at @p to.
    bool MoveEffect(fg::AudioBusDef &bus, std::size_t from, std::size_t to);

    /// The value of @p key ("wet" included) the effect runs with.
    [[nodiscard]] float EffectValue(const fg::AudioEffectDef &effect, std::string_view key);

    /// Gain of the filters in @p effects at each frequency, measured on the real DSP so the
    /// plot cannot disagree with what is heard. Effects that are not filters are left out.
    [[nodiscard]] std::vector<float> FilterResponseDb(std::span<const fg::AudioEffectDef> effects,
                                                      std::span<const float> frequenciesHz);
    [[nodiscard]] bool IsFilterEffect(fg::AudioEffectKind kind);

    // --- Snapshots and parameters -----------------------------------------------------------

    [[nodiscard]] std::string SnapshotKey(std::string_view busPath, std::string_view effectId,
                                          std::string_view paramKey);

    /// Appends a snapshot holding every fader and effect value of the mixer as it is.
    std::size_t CreateSnapshot(fg::AudioMixerDefinition &mixer);

    /// Stores in the snapshot every fader and effect value that differs from @p saved, and puts
    /// those values of the mixer back to @p saved. Returns how many were stored.
    std::size_t CaptureSnapshotChanges(fg::AudioMixerDefinition &mixer,
                                       const fg::AudioMixerDefinition &saved,
                                       std::size_t snapshot);

    /// @p base, or "base 2", "base 3"... whichever no snapshot or parameter in @p taken uses.
    [[nodiscard]] std::string UniqueName(std::string_view base,
                                         std::span<const std::string> taken);

    // --- Applying to the engine -------------------------------------------------------------

    struct MixerLiveChange
    {
        enum class Kind : std::uint8_t
        {
            Volume,
            Mute,
            EffectParam, ///< Includes "wet".
            EffectBypass,
        };

        Kind        kind = Kind::Volume;
        std::string bus;
        std::string effect;
        std::string param;
        float       value = 0.0f; ///< Mute and bypass: 0 or 1.
    };

    /// The setters that turn a mixer built from @p from into @p to. False when the difference
    /// needs the graph rebuilt.
    [[nodiscard]] bool DiffLiveChanges(const fg::AudioMixerDefinition &from,
                                       const fg::AudioMixerDefinition &to,
                                       std::vector<MixerLiveChange> &out);

    // --- History ----------------------------------------------------------------------------

    /// Undo and redo over whole mixer documents. Commit once a gesture has ended, so one drag
    /// is one step.
    class AudioMixerHistory
    {
      public:
        static constexpr std::size_t kCapacity = 128;

        void Reset(const fg::AudioMixerDefinition &document);
        /// Records a step when @p document differs from the last one seen.
        bool Commit(const fg::AudioMixerDefinition &document);
        /// Replaces @p document with the previous step; uncommitted changes become a step first.
        bool Undo(fg::AudioMixerDefinition &document);
        bool Redo(fg::AudioMixerDefinition &document);

        [[nodiscard]] bool CanUndo() const
        {
            return !mUndo.empty();
        }

        [[nodiscard]] bool CanRedo() const
        {
            return !mRedo.empty();
        }

      private:
        std::deque<fg::AudioMixerDefinition> mUndo;
        std::deque<fg::AudioMixerDefinition> mRedo;
        fg::AudioMixerDefinition             mCurrent;
    };

    // --- Fader and meters -------------------------------------------------------------------

    inline constexpr float kFaderMaxDb = 12.0f;

    /// Position of a level on the fader and meter scale, 0 (silence) to 1 (kFaderMaxDb), with
    /// more travel around unity than at the bottom.
    [[nodiscard]] float FaderPosition(float db);
    [[nodiscard]] float FaderDb(float position);

    struct MeterHold
    {
        static constexpr float kHoldSec        = 1.5f;
        static constexpr float kFallDbPerSec   = 20.0f;

        float holdDb  = -80.0f;
        float age     = 0.0f;
        bool  clipped = false; ///< Latched until the user clears it.

        void Update(float peak, float deltaSec);
    };

    // --- Voices -----------------------------------------------------------------------------

    enum class VoiceColumn : std::uint8_t
    {
        Event,
        Clip,
        Bus,
        Time,
        Gain,
        Distance,
        State,
    };

    [[nodiscard]] std::string_view VoiceState(const fg::AudioVoiceInfo &voice);
    /// Case-insensitive match against event, clip, bus and state.
    [[nodiscard]] bool VoiceMatches(const fg::AudioVoiceInfo &voice, std::string_view filter);
    void SortVoices(std::vector<fg::AudioVoiceInfo> &voices, VoiceColumn column, bool ascending);
} // namespace editorassets
