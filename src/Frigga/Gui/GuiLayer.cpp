#include <Frigga/Gui/GuiLayer.hpp>

#include <Frigga/Gui/Styles/Styles.hpp>
#include <Frigga/Gui/ImGuiVulkanLifetime.hpp>

#include <Frigga/Gui/Backends/imgui_impl_sdl3.h>
#include <Frigga/Gui/Backends/imgui_impl_vulkan.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <vector>

#include <Freya/Advanced.hpp>
#include <Freya/Events/EventManager.hpp>
#include <Freya/Events/Gamepad.hpp>
#include <Freya/Events/Keyboard.hpp>
#include <Freya/Events/Mouse.hpp>
#include <Freya/Events/Window.hpp>
#include <Freya/WindowOptions.hpp>

#include <vulkan/vulkan.h>

namespace FRIGGA_NAMESPACE
{
    struct PendingImGuiSdlEvents
    {
        std::vector<SDL_Event> events;
    };

    namespace
    {
        struct KeyModState
        {
            bool shift    = false;
            bool ctrl     = false;
            bool alt      = false;
            bool capsLock = false;
        };

        bool &PendingPipelineRecreate()
        {
            static bool pending = false;
            return pending;
        }

        /// Freya's Window::pollEvents drops SDL wheel/text events before ImGui
        /// sees them. Capture via SDL_AddEventWatch and flush in begin().
        bool SDLCALL CaptureDroppedSdlEvents(void *userdata, SDL_Event *event)
        {
            if(event == nullptr || userdata == nullptr)
            {
                return true;
            }

            switch(event->type)
            {
            case SDL_EVENT_MOUSE_WHEEL:
            case SDL_EVENT_TEXT_INPUT:
                static_cast<PendingImGuiSdlEvents *>(userdata)->events.push_back(*event);
                break;
            default:
                break;
            }

            return true;
        }

        void DispatchImGuiKey(const fra::KeyCode key, const bool down,
                              const SDL_WindowID windowId, KeyModState &mods)
        {
            const auto scancode = static_cast<SDL_Scancode>(key);

            if(key == fra::KeyCode::LShift || key == fra::KeyCode::RShift)
            {
                mods.shift = down;
            }
            else if(key == fra::KeyCode::LCtrl || key == fra::KeyCode::RCtrl)
            {
                mods.ctrl = down;
            }
            else if(key == fra::KeyCode::LAlt || key == fra::KeyCode::RAlt)
            {
                mods.alt = down;
            }
            else if(key == fra::KeyCode::CapsLock && down)
            {
                mods.capsLock = !mods.capsLock;
            }

            const auto keymod = static_cast<SDL_Keymod>(
                (mods.shift ? SDL_KMOD_SHIFT : SDL_KMOD_NONE) |
                (mods.ctrl ? SDL_KMOD_CTRL : SDL_KMOD_NONE) |
                (mods.alt ? SDL_KMOD_ALT : SDL_KMOD_NONE));

            SDL_Event ev {};
            ev.type         = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            ev.key.windowID = windowId;
            ev.key.scancode = scancode;
            ev.key.key      = SDL_GetKeyFromScancode(scancode, keymod, false);
            ev.key.mod      = keymod;
            ev.key.repeat   = false;
            ev.key.down     = down;
            ev.key.which    = 0;
            ImGui_ImplSDL3_ProcessEvent(&ev);
        }

        void DispatchImGuiMouseButton(const fra::MouseButton button, const bool down,
                                      const SDL_WindowID windowId)
        {
            SDL_Event ev {};
            ev.type            = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            ev.button.windowID = windowId;
            ev.button.button   = static_cast<std::uint8_t>(button);
            ev.button.down     = down;
            ev.button.clicks   = 1;
            ev.button.which    = 0;
            ImGui_ImplSDL3_ProcessEvent(&ev);
        }

        void DispatchImGuiMouseMove(const fra::MouseMoveEvent &event,
                                    const SDL_WindowID windowId)
        {
            SDL_Event ev {};
            ev.type            = SDL_EVENT_MOUSE_MOTION;
            ev.motion.windowID = windowId;
            ev.motion.x        = event.x;
            ev.motion.y        = event.y;
            ev.motion.xrel     = event.deltaX;
            ev.motion.yrel     = event.deltaY;
            ev.motion.which    = 0;
            ImGui_ImplSDL3_ProcessEvent(&ev);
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

        auto sdlWindow              = static_cast<SDL_Window *>(native.window);
        const SDL_WindowID windowId = SDL_GetWindowID(sdlWindow);

        ImGui_ImplSDL3_InitForVulkan(sdlWindow);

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

        if(mPendingSdlEvents == nullptr)
        {
            mPendingSdlEvents = skr::MakeArc<PendingImGuiSdlEvents>();
            SDL_AddEventWatch(CaptureDroppedSdlEvents, mPendingSdlEvents.get());
        }

        if(!mEventCallbackRegistered)
        {
            if(auto events = mServiceProvider->GetService<fra::EventManager>())
            {
                auto mods = skr::MakeArc<KeyModState>();
                events->Subscribe<fra::KeyPressedEvent>(
                    [windowId, mods](const fra::KeyPressedEvent &event) {
                        DispatchImGuiKey(event.key, true, windowId, *mods);
                    });
                events->Subscribe<fra::KeyReleasedEvent>(
                    [windowId, mods](const fra::KeyReleasedEvent &event) {
                        DispatchImGuiKey(event.key, false, windowId, *mods);
                    });
                events->Subscribe<fra::MouseButtonPressedEvent>(
                    [windowId](const fra::MouseButtonPressedEvent &event) {
                        DispatchImGuiMouseButton(event.button, true, windowId);
                    });
                events->Subscribe<fra::MouseButtonReleasedEvent>(
                    [windowId](const fra::MouseButtonReleasedEvent &event) {
                        DispatchImGuiMouseButton(event.button, false, windowId);
                    });
                events->Subscribe<fra::MouseMoveEvent>(
                    [windowId](const fra::MouseMoveEvent &event) {
                        DispatchImGuiMouseMove(event, windowId);
                    });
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
        if(mPendingSdlEvents != nullptr)
        {
            SDL_RemoveEventWatch(CaptureDroppedSdlEvents, mPendingSdlEvents.get());
            mPendingSdlEvents.reset();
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
        if(mPendingSdlEvents != nullptr)
        {
            for(const SDL_Event &event : mPendingSdlEvents->events)
            {
                ImGui_ImplSDL3_ProcessEvent(&event);
            }
            mPendingSdlEvents->events.clear();
        }

        ImGuiVulkanLifetime::Tick();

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

        ImGui::Render();

        // After Freya BeginFrame (possible swapchain/UI-pass rebuild).
        flushPendingPipelineRecreate();

        ImDrawData *drawData = ImGui::GetDrawData();
        if(drawData != nullptr && drawData->TotalVtxCount > 0)
        {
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
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }
    }

    void GuiLayer::configureStyle()
    {
        StyleModernMetrics();
    }

} // namespace FRIGGA_NAMESPACE
