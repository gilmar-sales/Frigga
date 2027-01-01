#include "PlayWindowApplication.hpp"

#include "EditorWindowLayout.hpp"

#include <Frigga/Graphics/GraphicsConfigIO.hpp>
#include <Frigga/Render/SceneRenderer.hpp>
#include <Frigga/Scene/Scene.hpp>

namespace
{
    constexpr const char *kPlayPipelines[] = {"Simulation", "Main", "HierarchyPropagation",
                                              "Render"};
} // namespace

PlayWindowApplication::PlayWindowApplication(const skr::Arc<skr::ServiceProvider> &serviceProvider)
    : fg::AbstractApplication(serviceProvider),
      mRegistry(serviceProvider->GetService<fr::Registry>()),
      mSystemManager(serviceProvider->GetService<fr::SystemManager>()),
      mSimulation(serviceProvider->GetService<fg::SceneSimulationState>()),
      mInput(GetMainServiceProvider()->GetService<fg::Input>())
{
    const auto logger  = serviceProvider->GetService<skr::Logger<PlayWindowApplication>>();
    const auto session = GetMainServiceProvider()->GetService<ProjectSession>();
    const auto startup = serviceProvider->GetService<EditorStartup>();

    if(!session || !startup || !startup->project || !mSimulation || !mSystemManager)
    {
        logger->LogError("Play window needs --project <frigga.project>");
        mWindow->Close();
        return;
    }

    if(!session->OpenForPlayWindow(*startup->project))
    {
        logger->LogError("Unable to open project for play: {}", session->GetLastError());
        mWindow->Close();
        return;
    }

    if(const auto scene = GetMainServiceProvider()->GetService<fg::Scene>())
    {
        scene->PreferGameplayCamera();
    }

    if(session->HasProjectGraphics())
    {
        GetMainServiceProvider()->GetService<fg::SceneRenderer>()->SetFoliageSettings(
            fg::MakeFoliageSettings(session->ProjectGraphicsConfig()));
    }

    EditorWindowLayout::Maximize(*mWindow);
    enablePlayPipelines();
    mSimulation->SetProfileOnPlay(startup->profile);
    mProfileSecondsLeft = startup->profileSeconds;
    mSimulation->Play();
    if(mInput)
    {
        // The whole window is the gameplay viewport; the play window has no Editor panels.
        mInput->SetGameplayViewportHovered(true);
    }
    if(startup->profile)
    {
        logger->LogInformation(
            "Play window profiling: Freyr trace is written when the window closes");
    }
}

void PlayWindowApplication::EndPlaySession()
{
    if(mSimulation && mSimulation->IsPlaying())
    {
        mSimulation->Stop();
    }
}

void PlayWindowApplication::enablePlayPipelines()
{
    for(const auto pipeline: kPlayPipelines)
    {
        if(const auto pipelineId = mSystemManager->FindPipelineId(pipeline))
        {
            mSystemManager->SetPipelineEnabled(*pipelineId, true);
        }
    }
}

void PlayWindowApplication::RenderScene()
{
    if(mSimulation)
    {
        mSimulation->FlushPending();
    }
    if(mProfileSecondsLeft > 0.0f && mSimulation)
    {
        mProfileSecondsLeft -= mWindow->GetDeltaTime();
        if(mProfileSecondsLeft <= 0.0f)
        {
            // Stopping writes the trace; it is applied before the window goes away.
            mSimulation->Stop();
            mSimulation->FlushPending();
            mWindow->Close();
            return;
        }
    }
    enablePlayPipelines();
    if(mInput)
    {
        mInput->BeginFrame(mWindow->GetDeltaTime());
    }
    mRegistry->ExecuteTasks();
    mRegistry->Update(mWindow->GetDeltaTime());
}
