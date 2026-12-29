#pragma once

#include "Editor/AnimGraph/AnimGraphEdit.hpp"
#include "Editor/AnimGraph/AnimGraphGeometry.hpp"
#include "Frigga/Animation/AnimationController.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"

#include <Freyr/Freyr.hpp>
#include <imgui.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// State and actions shared by the parts of the Anim Graph window.
namespace animgraph::ui
{
    /// What the window remembers about each entity during the session.
    struct EntityView
    {
        fr::Generation generation = 0;
        View view;
        /// False until the graph was framed once.
        bool framed = false;
        Selection selection;
        /// Any State was added from the menu; it also shows while a transition uses it.
        bool showAnyState = false;
    };

    enum class CanvasMode
    {
        Idle,
        PressNode,
        DragNodes,
        BoxSelect,
        Pan,
        PressRight,
        /// Dragging from the edge of a node.
        DragLink,
        /// The add menu opens on release: a menu under a held button would pick its first item.
        PressAdd,
        /// "Make transition": the link follows the mouse until a click.
        PlaceLink
    };

    struct CanvasState
    {
        CanvasMode mode = CanvasMode::Idle;
        ImVec2 pressScreen;
        int button = 0;
        /// Node pressed or linked from.
        std::string node;
        /// The click on an already selected node narrows the selection when nothing is dragged.
        bool narrowOnRelease = false;
        bool additive        = false;
        /// Positions of all states when the drag started.
        std::vector<Vec2> origin;
        /// Whether the graph had no stored layout then, so a cancelled drag restores that.
        bool unbaked = false;
        Vec2 anyState;
    };

    enum class FrameRequest
    {
        None,
        All,
        Selection
    };

    /// What a right click or a drop on empty space refers to.
    struct MenuTarget
    {
        std::string state;
        std::optional<TransitionKey> transition;
        Vec2 world;
    };

    struct NameEdit
    {
        bool active = false;
        bool param  = false;
        bool seen   = false;
        bool done   = false;
        std::string target;
        std::string text;
    };

    /// Window state that outlives a frame.
    struct Session
    {
        bool snap = true;
        std::optional<bool> parametersOpen;
        std::optional<bool> inspectorOpen;
        char search[64]{};
        /// The parameter panel edits the preview value instead of the saved default.
        bool liveValues = false;

        FrameRequest frame = FrameRequest::None;
        std::string center;
        std::string hint;
        double hintUntil   = 0.0;
        int flashParam     = -1;
        double flashUntil  = 0.0;
        bool expandSamples = false;
        int selectedSample = 0;

        /// Popups are opened at the root of the window, whoever asks.
        bool openAddMenu     = false;
        bool openContextMenu = false;
        bool openProblems    = false;
        bool openCreate      = false;
        MenuTarget menu;
        std::string linkFrom;
        std::string deleteParam;
        Vec2 canvasCenter;

        CanvasState canvas;
        NameEdit name;
        /// Why the last rename was refused.
        std::string nameErrorTarget;
        std::string nameError;
    };

    /// What the running graph does, when there is one. Views into the evaluator.
    struct LiveState
    {
        bool active = false;
        std::string_view state;
        std::string_view previous;
        float normalized   = 0.0f;
        bool transitioning = false;
        float blend        = 0.0f;
        int transition     = -1;
    };

    /// One frame of the window. The graph must not change while it is drawn: edits are queued.
    struct Context
    {
        fr::Entity entity;
        fg::AnimatorComponent &animator;
        fg::AnimGraphDefinition &graph;
        const fg::ModelAsset *model;
        fg::AnimationController &controller;
        Session &session;
        EntityView &view;
        const std::vector<fg::AnimGraphIssue> &issues;
        /// Playing: the structure is read-only.
        bool readOnly = false;
        LiveState live;
        /// Display positions by state index.
        std::vector<Vec2> positions;
        Vec2 anyState;
        bool showAnyState = false;

        std::vector<std::function<void()>> edits;

        /// Queues a change of states or transitions; the layout shown is stored with it.
        template<typename Fn>
        void Edit(Fn fn)
        {
            edits.emplace_back([this, fn = std::move(fn)] {
                BakeLayout();
                fn();
            });
        }

        /// Queues a change that does not move anything.
        template<typename Fn>
        void EditValues(Fn fn)
        {
            edits.emplace_back(std::move(fn));
        }

        void BakeLayout()
        {
            if(NeedsLayout(graph))
            {
                ApplyPositions(graph, DisplayPositions(graph));
            }
        }

        void Apply()
        {
            // An edit may queue another one.
            for(std::size_t i = 0; i < edits.size(); ++i)
            {
                const auto edit = std::move(edits[i]);
                edit();
            }
            edits.clear();
        }

        void Hint(std::string text)
        {
            session.hint      = std::move(text);
            session.hintUntil = ImGui::GetTime() + 4.0;
        }
    };

    // --- Actions
    // ----------------------------------------------------------------------------------

    /// Adds a state at @p world, and a transition to it from @p linkFrom when not empty.
    void AddStateAt(Context &ctx, std::string kind, Vec2 world, std::string linkFrom = {});
    void AddClipStateAt(Context &ctx, std::string clip, Vec2 world, std::string linkFrom = {});
    /// Adds and selects the transition, or explains why it cannot exist.
    void Connect(Context &ctx, std::string from, std::string to);
    void StartTransition(Context &ctx, std::string from);
    void DeleteSelection(Context &ctx);
    void DuplicateSelection(Context &ctx);
    void SetEntryState(Context &ctx, std::string state);
    void PlayState(Context &ctx, const std::string &state);
    void AutoArrange(Context &ctx);
    /// Asks first when the graph has states.
    void RequestCreateFromClips(Context &ctx);
    void CreateFromClips(Context &ctx);
    void AddClipsNotUsed(Context &ctx);
    /// Selects what the issue is about and brings it into view.
    void RevealIssue(Context &ctx, const fg::AnimGraphIssue &issue);
    void ShowAnimatorPanel();

    [[nodiscard]] std::string_view StateNameOf(const fg::AnimGraphDefinition &graph, int index);
} // namespace animgraph::ui
