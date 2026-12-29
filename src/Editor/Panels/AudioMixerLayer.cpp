#include "AudioMixerLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Audio/AudioEventEdit.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AudioFader.hpp"
#include "Editor/Ui/HistoryShortcut.hpp"

#include "Frigga/Audio/AudioBankIO.hpp"
#include "Frigga/Audio/AudioMath.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <format>

using editorassets::FindBus;

namespace
{
    constexpr const char *kEffectPayload = "FG_AUDIO_EFFECT";
    constexpr float kStripWidth          = 104.0f;

    struct EffectCategory
    {
        const char *name;
        std::vector<fg::AudioEffectKind> kinds;
    };

    const std::vector<EffectCategory> &effectCategories()
    {
        using enum fg::AudioEffectKind;
        static const std::vector<EffectCategory> categories {
            {"Filter and EQ", {LowPass, HighPass, BandPass, PeakEq, LowShelf, HighShelf}},
            {"Dynamics", {Compressor, Limiter}},
            {"Time", {Delay, Reverb}},
            {"Character", {Distortion}},
        };
        return categories;
    }

    const char *effectLabel(fg::AudioEffectKind kind)
    {
        using enum fg::AudioEffectKind;
        switch(kind)
        {
        case LowPass: return "Low pass";
        case HighPass: return "High pass";
        case BandPass: return "Band pass";
        case PeakEq: return "Peak EQ";
        case LowShelf: return "Low shelf";
        case HighShelf: return "High shelf";
        case Compressor: return "Compressor";
        case Limiter: return "Limiter";
        case Delay: return "Delay";
        case Reverb: return "Reverb";
        case Distortion: return "Distortion";
        }
        return "Effect";
    }

    const char *paramFormat(const fg::AudioEffectParam &param)
    {
        if(param.unit == "Hz")
        {
            return "%.0f Hz";
        }
        if(param.unit == "dB")
        {
            return "%.1f dB";
        }
        if(param.unit == "ms")
        {
            return "%.1f ms";
        }
        return "%.2f";
    }

    /// Bus path without its scheme, for narrow labels.
    std::string shortName(const std::string &path)
    {
        return path.starts_with("bus:/") ? path.substr(5) : path;
    }

    /// Keeps the next item on the line only while it fits, so toolbars wrap in narrow docks.
    void sameLineIfFits(float width)
    {
        ImGui::SameLine();
        if(ImGui::GetContentRegionAvail().x < width)
        {
            ImGui::NewLine();
        }
    }

    bool toolButton(const char *label, Carbon::ButtonKind kind = Carbon::ButtonKind::Ghost,
                    bool enabled = true)
    {
        ImGui::BeginDisabled(!enabled);
        const bool pressed = Carbon::Button(label, kind, 0.0f, Carbon::kSizeSm);
        ImGui::EndDisabled();
        return pressed;
    }

