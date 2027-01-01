#include "RuntimeApplication.hpp"
#include <Frigga/Graphics/ShaderGraphSlots.hpp>
#include <Freya/EngineOptions.hpp>
#include <Frigga/Gui/GuiLayer.hpp>
#include <Frigga/Graphics/GraphicsConfigIO.hpp>
#include <Frigga/Render/SceneRenderer.hpp>

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Audio/IAudioEngine.hpp>
#include <Frigga/Diagnostics/RuntimeDiagnostics.hpp>
#include <Frigga/ECS/EcsLayout.hpp>
#include <Frigga/Input/InputMapIO.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>

RuntimeApplication::RuntimeApplication(const skr::Arc<skr::ServiceProvider> &serviceProvider)
    : fg::AbstractApplication(serviceProvider),
      mRegistry(serviceProvider->GetService<fr::Registry>()),
      mSystemManager(serviceProvider->GetService<fr::SystemManager>()),
      mScene(GetMainServiceProvider()->GetService<fg::Scene>()),
      mInput(GetMainServiceProvider()->GetService<fg::Input>()),
      mSimulation(serviceProvider->GetService<fg::SceneSimulationState>())
{
    const auto logger  = serviceProvider->GetService<skr::Logger<RuntimeApplication>>();
    const auto project = serviceProvider->GetService<RuntimeProject>();
    const auto assets  = serviceProvider->GetService<fg::AssetRegistry>();
    const auto modules = serviceProvider->GetService<fg::GameplayModuleHost>();

    if(!project || !assets || !modules || !mScene || !mSimulation)
    {
        mWindow->Close();
        return;
    }

    if(const char *profilePath = std::getenv("FRIGGA_PROFILE_FILE"))
    {
        mProfiler = std::make_unique<fg::FrameProfiler>(profilePath);
    }

    assets->SetResourcesRoot(project->root / "Resources");
    const auto slots = fg::ShaderGraphSlots::Read(
        assets->ResourcesRoot(), serviceProvider->GetService<fra::EngineOptions>()->shaderRoot);
    if(slots != fg::ShaderGraphSlots{} &&
       slots.Install(*serviceProvider->GetService<fra::MaterialTechniqueRegistry>()))
    {
        mRenderer->RebuildSwapChain();
        fg::GuiLayer::RecreateMainPipeline(mRenderer);
    }
    if(fg::GraphicsConfig graphics;
       fg::LoadGraphicsConfigFile(project->root / fg::kGraphicsConfigFileName, graphics))
    {
        serviceProvider->GetService<fg::SceneRenderer>()->SetFoliageSettings(
            fg::MakeFoliageSettings(graphics));
    }
    assets->SetAudioEngine(serviceProvider->GetService<fg::IAudioEngine>());
    assets->LoadAllBanks();
    if(mInput)
    {
        fg::InputMap map;
        std::string error;
        const auto inputPath = project->root / "input.json";
        if(std::filesystem::exists(inputPath) && fg::LoadInputMapFile(inputPath, map, &error))
        {
            mInput->LoadBindings(map);
        }
        else if(!error.empty())
        {
            logger->LogWarning("Input bindings were not loaded: {}", error);
        }
        mInput->SetGameplayViewportHovered(true);
    }

    std::vector<fg::ModuleLoadRequest> requests;
    for(const auto &entry: project->modules)
    {
        if(!entry.enabled)
        {
            continue;
        }
        const auto library = project->root / entry.library;
        if(!std::filesystem::exists(library))
        {
            logger->LogError("Published module is missing: {}", library.string());
            mWindow->Close();
            return;
        }
        requests.push_back(fg::ModuleLoadRequest{
            .id          = entry.id,
            .name        = entry.name,
            .libraryPath = library,
        });
    }
    if(!modules->LoadAll(requests, /*stageForReload=*/false))
    {
        logger->LogError("Unable to load gameplay modules: {}", modules->GetLastError());
        mWindow->Close();
        return;
    }
    fg::CrashReporter::AddBreadcrumb(std::format("Loaded {} gameplay module(s)", requests.size()));

    const auto ecsLayoutPath = project->root / fg::kEcsLayoutFileName;
    if(std::filesystem::exists(ecsLayoutPath))
    {
        fg::EcsLayout layout;
        std::string layoutError;
        if(!fg::LoadEcsLayoutFile(ecsLayoutPath, layout, &layoutError))
        {
            logger->LogError("Unable to load ECS layout: {}", layoutError);
            mWindow->Close();
            return;
        }
        const auto applied = fg::ApplyEcsLayout(*mRegistry, layout);
        if(!applied.ok)
        {
            logger->LogError("Unable to apply ECS layout: {}", applied.error);
            mWindow->Close();
            return;
        }
    }

    if(project->bakeNavigation)
    {
        mExitCode = bakeNavigation(project->root) ? 0 : 1;
        mWindow->Close();
        return;
    }

    // Scenes name materials by guid; the library holds the values and model material changes.
    (void)fg::SceneSerializer::LoadMaterialLibrary(
        *mScene, project->root / "Resources" / "Materials" / "library.json");

    if(!mScene->LoadScene(project->ScenePath()))
    {
        logger->LogError("Unable to load startup scene: {}", project->ScenePath().string());
        mWindow->Close();
        return;
    }
    fg::CrashReporter::AddBreadcrumb("Startup scene loaded");
    mScene->PreferGameplayCamera();

    for(const auto pipeline: {"Simulation", "Main", "HierarchyPropagation", "Render"})
    {
        if(const auto pipelineId = mSystemManager->FindPipelineId(pipeline))
        {
            mSystemManager->SetPipelineEnabled(*pipelineId, true);
        }
    }
    mSimulation->Play();
    // Published games start with relative mouse so LookX/LookY work without an Editor viewport.
    if(mInput)
    {
        mInput->SetCursorLocked(true);
    }
}

