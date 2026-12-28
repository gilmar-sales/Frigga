#include <Frigga/Gui/GuiLayer.hpp>

#include <Frigga/Gui/DragCursorLock.hpp>
#include <Frigga/Gui/Styles/Styles.hpp>
#include <Frigga/Gui/ImGuiVulkanLifetime.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Frigga/Gui/Backends/imgui_impl_sdl3.h>
#include <Frigga/Gui/Backends/imgui_impl_vulkan.h>

#include <Freyr/Diagnostics/Profiling.hpp>
#include <SDL3/SDL.h>

#include <algorithm>

#include <Freya/Advanced.hpp>
#include <Freya/Core/Window.hpp>
#include <Freya/Events/EventManager.hpp>
#include <Freya/Events/Window.hpp>
#include <Freya/WindowOptions.hpp>

#include <vulkan/vulkan.h>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        class WindowPointer final: public DragCursorLock::Pointer
        {
          public:
            explicit WindowPointer(fra::Window &window) : mWindow(window)
            {
            }

            bool HasKeyboardFocus() const override
            {
                return mWindow.HasKeyboardFocus();
            }

            bool IsRelativeMouseMode() const override
            {
                return mWindow.IsRelativeMouseMode();
            }

            void SetRelativeMouseMode(bool enabled) override
            {
                mWindow.SetRelativeMouseMode(enabled);
            }

            void WarpMouse(float x, float y) override
            {
                mWindow.WarpMouse(x, y);
            }

          private:
            fra::Window &mWindow;
        };

        bool &PendingPipelineRecreate()
        {
            static bool pending = false;
            return pending;
        }

        // ImGui uses SDL window coordinates. Freya converts mouse motion to drawable
        // pixels, so forward the original events in polling order before translation.
        void ProcessImGuiEvent(const void *event, void *)
        {
            const auto *sdl = static_cast<const SDL_Event *>(event);
            if(sdl->type >= SDL_EVENT_GAMEPAD_AXIS_MOTION &&
               sdl->type <= SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED &&
               !(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableGamepad))
            {
                return;
            }
            if(DragCursorLock::ProcessEvent(*sdl))
            {
                return;
            }
            ImGui_ImplSDL3_ProcessEvent(sdl);
        }

        void SyncGamepadNavigation(bool allowGamepad)
        {
            auto &io = ImGui::GetIO();
            const bool enabled = (io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0;
            if(enabled == allowGamepad)
            {
                return;
            }

            // SDL3 polls controllers even when navigation is disabled. Give ImGui an
            // empty list during Play, then rescan on Stop to pick up hotplug changes.
            if(!allowGamepad)
            {
                io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
                ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
            }
            else
            {
                io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
                ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoFirst);
            }
        }
    } // namespace

    void GuiLayer::onAttach()
    {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
        io.ConfigFlags |= ImGuiConfigFlags_DpiEnableScaleViewports;

        configureStyle();

        StylePhantomDark();

        mRenderer = mServiceProvider->GetService<fra::Renderer>();
        const fra::ImGuiNativeHandles native =
            fra::Advanced(*mRenderer).GetImGuiNativeHandles();

        ImGui_ImplSDL3_InitForVulkan(static_cast<SDL_Window *>(native.window));

        std::uint32_t imageCount = native.minImageCount;
        if(const auto options = mServiceProvider->GetService<fra::WindowOptions>())
        {
            imageCount = std::max(imageCount, options->frameCount);
        }
        imageCount = std::max(imageCount, mRenderer->GetFrameCount());
        imageCount = std::max(imageCount, 2u);
        ImGuiVulkanLifetime::SetFramesInFlight(imageCount);

        auto imguiSdl3VulkanInitInfo     = ImGui_ImplVulkan_InitInfo{};
        imguiSdl3VulkanInitInfo.Instance = static_cast<VkInstance>(native.instance);
        imguiSdl3VulkanInitInfo.PhysicalDevice =
            static_cast<VkPhysicalDevice>(native.physicalDevice);
        imguiSdl3VulkanInitInfo.Device = static_cast<VkDevice>(native.device);
        imguiSdl3VulkanInitInfo.Queue =
            static_cast<VkQueue>(native.graphicsQueue);
        imguiSdl3VulkanInitInfo.QueueFamily       = native.graphicsQueueFamily;
        imguiSdl3VulkanInitInfo.ImageCount         = imageCount;
        imguiSdl3VulkanInitInfo.MinImageCount      = native.minImageCount;
        // Each ImGui_ImplVulkan_AddTexture (viewport, material thumbnails) takes one set from this
        // pool. Exhausting it makes the backend update a null set and crash, so leave generous room.
        imguiSdl3VulkanInitInfo.DescriptorPoolSize = 1024;
        imguiSdl3VulkanInitInfo.PipelineInfoMain.RenderPass =
            static_cast<VkRenderPass>(native.renderPass);

        ImGui_ImplVulkan_Init(&imguiSdl3VulkanInitInfo);

        mPlatform = mServiceProvider->GetService<fra::IPlatform>();
        mPlatform->SetNativeEventObserver(ProcessImGuiEvent, nullptr);

        if(!mEventCallbackRegistered)
        {
            if(auto events = mServiceProvider->GetService<fra::EventManager>())
            {
                // Defer until end(): Freya rebuilds the UI render pass in
                // BeginFrame on resize; recreating here would bind the old pass.
                events->Subscribe<fra::WindowResizeEvent>(
                    [](const fra::WindowResizeEvent &) {
                        RequestRecreateMainPipeline();
                    });
            }
            mEventCallbackRegistered = true;
        }
    }

    void GuiLayer::onDettach()
    {
        if(mPlatform)
        {
            mPlatform->SetNativeEventObserver(nullptr, nullptr);
            mPlatform.reset();
        }

        if(!ImGui::GetCurrentContext())
        {
            return;
        }

        VkDevice device = VK_NULL_HANDLE;
        if(mRenderer)
        {
            const fra::ImGuiNativeHandles native =
                fra::Advanced(*mRenderer).GetImGuiNativeHandles();
            device = static_cast<VkDevice>(native.device);
        }

        // Drain deferred viewport descriptors and idle before ImGui tears down
        // frame buffers / pipeline still referenced by Freya command buffers.
        ImGuiVulkanLifetime::FlushImmediate(device);

        // ViewportsEnable requires an explicit destroy while the platform +
        // renderer backends are still alive (DestroyContext alone asserts).
        ImGui::DestroyPlatformWindows();
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        PendingPipelineRecreate() = false;
    }

    void GuiLayer::onEvent(Event &event)
    {
        if(m_blockEvents)
        {
            ImGuiIO &io = ImGui::GetIO();
            event.Handled |= event.isInCategory(EventCategoryMouse) & io.WantCaptureMouse;
            event.Handled |= event.isInCategory(EventCategoryKeyboard) & io.WantCaptureKeyboard;
        }
    }

    void GuiLayer::RequestRecreateMainPipeline()
    {
        PendingPipelineRecreate() = true;
    }

    void GuiLayer::RecreateMainPipeline(const skr::Arc<fra::Renderer> &renderer)
    {
        if(renderer == nullptr || ImGui::GetCurrentContext() == nullptr)
        {
            return;
        }

        const fra::ImGuiNativeHandles native =
            fra::Advanced(*renderer).GetImGuiNativeHandles();
        if(native.device == nullptr || native.renderPass == nullptr)
        {
            return;
        }

        // CreateMainPipeline destroys the previous VkPipeline immediately.
        vkDeviceWaitIdle(static_cast<VkDevice>(native.device));

        ImGui_ImplVulkan_PipelineInfo pipelineInfo {};
        pipelineInfo.RenderPass = static_cast<VkRenderPass>(native.renderPass);
        ImGui_ImplVulkan_CreateMainPipeline(&pipelineInfo);
        PendingPipelineRecreate() = false;
    }

    void GuiLayer::flushPendingPipelineRecreate()
    {
        if(!PendingPipelineRecreate() || mRenderer == nullptr)
        {
            return;
        }
        RecreateMainPipeline(mRenderer);
    }

    void GuiLayer::begin()
    {
        ImGuiVulkanLifetime::Tick();

        const auto simulation = mServiceProvider->GetService<SceneSimulationState>();
        SyncGamepadNavigation(!simulation || !simulation->IsPlaying());
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
    }

    void GuiLayer::end()
    {
        auto renderer = mServiceProvider->GetService<fra::Renderer>();

        // Do not overwrite io.DisplaySize here. ImGui_ImplSDL3_NewFrame already
        // sets DisplaySize (SDL window points) and DisplayFramebufferScale
        // (pixels/points). Freya's Window::GetWidth/Height track drawable pixels
        // after resize — stomping DisplaySize with that on HiDPI (4K@200%) makes
        // FramebufferScale apply twice: soft viewports and mis-scaled UI.

        {
            FREYR_TRACE("USER", "UI: ImGui::Render");
            ImGui::Render();
        }
        WindowPointer pointer(*mServiceProvider->GetService<fra::Window>());
        DragCursorLock::EndFrame(&pointer);

        // After Freya BeginFrame (possible swapchain/UI-pass rebuild).
        flushPendingPipelineRecreate();

        ImDrawData *drawData = ImGui::GetDrawData();
        if(drawData != nullptr && drawData->TotalVtxCount > 0)
        {
            FREYR_TRACE("USER", "UI: record main window");
            auto advanced = fra::Advanced(*renderer);
            if(advanced.BeginUI())
            {
                ImGui_ImplVulkan_RenderDrawData(
                    drawData,
                    static_cast<VkCommandBuffer>(advanced.NativeCommandBuffer()));
                advanced.EndUI();
            }
        }

        ImGuiIO &io = ImGui::GetIO();
        if(io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
        {
            FREYR_TRACE("USER", "UI: detached windows");
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }
    }

    void GuiLayer::configureStyle()
    {
        StyleModernMetrics();
    }

} // namespace FRIGGA_NAMESPACE
