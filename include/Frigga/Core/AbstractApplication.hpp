#pragma once

#include <Frigga/Export.hpp>

#include <vector>

#include "Freya/Core/AbstractApplication.hpp"
#include "Freya/Core/LightService.hpp"
#include "Frigga/Core/LayerStack.hpp"
#include "Frigga/Gui/GuiLayer.hpp"
#include "Frigga/Scene/Scene.hpp"

namespace FRIGGA_NAMESPACE
{
#define BIND_EVENT_FN(x) std::bind(&Application::x, this, std::placeholders::_1)

    class AnimationSystem;
    class FrameDispatcher;
    class RenderTrace;
    class SceneLoader;
    class SceneRenderer;

    class FRI_API AbstractApplication: public fra::AbstractApplication
    {
      public:
        AbstractApplication(const skr::Arc<skr::ServiceProvider> &serviceProvider);

        ~AbstractApplication();

        void Update() override;

        void OnEvent(Event &event);

        void PushLayer(skr::Arc<Layer> layer);
        void PushOverlay(skr::Arc<Layer> layer);

      protected:
        /// Called between BeginFrame and EndScene to queue scene draw commands.
        virtual void RenderScene() {}

        /// Called after onGuiBegin and before BeginFrame (editor: apply viewport claims).
        virtual void OnAfterGuiLayout() {}

        /// Called after Renderer::BeginFrame (editor: reassert panel RT if swapchain rebuild resized it).
        virtual void OnAfterBeginFrame() {}

        /// When false, skip bootstrapping a full-window viewport if the offscreen image is invalid.
        [[nodiscard]] virtual bool ShouldBootstrapViewportFallback() const
        {
            return true;
        }

        /// Called when the frame is fully recorded, right before Renderer::Present (which may
        /// block on the display).
        virtual void OnBeforePresent() {}

        /// Bind Frigga UI / LayerStack to Freya's main window scope (not a sibling).
        void createScope();

        /// Construct Freya-bound singletons from the main window provider so later
        /// root/Freyr lookups hit the cache instead of an unseeded scope.
        void warmFreyaBoundSingletons();

        skr::Arc<skr::ServiceScope> mScope;
        skr::Arc<GuiLayer>          mGuiLayer;
        skr::Arc<fra::LightService> mLights;
        skr::Arc<AnimationSystem>   mAnimation;
        skr::Arc<SceneRenderer>     mSceneRenderer;
        skr::Arc<FrameDispatcher>   mDispatcher;
        skr::Arc<SceneLoader>       mSceneLoader;
        skr::Arc<RenderTrace> mRenderTrace;
        std::uint32_t mFramesInFlight = 0;
    };

} // namespace FRIGGA_NAMESPACE
