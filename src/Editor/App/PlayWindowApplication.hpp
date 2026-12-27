#pragma once

#include "EditorStartup.hpp"
#include "ProjectSession.hpp"

#include <Frigga/Core/AbstractApplication.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freyr/Core/SystemManager.hpp>

/// Standalone game window started by `Editor --play-window --project <frigga.project>`.
///
/// Runs one play session of the project with no Editor layers, no MCP service and no viewport
/// claims: the Editor's UI is never built or drawn in this process, so the frame cost and any
/// Freyr Perfetto trace (`--profile`) describe the game alone. Loads the scene from disk.
class PlayWindowApplication final: public fg::AbstractApplication
{
  public:
    PlayWindowApplication(const skr::Arc<skr::ServiceProvider> &serviceProvider);

    /// Ends the play session after the window closed. Stopping is what finishes a Freyr
    /// profiling trace, so the trace is only written when this runs.
    void EndPlaySession();

  protected:
    void RenderScene() override;

    /// The play window presents straight to the swapchain; there is no Editor viewport target.
    [[nodiscard]] bool ShouldBootstrapViewportFallback() const override
    {
        return false;
    }

  private:
    void enablePlayPipelines();

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fr::SystemManager> mSystemManager;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::Input> mInput;
        float mProfileSecondsLeft = 0.0f;
};
