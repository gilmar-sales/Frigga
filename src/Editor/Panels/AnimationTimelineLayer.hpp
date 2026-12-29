#pragma once

#include "Editor/History/CommandHistory.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freya/Asset/AnimationClip.hpp>

#include <Freyr/Freyr.hpp>
#include <Frigga/Core/Layer.hpp>

#include <string>
#include <vector>

struct ImVec2;

class AnimationTimelineLayer: public fg::Layer
{
  public:
    AnimationTimelineLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                           skr::Arc<fr::Registry> registry,
                           skr::Arc<fg::SceneSimulationState> simulation,
                           skr::Arc<CommandHistory> history);
    ~AnimationTimelineLayer() override = default;

    void onGui() override;

  private:
    /// The clip being shown and what may be done with it, for one frame.
    struct View
    {
        fg::AnimatorComponent *animator = nullptr;
        const fg::ModelAsset *model     = nullptr;
        const fra::AnimationClip *clip  = nullptr;
        /// The playhead: the entity's clip time, or a panel cursor while a graph drives it.
        float *position = nullptr;
        float duration  = 0.0f;
        float fps       = 30.0f;
        bool graph      = false;
        /// Play mode.
        bool readOnly = false;
    };

    enum class Drag
    {
        None,
        Playhead,
        /// A marker dragged on the track.
        Event,
        /// A time field dragged in the event list.
        Field,
    };

    void drawAnimator(fr::Entity entity, fg::AnimatorComponent &animator);
    void drawClipHeader(const View &view);
    void drawTransport(const View &view);
    void drawTrack(const View &view);
    void drawRuler(const View &view, const ImVec2 &origin, float usable, float scroll,
                   float viewWidth) const;
    void drawMarkers(const View &view, const ImVec2 &origin, float usable) const;
    void handleTrackMouse(const View &view, const ImVec2 &origin, float usable);
    void drawTrackMenu(const View &view);
    void drawEventList(const View &view);
    void handleKeys(const View &view);

    void syncStaged(const View &view);
    /// Saves mStaged to the clip and records the change for undo.
    void commit(const View &view);
    void addEvent(const View &view, float time);
    void deleteEvent(const View &view, int index);
    void beginRename(int index);
    void seek(const View &view, float time);
    void togglePlaying(const View &view);
    [[nodiscard]] static float Snap(const View &view, float time);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<CommandHistory> mHistory;

    /// Events as edited: drags preview here and are saved on release.
    std::vector<fra::AnimationEvent> mStaged;
    std::string mStagedKey;
    int mSelectedEvent = -1;
    int mRenaming      = -1;
    bool mFocusRename  = false;
    char mRenameBuf[128]{};
    Drag mDrag         = Drag::None;
    float mDragStartX  = 0.0f;
    bool mDragMoved    = false;
    float mMenuTime    = 0.0f;
    float mZoom        = 1.0f;
    float mGraphCursor = 0.0f;
    /// Clip whose events are edited while a graph drives the entity.
    std::string mGraphClip;
    std::string mGraphKey;
    std::string mError;
};
