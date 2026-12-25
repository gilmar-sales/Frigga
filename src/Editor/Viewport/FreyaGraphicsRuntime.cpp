#include "FreyaGraphicsRuntime.hpp"

#include <Frigga/Gui/GuiLayer.hpp>

#include <vulkan/vulkan.hpp>

namespace editor
{
    namespace
    {
        GraphicsReloadResult FinishReload(const skr::Arc<fra::Renderer> &renderer)
        {
            renderer->RebuildSwapChain();
            fg::GuiLayer::RecreateMainPipeline(renderer);
            return GraphicsReloadResult {.rebuiltSwapChain = true};
        }
    } // namespace

    GraphicsReloadResult ApplyShaderRoot(const skr::Arc<fra::Renderer> &renderer,
                                         const skr::Arc<fra::EngineOptions> &engineOptions,
                                         std::string shaderRoot)
    {
        if(!renderer || !engineOptions)
        {
            return {};
        }

        engineOptions->shaderRoot = std::move(shaderRoot);
        return FinishReload(renderer);
    }

    GraphicsReloadResult ApplyEnvironmentMap(const skr::Arc<skr::ServiceProvider> &services,
                                             const skr::Arc<fra::Renderer> &renderer,
                                             const skr::Arc<fra::WindowOptions> &options,
                                             std::string environmentMapPath)
    {
        GraphicsReloadResult result {};
        if(!services || !renderer || !options)
        {
            return result;
        }

        // Freya v0.66 made IBLService private and exposes no reload API, so the new map is
        // only picked up when IBL is rebuilt (next launch). rebuiltIbl stays false.
        options->environmentMapPath = std::move(environmentMapPath);

        result.rebuiltSwapChain = FinishReload(renderer).rebuiltSwapChain;
        return result;
    }

    GraphicsReloadResult ApplyReverseZ(const skr::Arc<fra::Renderer> &renderer,
                                       const skr::Arc<fra::WindowOptions> &options,
                                       const bool reverseZ)
    {
        if(!renderer || !options)
        {
            return {};
        }

        fra::SetFlag(options->renderFlags, fra::RenderFlags::ReverseZ, reverseZ);
        return FinishReload(renderer);
    }

    GraphicsReloadResult RebuildRenderGraph(const skr::Arc<fra::Renderer> &renderer)
    {
        if(!renderer)
        {
            return {};
        }
        return FinishReload(renderer);
    }

} // namespace editor