    /// A button that stays filled with @p color while @p on.
    bool toggle(const char *label, bool on, const ImVec4 &color, float width)
    {
        if(on)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, color);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color);
            ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().background);
        }
        const bool pressed = ImGui::Button(label, ImVec2(width, 0.0f));
        if(on)
        {
            ImGui::PopStyleColor(3);
        }
        return pressed;
    }

    /// Label column and stretched control column. Pair with ImGui::EndTable.
    bool beginFields(const char *id)
    {
        if(!ImGui::BeginTable(id, 2))
        {
            return false;
        }
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, Carbon::Px(96.0f));
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    void field(const char *label)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    bool drag(const char *id, float &value, float speed, float low, float high, const char *format)
    {
        return ImGui::DragFloat(id, &value, speed, low, high, format,
                                ImGuiSliderFlags_AlwaysClamp);
    }

    /// Text that is applied when editing ends, so half-typed names never reach the mixer.
    bool commitText(const char *id, const std::string &value, std::string &out)
    {
        // While it is edited ImGui keeps its own copy and writes it back into this one.
        std::array<char, 128> buffer {};
        std::snprintf(buffer.data(), buffer.size(), "%s", value.c_str());
        ImGui::InputText(id, buffer.data(), buffer.size());
        if(!ImGui::IsItemDeactivatedAfterEdit() || value == buffer.data())
        {
            return false;
        }
        out = buffer.data();
        return true;
    }

    bool busCombo(const char *id, std::string &value, const std::vector<std::string> &options)
    {
        bool changed = false;
        if(ImGui::BeginCombo(id, shortName(value).c_str()))
        {
            for(const auto &option: options)
            {
                if(ImGui::Selectable(shortName(option).c_str(), option == value))
                {
                    changed = option != value;
                    value   = option;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }
} // namespace

AudioMixerLayer::AudioMixerLayer(skr::Arc<fg::AssetRegistry> assets,
                                 skr::Arc<fg::IAudioEngine> audioEngine,
                                 skr::Arc<fg::SceneSimulationState> simulation,
                                 std::function<bool(const std::string &)> bankDirty)
    : Layer("Mixer"), mAssets(std::move(assets)), mAudioEngine(std::move(audioEngine)),
      mSimulation(std::move(simulation)), mBankDirty(std::move(bankDirty))
{
}

void AudioMixerLayer::onGui()
{
    sync();

    const auto title = EditorDock::WindowId(getName().c_str());
    const auto flags = dirty() ? ImGuiWindowFlags_UnsavedDocument : ImGuiWindowFlags_None;
    if(ImGui::Begin(title.c_str(), nullptr, flags))
    {
        mProblems = fg::ValidateAudioMixer(mDraft);
        updateMeters();

        ImGui::BeginDisabled(!mLoadError.empty());
        drawToolbar();
        ImGui::EndDisabled();
        drawNotices();

        ImGui::BeginDisabled(!mLoadError.empty());
        if(ImGui::BeginTabBar("##mixer_tabs"))
        {
            if(ImGui::BeginTabItem("Desk"))
            {
                drawDesk();
                ImGui::EndTabItem();
            }
            if(ImGui::BeginTabItem("Snapshots"))
            {
                drawSnapshots();
                ImGui::EndTabItem();
            }
            if(ImGui::BeginTabItem("Parameters"))
            {
                drawParameters();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::EndDisabled();
        drawDeletePopup();
        handleHistory();
    }
    ImGui::End();

    // One entry per gesture: a drag is committed when the mouse lets go.
    if(!ImGui::IsAnyItemActive())
    {
        mHistory.Commit(mDraft);
    }
    applyToEngine();
}

void AudioMixerLayer::DeclareParameter(const fg::AudioParameterDef &parameter)
{
    if(mLoadError.empty() && std::ranges::none_of(mDraft.parameters, [&](const auto &existing) {
           return existing.name == parameter.name;
       }))
    {
        mDraft.parameters.push_back(parameter);
    }
}

bool AudioMixerLayer::dirty() const
{
    return mDraft != mSaved;
}

void AudioMixerLayer::sync()
{
    // Whoever else loads a mixer (a project reload, Play, Stop) must not drop unsaved edits.
    if(mLoaded && dirty() && mAudioEngine->GetMixer() != mEngineMixer)
    {
        mRebuild = true;
    }

    const std::uint64_t generation = mAssets->CatalogGeneration();
    if(mLoaded && generation == mCatalogGeneration)
    {
        return;
    }
    mCatalogGeneration = generation;

    if(!mLoaded || mPath != mAssets->ResourcesRoot() / fg::kAudioMixerRelativePath)
    {
        load();
        return;
    }
    fg::AudioMixerDefinition disk;
    bool exists = false;
    std::string error;
    // An unrelated catalog change must not cost the undo history.
    if(readDisk(disk, exists, error) && disk == mSaved && exists == mOnDisk)
    {
        return;
    }
    if(dirty())
    {
        mDiskChanged = true;
    }
    else
    {
        load();
    }
}

bool AudioMixerLayer::readDisk(fg::AudioMixerDefinition &out, bool &exists,
                               std::string &error) const
{
    std::error_code ec;
    exists = std::filesystem::exists(mPath, ec);
    if(!exists)
    {
        out = fg::DefaultAudioMixer();
        return true;
    }
    return fg::LoadAudioMixerFile(mPath, out, &error);
}

void AudioMixerLayer::load()
{
    const auto path = mAssets->ResourcesRoot() / fg::kAudioMixerRelativePath;
    if(path != mPath)
    {
        mSelected = fg::kMasterBusPath;
        mSolo.clear();
        mMeters.clear();
        mTestValues.clear();
        mReferenceWarnings.clear();
        mRenamedUses.clear();
        mRenameStatus.clear();
    }
    mPath = path;

    fg::AudioMixerDefinition disk;
    mLoadError.clear();
    if(!readDisk(disk, mOnDisk, mLoadError))
    {
        disk = fg::DefaultAudioMixer();
    }
    mDraft = mSaved = std::move(disk);
    mHistory.Reset(mDraft);
    mSaveError.clear();
    mDiskChanged = false;
    mLoaded      = true;
    mRebuild     = true;
}

void AudioMixerLayer::save()
{
    mSaveError.clear();
    if(!fg::SaveAudioMixerFile(mPath, mDraft, &mSaveError))
    {
        return;
    }
    mSaved       = mDraft;
    mOnDisk      = true;
    mDiskChanged = false;
}

void AudioMixerLayer::applyToEngine()
{
    // A file that did not load must not replace what the engine has with the default.
    if(!mLoadError.empty() || !fg::ValidateAudioMixer(mDraft).empty())
    {
        return;
    }

    std::vector<editorassets::MixerLiveChange> changes;
    bool live = !mRebuild && editorassets::DiffLiveChanges(mApplied, mDraft, changes);
    if(live)
    {
        for(const auto &change: changes)
        {
            using Kind = editorassets::MixerLiveChange::Kind;
            switch(change.kind)
            {
            case Kind::Volume:
                mAudioEngine->SetBusVolumeDb(change.bus, change.value);
                break;
            case Kind::Mute:
                mAudioEngine->SetBusMute(change.bus, change.value != 0.0f);
                break;
            case Kind::EffectParam:
                live = mAudioEngine->SetBusEffectParam(change.bus, change.effect, change.param,
                                                       change.value) &&
                       live;
                break;
            case Kind::EffectBypass:
                live = mAudioEngine->SetBusEffectBypass(change.bus, change.effect,
                                                        change.value != 0.0f) &&
                       live;
                break;
            }
        }
        if(live)
        {
            if(!changes.empty())
            {
                mEngineMixer     = mAudioEngine->GetMixer();
                mApplied         = mDraft;
                mDefinitionStale = true;
            }
            // Stop rebuilds the mix from the engine's definition, which live setters leave
            // behind. Outside Play there is no gameplay state to lose by sending it whole.
            if(mDefinitionStale && !mSimulation->IsPlaying() && !ImGui::IsAnyItemActive())
            {
                rebuildEngine();
            }
            return;
        }
    }
    // Rebuilding the graph waits for the drag to end.
    if(mRebuild || !ImGui::IsAnyItemActive())
    {
        rebuildEngine();
    }
}

void AudioMixerLayer::rebuildEngine()
{
    // A new graph starts without the live state, which the game or the user may have set.
    const std::string snapshot = mAudioEngine->GetActiveSnapshot();
    std::string error;
    mEngineError     = mAudioEngine->SetMixer(mDraft, &error) ? std::string {} : error;
    mEngineMixer     = mAudioEngine->GetMixer();
    mApplied         = mDraft;
    mRebuild         = false;
    mDefinitionStale = false;
    for(const auto &path: mSolo)
    {
        mAudioEngine->SetBusSolo(path, true);
    }
    if(!snapshot.empty())
    {
        mAudioEngine->ApplySnapshot(snapshot, 0.0f);
    }
}

void AudioMixerLayer::handleHistory()
{
    if(!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
       ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive() || !mLoadError.empty())
    {
        return;
    }
    switch(PollHistoryShortcut())
    {
    case HistoryStep::Undo:
        mHistory.Undo(mDraft);
        break;
    case HistoryStep::Redo:
        mHistory.Redo(mDraft);
        break;
    case HistoryStep::None:
        break;
    }
}

void AudioMixerLayer::updateMeters()
{
    mReadings.clear();
    for(auto &meter: mAudioEngine->GetBusMeters())
    {
        mReadings.emplace(meter.path, std::move(meter));
    }
    const float delta = ImGui::GetIO().DeltaTime;
    for(const auto &bus: mDraft.buses)
    {
        AudioMeterState &state = mMeters[bus.path];
        const auto it          = mReadings.find(bus.path);
        const fg::AudioBusMeter reading =
            it != mReadings.end() ? it->second : fg::AudioBusMeter {};
        state.peakLeft  = reading.peakLeft;
        state.peakRight = reading.peakRight;
        state.rms       = reading.rms;
        state.holdLeft.Update(reading.peakLeft, delta);
        state.holdRight.Update(reading.peakRight, delta);
    }
}

void AudioMixerLayer::drawToolbar()
{
    const bool canSave = mProblems.empty() && (dirty() || !mOnDisk);
    if(toolButton(ICON_FG_SAVE " Save", Carbon::ButtonKind::Primary, canSave))
    {
        save();
    }
    sameLineIfFits(Carbon::Px(80.0f));
    if(toolButton("Revert", Carbon::ButtonKind::Ghost, dirty()))
    {
        mDraft = mSaved;
    }
    sameLineIfFits(Carbon::Px(64.0f));
    if(toolButton("Undo", Carbon::ButtonKind::Ghost, mHistory.CanUndo()))
    {
        mHistory.Undo(mDraft);
    }
    sameLineIfFits(Carbon::Px(64.0f));
    if(toolButton("Redo", Carbon::ButtonKind::Ghost, mHistory.CanRedo()))
    {
        mHistory.Redo(mDraft);
    }
    sameLineIfFits(Carbon::Px(96.0f));
    if(toolButton("Add bus"))
    {
        addBus(FindBus(mDraft, mSelected) != nullptr ? mSelected
                                                     : std::string(fg::kMasterBusPath));
    }

    const Carbon::Tokens &t = Carbon::Color();
    if(mSimulation->IsPlaying())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, t.supportInfo);
        ImGui::TextWrapped(ICON_FG_PLAY " Playing: changes are heard live and kept after Stop, "
                           "but are not saved until you press Save.");
        ImGui::PopStyleColor();
    }
    if(dirty())
    {
        ImGui::TextColored(t.supportWarning, "Unsaved changes");
    }
    else if(!mOnDisk && mLoadError.empty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, t.textHelper);
        ImGui::TextWrapped("This project uses the default mixer. Saving creates %.*s.",
                           static_cast<int>(fg::kAudioMixerRelativePath.size()),
                           fg::kAudioMixerRelativePath.data());
        ImGui::PopStyleColor();
    }
}

void AudioMixerLayer::drawNotices()
{
    if(!mLoadError.empty())
    {
        Carbon::ErrorNotification(mLoadError.c_str());
        if(toolButton("Reload file", Carbon::ButtonKind::Tertiary))
        {
            load();
        }
        sameLineIfFits(Carbon::Px(220.0f));
        if(toolButton("Start over from the default", Carbon::ButtonKind::DangerGhost))
        {
            mLoadError.clear();
            mSaved   = {};
            mRebuild = true;
        }
    }
    if(mDiskChanged)
    {
        Carbon::ErrorNotification("The mixer file changed on disk while you had unsaved edits.");
        if(toolButton("Reload and discard my edits", Carbon::ButtonKind::DangerGhost))
        {
            load();
        }
        sameLineIfFits(Carbon::Px(120.0f));
        if(toolButton("Keep my edits"))
        {
            mDiskChanged = false;
        }
    }
    for(const auto &problem: mProblems)
    {
        Carbon::ErrorNotification(
            std::format("{}. Nothing is applied or saved until this is fixed.", problem).c_str());
    }
    if(!mEngineError.empty())
    {
        Carbon::ErrorNotification(
            std::format("The engine refused the mixer: {}", mEngineError).c_str());
    }
    if(!mSaveError.empty())
    {
        Carbon::ErrorNotification(mSaveError.c_str());
    }
    if(!mReferenceWarnings.empty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().supportWarning);
        for(const auto &warning: mReferenceWarnings)
        {
            ImGui::TextWrapped("%s", warning.c_str());
        }
        ImGui::PopStyleColor();
        if(toolButton("Dismiss"))
        {
            mReferenceWarnings.clear();
        }
    }
    drawRenameOffer();
}

