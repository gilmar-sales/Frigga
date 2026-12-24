#include <Frigga/Core/AbstractApplication.hpp>
#include <Frigga/Core/FrameDispatcher.hpp>

#include <Frigga/ECS/Systems/AnimationSystem.hpp>
#include <Frigga/Render/SceneRenderer.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneLoader.hpp>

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
            mSceneLoader->Update();
        }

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

        if(!fra::Advanced(*mRenderer).GetViewportImage().valid && mWindow &&
           ShouldBootstrapViewportFallback())
        {
            (void)fra::Advanced(*mRenderer)
                .SetViewportTarget(mWindow->GetWidth(), mWindow->GetHeight());
        }

        mRenderer->BeginFrame();

        OnAfterBeginFrame();

        mRenderer->BeginBoneMatrixUploads();
        fra::Advanced(*mRenderer).GpuAnimation().BeginGpuAnimInstanceUploads();
        if(mLights)
        {
            mLights->BeginLightUploads();
        }
        mRenderer->BeginSceneInstances();

        RenderScene();

        // Draw after the ECS update has finished, outside any pipeline.
        if(mSceneRenderer)
        {
            mSceneRenderer->Draw(mWindow ? mWindow->GetDeltaTime() : 0.0f);
        }

        mRenderer->EndSceneInstances();
        if(mLights)
        {
            mLights->EndLightUploads();
        }
        mRenderer->EndBoneMatrixUploads();
        fra::Advanced(*mRenderer).GpuAnimation().EndGpuAnimInstanceUploads();
        if(mAnimation)
        {
            mAnimation->CommitGpuAnimationFrame();
        }

        mRenderer->EndScene();

        for(const auto &layer : *layerStack)
        {
            layer->onGuiEnd();
        }
        guiLayer->end();

        OnBeforePresent();
        mRenderer->Present();
    }

} // namespace FRIGGA_NAMESPACE
