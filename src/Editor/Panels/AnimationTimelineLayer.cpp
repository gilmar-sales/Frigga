#include "AnimationTimelineLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/History/AnimatorCommand.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <Frigga/Animation/ClipEventSidecar.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <format>

namespace
{
    constexpr float kMaxZoom = 32.0f;

    [[nodiscard]] std::string UniqueEventName(const std::vector<fra::AnimationEvent> &events)
    {
        for(int i = 1; i < 1000; ++i)
        {
            const std::string candidate = i == 1 ? "Event" : "Event " + std::to_string(i);
            if(std::ranges::find(events, candidate, &fra::AnimationEvent::name) == events.end())
            {
                return candidate;
            }
        }
        return "Event";
    }

    [[nodiscard]] int FindEvent(const std::vector<fra::AnimationEvent> &events,
                                const std::string &name, float time)
    {
        for(std::size_t i = 0; i < events.size(); ++i)
        {
            if(events[i].name == name && std::abs(events[i].timeSec - time) < 0.0005f)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    /// Distance between labelled ticks: the smallest round step at least @p minPixels wide.
    [[nodiscard]] float MajorStep(float pixelsPerSecond, float fps, float minPixels)
    {
        const std::array steps{1.0f / fps, 2.0f / fps, 5.0f / fps, 10.0f / fps, 0.5f, 1.0f,
                               2.0f,       5.0f,       10.0f,      30.0f,       60.0f};
        float best = 60.0f;
        for(const float step: steps)
        {
            if(step * pixelsPerSecond >= minPixels)
            {
                best = std::min(best, step);
            }
        }
        return best;
    }

    void SameLineIfFits(float width)
    {
        ImGui::SameLine();
        if(ImGui::GetContentRegionAvail().x < width)
        {
            ImGui::NewLine();
        }
    }
} // namespace

AnimationTimelineLayer::AnimationTimelineLayer(skr::Arc<fg::AssetRegistry> assets,
                                               skr::Arc<SelectionContext> selection,
                                               skr::Arc<fr::Registry> registry,
                                               skr::Arc<fg::SceneSimulationState> simulation,
                                               skr::Arc<CommandHistory> history)
    : Layer("Timeline"), mAssets(std::move(assets)), mSelection(std::move(selection)),
      mRegistry(std::move(registry)), mSimulation(std::move(simulation)),
      mHistory(std::move(history))
{
}

void AnimationTimelineLayer::onGui()
{
    const auto title = EditorDock::WindowId(getName().c_str());
    // Space and the arrows are transport keys here, not widget navigation.
    if(!ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_NoNavInputs))
    {
        ImGui::End();
        return;
    }

    const fr::Entity selection = mSelection->Get();
    if(selection == SelectionContext::Invalid || !mRegistry->IsAlive(selection) ||
       !mRegistry->HasComponent<fg::AnimatorComponent>(selection))
    {
        AnimationUi::EmptyState("Nothing to scrub",
                                "Select an entity with an Animator to see its clip and events.");
    }
    else
    {
        mRegistry->TryGetComponents<fg::AnimatorComponent>(
            selection, [&](fg::AnimatorComponent &animator) { drawAnimator(selection, animator); });
    }
    ImGui::End();
}

void AnimationTimelineLayer::drawAnimator(fr::Entity entity, fg::AnimatorComponent &animator)
{
    View view;
    view.animator = &animator;
    view.graph    = animator.useAnimGraph;
    view.readOnly = mSimulation->IsPlaying();
    view.model    = AnimationUi::FindOrLoadModel(*mAssets, animator.modelSource);
    if(view.model == nullptr || view.model->clips.empty())
    {
        if(AnimationUi::EmptyState("No clips", "The Animator needs a model with animation clips.",
                                   "Open Animator"))
        {
            ImGui::SetWindowFocus(EditorDock::WindowId("Animator").c_str());
        }
        return;
    }

    if(view.graph)
    {
        const auto key = std::format("{}\n{}", entity, animator.modelSource);
        if(key != mGraphKey)
        {
            mGraphKey          = key;
            mGraphCursor       = 0.0f;
            const auto &states = animator.animGraph.states;
            const auto state =
                std::ranges::find(states, animator.clipName, &fg::AnimGraphStateDef::name);
            mGraphClip = state != states.end() ? state->clip : std::string{};
        }
        view.clip     = AnimationUi::ResolveClip(*view.model, mGraphClip);
        view.position = &mGraphCursor;
    }
    else
    {
        view.clip     = AnimationUi::ResolveClip(*view.model, animator.clipName);
        view.position = &animator.timeSec;
    }
    view.duration = std::max(view.clip->duration, 0.001f);
    view.fps      = AnimationUi::ClipFps(*view.clip);

    syncStaged(view);
    drawClipHeader(view);
    // The header may have switched clips: the rest starts again next frame.
    if(mStagedKey != view.model->relativePath + '\n' + view.clip->name)
    {
        return;
    }
    drawTransport(view);
    drawTrack(view);
    if(!mError.empty())
    {
        AnimationUi::Notice(mError.c_str(), Carbon::Color().supportError);
    }
    drawEventList(view);
    handleKeys(view);
}

void AnimationTimelineLayer::syncStaged(const View &view)
{
    const auto key = view.model->relativePath + '\n' + view.clip->name;
    if(key != mStagedKey)
    {
        mStagedKey     = key;
        mSelectedEvent = -1;
        mRenaming      = -1;
        mDrag          = Drag::None;
        mZoom          = 1.0f;
        mError.clear();
        mStaged = view.clip->events;
    }
    // Undo, redo and reloads change the clip behind the panel.
    else if(mDrag != Drag::Event && mDrag != Drag::Field && mRenaming < 0 &&
            !ClipEventsCommand::Same(mStaged, view.clip->events))
    {
        mStaged = view.clip->events;
    }
    if(mSelectedEvent >= static_cast<int>(mStaged.size()))
    {
        mSelectedEvent = -1;
    }
}

void AnimationTimelineLayer::drawClipHeader(const View &view)
{
    auto &animator = *view.animator;
    if(view.graph)
    {
        const auto text = std::format(
            "The Anim Graph drives this character (state \"{}\"), so the playhead below does not "
            "move it. Pick any clip to edit its events.",
            animator.clipName.empty() ? "none" : animator.clipName);
        AnimationUi::Notice(text.c_str(), Carbon::Color().supportInfo);
    }
    else if(!view.readOnly && !animator.previewInEdit)
    {
        AnimationUi::Notice("Preview in Edit is off: the character does not follow the playhead.",
                            Carbon::Color().supportWarning);
        if(Carbon::Button("Enable preview", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
        {
            animator.previewInEdit = true;
        }
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled(view.graph ? "Events of" : "Clip");
    ImGui::SameLine();
    const float width = std::min(ImGui::GetContentRegionAvail().x, Carbon::Px(320.0f));
    std::string picked;
    if(view.graph)
    {
        if(AnimationUi::ClipPicker("clip", *view.model, view.clip->name, picked,
                                   {.allowFirst = false, .width = width}))
        {
            mGraphClip   = picked;
            mGraphCursor = 0.0f;
            mStagedKey.clear();
        }
    }
    else
    {
        ImGui::BeginDisabled(view.readOnly);
        if(AnimationUi::ClipPicker("clip", *view.model, animator.clipName, picked,
                                   {.width = width}))
        {
            AnimationUi::AssignClip(animator, *view.model, picked);
            mStagedKey.clear();
        }
        ImGui::EndDisabled();
    }
}

void AnimationTimelineLayer::drawTransport(const View &view)
{
    auto &animator      = *view.animator;
    const bool enabled  = !view.readOnly;
    const float frame   = 1.0f / view.fps;
    const float current = *view.position;

    if(AnimationUi::IconButton(ICON_FG_SKIP_BACK, "start", "Go to start (Home)", enabled))
    {
        seek(view, 0.0f);
    }
    ImGui::SameLine(0.0f, 0.0f);
    if(AnimationUi::IconButton(ICON_FG_CHEVRON_LEFT, "prev",
                               "Previous frame (Left, Shift: 10 frames)", enabled))
    {
        seek(view, (std::ceil(current * view.fps - 0.001f) - 1.0f) * frame);
    }
    ImGui::SameLine(0.0f, 0.0f);
    if(AnimationUi::IconButton(animator.playing ? ICON_FG_PAUSE : ICON_FG_PLAY, "play",
                               view.graph ? "Pause or resume the graph preview (Space)"
                                          : "Play or pause (Space)",
                               enabled))
    {
        togglePlaying(view);
    }
    ImGui::SameLine(0.0f, 0.0f);
    if(AnimationUi::IconButton(ICON_FG_CHEVRON_RIGHT, "next",
                               "Next frame (Right, Shift: 10 frames)", enabled))
    {
        seek(view, (std::floor(current * view.fps + 0.001f) + 1.0f) * frame);
    }
    ImGui::SameLine(0.0f, 0.0f);
    if(AnimationUi::IconButton(ICON_FG_STEP, "end", "Go to end (End)", enabled))
    {
        seek(view, view.duration);
    }
    ImGui::SameLine(0.0f, Carbon::Px(8.0f));
    if(AnimationUi::IconButton(ICON_FG_REPEAT, "loop",
                               view.graph ? "Loop: set per state in the Anim Graph" : "Loop",
                               enabled && !view.graph, !view.graph && animator.loop))
    {
        animator.loop = !animator.loop;
    }

    SameLineIfFits(Carbon::Px(72.0f));
    ImGui::BeginDisabled(!enabled);
    ImGui::SetNextItemWidth(Carbon::Px(72.0f));
    ImGui::DragFloat("##speed", &animator.speed, 0.01f, 0.0f, 8.0f, "%.2fx",
                     ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Playback speed");
    ImGui::EndDisabled();

    // Monospace and padded, so the row does not move while playing.
    const auto readout =
        std::format("{:6.3f} / {:.3f} s   frame {:3} / {}", *view.position, view.duration,
                    static_cast<int>(std::lround(*view.position * view.fps)),
                    static_cast<int>(std::lround(view.duration * view.fps)));
    ImGui::PushFont(Carbon::MonoFont(), 0.0f);
    SameLineIfFits(ImGui::CalcTextSize(readout.c_str()).x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(readout.c_str());
    ImGui::PopFont();

    SameLineIfFits(Carbon::Px(128.0f));
    ImGui::BeginDisabled(!enabled);
    if(Carbon::Button("Add event", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        addEvent(view, Snap(view, *view.position));
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Add an event at the playhead (or double-click the track)");

    if(mZoom > 1.001f)
    {
        SameLineIfFits(Carbon::Px(48.0f));
        if(AnimationUi::IconButton(ICON_FG_FIT, "fit", "Show the whole clip (Ctrl+wheel zooms)"))
        {
            mZoom = 1.0f;
        }
    }
}

void AnimationTimelineLayer::drawTrack(const View &view)
{
    const float height = Carbon::Px(72.0f) + ImGui::GetStyle().ScrollbarSize;
    if(!ImGui::BeginChild("##track", ImVec2{0.0f, height}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar |
                              ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs))
    {
        ImGui::EndChild();
        return;
    }

    const ImGuiIO &io     = ImGui::GetIO();
    const float viewWidth = std::max(ImGui::GetWindowWidth(), Carbon::Px(120.0f));
    const float pad       = Carbon::Px(16.0f);
    const float windowX   = ImGui::GetWindowPos().x;
    float scroll          = ImGui::GetScrollX();
    const bool hovered    = ImGui::IsWindowHovered();

    if(hovered && io.KeyCtrl && io.MouseWheel != 0.0f)
    {
        const float oldUsable = viewWidth * mZoom - pad * 2.0f;
        const float mouseX    = io.MousePos.x - windowX;
        const float anchor    = (mouseX + scroll - pad) / oldUsable;
        mZoom                 = std::clamp(mZoom * std::pow(1.25f, io.MouseWheel), 1.0f, kMaxZoom);
        scroll                = anchor * (viewWidth * mZoom - pad * 2.0f) + pad - mouseX;
        ImGui::SetScrollX(std::max(scroll, 0.0f));
    }
    else if(hovered && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f))
    {
        ImGui::SetScrollX(scroll - (io.MouseWheel + io.MouseWheelH) * Carbon::Px(48.0f));
    }

    const float width  = viewWidth * mZoom;
    const float usable = std::max(width - pad * 2.0f, 1.0f);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImVec2 origin{start.x + pad, start.y};

    ImGui::InvisibleButton("##surface", ImVec2{width, Carbon::Px(68.0f)});
    // Keep the wheel here instead of scrolling the panel.
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);

    handleTrackMouse(view, origin, usable);
    drawRuler(view, origin, usable, scroll, viewWidth);
    drawMarkers(view, origin, usable);

    // Follow the playhead of a running preview.
    if(view.animator->playing && !view.graph && mZoom > 1.001f && mDrag == Drag::None)
    {
        const float x = pad + *view.position / view.duration * usable - scroll;
        if(x < 0.0f || x > viewWidth - pad)
        {
            ImGui::SetScrollX(std::max(*view.position / view.duration * usable, 0.0f));
        }
    }

    drawTrackMenu(view);
    ImGui::EndChild();

    if(!view.readOnly && !view.graph)
    {
        if(const auto drop = AnimationUi::AcceptClipDrop())
        {
            if(const auto *model = AnimationUi::FindOrLoadModel(*mAssets, drop->modelPath))
            {
                AnimationUi::AssignClip(*view.animator, *model, drop->clipName);
                mStagedKey.clear();
            }
        }
    }
}

void AnimationTimelineLayer::handleTrackMouse(const View &view, const ImVec2 &origin, float usable)
{
    const ImVec2 mouse    = ImGui::GetMousePos();
    const float rulerH    = Carbon::Px(24.0f);
    const bool onRuler    = mouse.y < origin.y + rulerH;
    const float mouseTime = std::clamp((mouse.x - origin.x) / usable, 0.0f, 1.0f) * view.duration;

    int hit       = -1;
    float nearest = Carbon::Px(8.0f);
    for(std::size_t i = 0; !onRuler && i < mStaged.size(); ++i)
    {
        const float distance =
            std::abs(origin.x + mStaged[i].timeSec / view.duration * usable - mouse.x);
        if(distance <= nearest)
        {
            nearest = distance;
            hit     = static_cast<int>(i);
        }
    }

    if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && mDrag == Drag::None)
    {
        if(hit >= 0)
        {
            const auto &event = mStaged[static_cast<std::size_t>(hit)];
            ImGui::SetTooltip("%s  ·  %.3f s\nDrag to move (Alt: no snapping)", event.name.c_str(),
                              event.timeSec);
        }
        else
        {
            ImGui::SetTooltip("%.3f s\nDrag to scrub, double-click the track to add an event",
                              Snap(view, mouseTime));
        }
    }

    if(view.readOnly)
    {
        mDrag = Drag::None;
        return;
    }

    if(ImGui::IsItemActivated())
    {
        mDragStartX = mouse.x;
        mDragMoved  = false;
        if(hit >= 0)
        {
            mDrag          = Drag::Event;
            mSelectedEvent = hit;
            mRenaming      = -1;
        }
        else
        {
            mDrag          = Drag::Playhead;
            mSelectedEvent = -1;
        }
    }
    if(!onRuler && hit < 0 && ImGui::IsItemHovered() &&
       ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        mDrag = Drag::None;
        addEvent(view, Snap(view, mouseTime));
        return;
    }

    if(mDrag == Drag::Playhead)
    {
        seek(view, Snap(view, mouseTime));
    }
    else if(mDrag == Drag::Event && mSelectedEvent >= 0)
    {
        mDragMoved |= std::abs(mouse.x - mDragStartX) > Carbon::Px(3.0f);
        if(mDragMoved)
        {
            mStaged[static_cast<std::size_t>(mSelectedEvent)].timeSec = Snap(view, mouseTime);
        }
    }
    if((mDrag == Drag::Playhead || mDrag == Drag::Event) &&
       !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        const bool moved = mDrag == Drag::Event && mDragMoved;
        mDrag            = Drag::None;
        if(moved)
        {
            commit(view);
        }
    }

    if(ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        mSelectedEvent = hit;
        mMenuTime      = Snap(view, mouseTime);
        ImGui::OpenPopup("##menu");
    }
}

void AnimationTimelineLayer::drawRuler(const View &view, const ImVec2 &origin, float usable,
                                       float scroll, float viewWidth) const
{
    ImDrawList *draw   = ImGui::GetWindowDrawList();
    const auto &color  = Carbon::Color();
    const float rulerH = Carbon::Px(24.0f);
    const float trackH = Carbon::Px(44.0f);
    const float pps    = usable / view.duration;
    const float endX   = origin.x + usable;

    draw->AddRectFilled(ImVec2{origin.x, origin.y + rulerH},
                        ImVec2{endX, origin.y + rulerH + trackH}, Carbon::U32(color.layer01));
    draw->AddLine(ImVec2{origin.x, origin.y + rulerH}, ImVec2{endX, origin.y + rulerH},
                  Carbon::U32(color.borderStrong));

    const float major = MajorStep(pps, view.fps, Carbon::Px(64.0f));
    float minor       = 1.0f / view.fps;
    if(minor * pps < Carbon::Px(6.0f))
    {
        minor = major / 5.0f;
    }

    const float visibleFrom = std::max(scroll - Carbon::Px(64.0f), 0.0f) / pps;
    const float visibleTo = std::min(view.duration, (scroll + viewWidth + Carbon::Px(64.0f)) / pps);
    for(int i = static_cast<int>(visibleFrom / minor); i * minor <= visibleTo + 0.0001f; ++i)
    {
        const float x = origin.x + i * minor * pps;
        draw->AddLine(ImVec2{x, origin.y + rulerH - Carbon::Px(4.0f)}, ImVec2{x, origin.y + rulerH},
                      Carbon::U32(color.borderSubtle));
    }
    for(int i = static_cast<int>(visibleFrom / major); i * major <= visibleTo + 0.0001f; ++i)
    {
        const float time = i * major;
        const float x    = origin.x + time * pps;
        draw->AddLine(ImVec2{x, origin.y + Carbon::Px(4.0f)}, ImVec2{x, origin.y + rulerH + trackH},
                      Carbon::U32(color.borderSubtle));
        const auto label = std::format("{:.2f}s", time);
        if(x + Carbon::Px(4.0f) + ImGui::CalcTextSize(label.c_str()).x <= endX + Carbon::Px(12.0f))
        {
            draw->AddText(ImVec2{x + Carbon::Px(4.0f), origin.y}, Carbon::U32(color.textSecondary),
                          label.c_str());
        }
    }
    // Where the clip ends.
    draw->AddLine(ImVec2{endX, origin.y}, ImVec2{endX, origin.y + rulerH + trackH},
                  Carbon::U32(color.borderStrong));
}

void AnimationTimelineLayer::drawMarkers(const View &view, const ImVec2 &origin, float usable) const
{
    ImDrawList *draw   = ImGui::GetWindowDrawList();
    const auto &color  = Carbon::Color();
    const float rulerH = Carbon::Px(24.0f);
    const float trackH = Carbon::Px(44.0f);
    const float cy     = origin.y + rulerH + trackH * 0.5f;
    const float r      = Carbon::Px(6.0f);
    const auto timeToX = [&](float time) {
        return origin.x + std::clamp(time / view.duration, 0.0f, 1.0f) * usable;
    };

    for(std::size_t i = 0; i < mStaged.size(); ++i)
    {
        const float x       = timeToX(mStaged[i].timeSec);
        const bool selected = static_cast<int>(i) == mSelectedEvent;
        draw->AddQuadFilled(ImVec2{x, cy - r}, ImVec2{x + r, cy}, ImVec2{x, cy + r},
                            ImVec2{x - r, cy},
                            Carbon::U32(selected ? color.interactive : color.supportSuccess));
        if(selected)
        {
            draw->AddQuad(ImVec2{x, cy - r}, ImVec2{x + r, cy}, ImVec2{x, cy + r},
                          ImVec2{x - r, cy}, Carbon::U32(color.textPrimary), Carbon::Px(1.0f));
        }
        // Staged events are unsorted during a drag, so look for the closest one to the right.
        float next = origin.x + usable;
        for(const auto &other: mStaged)
        {
            const float otherX = timeToX(other.timeSec);
            if(otherX > x)
            {
                next = std::min(next, otherX);
            }
        }
        const auto &name = mStaged[i].name;
        if(next - x > ImGui::CalcTextSize(name.c_str()).x + r * 3.0f)
        {
            draw->AddText(ImVec2{x + r + Carbon::Px(4.0f), cy - ImGui::GetFontSize() * 0.5f},
                          Carbon::U32(color.textPrimary), name.c_str());
        }
    }

    const float x      = timeToX(*view.position);
    const ImU32 head   = Carbon::U32(view.graph ? color.textSecondary : color.supportError);
    const float arrow  = Carbon::Px(5.0f);
    const float arrowY = origin.y + rulerH - Carbon::Px(8.0f);
    draw->AddLine(ImVec2{x, arrowY}, ImVec2{x, origin.y + rulerH + trackH}, head, Carbon::Px(2.0f));
    draw->AddTriangleFilled(ImVec2{x - arrow, arrowY}, ImVec2{x + arrow, arrowY},
                            ImVec2{x, arrowY + arrow * 1.5f}, head);
}

void AnimationTimelineLayer::drawTrackMenu(const View &view)
{
    if(!ImGui::BeginPopup("##menu"))
    {
        return;
    }
    if(mSelectedEvent >= 0)
    {
        const int index = mSelectedEvent;
        ImGui::TextDisabled("%s", mStaged[static_cast<std::size_t>(index)].name.c_str());
        ImGui::Separator();
        if(ImGui::MenuItem("Rename", "F2"))
        {
            beginRename(index);
        }
        if(ImGui::MenuItem("Move to playhead"))
        {
            mStaged[static_cast<std::size_t>(index)].timeSec = *view.position;
            commit(view);
        }
        if(ImGui::MenuItem(ICON_FG_TRASH " Delete", "Delete"))
        {
            deleteEvent(view, index);
        }
        ImGui::Separator();
    }
    if(ImGui::MenuItem("Add event here"))
    {
        addEvent(view, mMenuTime);
    }
    ImGui::EndPopup();
}

void AnimationTimelineLayer::drawEventList(const View &view)
{
    if(mStaged.empty())
    {
        AnimationUi::Hint("No events in this clip. Events tell gameplay and audio when something "
                          "happens, such as a footstep.");
        return;
    }

    if(!ImGui::BeginTable(
           "##events", 4,
           ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH,
           ImVec2{0.0f, std::max(ImGui::GetContentRegionAvail().y, Carbon::Px(96.0f))}))
    {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Event", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, Carbon::Px(88.0f));
    ImGui::TableSetupColumn("Frame", ImGuiTableColumnFlags_WidthFixed, Carbon::Px(56.0f));
    ImGui::TableSetupColumn("##delete", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
    ImGui::TableHeadersRow();

    int remove = -1;
    for(int i = 0; i < static_cast<int>(mStaged.size()); ++i)
    {
        auto &event = mStaged[static_cast<std::size_t>(i)];
        ImGui::PushID(i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if(mRenaming == i)
        {
            if(mFocusRename)
            {
                ImGui::SetKeyboardFocusHere();
                mFocusRename = false;
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputText("##name", mRenameBuf, sizeof(mRenameBuf),
                             ImGuiInputTextFlags_AutoSelectAll);
            if(ImGui::IsItemDeactivated())
            {
                mRenaming = -1;
                if(!ImGui::IsKeyPressed(ImGuiKey_Escape) && mRenameBuf[0] != '\0')
                {
                    event.name = mRenameBuf;
                    commit(view);
                }
                ImGui::PopID();
                // Saving may reorder the list: draw it again next frame.
                break;
            }
        }
        else
        {
            ImGui::AlignTextToFramePadding();
            if(ImGui::Selectable(event.name.c_str(), mSelectedEvent == i,
                                 ImGuiSelectableFlags_AllowDoubleClick))
            {
                mSelectedEvent = i;
                if(!view.readOnly)
                {
                    seek(view, event.timeSec);
                    if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                    {
                        beginRename(i);
                    }
                }
            }
            ImGui::SetItemTooltip("Double-click or F2 to rename");
        }

        ImGui::BeginDisabled(view.readOnly);
        ImGui::TableNextColumn();
        float time = event.timeSec;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if(ImGui::DragFloat("##time", &time, 1.0f / view.fps, 0.0f, view.duration, "%.3f s",
                            ImGuiSliderFlags_AlwaysClamp))
        {
            event.timeSec  = Snap(view, time);
            mSelectedEvent = i;
            // Hold the staged copy until the drag ends.
            mDrag = Drag::Field;
        }
        const bool edited = ImGui::IsItemDeactivatedAfterEdit();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%d", static_cast<int>(std::lround(event.timeSec * view.fps)));
        ImGui::TableNextColumn();
        if(AnimationUi::IconButton(ICON_FG_TRASH, "delete", "Delete event (Delete)",
                                   !view.readOnly))
        {
            remove = i;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
        if(edited)
        {
            mDrag = Drag::None;
            commit(view);
            break;
        }
    }
    ImGui::EndTable();
    if(remove >= 0)
    {
        deleteEvent(view, remove);
    }
}

void AnimationTimelineLayer::handleKeys(const View &view)
{
    const ImGuiIO &io = ImGui::GetIO();
    if(view.readOnly || io.WantTextInput || io.KeyCtrl || ImGui::IsAnyItemActive() ||
       !ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
    {
        return;
    }
    const float frames = io.KeyShift ? 10.0f : 1.0f;
    const float frame  = *view.position * view.fps;
    if(ImGui::IsKeyPressed(ImGuiKey_Space, false))
    {
        togglePlaying(view);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
    {
        seek(view, (std::ceil(frame - 0.001f) - frames) / view.fps);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_RightArrow))
    {
        seek(view, (std::floor(frame + 0.001f) + frames) / view.fps);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_Home, false))
    {
        seek(view, 0.0f);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_End, false))
    {
        seek(view, view.duration);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_Delete, false) && mSelectedEvent >= 0)
    {
        deleteEvent(view, mSelectedEvent);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_F2, false) && mSelectedEvent >= 0)
    {
        beginRename(mSelectedEvent);
    }
}

void AnimationTimelineLayer::commit(const View &view)
{
    const std::string path = view.model->relativePath;
    const std::string clip = view.clip->name;
    const auto before      = view.clip->events;
    auto after             = mStaged;
    fg::NormalizeClipEvents(after, view.clip->duration);
    if(ClipEventsCommand::Same(before, after))
    {
        mStaged = before;
        return;
    }

    // Sorting moves events around: keep the selection on the same one.
    std::string selectedName;
    float selectedTime = 0.0f;
    if(mSelectedEvent >= 0)
    {
        const auto &event = mStaged[static_cast<std::size_t>(mSelectedEvent)];
        selectedName      = event.name;
        selectedTime      = std::clamp(event.timeSec, 0.0f, view.clip->duration);
    }

    ClipEventsCommand::Writer writer = [assets = mAssets, path,
                                        clip](const ClipEventsCommand::Events &events) {
        if(assets->FindModel(path) == nullptr)
        {
            (void)assets->AcquireModel(path);
        }
        return assets->SetClipEvents(path, clip, events);
    };

    std::string error;
    if(!mAssets->SetClipEvents(path, clip, after, &error))
    {
        mError         = "Could not save the events: " + error;
        mStaged        = before;
        mSelectedEvent = -1;
        return;
    }
    mError.clear();
    if(auto command = ClipEventsCommand::Make(std::move(writer), before, after))
    {
        mHistory->Push(std::move(command));
    }
    mStaged        = std::move(after);
    mSelectedEvent = FindEvent(mStaged, selectedName, selectedTime);
}

void AnimationTimelineLayer::addEvent(const View &view, float time)
{
    const auto name = UniqueEventName(mStaged);
    mStaged.push_back(fra::AnimationEvent{.name = name, .timeSec = time});
    mSelectedEvent = static_cast<int>(mStaged.size()) - 1;
    commit(view);
    if(mSelectedEvent >= 0)
    {
        beginRename(mSelectedEvent);
    }
}

void AnimationTimelineLayer::deleteEvent(const View &view, int index)
{
    mStaged.erase(mStaged.begin() + index);
    mSelectedEvent = -1;
    mRenaming      = -1;
    commit(view);
}

void AnimationTimelineLayer::beginRename(int index)
{
    std::snprintf(mRenameBuf, sizeof(mRenameBuf), "%s",
                  mStaged[static_cast<std::size_t>(index)].name.c_str());
    mSelectedEvent = index;
    mRenaming      = index;
    mFocusRename   = true;
}

void AnimationTimelineLayer::seek(const View &view, float time)
{
    *view.position = std::clamp(time, 0.0f, view.duration);
    // Scrubbing stops the automatic advance until play is pressed again.
    if(!view.graph)
    {
        view.animator->playing = false;
    }
}

void AnimationTimelineLayer::togglePlaying(const View &view)
{
    auto &animator = *view.animator;
    if(!animator.playing && !view.graph && !animator.loop &&
       animator.timeSec >= view.duration - 0.001f)
    {
        animator.timeSec = 0.0f;
    }
    animator.playing = !animator.playing;
}

float AnimationTimelineLayer::Snap(const View &view, float time)
{
    if(!ImGui::GetIO().KeyAlt)
    {
        time = std::round(time * view.fps) / view.fps;
    }
    return std::clamp(time, 0.0f, view.duration);
}