void AudioMixerLayer::drawRenameOffer()
{
    // Gone once the rename is undone.
    if(!mRenamedUses.empty() && FindBus(mDraft, mRenamedTo) != nullptr &&
       FindBus(mDraft, mRenamedFrom) == nullptr)
    {
        constexpr std::size_t kListed = 4;
        ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().supportWarning);
        ImGui::TextWrapped("These bank events still use %s and play on the master:",
                           mRenamedFrom.c_str());
        for(std::size_t i = 0; i < std::min(kListed, mRenamedUses.size()); ++i)
        {
            ImGui::TextWrapped("    %s", mRenamedUses[i].c_str());
        }
        if(mRenamedUses.size() > kListed)
        {
            ImGui::Text("    and %zu more", mRenamedUses.size() - kListed);
        }
        ImGui::PopStyleColor();
        // The mixer is saved first, so the files on disk never disagree.
        if(toolButton(dirty() ? "Save mixer and update events" : "Update events",
                      Carbon::ButtonKind::Tertiary, mProblems.empty()))
        {
            updateBankEvents();
        }
        sameLineIfFits(Carbon::Px(80.0f));
        if(toolButton("Ignore"))
        {
            mRenamedUses.clear();
            mRenameStatus.clear();
        }
    }
    if(!mRenameStatus.empty())
    {
        ImGui::TextWrapped("%s", mRenameStatus.c_str());
    }
}

void AudioMixerLayer::updateBankEvents()
{
    std::vector<std::pair<std::string, fg::AudioBankDefinition>> banks;
    for(const auto &file: mAssets->DiscoverBankFiles())
    {
        fg::AudioBankDefinition bank;
        if(!fg::LoadAudioBankFile(mAssets->ToAbsoluteResourcePath(file), bank) ||
           editorassets::EventsUsingBus(bank, mRenamedFrom).empty())
        {
            continue;
        }
        const std::string path = file.generic_string();
        // Writing under unsaved edits would lose them on the next save of that bank.
        if(mBankDirty(path))
        {
            mRenameStatus = std::format("{} has unsaved edits. Save or revert it in Audio Banks, "
                                        "then update.",
                                        path);
            return;
        }
        for(auto &event: bank.events)
        {
            editoraudio::ReplaceBus(event, mRenamedFrom, mRenamedTo);
        }
        banks.emplace_back(path, std::move(bank));
    }
    if(dirty())
    {
        save();
        if(dirty())
        {
            return;
        }
    }
    for(const auto &[path, bank]: banks)
    {
        std::string error;
        if(!mAssets->SaveBank(path, bank, &error))
        {
            mRenameStatus = std::format("Could not update {}: {}", path, error);
            return;
        }
    }
    mRenameStatus = std::format("Updated {} bank(s).", banks.size());
    mRenamedUses.clear();
}

