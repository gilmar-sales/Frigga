#pragma once

#include "Editor/Assets/AudioMixerEdit.hpp"
#include "Editor/Ui/AudioMeter.hpp"

#include "Frigga/Audio/IAudioEngine.hpp"

#include <Frigga/Asset/AssetFwd.hpp>
#include <Frigga/Core/Layer.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

/// The mixing desk. Edits a draft of the project's mixer, which the engine plays as it changes
/// and which reaches the file only on Save.
class AudioMixerLayer: public fg::Layer
{
  public:
    /// @p bankDirty says whether a bank, by its path relative to Resources/, has unsaved edits.
    AudioMixerLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<fg::IAudioEngine> audioEngine,
                    skr::Arc<fg::SceneSimulationState>      simulation,
                    std::function<bool(const std::string &)> bankDirty);
    ~AudioMixerLayer() override = default;

    void onGui() override;

    /// Adds a parameter to the unsaved mixer, for the fix offered next to an event warning.
    void DeclareParameter(const fg::AudioParameterDef &parameter);

  private:
    // Document.
    void sync();
    void load();
    [[nodiscard]] bool readDisk(fg::AudioMixerDefinition &out, bool &exists,
                                std::string &error) const;
    void save();
    void applyToEngine();
    void rebuildEngine();
    void handleHistory();
    [[nodiscard]] bool dirty() const;

    // Panel.
    void drawToolbar();
    void drawNotices();
    void drawDesk();
    void drawStrip(std::size_t bus, int depth, float width, float height, std::size_t effectLines);
    void drawBusDetail();
    void drawEffects(fg::AudioBusDef &bus);
    void drawResponse(const fg::AudioBusDef &bus);
    void drawSends(fg::AudioBusDef &bus);
    void drawDucks(fg::AudioBusDef &bus);
    void drawDeletePopup();
    void drawSnapshots();
    void drawSnapshotDetail();
    void drawParameters();

    void updateMeters();
    void addBus(const std::string &parent);
    void renameBus(const std::string &from, const std::string &to);
    void deleteBus(const std::string &path);
    void drawRenameOffer();
    void updateBankEvents();
    /// "bank: event" for every bank event that plays on or sends to @p busPath.
    [[nodiscard]] std::vector<std::string> bankUses(const std::string &busPath) const;

    skr::Arc<fg::AssetRegistry>        mAssets;
    skr::Arc<fg::IAudioEngine>         mAudioEngine;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    std::function<bool(const std::string &)> mBankDirty;

    std::filesystem::path          mPath;
    fg::AudioMixerDefinition       mDraft;
    fg::AudioMixerDefinition       mSaved;
    fg::AudioMixerDefinition       mApplied; ///< What the engine plays.
    fg::AudioMixerDefinition       mEngineMixer; ///< GetMixer() after the last apply.
    editorassets::AudioMixerHistory mHistory;
    std::uint64_t                  mCatalogGeneration = 0;
    bool                           mLoaded            = false;
    bool                           mOnDisk            = false;
    bool                           mDiskChanged       = false; ///< Under unsaved edits.
    bool                           mRebuild           = true;
    bool                           mDefinitionStale   = false; ///< Live setters since SetMixer.

    std::string              mLoadError;
    std::string              mEngineError;
    std::string              mSaveError;
    std::vector<std::string> mProblems;
    std::vector<std::string> mReferenceWarnings;
    /// A renamed bus that bank events still use: the old and the new path.
    std::string              mRenamedFrom;
    std::string              mRenamedTo;
    std::vector<std::string> mRenamedUses;
    std::string              mRenameStatus;

    std::string                                  mSelected {fg::kMasterBusPath};
    std::set<std::string>                        mSolo;
    std::map<std::string, AudioMeterState>       mMeters;
    std::map<std::string, fg::AudioBusMeter>     mReadings;
    std::string                                  mDeleting;
    std::vector<std::string>                     mDeletionNotes;
    std::string                                  mClicked;
    std::vector<fg::AudioEffectDef>              mResponseEffects;
    std::vector<float>                           mResponse;
    std::size_t                                  mSnapshot = 0;
    std::string                                  mSnapshotStatus;
    std::map<std::string, float>                 mTestValues;
};
