#pragma once

#include "Editor/App/ProjectSession.hpp"
#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Ui/GamepadGlyphs.hpp"

#include <Frigga/Core/Layer.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Input/InputMap.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <cstdint>
#include <string>
#include <vector>

class InputMapLayer: public fg::Layer
{
  public:
    InputMapLayer(skr::Arc<ProjectSession> session, skr::Arc<fg::Input> input,
                  skr::Arc<fg::SceneSimulationState> simulation,
                  skr::Arc<fra::EventManager> events,
                  skr::Arc<EditorPreferences> preferences);
    ~InputMapLayer() override;

    void onUpdate() override;
    void onGui() override;

    static bool IsOpen;

  private:
    enum class SelectionKind
    {
        None,
        Action,
        Axis,
    };

    enum class Capture
    {
        None,
        Keys,
        Mouse,
        Gamepad,
        NegativeKey,
        PositiveKey
    };
    void drawCaptureButton(Capture capture);
    void syncFromHostIfNeeded();
    void markDirty();
    void applyToHost();
    void saveToDisk();
    void reloadFromDisk();
    void resetDefaults();

    [[nodiscard]] GamepadGlyphs::Style controllerStyle() const;
    void drawToolbar();
    void drawActionList();
    void drawAxisList();
    void drawActionEditor();
    void drawAxisEditor();
    void drawLivePreview();

    void drawEnumChipList(const char *label, std::vector<fra::KeyCode> &values);
    void drawEnumChipList(const char *label, std::vector<fra::MouseButton> &values);
    void drawEnumChipList(const char *label, std::vector<fra::GamepadButton> &values);
    void drawKeyAddRow(const char *id, std::vector<fra::KeyCode> &values);
    void drawMouseAddRow(const char *id, std::vector<fra::MouseButton> &values);
    void drawGamepadAddRow(const char *id, std::vector<fra::GamepadButton> &values);

    [[nodiscard]] std::vector<std::string> sortedActionNames() const;
    [[nodiscard]] std::vector<std::string> sortedAxisNames() const;

    skr::Arc<ProjectSession> mSession;
    skr::Arc<fg::Input> mInput;
    skr::Arc<fg::SceneSimulationState> mSimulation;

    skr::Arc<fra::EventManager> mEvents;
    skr::Arc<EditorPreferences> mPreferences;
    std::uint64_t mKeySubscription     = 0;
    std::uint64_t mMouseSubscription   = 0;
    std::uint64_t mGamepadSubscription = 0;
    Capture mCapture                   = Capture::None;

    fg::InputMap mDraft{};
    std::string mProjectRootKey;
    bool mDirty         = false;
    bool mWasOpen       = false;
    SelectionKind mKind = SelectionKind::None;
    std::string mSelected;

    char mNewActionName[64] = {};
    char mNewAxisName[64]   = {};
    char mRenameBuf[64]     = {};

    std::string mStatus;
    std::string mError;

    int mAddKeyIndex     = 0;
    int mAddMouseIndex   = 0;
    int mAddGamepadIndex = 0;
    int mAddNegKeyIndex  = 0;
    int mAddPosKeyIndex  = 0;
};