void AudioMixerLayer::drawDesk()
{
    if(FindBus(mDraft, mSelected) == nullptr)
    {
        mSelected = fg::kMasterBusPath;
    }

    std::optional<std::size_t> master;
    // Strips reserve the same effect rows, so their faders line up.
    std::size_t effectLines = 0;
    for(std::size_t i = 0; i < mDraft.buses.size(); ++i)
    {
        effectLines = std::max(effectLines, std::min<std::size_t>(mDraft.buses[i].effects.size(), 3));
        if(mDraft.buses[i].path == fg::kMasterBusPath)
        {
            master = i;
        }
    }

    // Wide: the detail is a column beside the strips. Narrow: it follows them, and the window
    // is what scrolls.
    const ImVec2 avail  = ImGui::GetContentRegionAvail();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const bool beside   = avail.x >= Carbon::Px(720.0f);
    const float detail  = std::clamp(avail.x * 0.28f, Carbon::Px(320.0f), Carbon::Px(420.0f));
    const float minimum = Carbon::Px(232.0f) + ImGui::GetTextLineHeightWithSpacing() *
                                                   static_cast<float>(effectLines);
    const float tall = beside ? std::max(avail.y, minimum)
                              : std::max(minimum, std::min(avail.y * 0.6f, Carbon::Px(420.0f)));

    const float width = Carbon::Px(kStripWidth);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("##desk", ImVec2(beside ? avail.x - detail - spacing : 0.0f, tall));
    ImGui::PopStyleVar();

    // Too narrow to pin: the master scrolls with the others instead of covering them.
    const bool pinned = ImGui::GetContentRegionAvail().x >= width * 2.0f + spacing;
    const float list  = pinned ? ImGui::GetContentRegionAvail().x - width - spacing : 0.0f;
    ImGui::BeginChild("##strips", ImVec2(list, 0.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_HorizontalScrollbar);
    // Excludes the scrollbar, so the pinned master ends level with the others.
    const float height = std::max(ImGui::GetContentRegionAvail().y, minimum);
    bool first         = true;
    for(const auto &strip: editorassets::MixerStripOrder(mDraft))
    {
        if(!first)
        {
            ImGui::SameLine();
        }
        first = false;
        drawStrip(strip.bus, strip.depth, width, height, effectLines);
    }
    if(!pinned && master)
    {
        if(!first)
        {
            ImGui::SameLine();
        }
        drawStrip(*master, 0, width, height, effectLines);
    }
    ImGui::EndChild();
    if(pinned && master)
    {
        ImGui::SameLine();
        drawStrip(*master, 0, width, height, effectLines);
    }
    ImGui::EndChild();

    if(beside)
    {
        ImGui::SameLine();
    }
    ImGui::BeginChild("##detail", ImVec2(0.0f, beside ? tall : 0.0f),
                      beside ? ImGuiChildFlags_None : ImGuiChildFlags_AutoResizeY);
    drawBusDetail();
    ImGui::EndChild();
    // Only now: a name being typed in the detail is committed for the bus it belongs to.
    if(!mClicked.empty())
    {
        mSelected = std::exchange(mClicked, {});
    }
}

void AudioMixerLayer::drawStrip(std::size_t index, int depth, float width, float height,
                                std::size_t effectLines)
{
    // Copied: the context menu can change the bus list.
    const std::string path  = mDraft.buses[index].path;
    const Carbon::Tokens &t = Carbon::Color();
    const bool selected     = path == mSelected;

    ImGui::PushID(path.c_str());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(Carbon::Px(6.0f), Carbon::Px(8.0f)));
    ImGui::PushStyleColor(ImGuiCol_Border, selected ? t.interactive : t.borderSubtle);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, t.layer01);
    ImGui::BeginChild("##strip", ImVec2(width, height), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();

    fg::AudioBusDef &bus = mDraft.buses[index];
    if(ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseClicked(0))
    {
        mClicked = path;
    }

    ImGui::PushFont(Carbon::HeadingFont(), 0.0f);
    ImGui::Selectable(shortName(path).c_str(), selected);
    ImGui::PopFont();
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("%s", path.c_str());
    }
    bool addChild = false, remove = false;
    if(ImGui::BeginPopupContextWindow("##strip_menu"))
    {
        addChild = ImGui::MenuItem("Add child bus");
        remove   = ImGui::MenuItem("Delete bus...", nullptr, false, path != fg::kMasterBusPath);
        ImGui::EndPopup();
    }
    // One mark per level under the master, then the parent's name.
    ImGui::TextDisabled("%s%s", depth > 1 ? std::string(depth - 1, '>').c_str() : "",
                        bus.parent.empty() ? "output" : (" " + shortName(bus.parent)).c_str());

    const float line    = ImGui::GetTextLineHeightWithSpacing();
    const float below   = line * static_cast<float>(2 + effectLines) +
                        ImGui::GetFrameHeightWithSpacing();
    const float travel  = std::max(Carbon::Px(96.0f), ImGui::GetContentRegionAvail().y - below);
    const ImVec2 origin = ImGui::GetCursorScreenPos();

    // dB scale left of the fader, at the meter's and fader's positions.
    ImGui::PushFont(nullptr, 14.0f);
    const float grip = Carbon::Px(8.0f);
    for(const float mark: {12.0f, 0.0f, -12.0f, -24.0f, -40.0f, -60.0f})
    {
        char text[8];
        std::snprintf(text, sizeof(text), "%.0f", mark);
        const float y = origin.y + grip +
                        (1.0f - editorassets::FaderPosition(mark)) * (travel - grip * 2.0f);
        ImGui::GetWindowDrawList()->AddText(ImVec2(origin.x, y - ImGui::GetFontSize() * 0.5f),
                                            Carbon::U32(t.textHelper), text);
    }
    ImGui::PopFont();

    ImGui::SetCursorScreenPos(ImVec2(origin.x + Carbon::Px(24.0f), origin.y));
    AudioFader("##fader", bus.volumeDb, ImVec2(Carbon::Px(40.0f), travel));
    ImGui::SameLine(0.0f, Carbon::Px(8.0f));
    AudioMeter("##meter", mMeters[path], ImVec2(Carbon::Px(20.0f), travel));

    if(bus.volumeDb <= fg::kSilenceDb)
    {
        ImGui::TextUnformatted("-inf dB");
    }
    else
    {
        ImGui::Text("%.1f dB", bus.volumeDb);
    }

    const float half =
        (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if(toggle("M", bus.muted, t.supportError, half))
    {
        bus.muted = !bus.muted;
    }
    ImGui::SetItemTooltip("Mute");
    ImGui::SameLine();
    const bool solo = mSolo.contains(path);
    if(toggle("S", solo, t.supportWarning, half))
    {
        if(solo)
        {
            mSolo.erase(path);
        }
        else
        {
            mSolo.insert(path);
        }
        mAudioEngine->SetBusSolo(path, !solo);
    }
    ImGui::SetItemTooltip("Solo (not saved)");

    const auto reading = mReadings.find(path);
    const float duck   = reading != mReadings.end() ? reading->second.duckDb : 0.0f;
    const float gr     = reading != mReadings.end() ? reading->second.gainReductionDb : 0.0f;
    if(duck < -0.1f)
    {
        ImGui::TextColored(t.supportInfo, "Duck %.1f", duck);
    }
    else if(gr < -0.1f)
    {
        ImGui::TextColored(t.supportWarning, "GR %.1f", gr);
    }
    else
    {
        ImGui::TextDisabled(bus.ducks.empty() ? " " : "Duck 0.0");
    }

    const std::size_t shown = bus.effects.size() > 3 ? 2 : bus.effects.size();
    for(std::size_t i = 0; i < shown; ++i)
    {
        const auto &effect = bus.effects[i];
        ImGui::PushStyleColor(ImGuiCol_Text, effect.bypass ? t.textDisabled : t.textSecondary);
        ImGui::TextUnformatted(effectLabel(effect.kind));
        ImGui::PopStyleColor();
    }
    if(shown < bus.effects.size())
    {
        ImGui::TextDisabled("+%zu more", bus.effects.size() - shown);
    }

    ImGui::EndChild();
    ImGui::PopID();

    if(addChild)
    {
        addBus(path);
    }
    if(remove)
    {
        deleteBus(path);
    }
}

