#pragma once

#include <Freya/Freya.hpp>
#include <Skirnir/Skirnir.hpp>

#include <string>

namespace editor
{

    struct GraphicsReloadResult
    {
        bool rebuiltSwapChain = false;
        bool rebuiltIbl       = false;
    };

    /// shaderRoot is process-wide, so it lives in EngineOptions (not per window).
    GraphicsReloadResult ApplyShaderRoot(const skr::Arc<fra::Renderer> &renderer,
                                         const skr::Arc<fra::EngineOptions> &engineOptions,
                                         std::string shaderRoot);

    GraphicsReloadResult ApplyEnvironmentMap(const skr::Arc<skr::ServiceProvider> &services,
                                             const skr::Arc<fra::Renderer> &renderer,
                                             const skr::Arc<fra::WindowOptions> &options,
                                             std::string environmentMapPath);

    GraphicsReloadResult ApplyReverseZ(const skr::Arc<fra::Renderer> &renderer,
                                       const skr::Arc<fra::WindowOptions> &options, bool reverseZ);

    /// Rebuilds the swapchain and scene resources. Call after changing a WindowOptions field
    /// that the passes read only when they are built (SSAO/bloom resolution, depth precision,
    /// motion blur enabled).
    GraphicsReloadResult RebuildRenderGraph(const skr::Arc<fra::Renderer> &renderer);

} // namespace editor
