#include <Frigga/Core/AbstractApplication.hpp>
#include <Frigga/Core/FrameDispatcher.hpp>

#include <Frigga/ECS/Systems/AnimationSystem.hpp>
#include <Frigga/Render/SceneRenderer.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneLoader.hpp>

#include "../Diagnostics/RenderTrace.hpp"

#include <Freya/Advanced.hpp>

namespace FRIGGA_NAMESPACE
{
    AbstractApplication::AbstractApplication(
        const skr::Arc<skr::ServiceProvider> &serviceProvider)
        : fra::AbstractApplication(serviceProvider)
    {
        createScope();
        warmFreyaBoundSingletons();
    }

    AbstractApplication::~AbstractApplication()
    {
        auto layerStack = mScope->GetServiceProvider()->GetService<LayerStack>();
        for(const auto &layer : *layerStack)
        {
            layer->onDettach();
        }
    }

    void AbstractApplication::createScope()
    {
        // Freya 0.44+: Window / Renderer / EventManager / WindowOptions are scoped
        // to the main window. Nested Frigga services must share that scope.
        mScope = GetMainScope();

        mGuiLayer = mScope->GetServiceProvider()->GetService<GuiLayer>();
        PushLayer(mGuiLayer);
    }

    void AbstractApplication::warmFreyaBoundSingletons()
    {
        const auto sp = GetMainServiceProvider();
        if(!sp)
        {
            return;
        }

        // Scene hands out the main-window scope so gameplay modules can build Freya objects
        // that record on the frame's command pool (see Scene::GetWindowServices).
        sp->GetService<Scene>()->SetWindowServices(sp);
        (void)sp->GetService<Input>();
        mAnimation     = sp->GetService<AnimationSystem>();
        mSceneRenderer = sp->GetService<SceneRenderer>();
        mLights    = sp->GetService<fra::LightService>();
        mDispatcher    = sp->GetService<FrameDispatcher>();
        mSceneLoader   = sp->GetService<SceneLoader>();
        mSceneLoader->SetTerrainPreparer(
            // Not an owner: the renderer must not outlive the device with the loader.
            [renderer = mSceneRenderer.get()](std::span<const fra::TerrainData *const> terrains) {
                return renderer->PrepareTerrains(terrains);
            });
        mRenderTrace    = skr::MakeArc<RenderTrace>();
        mFramesInFlight = sp->GetService<fra::WindowOptions>()->frameCount;
    }

    void AbstractApplication::OnEvent(Event &event) {}

    void AbstractApplication::PushLayer(skr::Arc<Layer> layer)
    {
        auto layerStack = mScope->GetServiceProvider()->GetService<LayerStack>();
        layerStack->pushLayer(layer);
    }

    void AbstractApplication::PushOverlay(skr::Arc<Layer> layer)
    {
        auto layerStack = mScope->GetServiceProvider()->GetService<LayerStack>();
        layerStack->pushOverlay(layer);
    }

    void AbstractApplication::Update()
    {
        mRenderTrace->Begin();

        // Between frames: the previous frame is submitted and GPU anim upload staging
        // is closed, so the clip cache may evict unpinned clips here (see
        // AnimationSystem::ServiceGpuStreaming). Must stay before BeginFrame.
        if(mAnimation)
        {
            mAnimation->ServiceGpuStreaming();
        }
        if(mDispatcher)
        {
            mDispatcher->Drain();
        }
        if(mSceneLoader)
        {
            if(mSceneRenderer)
            {
                mSceneLoader->ReportTerrainBuild(mSceneRenderer->TerrainBuild());
            }
            mSceneLoader->Update();
        }
        mRenderTrace->Mark("Frame: streaming and loading");

        auto layerStack = mScope->GetServiceProvider()->GetService<LayerStack>();

        for(const auto &layer : *layerStack)
        {
            layer->onUpdate();
        }

        auto guiLayer = mGuiLayer;
        if(guiLayer == nullptr)
        {
            guiLayer = mScope->GetServiceProvider()->GetService<GuiLayer>();
        }

        guiLayer->begin();
        for(const auto &layer : *layerStack)
        {
            layer->onGuiBegin();
        }

        OnAfterGuiLayout();
        mRenderTrace->Mark("Frame: UI build");

        if(!fra::Advanced(*mRenderer).GetViewportImage().valid && mWindow &&
           ShouldBootstrapViewportFallback())
        {
            (void)fra::Advanced(*mRenderer)
                .SetViewportTarget(mWindow->GetWidth(), mWindow->GetHeight());
        }

        mRenderer->BeginFrame();
        mRenderTrace->Mark("Render: BeginFrame (wait for GPU and swapchain)");

        OnAfterBeginFrame();

        mRenderer->BeginBoneMatrixUploads();
        fra::Advanced(*mRenderer).GpuAnimation().BeginGpuAnimInstanceUploads();
        if(mLights)
        {
            mLights->BeginLightUploads();
        }
        mRenderer->BeginSceneInstances();
        mRenderTrace->Mark("Render: begin uploads");

        RenderScene();
        mRenderTrace->Mark("Frame: scene update (ECS)");

        // Draw after the ECS update has finished, outside any pipeline.
        if(mSceneRenderer)
        {
            mSceneRenderer->Draw(mWindow ? mWindow->GetDeltaTime() : 0.0f);
        }
        mRenderTrace->Mark("Render: submit scene draws");

        mRenderer->EndSceneInstances();
        mRenderTrace->Mark("Render: upload scene instances");
        if(mLights)
        {
            mLights->EndLightUploads();
        }
        mRenderer->EndBoneMatrixUploads();
        mRenderTrace->Mark("Render: upload lights and bones");
        fra::Advanced(*mRenderer).GpuAnimation().EndGpuAnimInstanceUploads();
        if(mAnimation)
        {
            mAnimation->CommitGpuAnimationFrame();
        }

        mRenderTrace->Mark("Render: GPU anim uploads and events");

        mRenderer->EndScene();
        mRenderTrace->Mark("Render: record passes (EndScene)");
        mRenderTrace->Gpu(*mRenderer, mFramesInFlight);

        for(const auto &layer : *layerStack)
        {
            layer->onGuiEnd();
        }
        guiLayer->end();

        OnBeforePresent();
        mRenderTrace->Mark("Render: UI panels and recording");
        mRenderTrace->Submitting(mFramesInFlight);
        mRenderer->Present();
        mRenderTrace->Mark("Render: submit and present");
    }

} // namespace FRIGGA_NAMESPACE