bool RuntimeApplication::bakeNavigation(const std::filesystem::path &root)
{
    using Bake = fg::SceneSimulationState::NavigationBake;
    std::error_code error;
    bool ok = true;
    for(const auto &entry: std::filesystem::recursive_directory_iterator(root / "Scenes", error))
    {
        if(entry.path().extension() != ".json")
        {
            continue;
        }
        const auto name = entry.path().filename().string();
        if(!mScene->LoadScene(entry.path()))
        {
            std::cout << "NavMesh " << name << ": unable to load the scene\n";
            ok = false;
            continue;
        }
        switch(mSimulation->BakeNavigation())
        {
        case Bake::NoSurface: break;
        case Bake::UpToDate: std::cout << "NavMesh " << name << ": up to date\n"; break;
        case Bake::Baked: std::cout << "NavMesh " << name << ": baked\n"; break;
        case Bake::Failed:
            std::cout << "NavMesh " << name << ": bake failed\n";
            ok = false;
            break;
        }
    }
    std::cout.flush();
    return ok && !error;
}

void RuntimeApplication::RenderScene()
{
    const auto frameStarted = std::chrono::steady_clock::now();
    if(mSimulation)
    {
        mSimulation->FlushPending();
    }
    for(const auto pipeline: {"Simulation", "Main", "HierarchyPropagation", "Render"})
    {
        if(const auto pipelineId = mSystemManager->FindPipelineId(pipeline))
        {
            mSystemManager->SetPipelineEnabled(*pipelineId, true);
        }
    }
    if(mInput)
    {
        mInput->BeginFrame(mWindow->GetDeltaTime());
    }
    mRegistry->ExecuteTasks();
    mRegistry->Update(mWindow->GetDeltaTime());

    // Apply gameplay cursor lock to the OS window (published builds have no Editor GameplayLayer).
    if(mInput && mWindow)
    {
        const bool wantGrab = mInput->IsCursorLocked();
        if(wantGrab != mWindow->IsMouseGrab())
        {
            mWindow->SetMouseGrab(wantGrab);
        }
    }

    if(mProfiler)
    {
        mProfiler->Record("RuntimeFrame", std::chrono::steady_clock::now() - frameStarted);
    }
}