void AudioMixerLayer::drawBusDetail()
{
    fg::AudioBusDef *bus = FindBus(mDraft, mSelected);
    if(bus == nullptr)
    {
        return;
    }
    const bool master = bus->path == fg::kMasterBusPath;

    ImGui::PushID(bus->path.c_str());
    std::string renamed;
    if(beginFields("##bus"))
    {
        field("Name");
        ImGui::BeginDisabled(master);
        std::string name;
        if(commitText("##name", shortName(bus->path), name))
        {
            renamed = "bus:/" + name;
        }
        ImGui::EndDisabled();

        if(!master)
        {
            field("Parent");
            std::vector<std::string> parents;
            for(const auto &other: mDraft.buses)
            {
                if(editorassets::CanRouteBus(mDraft, bus->path, other.path))
                {
                    parents.push_back(other.path);
                }
            }
            busCombo("##parent", bus->parent, parents);
        }
        field("Volume");
        drag("##volume", bus->volumeDb, 0.1f, fg::kSilenceDb, editorassets::kFaderMaxDb,
             "%.1f dB");
        ImGui::EndTable();
    }
    if(!master && toolButton(ICON_FG_TRASH " Delete bus", Carbon::ButtonKind::DangerGhost))
    {
        deleteBus(bus->path);
    }

    if(ImGui::CollapsingHeader("Effects", ImGuiTreeNodeFlags_DefaultOpen))
    {
        drawEffects(*bus);
    }
    if(!master && ImGui::CollapsingHeader("Sends", ImGuiTreeNodeFlags_DefaultOpen))
    {
        drawSends(*bus);
    }
    if(ImGui::CollapsingHeader("Ducking", ImGuiTreeNodeFlags_DefaultOpen))
    {
        drawDucks(*bus);
    }
    ImGui::PopID();

    // Last: it moves the strings the widgets above point to.
    if(!renamed.empty())
    {
        renameBus(mSelected, renamed);
    }
}

void AudioMixerLayer::drawEffects(fg::AudioBusDef &bus)
{
    std::optional<std::pair<std::size_t, std::size_t>> move;
    std::string removed;

    for(std::size_t i = 0; i < bus.effects.size(); ++i)
    {
        fg::AudioEffectDef &effect = bus.effects[i];
        ImGui::PushID(effect.id.c_str());

        const float buttonsX =
            ImGui::GetCursorPosX() +
            std::max(Carbon::Px(120.0f), ImGui::GetContentRegionAvail().x - Carbon::Px(136.0f));
        const bool open     = ImGui::TreeNodeEx(
            "##effect", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap |
                            ImGuiTreeNodeFlags_Framed,
            "%s  %s", ICON_FG_LIST, effectLabel(effect.kind));
        if(ImGui::BeginDragDropSource())
        {
            ImGui::SetDragDropPayload(kEffectPayload, &i, sizeof(i));
            ImGui::TextUnformatted(effectLabel(effect.kind));
            ImGui::EndDragDropSource();
        }
        if(ImGui::BeginDragDropTarget())
        {
            if(const auto *payload = ImGui::AcceptDragDropPayload(kEffectPayload))
            {
                move = {*static_cast<const std::size_t *>(payload->Data), i};
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::SetItemTooltip("Id \"%s\". Drag to reorder.", effect.id.c_str());

        ImGui::SameLine(buttonsX);
        Carbon::Checkbox("Bypass", &effect.bypass);
        ImGui::SameLine();
        if(ImGui::Button(ICON_FG_TRASH))
        {
            removed = effect.id;
        }
        ImGui::SetItemTooltip("Remove effect");

        if(open)
        {
            if(beginFields("##params"))
            {
                field("Wet");
                float percent = effect.wet * 100.0f;
                if(ImGui::SliderFloat("##wet", &percent, 0.0f, 100.0f, "%.0f %%",
                                      ImGuiSliderFlags_AlwaysClamp))
                {
                    effect.wet = percent / 100.0f;
                }
                for(const auto &param: fg::AudioEffectParams(effect.kind))
                {
                    const std::string key(param.key);
                    field(std::string(param.label).c_str());
                    ImGui::PushID(key.c_str());
                    float value = editorassets::EffectValue(effect, param.key);
                    if(ImGui::SliderFloat("##value", &value, param.min, param.max,
                                          paramFormat(param),
                                          ImGuiSliderFlags_AlwaysClamp |
                                              (param.logarithmic ? ImGuiSliderFlags_Logarithmic
                                                                 : ImGuiSliderFlags_None)))
                    {
                        effect.params[key] = value;
                    }
                    if(ImGui::BeginPopupContextItem("##reset"))
                    {
                        if(ImGui::MenuItem("Reset to default"))
                        {
                            effect.params.erase(key);
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    if(toolButton("Add effect", Carbon::ButtonKind::Tertiary))
    {
        ImGui::OpenPopup("##add_effect");
    }
    if(ImGui::BeginPopup("##add_effect"))
    {
        for(const auto &category: effectCategories())
        {
            ImGui::SeparatorText(category.name);
            for(const auto kind: category.kinds)
            {
                if(ImGui::MenuItem(effectLabel(kind)))
                {
                    editorassets::AddEffect(bus, kind);
                }
            }
        }
        ImGui::EndPopup();
    }

    if(move)
    {
        editorassets::MoveEffect(bus, move->first, move->second);
    }
    if(!removed.empty())
    {
        editorassets::RemoveEffect(mDraft, bus.path, removed);
    }
    drawResponse(bus);
}

void AudioMixerLayer::drawResponse(const fg::AudioBusDef &bus)
{
    constexpr int kPoints   = 96;
    constexpr float kLowHz  = 20.0f;
    constexpr float kHighHz = 20000.0f;
    constexpr float kTopDb  = 24.0f;
    constexpr float kLowDb  = -36.0f;

    std::vector<fg::AudioEffectDef> filters;
    std::ranges::copy_if(bus.effects, std::back_inserter(filters), [](const auto &effect) {
        return editorassets::IsFilterEffect(effect.kind) && !effect.bypass;
    });
    if(filters.empty())
    {
        return;
    }
    if(filters != mResponseEffects || mResponse.empty())
    {
        std::array<float, kPoints> frequencies {};
        for(int i = 0; i < kPoints; ++i)
        {
            frequencies[i] =
                kLowHz * std::pow(kHighHz / kLowHz, static_cast<float>(i) / (kPoints - 1));
        }
        mResponse        = editorassets::FilterResponseDb(filters, frequencies);
        mResponseEffects = std::move(filters);
    }

    Carbon::Label("Frequency response of the filters");
    const Carbon::Tokens &t = Carbon::Color();
    const ImVec2 min        = ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(1.0f, ImGui::GetContentRegionAvail().x), Carbon::Px(128.0f));
    const ImVec2 max(min.x + size.x, min.y + size.y);
    ImGui::Dummy(size);

    ImDrawList *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(min, max, Carbon::U32(t.layer01));
    draw->PushClipRect(min, max, true);
    const auto xOf = [&](float hz) {
        return min.x + size.x * std::log(hz / kLowHz) / std::log(kHighHz / kLowHz);
    };
    const auto yOf = [&](float db) {
        return min.y + size.y * (kTopDb - db) / (kTopDb - kLowDb);
    };
    for(const auto &[hz, label]:
        {std::pair {100.0f, "100"}, std::pair {1000.0f, "1k"}, std::pair {10000.0f, "10k"}})
    {
        draw->AddLine(ImVec2(xOf(hz), min.y), ImVec2(xOf(hz), max.y),
                      Carbon::U32(t.borderSubtle));
        draw->AddText(ImVec2(xOf(hz) + Carbon::Px(4.0f), max.y - ImGui::GetFontSize()),
                      Carbon::U32(t.textHelper), label);
    }
    for(const float db: {12.0f, 0.0f, -12.0f, -24.0f})
    {
        draw->AddLine(ImVec2(min.x, yOf(db)), ImVec2(max.x, yOf(db)),
                      Carbon::U32(db == 0.0f ? t.borderStrong : t.borderSubtle));
        char text[8];
        std::snprintf(text, sizeof(text), "%.0f", db);
        draw->AddText(ImVec2(min.x + Carbon::Px(4.0f), yOf(db) - ImGui::GetFontSize()),
                      Carbon::U32(t.textHelper), text);
    }
    std::array<ImVec2, kPoints> points {};
    for(int i = 0; i < kPoints; ++i)
    {
        points[i] = ImVec2(min.x + size.x * static_cast<float>(i) / (kPoints - 1),
                           yOf(std::max(mResponse[i], kLowDb - 6.0f)));
    }
    draw->AddPolyline(points.data(), kPoints, Carbon::U32(t.interactive), ImDrawFlags_None,
                      Carbon::Px(2.0f));
    draw->PopClipRect();
}

void AudioMixerLayer::drawSends(fg::AudioBusDef &bus)
{
    const auto targets = [&](const std::string &current) {
        std::vector<std::string> paths;
        for(const auto &other: mDraft.buses)
        {
            const bool used =
                other.path != current &&
                std::ranges::find(bus.sends, other.path, &fg::AudioSendDef::bus) != bus.sends.end();
            if(!used && editorassets::CanRouteBus(mDraft, bus.path, other.path))
            {
                paths.push_back(other.path);
            }
        }
        return paths;
    };

    std::optional<std::size_t> removed;
    for(std::size_t i = 0; i < bus.sends.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i));
        fg::AudioSendDef &send = bus.sends[i];
        if(beginFields("##send"))
        {
            field("To");
            busCombo("##target", send.bus, targets(send.bus));
            field("Level");
            drag("##gain", send.gainDb, 0.1f, -60.0f, 12.0f, "%.1f dB");
            ImGui::EndTable();
        }
        if(toolButton("Remove send", Carbon::ButtonKind::DangerGhost))
        {
            removed = i;
        }
        ImGui::PopID();
    }
    if(removed)
    {
        bus.sends.erase(bus.sends.begin() + static_cast<std::ptrdiff_t>(*removed));
    }

    const auto free = targets({});
    if(toolButton("Add send", Carbon::ButtonKind::Tertiary,
                  bus.sends.size() < fg::kMaxAudioSends && !free.empty()))
    {
        ImGui::OpenPopup("##add_send");
    }
    if(ImGui::BeginPopup("##add_send"))
    {
        for(const auto &path: free)
        {
            if(ImGui::MenuItem(shortName(path).c_str()))
            {
                bus.sends.push_back({.bus = path});
            }
        }
        ImGui::EndPopup();
    }
}

void AudioMixerLayer::drawDucks(fg::AudioBusDef &bus)
{
    std::vector<std::string> triggers;
    for(const auto &other: mDraft.buses)
    {
        if(other.path != bus.path)
        {
            triggers.push_back(other.path);
        }
    }

    std::optional<std::size_t> removed;
    for(std::size_t i = 0; i < bus.ducks.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i));
        fg::AudioDuckDef &duck = bus.ducks[i];
        if(beginFields("##duck"))
        {
            field("While");
            busCombo("##trigger", duck.trigger, triggers);
            field("Is above");
            drag("##threshold", duck.thresholdDb, 0.2f, -60.0f, 0.0f, "%.1f dB");
            field("Lower by");
            drag("##amount", duck.amountDb, 0.2f, -60.0f, 0.0f, "%.1f dB");
            field("Attack");
            drag("##attack", duck.attackMs, 1.0f, 1.0f, 2000.0f, "%.0f ms");
            field("Release");
            drag("##release", duck.releaseMs, 2.0f, 1.0f, 5000.0f, "%.0f ms");
            ImGui::EndTable();
        }
        if(toolButton("Remove rule", Carbon::ButtonKind::DangerGhost))
        {
            removed = i;
        }
        ImGui::PopID();
    }
    if(removed)
    {
        bus.ducks.erase(bus.ducks.begin() + static_cast<std::ptrdiff_t>(*removed));
    }
    if(toolButton("Add ducking rule", Carbon::ButtonKind::Tertiary, !triggers.empty()))
    {
        bus.ducks.push_back({.trigger = triggers.front()});
    }
}

void AudioMixerLayer::addBus(const std::string &parent)
{
    mSelected = editorassets::AddBus(mDraft, parent);
}

std::vector<std::string> AudioMixerLayer::bankUses(const std::string &busPath) const
{
    std::vector<std::string> uses;
    for(const auto &file: mAssets->DiscoverBankFiles())
    {
        fg::AudioBankDefinition bank;
        if(!fg::LoadAudioBankFile(mAssets->ToAbsoluteResourcePath(file), bank))
        {
            continue;
        }
        for(const auto &event: editorassets::EventsUsingBus(bank, busPath))
        {
            uses.push_back(std::format("{}: {}", file.filename().string(), event));
        }
    }
    return uses;
}

void AudioMixerLayer::renameBus(const std::string &from, const std::string &to)
{
    const std::string old = from;
    if(!editorassets::RenameBus(mDraft, old, to))
    {
        mReferenceWarnings = {std::format("\"{}\" is taken or not a valid bus name.", to)};
        return;
    }
    mReferenceWarnings.clear();
    mRenameStatus.clear();
    mSelected = to;
    if(mSolo.erase(old) > 0)
    {
        mSolo.insert(to);
    }

    // Renamed again before the banks were updated: they still hold the first name.
    mRenamedFrom = !mRenamedUses.empty() && old == mRenamedTo ? mRenamedFrom : old;
    mRenamedTo   = to;
    mRenamedUses = bankUses(mRenamedFrom);
}

void AudioMixerLayer::deleteBus(const std::string &path)
{
    mDeleting      = path;
    mDeletionNotes = editorassets::DescribeBusDeletion(mDraft, path);
    if(const auto uses = bankUses(path); !uses.empty())
    {
        mDeletionNotes.push_back("These bank events are not changed and will play on the master:");
        mDeletionNotes.insert(mDeletionNotes.end(), uses.begin(), uses.end());
    }
}

void AudioMixerLayer::drawDeletePopup()
{
    constexpr const char *kTitle = "Delete bus";
    if(!mDeleting.empty() && !ImGui::IsPopupOpen(kTitle))
    {
        ImGui::OpenPopup(kTitle);
    }
    ImGui::SetNextWindowSize(ImVec2(Carbon::Px(440.0f), 0.0f), ImGuiCond_Appearing);
    if(!ImGui::BeginPopupModal(kTitle))
    {
        return;
    }
    ImGui::TextWrapped("Delete %s?", mDeleting.c_str());
    for(const auto &note: mDeletionNotes)
    {
        ImGui::Bullet();
        ImGui::TextWrapped("%s", note.c_str());
    }
    ImGui::TextWrapped("Scene reverb zones and gameplay code that name this bus are not updated.");

    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary, Carbon::Px(160.0f)) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        mDeleting.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(Carbon::Button("Delete", Carbon::ButtonKind::Danger, Carbon::Px(160.0f)))
    {
        editorassets::DeleteBus(mDraft, mDeleting);
        mSolo.erase(mDeleting);
        mDeleting.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void AudioMixerLayer::drawSnapshots()
{
    const bool wide = ImGui::GetContentRegionAvail().x >= Carbon::Px(520.0f);
    ImGui::BeginChild("##snapshot_list",
                      ImVec2(wide ? Carbon::Px(200.0f) : 0.0f, wide ? 0.0f : Carbon::Px(160.0f)),
                      ImGuiChildFlags_Borders);
    if(toolButton("New from current", Carbon::ButtonKind::Tertiary))
    {
        mSnapshot = editorassets::CreateSnapshot(mDraft);
        mSnapshotStatus.clear();
    }
    const std::string active = mAudioEngine->GetActiveSnapshot();
    for(std::size_t i = 0; i < mDraft.snapshots.size(); ++i)
    {
        const auto &name = mDraft.snapshots[i].name;
        ImGui::PushID(static_cast<int>(i));
        const std::string label = name == active ? ICON_FG_PLAY " " + name : name;
        if(ImGui::Selectable(label.c_str(), i == mSnapshot))
        {
            mSnapshot = i;
            mSnapshotStatus.clear();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if(wide)
    {
        ImGui::SameLine();
    }
    ImGui::BeginChild("##snapshot_detail");
    drawSnapshotDetail();
    ImGui::EndChild();
}

void AudioMixerLayer::drawSnapshotDetail()
{
    if(mDraft.snapshots.empty())
    {
        ImGui::TextWrapped("A snapshot is a named set of fader and effect values the game can "
                           "blend to, such as \"Paused\" or \"Underwater\". Create one from the "
                           "current desk.");
        return;
    }
    mSnapshot                    = std::min(mSnapshot, mDraft.snapshots.size() - 1);
    fg::AudioSnapshotDef &edited = mDraft.snapshots[mSnapshot];

    ImGui::PushID(static_cast<int>(mSnapshot));
    if(beginFields("##snapshot"))
    {
        field("Name");
        std::string name;
        if(commitText("##name", edited.name, name) && !name.empty() &&
           std::ranges::find(mDraft.snapshots, name, &fg::AudioSnapshotDef::name) ==
               mDraft.snapshots.end())
        {
            edited.name = name;
        }
        field("Fade");
        drag("##fade", edited.fadeSec, 0.05f, 0.0f, 30.0f, "%.2f s");
        ImGui::EndTable();
    }

    if(toolButton("Preview", Carbon::ButtonKind::Tertiary, mProblems.empty()))
    {
        // The engine blends from its own definition, which must be the draft.
        if(mAudioEngine->GetMixer() != mDraft)
        {
            rebuildEngine();
        }
        mAudioEngine->ApplySnapshot(edited.name);
    }
    sameLineIfFits(Carbon::Px(112.0f));
    if(toolButton("Reset mix"))
    {
        mAudioEngine->ApplySnapshot("", edited.fadeSec);
    }
    sameLineIfFits(Carbon::Px(144.0f));
    bool captured = toolButton("Capture changes");
    ImGui::SetItemTooltip("Move what differs from the saved mix into this snapshot\n"
                          "and put the desk back.");
    sameLineIfFits(Carbon::Px(80.0f));
    const bool remove = toolButton("Delete", Carbon::ButtonKind::DangerGhost);
    if(!mSnapshotStatus.empty())
    {
        ImGui::TextDisabled("%s", mSnapshotStatus.c_str());
    }

    if(ImGui::BeginTable("##values", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable))
    {
        ImGui::TableSetupColumn("Target", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("##remove", ImGuiTableColumnFlags_WidthFixed, Carbon::Px(40.0f));
        ImGui::TableHeadersRow();

        const auto values = [](auto &map, const char *format, auto label) {
            for(auto it = map.begin(); it != map.end();)
            {
                ImGui::PushID(it->first.c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(label(it->first).c_str());
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::DragFloat("##value", &it->second, 0.1f, 0.0f, 0.0f, format);
                ImGui::TableNextColumn();
                const bool erase = ImGui::Button(ICON_FG_TRASH);
                ImGui::PopID();
                it = erase ? map.erase(it) : std::next(it);
            }
        };
        values(edited.busVolumeDb, "%.1f dB",
               [](const std::string &key) { return shortName(key) + " volume"; });
        values(edited.effectParams, "%.2f", [](const std::string &key) {
            std::string text = shortName(key);
            std::ranges::replace(text, '|', ' ');
            return text;
        });
        ImGui::EndTable();
    }
    ImGui::PopID();

    if(captured)
    {
        const auto count =
            editorassets::CaptureSnapshotChanges(mDraft, mSaved, mSnapshot);
        mSnapshotStatus = count == 0 ? "Nothing on the desk differs from the saved mix."
                                     : std::format("Stored {} value(s).", count);
    }
    if(remove)
    {
        if(mAudioEngine->GetActiveSnapshot() == mDraft.snapshots[mSnapshot].name)
        {
            mAudioEngine->ApplySnapshot("", 0.0f);
        }
        mDraft.snapshots.erase(mDraft.snapshots.begin() +
                               static_cast<std::ptrdiff_t>(mSnapshot));
    }
}

void AudioMixerLayer::drawParameters()
{
    ImGui::BeginChild("##parameters");
    if(beginFields("##engine"))
    {
        field("Max voices");
        int voices = static_cast<int>(mDraft.maxVoices);
        if(ImGui::DragInt("##voices", &voices, 0.5f, 1, 256, "%d", ImGuiSliderFlags_AlwaysClamp))
        {
            mDraft.maxVoices = static_cast<std::uint32_t>(voices);
        }
        ImGui::EndTable();
    }
    ImGui::TextWrapped("Global parameters drive blends, switches and modulations of every event.");

    std::vector<std::string> names;
    for(const auto &parameter: mDraft.parameters)
    {
        names.push_back(parameter.name);
    }

    std::optional<std::size_t> removed;
    for(std::size_t i = 0; i < mDraft.parameters.size(); ++i)
    {
        fg::AudioParameterDef &parameter = mDraft.parameters[i];
        ImGui::PushID(static_cast<int>(i));
        const bool open = ImGui::TreeNodeEx(
            "##parameter", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed, "%s",
            parameter.name.c_str());
        if(open)
        {
            if(beginFields("##fields"))
            {
                field("Name");
                std::string name;
                if(commitText("##name", parameter.name, name) && !name.empty() &&
                   std::ranges::find(names, name) == names.end())
                {
                    parameter.name = name;
                }
                field("Minimum");
                drag("##min", parameter.min, 0.05f, -100000.0f, parameter.max, "%.2f");
                field("Maximum");
                drag("##max", parameter.max, 0.05f, parameter.min, 100000.0f, "%.2f");
                field("Default");
                drag("##default", parameter.defaultValue, 0.01f, parameter.min, parameter.max,
                     "%.2f");
                parameter.defaultValue = std::clamp(parameter.defaultValue, parameter.min,
                                                    std::max(parameter.min, parameter.max));
                field("Smoothing");
                drag("##smoothing", parameter.smoothingSec, 0.01f, 0.0f, 10.0f, "%.2f s");

                field("Test");
                const auto [test, added] =
                    mTestValues.try_emplace(parameter.name, parameter.defaultValue);
                if(ImGui::SliderFloat("##test", &test->second, parameter.min, parameter.max,
                                      "%.2f", ImGuiSliderFlags_AlwaysClamp))
                {
                    mAudioEngine->SetGlobalParameter(parameter.name, test->second);
                }
                ImGui::SetItemTooltip("Sets the value in the engine; it is not saved.");
                ImGui::EndTable();
            }
            if(toolButton("Remove parameter", Carbon::ButtonKind::DangerGhost))
            {
                removed = i;
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if(removed)
    {
        mDraft.parameters.erase(mDraft.parameters.begin() +
                                static_cast<std::ptrdiff_t>(*removed));
    }
    if(toolButton("Add parameter", Carbon::ButtonKind::Tertiary))
    {
        mDraft.parameters.push_back({.name = editorassets::UniqueName("parameter", names)});
    }
    ImGui::EndChild();
}
